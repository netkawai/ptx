/* Pixel-level scrollbar rendering probe: allocates a CPU scene, renders the
 * scrollbar, and reports where the slider's pixels actually land. */
#include <stdio.h>
#include <stdlib.h>

#include "scrollbar.h"
#include "adjustment.h"

#include <SDL3/SDL.h>

typedef struct { int top, bottom, count; } SliderPixels;

static SliderPixels sliders_px(PtxScrollbar *sb, int w, int h,
                               int gutter_x, int gutter_w) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_scene_cpu_new(w, h, &error);
    if (!scene || error) { fprintf(stderr, "scene failed\n"); exit(1); }

    /* opaque black background so the translucent slider is visible */
    PtxColor black = { 0, 0, 0, 1 };
    PtxRect all = PTX_RECT_INIT(0, 0, (float)w, (float)h);
    ptx_snapshot_append_color(scene, &black, &all);

    ptx_scrollbar_render(sb, scene);
    SDL_Surface *s = ptx_scene_get_pixels(scene, NULL, NULL);
    Uint32 *px = (Uint32 *)s->pixels;
    SDL_PixelFormatDetails *det =
        (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(s->format);

    SliderPixels out = { -1, -1, 0 };
    for (int y = 0; y < h; y++) {
        int x = gutter_x + gutter_w / 2;
        Uint8 r, g, b, a;
        SDL_GetRGBA(px[y * (s->pitch / 4) + x], det, NULL, &r, &g, &b, &a);
        if (r > 60 || g > 60 || b > 60) {   /* slider pill */
            if (out.top < 0) out.top = y;
            out.bottom = y;
            out.count++;
        }
    }
    ptx_scene_free(scene);
    return out;
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);

    const int W = 120, H = 200, GX = 108, GW = 12;

    PtxAdjustment *a = ptx_adjustment_new(0, 0, 100 + 25, 1, 24, 25);
    PtxScrollbar *sb = ptx_scrollbar_new(PTX_ORIENTATION_VERTICAL, a);
    ptx_scrollbar_allocate(sb, GX, 0, GW, H);
    ptx_range_set_inverted(&sb->range, true);

    /* value 0 = live = should sit at the BOTTOM */
    SliderPixels p = sliders_px(sb, W, H, GX, GW);
    printf("value 0: top=%d bottom=%d count=%d (expect near bottom %d)\n",
           p.top, p.bottom, p.count, H);
    /* top of history = should sit at TOP */
    ptx_adjustment_set_value(a, 100);
    p = sliders_px(sb, W, H, GX, GW);
    printf("value 100: top=%d bottom=%d count=%d (expect near top 0)\n",
           p.top, p.bottom, p.count);

    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    return 0;
}
