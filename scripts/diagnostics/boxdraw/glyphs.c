#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

/* Draw single box-drawing glyphs, one per cell column, exactly like ptx. */
int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();

    TTF_Font *font = TTF_OpenFont("/usr/share/fonts/liberation/LiberationMono-Regular.ttf", 16.0f);
    int gw = 0, gh = 0;
    TTF_GetStringSize(font, "M", 1, &gw, &gh);

    /* glyphs to probe, one per row */
    const char *gl[] = {
        "\xe2\x94\x80", /* ─ U+2500 */
        "\xe2\x94\x82", /* │ U+2502 */
        "\xe2\x94\x8c", /* ┌ U+250C */
        "\xe2\x95\xad", /* ╭ U+256D */
        "\xe2\x95\xae", /* ╮ U+256E */
        "\xe2\x96\x88", /* █ U+2588 */
        "\xe2\x94\xbc", /* ┼ U+253C */
    };
    int n = 7;

    SDL_Window *win = SDL_CreateWindow("p", n * gw * 4, 4 * gh, SDL_WINDOW_HIDDEN);
    SDL_Renderer *ren = SDL_CreateRenderer(win, NULL);
    TTF_TextEngine *eng = TTF_CreateRendererTextEngine(ren);
    SDL_SetRenderDrawColor(ren, 30, 30, 30, 255);
    SDL_RenderClear(ren);

    int col = 0;
    for (int i = 0; i < n; i++) {
        /* normal size, at the cell origin (as ptx does) */
        TTF_Text *t = TTF_CreateText(eng, font, gl[i], 0);
        TTF_SetTextColor(t, 240, 240, 240, 255);
        TTF_DrawRendererText(t, (float)(col * gw), 0);
        TTF_DestroyText(t);

        /* same glyph stacked 1 cell below, to see if the vertical strokes of
         * consecutive rows would join */
        TTF_Text *t2 = TTF_CreateText(eng, font, gl[i], 0);
        TTF_SetTextColor(t2, 240, 240, 240, 255);
        TTF_DrawRendererText(t2, (float)(col * gw), (float)gh);
        TTF_DestroyText(t2);
        col++;
    }

    SDL_Surface *s = SDL_RenderReadPixels(ren, NULL);
    SDL_SaveBMP(s, "/tmp/opencode/glyphs.bmp");
    printf("glyphs.bmp %dx%d (cell %dx%d)\n", s->w, s->h, gw, gh);
    return 0;
}
