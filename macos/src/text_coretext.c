/*
 * ptx text backend: native macOS CoreText/CoreGraphics.
 *
 * Pure C11; uses only CoreText, CoreGraphics and CoreFoundation. Rasterizes
 * glyphs into an alpha-only CoreGraphics bitmap, then expands the coverage to
 * a straight-alpha SDL texture that shim.c composites through the SDL3
 * renderer. No AppKit/Cocoa, Foundation, or Objective-C is used.
 *
 * All macOS-native text API calls live in this file. The rest of ptx sees
 * only the GTK/Pango-shaped ptx_text.h API and the small internal hooks in
 * src/text_backend.h.
 */

#include "ptx.h"
#include "text_backend.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <SDL3/SDL.h>

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PTX_SHAPE_CACHE_BUCKETS 64
#define PTX_SHAPE_CACHE_MAX     2048
#define PTX_TEXT_CACHE_BUCKETS  128
#define PTX_TEXT_CACHE_MAX      2048

typedef struct PtxFont PtxFont;

/* Immutable shaped line shared between layouts and the per-font cache. */
typedef struct ShapedText {
    int       refs;
    CTLineRef line;
    int       width, height;
    CGFloat   ascent, descent;
} ShapedText;

typedef struct ShapeCacheEntry {
    struct ShapeCacheEntry *next;
    char                   *text;
    int                     length;
    ShapedText             *shaped;
} ShapeCacheEntry;

struct PtxFont {
    CTFontRef        font;
    float            size;
    ShapeCacheEntry *shape_buckets[PTX_SHAPE_CACHE_BUCKETS];
    int              shape_count;
};

struct PtxLayout {
    int         refs;
    PtxFont    *font;        /* borrowed; owned by the application */
    char       *text;
    int         length;
    ShapedText *shaped;
};

static bool g_text_ready;

static void set_error(PtxError **error, PtxErrorDomain domain,
                      const char *message) {
    if (error && !*error) *error = ptx_error_new(domain, message);
}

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

/* ---- Shaped-text cache (per font) ----------------------------------- */

static void shaped_ref(ShapedText *shaped) {
    if (shaped) shaped->refs++;
}

static void shaped_unref(ShapedText *shaped) {
    if (!shaped) return;
    if (--shaped->refs > 0) return;
    if (shaped->line) CFRelease(shaped->line);
    free(shaped);
}

static void shape_cache_clear(PtxFont *font) {
    if (!font) return;
    for (int b = 0; b < PTX_SHAPE_CACHE_BUCKETS; b++) {
        ShapeCacheEntry *entry = font->shape_buckets[b];
        while (entry) {
            ShapeCacheEntry *next = entry->next;
            shaped_unref(entry->shaped);
            free(entry->text);
            free(entry);
            entry = next;
        }
        font->shape_buckets[b] = NULL;
    }
    font->shape_count = 0;
}

static ShapedText *shaped_create(PtxFont *font, const char *text,
                                 int length) {
    CFStringRef cftext = CFStringCreateWithBytes(
        kCFAllocatorDefault, (const UInt8 *)text, (CFIndex)length,
        kCFStringEncodingUTF8, false);
    if (!cftext) return NULL;

    const void *keys[1] = { kCTFontAttributeName };
    const void *values[1] = { font->font };
    CFDictionaryRef attributes = CFDictionaryCreate(
        kCFAllocatorDefault, keys, values, 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (!attributes) {
        CFRelease(cftext);
        return NULL;
    }
    CFAttributedStringRef attributed = CFAttributedStringCreate(
        kCFAllocatorDefault, cftext, attributes);
    CFRelease(attributes);
    CFRelease(cftext);
    if (!attributed) return NULL;

    CTLineRef line = CTLineCreateWithAttributedString(attributed);
    CFRelease(attributed);
    if (!line) return NULL;

    CGFloat ascent = 0.0, descent = 0.0, leading = 0.0;
    double width = CTLineGetTypographicBounds(line, &ascent, &descent,
                                              &leading);
    (void)leading;

    int w = width > 0.0 ? (int)ceil(width) : 0;
    double line_height = ascent + descent;
    int h = line_height > 0.0 ? (int)ceil(line_height) : 1;
    if (h < 1) h = 1;

    ShapedText *shaped = calloc(1, sizeof(*shaped));
    if (!shaped) {
        CFRelease(line);
        return NULL;
    }
    shaped->refs = 1;
    shaped->line = line;
    shaped->width = w;
    shaped->height = h;
    shaped->ascent = ascent;
    shaped->descent = descent;
    return shaped;
}

/* Returns a new reference owned by the caller. */
static ShapedText *shaped_get(PtxFont *font, const char *text, int length) {
    if (!font) return NULL;
    uint32_t bucket = hash_bytes(text, length) % PTX_SHAPE_CACHE_BUCKETS;
    for (ShapeCacheEntry *entry = font->shape_buckets[bucket]; entry;
         entry = entry->next) {
        if (entry->length == length &&
            memcmp(entry->text, text, (size_t)length) == 0) {
            shaped_ref(entry->shaped);
            return entry->shaped;
        }
    }

    if (font->shape_count >= PTX_SHAPE_CACHE_MAX)
        shape_cache_clear(font);

    ShapedText *shaped = shaped_create(font, text, length);
    if (!shaped) return NULL;

    ShapeCacheEntry *entry = calloc(1, sizeof(*entry));
    if (!entry) {
        shaped_unref(shaped);
        return NULL;
    }
    entry->text = malloc((size_t)length + 1);
    if (!entry->text) {
        free(entry);
        shaped_unref(shaped);
        return NULL;
    }
    memcpy(entry->text, text, (size_t)length);
    entry->text[length] = '\0';
    entry->length = length;
    entry->shaped = shaped;   /* cache owns the create reference */
    entry->next = font->shape_buckets[bucket];
    font->shape_buckets[bucket] = entry;
    font->shape_count++;

    shaped_ref(shaped);       /* caller owns this reference */
    return shaped;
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
    SDL_Renderer  *renderer;
    TextCacheEntry *buckets[PTX_TEXT_CACHE_BUCKETS];
    int            count;
} TextTarget;

static TextTarget *g_targets;
static size_t      g_n_targets;
static size_t      g_cap_targets;
static unsigned long g_tick;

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

/* ---- Fonts and layouts (Pango-equivalent API) ----------------------- */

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

    CFURLRef url = CFURLCreateFromFileSystemRepresentation(
        kCFAllocatorDefault, (const UInt8 *)font_file,
        (CFIndex)strlen(font_file), false);
    if (!url) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, "Invalid font path");
        return NULL;
    }
    CFArrayRef descriptors = CTFontManagerCreateFontDescriptorsFromURL(url);
    CFRelease(url);
    if (!descriptors) {
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Cannot load font descriptors from file");
        return NULL;
    }
    CFIndex descriptor_count = CFArrayGetCount(descriptors);
    if (descriptor_count <= 0) {
        CFRelease(descriptors);
        set_error(error, PTX_ERROR_DOMAIN_FONT, "Font file contains no faces");
        return NULL;
    }

    /* Font files such as SFNSMono.ttf contain several faces; prefer the
     * Regular face rather than whichever face happens to be first. */
    CTFontDescriptorRef fallback = NULL;
    CTFontDescriptorRef regular = NULL;
    for (CFIndex i = 0; i < descriptor_count; i++) {
        CTFontDescriptorRef descriptor =
            (CTFontDescriptorRef)CFArrayGetValueAtIndex(descriptors, i);
        if (!fallback) fallback = descriptor;
        CFStringRef style = (CFStringRef)CTFontDescriptorCopyAttribute(
            descriptor, kCTFontStyleNameAttribute);
        bool is_regular = style &&
            CFStringCompare(style, CFSTR("Regular"),
                            kCFCompareCaseInsensitive) == kCFCompareEqualTo;
        if (style) CFRelease(style);
        if (is_regular) {
            regular = descriptor;
            break;
        }
    }
    CTFontDescriptorRef descriptor = regular ? regular : fallback;
    CTFontRef ctfont =
        CTFontCreateWithFontDescriptor(descriptor, (CGFloat)size, NULL);
    CFRelease(descriptors);
    if (!ctfont) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, "Cannot create font face");
        return NULL;
    }

    PtxFont *font = calloc(1, sizeof(*font));
    if (!font) {
        CFRelease(ctfont);
        set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
        return NULL;
    }
    font->font = ctfont;
    font->size = size;
    return font;
}

void ptx_font_free(void *font_ptr) {
    if (!font_ptr) return;
    PtxFont *font = font_ptr;
    cache_clear_font(font);
    shape_cache_clear(font);
    if (font->font) CFRelease(font->font);
    free(font);
}

PtxLayout *ptx_text_get_layout(const char *text, int length, void *font_ptr) {
    if (!g_text_ready || !text || !font_ptr) return NULL;
    if (length < 0) length = (int)strlen(text);
    PtxFont *font = font_ptr;

    PtxLayout *layout = calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->refs = 1;
    layout->font = font;
    layout->text = malloc((size_t)length + 1);
    if (!layout->text) {
        free(layout);
        return NULL;
    }
    memcpy(layout->text, text, (size_t)length);
    layout->text[length] = '\0';
    layout->length = length;

    layout->shaped = shaped_get(font, layout->text, length);
    if (!layout->shaped) {
        free(layout->text);
        free(layout);
        return NULL;
    }
    return layout;
}

void ptx_layout_set_text(PtxLayout *layout, const char *text, int length) {
    if (!layout || !text) return;
    if (length < 0) length = (int)strlen(text);

    char *copy = malloc((size_t)length + 1);
    if (!copy) return;
    memcpy(copy, text, (size_t)length);
    copy[length] = '\0';

    ShapedText *shaped = shaped_get(layout->font, copy, length);
    if (!shaped) {
        free(copy);
        return;
    }

    shaped_unref(layout->shaped);
    free(layout->text);
    layout->shaped = shaped;
    layout->text = copy;
    layout->length = length;
}

void ptx_layout_get_pixel_size(PtxLayout *layout, int *width, int *height) {
    int w = layout && layout->shaped ? layout->shaped->width : 0;
    int h = layout && layout->shaped ? layout->shaped->height : 0;
    if (width) *width = w;
    if (height) *height = h;
}

void ptx_layout_free(PtxLayout *layout) {
    if (!layout) return;
    if (--layout->refs > 0) return;
    shaped_unref(layout->shaped);
    free(layout->text);
    free(layout);
}

void ptx_text_backend_layout_ref(PtxLayout *layout) {
    if (layout) layout->refs++;
}

/* ---- Rasterization and SDL texture cache ---------------------------- */

static SDL_Texture *rasterize_layout(SDL_Renderer *renderer,
                                     const PtxLayout *layout) {
    int w = layout->shaped->width > 0 ? layout->shaped->width : 1;
    int h = layout->shaped->height > 0 ? layout->shaped->height : 1;
    size_t pixels = (size_t)w * (size_t)h;

    unsigned char *coverage = calloc(pixels, 1);
    if (!coverage) return NULL;

    CGContextRef ctx = CGBitmapContextCreate(
        coverage, (size_t)w, (size_t)h, 8, (size_t)w, NULL,
        kCGImageAlphaOnly);
    if (!ctx) {
        free(coverage);
        return NULL;
    }

    CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
    CGContextSetShouldAntialias(ctx, true);
    CGContextSetShouldSubpixelPositionFonts(ctx, true);
    CGContextSetTextPosition(ctx, 0, layout->shaped->descent);
    CTLineDraw(layout->shaped->line, ctx);
    CGContextRelease(ctx);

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
    if (!layout || !layout->shaped || !color || !renderer) return false;
    if (layout->shaped->width <= 0 || layout->shaped->height <= 0) return true;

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

    SDL_FRect dst = { x, y, (float)layout->shaped->width,
                      (float)layout->shaped->height };
    return SDL_RenderTexture(renderer, entry->texture, NULL, &dst);
}
