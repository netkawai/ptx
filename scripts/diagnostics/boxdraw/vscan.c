#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* Draw a vertical ─│ column over 10 rows like ptx does, and report which
 * pixel rows of each cell contain ink. A correct box-drawing font fills the
 * full cell height so consecutive rows join. */
static void scan(TTF_Font *f, const char *label) {
    int gw = 0, gh = 0;
    TTF_GetStringSize(f, "M", 1, &gw, &gh);

    SDL_Window *win = SDL_CreateWindow("s", gw, gh * 10, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);

    for (int r = 0; r < 10; r++) {
        TTF_Text *t = TTF_CreateText(eng, f, "\xe2\x94\x82", 0);
        TTF_SetTextColor(t, 255, 255, 255, 255);
        TTF_DrawRendererText(t, 0, (float)(r * gh)); /* ptx: row*gh */
        TTF_DestroyText(t);
    }
    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    Uint32 *px = (Uint32 *)s->pixels;
    SDL_PixelFormatDetails *det = (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(s->format);

    printf("== %s (cell %dx%d) ==\n", label, gw, gh);
    /* ink rows inside cell 0 and the boundary between cell 0 and 1 */
    for (int y = 0; y < gh * 2; y++) {
        int on = 0;
        for (int x = 0; x < gw; x++) {
            Uint8 r, g, b, a;
            SDL_GetRGBA(px[y * (s->pitch / 4) + x], det, NULL, &r, &g, &b, &a);
            if (r > 128) on++;
        }
        printf("%2d %s cell%d%s\n", y, on ? "#" : ".", y / gh,
               (y % gh == 0) ? "  <-- cell top" : (y % gh == gh - 1) ? "  <-- cell bottom" : "");
    }
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();
    scan(TTF_OpenFont("/usr/share/fonts/liberation/LiberationMono-Regular.ttf", 16.0f), "LiberationMono");
    scan(TTF_OpenFont("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf", 16.0f), "AdwaitaMono");
    return 0;
}
