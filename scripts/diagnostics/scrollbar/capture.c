/* Visual capture: renders the terminal's on-screen layout the way
 * render_terminal_cells() composes it -- a filled background, a grid of
 * "text" rows, and the vertical scrollbar in the right gutter -- into a CPU
 * scene and writes it to a BMP. Used to eyeball the scrollbar manually and as
 * a coarse "screen capture" check. */
#include <stdio.h>
#include <stdlib.h>

#include "adjustment.h"
#include "scrollbar.h"

#include <SDL3/SDL.h>

#define SCROLLBAR_W 12
#define W 480
#define H 320
#define PAD_X 0

int main(int argc, char **argv) {
    const char *out = argc > 1 ? argv[1] : "/tmp/opencode/ptx_frame.bmp";
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);

    /* 60 lines of history behind a 20-row page: a 1/4-tall slider. */
    int rows = 20, history = 60;
    PtxAdjustment *a = ptx_adjustment_new(0, 0, history + rows, 1,
                                          rows - 1, rows);
    PtxScrollbar *sb = ptx_scrollbar_new(PTX_ORIENTATION_VERTICAL, a);
    ptx_scrollbar_allocate(sb, (float)(W - SCROLLBAR_W), 0.0f,
                           (float)SCROLLBAR_W, (float)H);
    ptx_range_set_inverted(&sb->range, true);

    PtxError *error = NULL;
    PtxScene *scene = ptx_scene_cpu_new(W, H, &error);
    if (!scene || error) { fprintf(stderr, "scene failed\n"); return 1; }

    /* Terminal background (matches render.c BACKGROUND). */
    PtxColor bg = { 30 / 255.0f, 30 / 255.0f, 30 / 255.0f, 1.0f };
    PtxRect all = PTX_RECT_INIT(0, 0, W, H);
    ptx_snapshot_append_color(scene, &bg, &all);

    /* A "text" grid: alternating row bands so the page is visible under the
     * gutter and the scrollbar's position is easy to judge. */
    PtxColor band = { 70 / 255.0f, 70 / 255.0f, 90 / 255.0f, 1.0f };
    int gh = H / rows;
    for (int r = 0; r < rows; r += 2) {
        PtxRect rect = PTX_RECT_INIT(0, (float)(r * gh),
                                      (float)(W - SCROLLBAR_W), (float)gh);
        ptx_snapshot_append_color(scene, &band, &rect);
    }

    ptx_scrollbar_render(sb, scene);
    if (ptx_scene_get_error(scene)) {
        fprintf(stderr, "render error\n");
        return 1;
    }

    SDL_Surface *s = ptx_scene_get_pixels(scene, NULL, NULL);
    if (!SDL_SaveBMP(s, out)) {
        fprintf(stderr, "save failed: %s\n", SDL_GetError());
        return 1;
    }
    printf("wrote %s\n", out);

    ptx_scene_free(scene);
    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    return 0;
}
