#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* For each glyph: does the font have it (TTF_FontHasGlyph), and does the
 * raw outline render non-empty through the same path ptx uses? */
int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    TTF_Font *f = TTF_OpenFont("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf", 16.0f);
    SDL_Window *win = SDL_CreateWindow("d", 64, 64, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);

    int cps[] = { 0x251C, 0x2500, 0x253C, 0x2524, 0x256D, 0x256E };
    for (int i = 0; i < 6; i++) {
        char buf[8] = {0};
        buf[0] = (char)(0xE0 | (cps[i] >> 12));
        buf[1] = (char)(0x80 | ((cps[i] >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cps[i] & 0x3F));

        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        TTF_Text *t = TTF_CreateText(eng, f, buf, 0);
        TTF_SetTextColor(t, 255, 255, 255, 255);
        TTF_DrawRendererText(t, 0, 0);
        TTF_DestroyText(t);
        SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
        Uint32 *px = (Uint32 *)s->pixels;
        SDL_PixelFormatDetails *det = (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(s->format);
        int ink = 0;
        for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
            Uint8 r,g,b,a; SDL_GetRGBA(px[y*(s->pitch/4)+x], det, NULL, &r,&g,&b,&a);
            if (r > 60) ink++;
        }
        printf("U+%04X has=%d ink_px=%d\n", cps[i], TTF_FontHasGlyph(f, cps[i]), ink);
    }
    return 0;
}
