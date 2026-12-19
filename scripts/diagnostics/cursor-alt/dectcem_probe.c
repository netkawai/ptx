/* Tracks libvterm's DECTCEM (?25h/?25l) visibility across a real TUI stream
 * and shows how it relates to ptx's per-buffer repaint.
 *
 * The point: libvterm reports cursor visibility ONLY through the movecursor
 * callback's `visible` argument. ptx's cb_movecursor() discards it, so ptx's
 * renderer paints a cursor regardless of what the application asked for.
 *
 * Usage: scripts/diagnostics/cursor-alt/run.sh
 */
#include <stdio.h>
#include <string.h>

#include <vterm.h>

static int last_visible = 1;
static int movecursor_calls;
static int visible_change_calls;

static int on_movecursor(VTermPos pos, VTermPos oldpos, int visible, void *user) {
    (void)pos; (void)oldpos; (void)user;
    movecursor_calls++;
    if (visible != last_visible) visible_change_calls++;
    last_visible = visible;
    return 1;
}

static VTermScreenCallbacks cbs = { .movecursor = on_movecursor };

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s STREAM.bin\n", argv[0]); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    static char data[1 << 22];
    size_t n = fread(data, 1, sizeof(data), f);
    fclose(f);

    VTerm *vt = vterm_new(24, 80);
    vterm_set_utf8(vt, 1);
    VTermScreen *vts = vterm_obtain_screen(vt);
    vterm_screen_set_callbacks(vts, &cbs, NULL);
    vterm_screen_enable_altscreen(vts, 1);
    vterm_screen_reset(vts, 1);

    /* Feed byte-by-byte is wasteful; feed in chunks but record the
     * visibility after each complete ?2026 frame flush (the point where a
     * naive "repaint on every read" would observe the cursor). */
    size_t i = 0;
    int hidden_after_flush = 0, visible_after_flush = 0;
    while (i < n) {
        size_t end = i;
        while (end < n) {
            if (end + 8 <= n && memcmp(data + end, "\x1b[?2026l", 8) == 0) {
                end += 8;
                break;
            }
            end++;
        }
        vterm_input_write(vt, data + i, end - i);
        if (last_visible) visible_after_flush++;
        else hidden_after_flush++;
        i = end;
    }

    printf("movecursor calls: %d, visibility changes: %d\n",
           movecursor_calls, visible_change_calls);
    printf("chunks after which the app wants the cursor HIDDEN: %d\n",
           hidden_after_flush);
    printf("chunks after which the app wants the cursor VISIBLE: %d\n",
           visible_after_flush);
    printf("final visibility: %s\n", last_visible ? "visible" : "hidden");
    vterm_free(vt);
    return 0;
}
