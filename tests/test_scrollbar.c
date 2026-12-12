/*
 * Scrollbar rendering tests.
 *
 * Regression cover for the "vertical scrollbar is not visible" bug: the
 * slider must actually paint pixels (a zero-width slider paints nothing),
 * sit at the bottom of the gutter when the viewport is at the live screen,
 * and at the top when scrolled to the oldest history. Rendering happens into
 * an offscreen CPU scene, so no window is needed.
 */
#include "adjustment.h"
#include "scrollbar.h"

#undef NDEBUG
#include <assert.h>
#include <stdio.h>

/* Tests inspect pixels, so they read the toolkit's CPU surface directly. */
#include <SDL3/SDL.h>

#define SCENE_W 120
#define SCENE_H 200
#define GUTTER_X 108
#define GUTTER_W 12

typedef struct {
    int top, bottom, count;   /* rows where the slider pill is painted */
    int pixels;               /* total lit pixels of the slider */
} SliderPaint;

/* Renders the scrollbar into a black CPU scene and locates the slider's
 * painted pixels. The slider is grey (~120) over black, so "lit" is any
 * channel above 60; the near-invisible trough (alpha 25) stays dark. */
static SliderPaint paint_scrollbar(PtxScrollbar *sb) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_scene_cpu_new(SCENE_W, SCENE_H, &error);
    assert(scene && !error);

    PtxColor black = { 0.0f, 0.0f, 0.0f, 1.0f };
    PtxRect all = PTX_RECT_INIT(0, 0, SCENE_W, SCENE_H);
    ptx_snapshot_append_color(scene, &black, &all);

    ptx_scrollbar_render(sb, scene);
    assert(!ptx_scene_get_error(scene));

    SDL_Surface *s = ptx_scene_get_pixels(scene, NULL, NULL);
    assert(s);
    Uint32 *px = (Uint32 *)s->pixels;
    SDL_PixelFormatDetails *det =
        (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(s->format);
    int stride = s->pitch / 4;

    SliderPaint out = { -1, -1, 0, 0 };
    for (int y = 0; y < SCENE_H; y++) {
        for (int x = GUTTER_X; x < GUTTER_X + GUTTER_W; x++) {
            Uint8 r, g, b, a;
            SDL_GetRGBA(px[y * stride + x], det, NULL, &r, &g, &b, &a);
            if (r > 60 || g > 60 || b > 60) {
                if (out.top < 0 || y < out.top) out.top = y;
                if (y > out.bottom) out.bottom = y;
                out.pixels++;
                out.count++;
            }
        }
    }
    ptx_scene_free(scene);
    return out;
}

static PtxScrollbar *make_scrollbar(PtxAdjustment **out_adj) {
    /* 100 lines of history above a 25-row page: the slider is 1/5 tall. */
    PtxAdjustment *a = ptx_adjustment_new(0, 0, 100 + 25, 1, 24, 25);
    PtxScrollbar *sb = ptx_scrollbar_new(PTX_ORIENTATION_VERTICAL, a);
    ptx_scrollbar_allocate(sb, GUTTER_X, 0, GUTTER_W, SCENE_H);
    ptx_range_set_inverted(&sb->range, true);   /* conventional terminal */
    *out_adj = a;
    return sb;
}

static void test_slider_paints(void) {
    PtxAdjustment *a;
    PtxScrollbar *sb = make_scrollbar(&a);

    SliderPaint p = paint_scrollbar(sb);
    /* The regression: a zero-width slider painted nothing. */
    assert(p.pixels > 0);
    assert(p.bottom >= p.top);
    assert(p.bottom - p.top + 1 >= 20);   /* it has real height, not a line */
    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    puts("ok: slider paints real pixels");
}

static void test_slider_bottom_anchored(void) {
    PtxAdjustment *a;
    PtxScrollbar *sb = make_scrollbar(&a);

    /* value 0 is the live screen: the pill rests against the bottom edge. */
    ptx_adjustment_set_value(a, 0);
    SliderPaint bottom = paint_scrollbar(sb);
    assert(bottom.bottom >= SCENE_H - 4);
    assert(bottom.bottom > bottom.top);

    /* The oldest reachable value pins it to the top edge. */
    ptx_adjustment_set_value(a, 100);
    SliderPaint top = paint_scrollbar(sb);
    assert(top.top <= 4);
    assert(top.bottom < SCENE_H / 2);

    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    puts("ok: slider is bottom-anchored at value 0 and top-anchored at max");
}

static void test_slider_moves_with_value(void) {
    PtxAdjustment *a;
    PtxScrollbar *sb = make_scrollbar(&a);

    ptx_adjustment_set_value(a, 0);
    SliderPaint low = paint_scrollbar(sb);
    ptx_adjustment_set_value(a, 50);
    SliderPaint mid = paint_scrollbar(sb);
    ptx_adjustment_set_value(a, 100);
    SliderPaint high = paint_scrollbar(sb);

    /* Scrolling back in history (larger value) moves the pill up. */
    assert(high.top   < mid.top);
    assert(mid.top    < low.top);
    assert(high.bottom < low.bottom);
    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    puts("ok: slider tracks the viewport value");
}

static void test_hidden_when_page_covers_range(void) {
    PtxAdjustment *a;
    PtxScrollbar *sb = make_scrollbar(&a);

    /* A page as tall as the range covers everything: nothing scrolls. */
    ptx_adjustment_set_page_size(a, 125);
    assert(!ptx_scrollbar_is_visible(sb));
    SliderPaint p = paint_scrollbar(sb);
    assert(p.pixels == 0);

    ptx_scrollbar_free(sb);
    ptx_adjustment_unref(a);
    puts("ok: no slider when the page covers the whole range");
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_Init(SDL_INIT_VIDEO);

    test_slider_paints();
    test_slider_bottom_anchored();
    test_slider_moves_with_value();
    test_hidden_when_page_covers_range();

    puts("all scrollbar render tests passed");
    return 0;
}
