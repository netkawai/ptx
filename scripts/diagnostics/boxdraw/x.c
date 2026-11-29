#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* Draw the same glyphs two ways and report their rendered pixel extents. */
static void probe(TTF_Font *font, const char *fontname) {
    printf("== %s ==\n", fontname);
    for (int cp = 0x2500; cp <= 0x2503; cp++) {
        const char *g = cp == 0x2500 ? "\xe2\x94\x80"
                      : cp == 0x2501 ? "\xe2\x94\x81"
                      : cp == 0x2502 ? "\xe2\x94\x82"
                                     : "\xe2\x94\x83";
        int w = 0, h = 0;
        if (!TTF_GetStringSize(font, g, 0, &w, &h)) { printf("  cp %04x size fail\n", cp); continue; }
        printf("  U+%04X logical size %dx%d\n", cp, w, h);
    }
    int minx = 0, maxx = 0, miny = 0, maxy = 0, adv = 0;
    TTF_GetGlyphMetrics(font, 'M', &minx, &maxx, &miny, &maxy, &adv);
    printf("  'M' metrics: minx=%d maxx=%d miny=%d maxy=%d adv=%d\n", minx, maxx, miny, maxy, adv);
    /* Font-wide line metrics that decide where the baseline sits inside the
     * cell renderer draws at. */
    int fh = TTF_GetFontHeight(font);
    int fa = TTF_GetFontAscent(font);
    int fd = TTF_GetFontDescent(font);
    printf("  font height=%d ascent=%d descent=%d\n", fh, fa, fd);
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    const char *fonts[] = {
        "/usr/share/fonts/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    };
    for (int i = 0; i < 3; i++) {
        TTF_Font *f = TTF_OpenFont(fonts[i], 16.0f);
        if (!f) { printf("== %s: not found ==\n", fonts[i]); continue; }
        probe(f, fonts[i]);
    }
    return 0;
}
