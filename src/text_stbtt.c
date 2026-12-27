/*
 * ptx text backend: stb_truetype (Linux/POSIX default).
 *
 * Uses the vendored, public-domain single-header TrueType rasterizer
 * third_party/stb/stb_truetype.h. Fonts are loaded from disk, glyphs are
 * rasterized into an alpha coverage bitmap and expanded to a straight-alpha
 * white RGBA SDL_Texture that shim.c composites through the SDL3 renderer.
 *
 * This backend is independent of SDL3_ttf. SDL3 still owns windows, renderers,
 * scenes, input, clipboard, composition, and presentation.
 */

#include "ptx.h"
#include "text_backend.h"

#include <SDL3/SDL.h>

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PTX_TEXT_CACHE_BUCKETS 128
#define PTX_TEXT_CACHE_MAX     2048

typedef struct PtxFont PtxFont;

struct PtxFont {
    unsigned char *data;
    size_t         data_size;
    stbtt_fontinfo info;
    float          size;
    float          scale;
    int            baseline;
    int            line_height;
};

struct PtxLayout {
    int      refs;
    PtxFont *font;        /* borrowed; owned by the application */
    char    *text;
    int      length;
    int      width, height;
};

static bool g_text_ready;

static void set_error(PtxError **error, PtxErrorDomain domain,
                      const char *message) {
    if (error && !*error) *error = ptx_error_new(domain, message);
}

/* ---- UTF-8 helpers --------------------------------------------------- */

static uint32_t utf8_next(const char *text, int length, int *pos) {
    const unsigned char *s = (const unsigned char *)text;
    int i = *pos;
    unsigned char c = s[i++];
    if (c < 0x80) {
        *pos = i;
        return c;
    }
    int extra = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) {
        extra = 1;
        cp = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        extra = 2;
        cp = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        extra = 3;
        cp = c & 0x07;
    } else {
        *pos = i;
        return 0xFFFD;
    }
    if (i + extra > length) {
        *pos = i;
        return 0xFFFD;
    }
    for (int k = 0; k < extra; k++) {
        unsigned char cont = s[i + k];
        if ((cont & 0xC0) != 0x80) {
            *pos = i;
            return 0xFFFD;
        }
        cp = (cp << 6) | (cont & 0x3F);
    }
    *pos = i + extra;
    return cp;
}

/* ---- Renderer targets and rasterized-text cache --------------------- */

typedef struct TextCacheEntry {
    struct TextCacheEntry *next;
    PtxFont    *font;
    char       *text;
    int         length;
    unsigned long last_used;
    SDL_Texture *texture;
} TextCacheEntry;

typedef struct {
    SDL_Renderer   *renderer;
    TextCacheEntry *buckets[PTX_TEXT_CACHE_BUCKETS];
    int             count;
} TextTarget;

static TextTarget *g_targets;
static size_t      g_n_targets;
static size_t      g_cap_targets;
static unsigned long g_tick;

static uint32_t hash_bytes(const char *text, int length) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < length; i++) {
        h ^= (unsigned char)text[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t hash_key(const void *font, const char *text, int length) {
    uint32_t h = hash_bytes(text, length);
    uintptr_t p = (uintptr_t)font;
    h ^= (uint32_t)(p >> 4);
    h *= 16777619u;
    return h;
}

static void cache_entry_free(TextCacheEntry *entry) {
    if (!entry) return;
    if (entry->texture) SDL_DestroyTexture(entry->texture);
    free(entry->text);
    free(entry);
}

static void cache_clear_target(TextTarget *target) {
    if (!target) return;
    for (int b = 0; b < PTX_TEXT_CACHE_BUCKETS; b++) {
        TextCacheEntry *entry = target->buckets[b];
        while (entry) {
            TextCacheEntry *next = entry->next;
            cache_entry_free(entry);
            entry = next;
        }
        target->buckets[b] = NULL;
    }
    target->count = 0;
}

static void cache_clear_all(void) {
    for (size_t i = 0; i < g_n_targets; i++)
        cache_clear_target(&g_targets[i]);
}

static void cache_clear_font(PtxFont *font) {
    for (size_t i = 0; i < g_n_targets; i++) {
        TextTarget *target = &g_targets[i];
        for (int b = 0; b < PTX_TEXT_CACHE_BUCKETS; b++) {
            TextCacheEntry **it = &target->buckets[b];
            while (*it) {
                TextCacheEntry *entry = *it;
                if (entry->font == font) {
                    *it = entry->next;
                    cache_entry_free(entry);
                    target->count--;
                } else {
                    it = &entry->next;
                }
            }
        }
    }
}

static TextTarget *find_target(SDL_Renderer *renderer) {
    for (size_t i = 0; i < g_n_targets; i++)
        if (g_targets[i].renderer == renderer) return &g_targets[i];
    return NULL;
}

bool ptx_text_backend_attach_renderer(SDL_Renderer *renderer,
                                      PtxError **error) {
    if (!renderer) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER,
                  "Cannot attach a NULL renderer");
        return false;
    }
    if (find_target(renderer)) return true;

    if (g_n_targets == g_cap_targets) {
        size_t cap = g_cap_targets ? g_cap_targets * 2 : 4;
        void *tmp = realloc(g_targets, cap * sizeof(*g_targets));
        if (!tmp) {
            set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
            return false;
        }
        g_targets = tmp;
        g_cap_targets = cap;
    }
    memset(&g_targets[g_n_targets], 0, sizeof(g_targets[g_n_targets]));
    g_targets[g_n_targets].renderer = renderer;
    g_n_targets++;
    return true;
}

void ptx_text_backend_detach_renderer(SDL_Renderer *renderer) {
    if (!renderer) return;
    for (size_t i = 0; i < g_n_targets; i++) {
        if (g_targets[i].renderer != renderer) continue;
        cache_clear_target(&g_targets[i]);
        memmove(&g_targets[i], &g_targets[i + 1],
                (g_n_targets - i - 1) * sizeof(*g_targets));
        g_n_targets--;
        if (g_n_targets == 0) {
            free(g_targets);
            g_targets = NULL;
            g_cap_targets = 0;
        }
        return;
    }
}

/* ---- Font loading ---------------------------------------------------- */

static unsigned char *read_font_file(const char *path, size_t *out_size) {
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;

    size_t cap = 64 * 1024;
    size_t len = 0;
    unsigned char *data = malloc(cap);
    if (!data) {
        fclose(file);
        return NULL;
    }

    for (;;) {
        if (len == cap) {
            if (cap > ((size_t)-1) / 2) {
                free(data);
                fclose(file);
                return NULL;
            }
            cap *= 2;
            unsigned char *grown = realloc(data, cap);
            if (!grown) {
                free(data);
                fclose(file);
                return NULL;
            }
            data = grown;
        }
        size_t n = fread(data + len, 1, cap - len, file);
        len += n;
        if (n == 0) break;
    }

    bool failed = ferror(file) != 0;
    fclose(file);
    if (failed || len == 0) {
        free(data);
        return NULL;
    }
    *out_size = len;
    return data;
}

/* TrueType collections (e.g. Menlo.ttc) carry several faces. Prefer a face
 * whose subfamily name is "Regular" over whichever one comes first. */
static bool font_is_regular(const stbtt_fontinfo *info) {
    int length = 0;
    const char *name = stbtt_GetFontNameString(
        info, &length, STBTT_PLATFORM_ID_MICROSOFT,
        STBTT_MS_EID_UNICODE_BMP, STBTT_MS_LANG_ENGLISH, 2);
    if (!name || length < 2) return false;

    static const char regular[] = "regular";
    int n = 0;
    for (int i = 0; i + 1 < length; i += 2) {
        unsigned int ch = ((unsigned char)name[i] << 8) |
                          (unsigned char)name[i + 1];
        if (ch == 0) break;
        if (ch >= 0x80) return false;
        if (n >= (int)sizeof(regular) - 1) return false;
        if (tolower((int)ch) != regular[n++]) return false;
    }
    return n == (int)sizeof(regular) - 1;
}

static bool load_font_face(unsigned char *data, stbtt_fontinfo *out) {
    int count = stbtt_GetNumberOfFonts(data);
    if (count < 1) count = 1;

    bool have_fallback = false;
    stbtt_fontinfo fallback;
    memset(&fallback, 0, sizeof(fallback));

    for (int i = 0; i < count; i++) {
        int offset = stbtt_GetFontOffsetForIndex(data, i);
        if (offset < 0) continue;
        stbtt_fontinfo info;
        memset(&info, 0, sizeof(info));
        if (!stbtt_InitFont(&info, data, offset)) continue;
        if (!have_fallback) {
            fallback = info;
            have_fallback = true;
        }
        if (font_is_regular(&info)) {
            *out = info;
            return true;
        }
    }
    if (have_fallback) {
        *out = fallback;
        return true;
    }
    return false;
}

bool ptx_text_init(PtxError **error) {
    (void)error;
    if (g_text_ready) return true;
    g_text_ready = true;
    return true;
}

void ptx_text_shutdown(void) {
    cache_clear_all();
    free(g_targets);
    g_targets = NULL;
    g_n_targets = 0;
    g_cap_targets = 0;
    g_text_ready = false;
}

void *ptx_font_new(const char *font_file, float size, PtxError **error) {
    if (!g_text_ready) {
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Text backend is not initialized");
        return NULL;
    }
    if (!font_file || size <= 0.0f) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, "Invalid font path or size");
        return NULL;
    }

    size_t data_size = 0;
    unsigned char *data = read_font_file(font_file, &data_size);
    if (!data) {
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Cannot read font file");
        return NULL;
    }

    PtxFont *font = calloc(1, sizeof(*font));
    if (!font) {
        free(data);
        set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
        return NULL;
    }
    font->data = data;
    font->data_size = data_size;
    font->size = size;

    if (!load_font_face(data, &font->info)) {
        free(data);
        free(font);
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Font file contains no usable TrueType faces");
        return NULL;
    }

    font->scale = stbtt_ScaleForPixelHeight(&font->info, size);
    if (!(font->scale > 0.0f) || !isfinite(font->scale)) {
        free(data);
        free(font);
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Font has invalid vertical metrics");
        return NULL;
    }

    int ascent_units = 0, descent_units = 0, line_gap_units = 0;
    stbtt_GetFontVMetrics(&font->info, &ascent_units, &descent_units,
                          &line_gap_units);
    (void)line_gap_units;
    if (ascent_units < 0) ascent_units = 0;
    if (descent_units > 0) descent_units = 0;

    float ascent = ascent_units * font->scale;
    float descent = -(float)descent_units * font->scale;
    int baseline = (int)ceilf(ascent - 0.001f);
    if (baseline < 1) baseline = 1;
    int height = (int)ceilf(ascent + descent - 0.001f);
    if (height < baseline + 1) height = baseline + 1;
    font->baseline = baseline;
    font->line_height = height;
    return font;
}

void ptx_font_free(void *font_ptr) {
    if (!font_ptr) return;
    PtxFont *font = font_ptr;
    cache_clear_font(font);
    free(font->data);
    free(font);
}

/* ---- Layouts (Pango-equivalent API) ---------------------------------- */

static void layout_measure(PtxLayout *layout) {
    PtxFont *font = layout->font;
    float x = 0.0f;
    uint32_t prev = 0;
    bool have_prev = false;
    int pos = 0;
    while (pos < layout->length) {
        uint32_t cp = utf8_next(layout->text, layout->length, &pos);
        if (have_prev) {
            int kern = stbtt_GetCodepointKernAdvance(
                &font->info, (int)prev, (int)cp);
            x += kern * font->scale;
        }
        int advance = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font->info, (int)cp, &advance, &lsb);
        (void)lsb;
        x += advance * font->scale;
        prev = cp;
        have_prev = true;
    }
    int width = (int)ceilf(x - 0.001f);
    if (width < 0) width = 0;
    layout->width = width;
    layout->height = font->line_height;
}

PtxLayout *ptx_text_get_layout(const char *text, int length, void *font_ptr) {
    if (!g_text_ready || !text || !font_ptr) return NULL;
    if (length < 0) length = (int)strlen(text);

    PtxLayout *layout = calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->refs = 1;
    layout->font = font_ptr;
    layout->text = malloc((size_t)length + 1);
    if (!layout->text) {
        free(layout);
        return NULL;
    }
    memcpy(layout->text, text, (size_t)length);
    layout->text[length] = '\0';
    layout->length = length;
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

/* ---- Rasterization and SDL texture cache ---------------------------- */

static SDL_Texture *rasterize_layout(SDL_Renderer *renderer,
                                     const PtxLayout *layout) {
    PtxFont *font = layout->font;
    int w = layout->width > 0 ? layout->width : 1;
    int h = layout->height > 0 ? layout->height : 1;
    size_t pixels = (size_t)w * (size_t)h;

    unsigned char *coverage = calloc(pixels, 1);
    if (!coverage) return NULL;

    float xpos = 0.0f;
    uint32_t prev = 0;
    bool have_prev = false;
    int pos = 0;
    while (pos < layout->length) {
        uint32_t cp = utf8_next(layout->text, layout->length, &pos);
        if (have_prev) {
            int kern = stbtt_GetCodepointKernAdvance(
                &font->info, (int)prev, (int)cp);
            xpos += kern * font->scale;
        }

        float shift_x = xpos - floorf(xpos);
        int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
        stbtt_GetCodepointBitmapBoxSubpixel(
            &font->info, (int)cp, font->scale, font->scale,
            shift_x, 0.0f, &bx0, &by0, &bx1, &by1);
        int gw = bx1 - bx0;
        int gh = by1 - by0;
        if (gw > 0 && gh > 0) {
            unsigned char *glyph = malloc((size_t)gw * (size_t)gh);
            if (!glyph) {
                free(coverage);
                return NULL;
            }
            stbtt_MakeCodepointBitmapSubpixel(
                &font->info, glyph, gw, gh, gw, font->scale, font->scale,
                shift_x, 0.0f, (int)cp);

            int dx = (int)floorf(xpos) + bx0;
            int dy = font->baseline + by0;
            for (int row = 0; row < gh; row++) {
                int ty = dy + row;
                if (ty < 0 || ty >= h) continue;
                int sx0 = dx < 0 ? -dx : 0;
                int sx1 = dx + gw > w ? w - dx : gw;
                if (sx1 <= sx0) continue;
                const unsigned char *src = glyph + (size_t)row * gw;
                unsigned char *dst = coverage + (size_t)ty * w;
                for (int col = sx0; col < sx1; col++) {
                    unsigned int a = src[col];
                    if (!a) continue;
                    unsigned int d = dst[dx + col];
                    dst[dx + col] = (unsigned char)(
                        a + (d * (255u - a) + 127u) / 255u);
                }
            }
            free(glyph);
        }

        int advance = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&font->info, (int)cp, &advance, &lsb);
        (void)lsb;
        xpos += advance * font->scale;
        prev = cp;
        have_prev = true;
    }

    unsigned char *rgba = malloc(pixels * 4);
    if (!rgba) {
        free(coverage);
        return NULL;
    }
    for (size_t i = 0; i < pixels; i++) {
        unsigned char alpha = coverage[i];
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = alpha;
    }
    free(coverage);

    SDL_Texture *texture = SDL_CreateTexture(
        renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!texture) {
        free(rgba);
        return NULL;
    }
    if (!SDL_UpdateTexture(texture, NULL, rgba, w * 4)) {
        SDL_DestroyTexture(texture);
        free(rgba);
        return NULL;
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    free(rgba);
    return texture;
}

static void cache_evict_oldest(TextTarget *target) {
    if (!target) return;
    TextCacheEntry *oldest = NULL;
    TextCacheEntry **oldest_link = NULL;
    for (int b = 0; b < PTX_TEXT_CACHE_BUCKETS; b++) {
        TextCacheEntry **it = &target->buckets[b];
        while (*it) {
            if (!oldest || (*it)->last_used < oldest->last_used) {
                oldest = *it;
                oldest_link = it;
            }
            it = &(*it)->next;
        }
    }
    if (!oldest) return;
    *oldest_link = oldest->next;
    cache_entry_free(oldest);
    target->count--;
}

static TextCacheEntry *cache_get_or_create(TextTarget *target,
                                           const PtxLayout *layout,
                                           SDL_Renderer *renderer) {
    uint32_t bucket =
        hash_key(layout->font, layout->text, layout->length) %
        PTX_TEXT_CACHE_BUCKETS;
    for (TextCacheEntry *entry = target->buckets[bucket]; entry;
         entry = entry->next) {
        if (entry->font == layout->font &&
            entry->length == layout->length &&
            memcmp(entry->text, layout->text, (size_t)layout->length) == 0) {
            entry->last_used = ++g_tick;
            return entry;
        }
    }

    if (target->count >= PTX_TEXT_CACHE_MAX)
        cache_evict_oldest(target);

    SDL_Texture *texture = rasterize_layout(renderer, layout);
    if (!texture) return NULL;

    TextCacheEntry *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        SDL_DestroyTexture(texture);
        return NULL;
    }
    entry->text = malloc((size_t)layout->length + 1);
    if (!entry->text) {
        SDL_DestroyTexture(texture);
        free(entry);
        return NULL;
    }
    memcpy(entry->text, layout->text, (size_t)layout->length);
    entry->text[layout->length] = '\0';
    entry->length = layout->length;
    entry->font = layout->font;
    entry->last_used = ++g_tick;
    entry->texture = texture;
    entry->next = target->buckets[bucket];
    target->buckets[bucket] = entry;
    target->count++;
    return entry;
}

bool ptx_text_backend_draw_layout(PtxLayout *layout, const PtxColor *color,
                                  float x, float y, SDL_Renderer *renderer) {
    if (!layout || !color || !renderer) return false;
    if (layout->width <= 0 || layout->height <= 0) return true;

    TextTarget *target = find_target(renderer);
    if (!target) return false;
    TextCacheEntry *entry = cache_get_or_create(target, layout, renderer);
    if (!entry || !entry->texture) return false;

    Uint8 r = (Uint8)(color->red * 255.0f + 0.5f);
    Uint8 g = (Uint8)(color->green * 255.0f + 0.5f);
    Uint8 b = (Uint8)(color->blue * 255.0f + 0.5f);
    Uint8 a = (Uint8)(color->alpha * 255.0f + 0.5f);
    SDL_SetTextureColorMod(entry->texture, r, g, b);
    SDL_SetTextureAlphaMod(entry->texture, a);

    SDL_FRect dst = { x, y, (float)layout->width, (float)layout->height };
    return SDL_RenderTexture(renderer, entry->texture, NULL, &dst);
}
