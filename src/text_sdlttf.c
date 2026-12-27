/*
 * ptx text backend: SDL3_ttf.
 *
 * Optional fallback on every platform for A/B testing or when requested with
 * the CMake option -DPTX_TEXT_BACKEND=sdl3_ttf. Default backends are
 * CoreText on macOS, DirectWrite on Windows, and stb_truetype on Linux.
 */

#include "ptx.h"
#include "text_backend.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <stdlib.h>
#include <string.h>

/* The application and CPU scenes each attach their SDL_Renderer here; every
 * renderer gets its own TTF_TextEngine. */
typedef struct {
    SDL_Renderer   *renderer;
    TTF_TextEngine *engine;
} TextTarget;

static TextTarget *g_targets;
static size_t      g_n_targets;
static size_t      g_cap_targets;
static TTF_TextEngine *g_text_engine;
static bool            g_text_ready;

struct PtxLayout {
    int       refs;
    TTF_Font *font;
    char     *text;
    int       length;
    int       width, height;
};

static void set_error(PtxError **error, PtxErrorDomain domain,
                      const char *message) {
    if (error && !*error) *error = ptx_error_new(domain, message);
}

static void update_global_engine(void) {
    g_text_engine = g_n_targets > 0 ? g_targets[0].engine : NULL;
}

bool ptx_text_backend_attach_renderer(SDL_Renderer *renderer,
                                      PtxError **error) {
    if (!renderer) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER,
                  "Cannot attach a NULL renderer");
        return false;
    }
    for (size_t i = 0; i < g_n_targets; i++)
        if (g_targets[i].renderer == renderer) return true;

    TTF_TextEngine *engine = TTF_CreateRendererTextEngine(renderer);
    if (!engine) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return false;
    }
    if (g_n_targets == g_cap_targets) {
        size_t cap = g_cap_targets ? g_cap_targets * 2 : 4;
        void *tmp = realloc(g_targets, cap * sizeof(*g_targets));
        if (!tmp) {
            TTF_DestroyRendererTextEngine(engine);
            set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
            return false;
        }
        g_targets = tmp;
        g_cap_targets = cap;
    }
    g_targets[g_n_targets].renderer = renderer;
    g_targets[g_n_targets].engine = engine;
    g_n_targets++;
    update_global_engine();
    return true;
}

void ptx_text_backend_detach_renderer(SDL_Renderer *renderer) {
    if (!renderer) return;
    for (size_t i = 0; i < g_n_targets; i++) {
        if (g_targets[i].renderer != renderer) continue;
        TTF_DestroyRendererTextEngine(g_targets[i].engine);
        memmove(&g_targets[i], &g_targets[i + 1],
                (g_n_targets - i - 1) * sizeof(*g_targets));
        g_n_targets--;
        update_global_engine();
        if (g_n_targets == 0) {
            free(g_targets);
            g_targets = NULL;
            g_cap_targets = 0;
        }
        return;
    }
}

bool ptx_text_init(PtxError **error) {
    if (g_text_ready) return true;
    if (!TTF_Init()) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return false;
    }
    g_text_ready = true;
    return true;
}

void ptx_text_shutdown(void) {
    for (size_t i = 0; i < g_n_targets; i++)
        TTF_DestroyRendererTextEngine(g_targets[i].engine);
    free(g_targets);
    g_targets = NULL;
    g_n_targets = 0;
    g_cap_targets = 0;
    g_text_engine = NULL;
    if (g_text_ready) {
        TTF_Quit();
        g_text_ready = false;
    }
}

void *ptx_font_new(const char *font_file, float size, PtxError **error) {
    if (!g_text_engine) {
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "No application renderer to shape text with");
        return NULL;
    }
    TTF_Font *font = TTF_OpenFont(font_file, size);
    if (!font) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return NULL;
    }
    return font;
}

void ptx_font_free(void *font) {
    if (font) TTF_CloseFont((TTF_Font *)font);
}

static void layout_measure(PtxLayout *layout) {
    TTF_GetStringSize(layout->font, layout->text, 0,
                      &layout->width, &layout->height);
}

PtxLayout *ptx_text_get_layout(const char *text, int length, void *font) {
    if (!text || !font || !g_text_engine) return NULL;
    if (length < 0) length = (int)strlen(text);

    PtxLayout *layout = calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->refs = 1;
    layout->text = malloc((size_t)length + 1);
    if (!layout->text) { free(layout); return NULL; }
    memcpy(layout->text, text, (size_t)length);
    layout->text[length] = '\0';
    layout->length = length;
    layout->font = font;
    layout_measure(layout);
    return layout;
}

void ptx_layout_set_text(PtxLayout *layout, const char *text, int length) {
    if (!layout || !text) return;
    if (length < 0) length = (int)strlen(text);
    char *copy = malloc((size_t)length + 1);
    if (!copy) return;
    memcpy(copy, text, (size_t)length);
    copy[length] = '\0';
    free(layout->text);
    layout->text = copy;
    layout->length = length;
    layout_measure(layout);
}

void ptx_layout_get_pixel_size(PtxLayout *layout, int *width, int *height) {
    if (width) *width = layout ? layout->width : 0;
    if (height) *height = layout ? layout->height : 0;
}

void ptx_layout_free(PtxLayout *layout) {
    if (!layout) return;
    if (--layout->refs > 0) return;
    free(layout->text);
    free(layout);
}

void ptx_text_backend_layout_ref(PtxLayout *layout) {
    if (layout) layout->refs++;
}

bool ptx_text_backend_draw_layout(PtxLayout *layout, const PtxColor *color,
                                  float x, float y, SDL_Renderer *renderer) {
    if (!layout || !color || !renderer) return false;
    TTF_TextEngine *engine = NULL;
    for (size_t i = 0; i < g_n_targets; i++) {
        if (g_targets[i].renderer == renderer) {
            engine = g_targets[i].engine;
            break;
        }
    }
    if (!engine) return false;

    TTF_Text *text = TTF_CreateText(engine, layout->font, layout->text, 0);
    if (!text) return false;
    TTF_SetTextColor(text,
                     (Uint8)(color->red * 255.0f + 0.5f),
                     (Uint8)(color->green * 255.0f + 0.5f),
                     (Uint8)(color->blue * 255.0f + 0.5f),
                     (Uint8)(color->alpha * 255.0f + 0.5f));
    bool ok = TTF_DrawRendererText(text, x, y);
    TTF_DestroyText(text);
    return ok;
}
