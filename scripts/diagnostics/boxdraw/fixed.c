#include "boxdraw.h"
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>
#include <string.h>

/* Mirrors render.c: box-drawing/block cells go through boxdraw_draw(),
 * everything else through the font. */
int main(int argc, char **argv) {
    const char *fontpath = argc > 1 ? argv[1]
        : "/usr/share/fonts/liberation/LiberationMono-Regular.ttf";
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    TTF_Font *f = TTF_OpenFont(fontpath, 16.0f);
    int gw = 0, gh = 0;
    TTF_GetStringSize(f, "M", 1, &gw, &gh);

    /* opencode-like UI: double-line panel, rounded corners, separators,
     * block bar, mixed junctions. */
    const char *lines[] = {
        "\xe2\x95\xad\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xae",
        "\xe2\x95\xb1 model \xe2\x96\x88\xe2\x96\x88\xe2\x96\x88  \xe2\x95\xb1",
        "\xe2\x95\x9e\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xa1",
        "\xe2\x95\xb1 build \xe2\x94\xbc\xe2\x94\x80\xe2\x94\x80\xe2\x95\xb1",
        "\xe2\x95\xb0\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xaf",
        NULL
    };
    int rows = 5, cols = 11;
    SDL_Window *win = SDL_CreateWindow("p", cols * gw, rows * gh, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);
    SDL_SetRenderDrawColor(ren, 30, 30, 30, 255);
    SDL_RenderClear(ren);

    for (int r = 0; r < rows; r++) {
        const unsigned char *p = (const unsigned char *)lines[r];
        int col = 0;
        while (*p && col < cols) {
            char buf[8] = {0};
            int n = 0;
            uint32_t cp;
            if (*p < 0x80) { n = 1; cp = *p; }
            else if ((*p >> 5) == 0x6) { n = 2; cp = (uint32_t)(*p & 0x1F) << 6; cp |= p[1] & 0x3F; }
            else { n = 3; cp = (uint32_t)(*p & 0x0F) << 12; cp |= (uint32_t)(p[1] & 0x3F) << 6; cp |= p[2] & 0x3F; }
            memcpy(buf, p, n);
            if (cp == ' ') { p += n; col++; continue; }

            if (boxdraw_has_codepoint(cp)) {
                boxdraw_draw(ren, cp, (float)(col * gw), (float)(r * gh),
                             (float)gw, (float)gh, 0xEBEBEB);
            } else {
                TTF_Text *t = TTF_CreateText(eng, f, buf, 0);
                if (t) {
                    TTF_SetTextColor(t, 235, 235, 235, 255);
                    TTF_DrawRendererText(t, (float)(col * gw), (float)(r * gh));
                    TTF_DestroyText(t);
                }
            }
            p += n;
            col++;
        }
    }

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    SDL_SaveBMP(s, "/tmp/opencode/fixed.bmp");
    printf("%s: %dx%d cell %dx%d\n", fontpath, s->w, s->h, gw, gh);
    return 0;
}
