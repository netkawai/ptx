#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);
    TTF_Init();
    TTF_Font *f = TTF_OpenFont("/usr/share/fonts/Adwaita/AdwaitaMono-Regular.ttf", 16.0f);
    int cw = 0, ch = 0;
    TTF_GetStringSize(f, "M", 1, &cw, &ch);
    printf("cell %dx%d\n", cw, ch);
    for (int cp = 0x2500; cp <= 0x257F; cp++) {
        char buf[8] = {0};
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        int w = 0, h = 0;
        if (!TTF_GetStringSize(f, buf, 0, &w, &h)) continue;
        if (w != cw || h != ch)
            printf("U+%04X advance %dx%d (cell %dx%d)\n", cp, w, h, cw, ch);
    }
    return 0;
}
