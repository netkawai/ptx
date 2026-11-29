#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* Does the *loaded* font really provide these glyphs, and is TTF quietly
 * falling back to another face? Compare: font A vs font B, and the font's
 * own face list. */
static void report(const char *path) {
    TTF_Font *f = TTF_OpenFont(path, 16.0f);
    if (!f) { printf("%s: cannot open\n", path); return; }
    printf("%s\n", path);
    printf("  faces in file: %d\n", TTF_GetNumFontFaces(path));
    int cps[] = { 0x2500, 0x2502, 0x250C, 0x256D, 0x256E, 0x253C, 0x2588 };
    const char *names[] = { "─", "│", "┌", "╭", "╮", "┼", "█" };
    for (int i = 0; i < 7; i++) {
        int w = 0, h = 0;
        char buf[8] = {0};
        int n = cps[i] < 0x800 ? 2 : 3;
        if (cps[i] < 0x80) { buf[0] = (char)cps[i]; n = 1; }
        else if (cps[i] < 0x800) { buf[0] = (char)(0xC0 | (cps[i] >> 6)); buf[1] = (char)(0x80 | (cps[i] & 0x3F)); }
        else { buf[0] = (char)(0xE0 | (cps[i] >> 12)); buf[1] = (char)(0x80 | ((cps[i] >> 6) & 0x3F)); buf[2] = (char)(0x80 | (cps[i] & 0x3F)); }
        TTF_GetStringSize(f, buf, 0, &w, &h);
        printf("  U+%04X %s  has=%d  rendered %dx%d\n", cps[i], names[i],
               TTF_FontHasGlyph(f, cps[i]), w, h);
    }
    /* What does the surface actually contain, pixel-wise, for ┼? */
    SDL_Color white = { 255, 255, 255, 255 };
    /* Render the glyph as an image to inspect it. */
    TTF_TextEngine *eng = NULL;
    (void)eng;
    (void)white;
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();
    report("/usr/share/fonts/liberation/LiberationMono-Regular.ttf");
    report("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf");
    return 0;
}
