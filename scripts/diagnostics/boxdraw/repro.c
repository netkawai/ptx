/* Reproduce how ptx draws opencode's box-drawing UI, at 1:1 with render.c. */
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <stdio.h>
#include <string.h>

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    const char *fontpath = "/usr/share/fonts/liberation/LiberationMono-Regular.ttf";
    TTF_Font *font = TTF_OpenFont(fontpath, 16.0f);
    if (!font) { printf("font fail: %s\n", SDL_GetError()); return 1; }

    int gw = 0, gh = 0;
    TTF_GetStringSize(font, "M", 1, &gw, &gh);
    printf("glyph cell: %dx%d\n", gw, gh);

    int cols = 40, rows = 8;
    SDL_Window *win = SDL_CreateWindow("r", cols * gw, rows * gh, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);

    SDL_SetRenderDrawColor(ren, 30, 30, 30, 255);
    SDL_RenderClear(ren);

    /* opencode-style panel: horizontal rule, verticals, corners, block. */
    const char *lines[] = {
        "\xe2\x94\x8c\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80 Which model? \xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x90",
        "\xe2\x94\x82 > build  \xe2\x96\x88\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88   \xe2\x94\x82",
        "\xe2\x94\x82   hidden       \xe2\x94\x82",
        "\xe2\x94\x94\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x98",
        "\xe2\x94\x9c\xe2\x94\x80\xe2\x94\x80\xe2\x94\xbc\xe2\x94\x80\xe2\x94\x80\xe2\x94\xa4  \xe2\x95\xad\xe2\x95\x90\xe2\x95\x90\xe2\x95\xae",
        "\xe2\x94\x82a \xe2\x94\x82b \xe2\x94\x82  \xe2\x95\xb0\xe2\x95\x90\xe2\x95\xaf",
        NULL
    };

    for (int r = 0; lines[r]; r++) {
        for (int c = 0; lines[r][c]; c++) {}
    }

    /* Split each line into one cell per UTF-8 codepoint, drawn exactly like
     * ptx: TTF_CreateText per cell, drawn at (col*gw, row*gh). */
    for (int r = 0; lines[r]; r++) {
        const unsigned char *p = (const unsigned char *)lines[r];
        int col = 0;
        while (*p) {
            int n = (*p < 0x80) ? 1 : (*p >> 5) == 0x6 ? 2 : (*p >> 4) == 0xE ? 3 : 4;
            char buf[8] = {0};
            memcpy(buf, p, n);
            TTF_Text *t = TTF_CreateText(eng, font, buf, 0);
            if (t) {
                TTF_SetTextColor(t, 240, 240, 240, 255);
                TTF_DrawRendererText(t, (float)(col * gw), (float)(r * gh));
                TTF_DestroyText(t);
            }
            p += n;
            col++;
        }
    }

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    SDL_SaveBMP(s, "/tmp/opencode/repro.bmp");
    printf("saved %dx%d\n", s->w, s->h);

    printf("font has U+2500: %d, U+2502: %d, U+250C: %d, U+2588: %d\n",
           TTF_FontHasGlyph(font, 0x2500), TTF_FontHasGlyph(font, 0x2502),
           TTF_FontHasGlyph(font, 0x250C), TTF_FontHasGlyph(font, 0x2588));
    return 0;
}
