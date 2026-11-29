#include "boxdraw.h"
#include <SDL3/SDL.h>
#include <stdio.h>

/* Verify joins: for a horizontal ─ run and a vertical │ run, no pixel row or
 * column inside the run may be blank (that is what made the dotted borders). */
static int run_check(SDL_Renderer *ren, int gw, int gh, uint32_t cp, int count, int vertical) {
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    for (int i = 0; i < count; i++)
        boxdraw_draw(ren, cp, (float)(vertical ? 0 : i * gw), (float)(vertical ? i * gh : 0),
                     (float)gw, (float)gh, 0xFFFFFF);

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    Uint32 *px = (Uint32 *)s->pixels;
    SDL_PixelFormatDetails *det = (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(s->format);
    int gaps = 0;
    int n = vertical ? count * gh : count * gw;
    for (int a = 0; a < n; a++) {
        int ink = 0;
        for (int b = 0; b < (vertical ? gw : gh); b++) {
            int x = vertical ? b : a, y = vertical ? a : b;
            Uint8 r, g, bl, al;
            SDL_GetRGBA(px[y * (s->pitch / 4) + x], det, NULL, &r, &g, &bl, &al);
            if (r > 40) ink++;
        }
        if (!ink) gaps++;
    }
    printf("  %s run of %d: %d blank slices (want 0)\n", vertical ? "vertical" : "horizontal", count, gaps);
    return gaps;
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    int gw = 10, gh = 19;
    SDL_Window *win = SDL_CreateWindow("j", gw * 20, gh * 20, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);

    int bad = 0;
    bad += run_check(ren, gw, gh, 0x2500, 20, 0);  /* ─ */
    bad += run_check(ren, gw, gh, 0x2502, 20, 1);  /* │ */
    bad += run_check(ren, gw, gh, 0x2550, 20, 0);  /* ═ */
    bad += run_check(ren, gw, gh, 0x2551, 20, 1);  /* ║ */
    printf(bad == 0 ? "JOINS OK\n" : "JOINS BROKEN\n");
    return bad != 0;
}
