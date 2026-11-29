#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>
#include <string.h>

/* Faithful ptx renderer model: every codepoint occupies exactly one grid
 * cell, drawn at (col*gw, row*gh). This is what render.c does. */
static int utf8_len(unsigned char c) {
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    return 4;
}

static void draw_panel(const char *fontpath, const char *out) {
    TTF_Font *f = TTF_OpenFont(fontpath, 16.0f);
    int gw = 0, gh = 0;
    TTF_GetStringSize(f, "M", 1, &gw, &gh);

    /* opencode-like layout: double-line panel with a separator */
    const char *lines[] = {
        "\xe2\x95\xad\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xae",
        "\xe2\x95\xb1 model \xe2\x96\x88\xe2\x96\x88\xe2\x96\x88  \xe2\x95\xb1",
        "\xe2\x95\x9e\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xa1",
        "\xe2\x95\xb1 build  \xe2\x95\xb1",
        "\xe2\x95\xb0\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\x90\xe2\x95\xaf",
        NULL
    };

    int rows = 5, cols = 11;
    SDL_Window *win = SDL_CreateWindow("p", cols * gw, rows * gh, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);
    SDL_SetRenderDrawColor(ren, 30, 30, 30, 255);
    SDL_RenderClear(ren);
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);

    for (int r = 0; r < rows; r++) {
        const unsigned char *p = (const unsigned char *)lines[r];
        int col = 0;
        while (*p && col < cols) {
            int n = utf8_len(*p);
            char buf[8] = {0};
            memcpy(buf, p, n);
            TTF_Text *t = TTF_CreateText(eng, f, buf, 0);
            if (t) {
                TTF_SetTextColor(t, 235, 235, 235, 255);
                TTF_DrawRendererText(t, (float)(col * gw), (float)(r * gh));
                TTF_DestroyText(t);
            }
            p += n;
            col++;   /* exactly one cell per codepoint */
        }
    }

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    SDL_SaveBMP(s, out);
    printf("%s -> %s (%dx%d, cell %dx%d)\n", fontpath, out, s->w, s->h, gw, gh);
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();
    draw_panel("/usr/share/fonts/liberation/LiberationMono-Regular.ttf", "/tmp/opencode/panel_liberation.bmp");
    draw_panel("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf", "/tmp/opencode/panel_adwaita.bmp");
    return 0;
}
