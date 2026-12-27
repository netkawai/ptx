/*
 * Text backend tests: font loading, layout measurement, and CPU-scene
 * rasterization through whichever backend was selected (CoreText on macOS,
 * stb_truetype on Linux, DirectWrite on Windows, or SDL3_ttf when explicitly
 * requested).
 *
 * Runs headless with SDL's dummy video driver; no PTY, no shell.
 */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "ptx.h"
#include "ptx_platform.h"

#define TEST_FONT_SIZE 16.0f

static void count_lit(SDL_Surface *surface, int *out_lit, int *out_max_r,
                      int *out_max_g, int *out_max_b) {
    Uint32 *px = (Uint32 *)surface->pixels;
    SDL_PixelFormatDetails *details =
        (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(surface->format);
    int stride = surface->pitch / 4;
    int lit = 0, max_r = 0, max_g = 0, max_b = 0;
    for (int y = 0; y < surface->h; y++) {
        for (int x = 0; x < surface->w; x++) {
            Uint8 r, g, b, a;
            SDL_GetRGBA(px[y * stride + x], details, NULL, &r, &g, &b, &a);
            if (r > max_r) max_r = r;
            if (g > max_g) max_g = g;
            if (b > max_b) max_b = b;
            if (r > 40 || g > 40 || b > 40) lit++;
        }
    }
    if (out_lit) *out_lit = lit;
    if (out_max_r) *out_max_r = max_r;
    if (out_max_g) *out_max_g = max_g;
    if (out_max_b) *out_max_b = max_b;
}

static PtxScene *black_scene(int w, int h) {
    PtxError *error = NULL;
    PtxScene *scene = ptx_scene_cpu_new(w, h, &error);
    assert(scene && !error);
    PtxColor black = { 0.0f, 0.0f, 0.0f, 1.0f };
    PtxRect all = PTX_RECT_INIT(0, 0, (float)w, (float)h);
    ptx_snapshot_append_color(scene, &black, &all);
    return scene;
}

int main(void) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");

    PtxError *error = NULL;
    PtxApplication *app = ptx_application_new("org.ptx.TestText",
                                              PTX_APPLICATION_FLAGS_NONE,
                                              &error);
    assert(app != NULL);
    PtxWindow window = { "text", 320, 96 };
    assert(ptx_application_add_window(app, &window, &error));

    /* ptx_text_init() is idempotent; the app already initialized it. */
    assert(ptx_text_init(&error));

    /* A missing font must fail cleanly with a FONT-domain error. */
    void *bad = ptx_font_new("/definitely/not/a/real/font-file.ttf",
                             TEST_FONT_SIZE, &error);
    assert(bad == NULL);
    assert(error != NULL);
    assert(ptx_error_get_domain(error) == PTX_ERROR_DOMAIN_FONT);
    assert(ptx_error_get_message(error)[0] != '\0');
    ptx_error_free(error);
    error = NULL;

    /* Load the first platform-appropriate monospace font. */
    char candidate[4096];
    void *font = NULL;
    for (int i = 0; ptx_platform_font_candidate(i, candidate,
                                                sizeof(candidate)); i++) {
        ptx_error_free(error);
        error = NULL;
        font = ptx_font_new(candidate, TEST_FONT_SIZE, &error);
        if (font) break;
    }
    ptx_error_free(error);
    error = NULL;
    assert(font != NULL);

    /* Measurement: "M" has positive metrics; longer strings are wider. */
    PtxLayout *m = ptx_text_get_layout("M", 1, font);
    assert(m != NULL);
    int mw = 0, mh = 0;
    ptx_layout_get_pixel_size(m, &mw, &mh);
    assert(mw > 0 && mh > 0);
    ptx_layout_get_pixel_size(m, NULL, NULL);

    PtxLayout *mm = ptx_text_get_layout("MM", 2, font);
    assert(mm != NULL);
    int mmw = 0, mmh = 0;
    ptx_layout_get_pixel_size(mm, &mmw, &mmh);
    assert(mmw > mw && mmh > 0);
    ptx_layout_free(mm);

    PtxLayout *hello = ptx_text_get_layout("Hello", 5, font);
    assert(hello != NULL);
    int hw = 0, hh = 0;
    ptx_layout_get_pixel_size(hello, &hw, &hh);
    assert(hw > 0 && hh > 0);
    ptx_layout_free(hello);

    PtxLayout *utf8 = ptx_text_get_layout("\xC3\xA9", -1, font);
    assert(utf8 != NULL);
    int uw = 0, uh = 0;
    ptx_layout_get_pixel_size(utf8, &uw, &uh);
    assert(uw > 0 && uh > 0);
    ptx_layout_free(utf8);

    ptx_layout_set_text(m, "MMMM", 4);
    int m4w = 0, m4h = 0;
    ptx_layout_get_pixel_size(m, &m4w, &m4h);
    assert(m4w > mw && m4h > 0);

    /* CPU rendering: white text on black paints real pixels. */
    PtxScene *scene = black_scene(64, 32);
    PtxColor white = { 1.0f, 1.0f, 1.0f, 1.0f };
    PtxLayout *glyph = ptx_text_get_layout("M", 1, font);
    assert(glyph != NULL);
    ptx_snapshot_append_colored_text(scene, glyph, &white, 4.0f, 4.0f,
                                     NULL, NULL);
    assert(!ptx_scene_get_error(scene));
    SDL_Surface *surface = ptx_scene_get_pixels(scene, NULL, NULL);
    assert(surface != NULL);
    int lit = 0, max_r = 0, max_g = 0, max_b = 0;
    count_lit(surface, &lit, &max_r, &max_g, &max_b);
    assert(lit > 0);
    assert(max_r > 100 && max_g > 100 && max_b > 100);
    assert(lit < surface->w * surface->h);
    ptx_scene_free(scene);

    /* Colored text must be tinted through the SDL texture path. */
    scene = black_scene(64, 32);
    PtxColor red = { 1.0f, 0.0f, 0.0f, 1.0f };
    ptx_snapshot_append_colored_text(scene, glyph, &red, 4.0f, 4.0f,
                                     NULL, NULL);
    assert(!ptx_scene_get_error(scene));
    surface = ptx_scene_get_pixels(scene, NULL, NULL);
    assert(surface != NULL);
    count_lit(surface, &lit, &max_r, &max_g, &max_b);
    assert(lit > 0);
    assert(max_r > 100);
    assert(max_g < 80 && max_b < 80);
    ptx_scene_free(scene);

    /* Translucent text must composite, not paint fully opaque white. */
    scene = black_scene(64, 32);
    PtxColor half = { 1.0f, 1.0f, 1.0f, 0.5f };
    ptx_snapshot_append_colored_text(scene, glyph, &half, 4.0f, 4.0f,
                                     NULL, NULL);
    assert(!ptx_scene_get_error(scene));
    surface = ptx_scene_get_pixels(scene, NULL, NULL);
    assert(surface != NULL);
    count_lit(surface, &lit, &max_r, &max_g, &max_b);
    assert(lit > 0);
    assert(max_r > 10 && max_r < 240);
    ptx_scene_free(scene);

    /* Translated text must honor the scene translation stack. */
    scene = black_scene(64, 32);
    ptx_snapshot_push_translate(scene, 32.0f, 0.0f);
    ptx_snapshot_append_colored_text(scene, glyph, &white, 4.0f, 4.0f,
                                     NULL, NULL);
    ptx_snapshot_pop(scene);
    assert(!ptx_scene_get_error(scene));
    surface = ptx_scene_get_pixels(scene, NULL, NULL);
    assert(surface != NULL);
    {
        Uint32 *px = (Uint32 *)surface->pixels;
        SDL_PixelFormatDetails *details =
            (SDL_PixelFormatDetails *)SDL_GetPixelFormatDetails(surface->format);
        int stride = surface->pitch / 4;
        int left_lit = 0, right_lit = 0;
        for (int y = 0; y < surface->h; y++) {
            for (int x = 0; x < surface->w; x++) {
                Uint8 r, g, b, a;
                SDL_GetRGBA(px[y * stride + x], details, NULL, &r, &g, &b, &a);
                if (r > 40 || g > 40 || b > 40) {
                    if (x < 32) left_lit++; else right_lit++;
                }
            }
        }
        assert(right_lit > 0);
        assert(left_lit == 0);
    }
    ptx_scene_free(scene);

    ptx_layout_free(glyph);
    ptx_layout_free(m);
    ptx_font_free(font);
    ptx_application_unref(app);

    puts("test_text: all ok");
    return 0;
}
