#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* Inspect the actual glyph bitmap for ┼ (U+253C) in LiberationMono, and
 * whether TTF_GetStringSize (11px) is wider than the cell (10px). */
int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    TTF_Font *f = TTF_OpenFont("/usr/share/fonts/liberation/LiberationMono-Regular.ttf", 16.0f);
    int gw = 0, gh = 0;
    TTF_GetStringSize(f, "M", 1, &gw, &gh);

    SDL_Window *win = SDL_CreateWindow("j", 64, 64, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);

    /* Draw ┼ once, alone, in a big white area so we can inspect the shape. */
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    TTF_Text *t = TTF_CreateText(eng, f, "\xe2\x94\xbc", 0);
    TTF_SetTextColor(t, 255, 255, 255, 255);
    TTF_DrawRendererText(t, 10, 10);
    TTF_DestroyText(t);

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    SDL_SaveBMP(s, "/tmp/opencode/junc.bmp");

    /* ASCII dump of the glyph area: '#' where bright. */
    Uint32 *px = (Uint32 *)s->pixels;
    for (int y = 8; y < 32; y++) {
        for (int x = 6; x < 26; x++) {
            Uint32 p = px[y * (s->pitch / 4) + x];
            Uint8 r, g, b, a;
            SDL_GetRGBA(p, SDL_GetPixelFormatDetails(s->format), NULL, &r, &g, &b, &a);
            putchar(r > 128 ? '#' : (r > 32 ? '+' : '.'));
        }
        putchar('\n');
    }
    printf("cell is %dx%d; glyph drawn at origin 10,10\n", gw, gh);
    return 0;
}
