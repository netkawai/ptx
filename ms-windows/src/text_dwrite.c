/*
 * ptx text backend: native Windows DirectWrite.
 *
 * Pure C11; uses only DirectWrite (dwrite.dll) plus Win32 UTF-8/UTF-16 and
 * COM initialization helpers. Rasterizes a glyph run into an 8-bit grayscale
 * alpha coverage bitmap with IDWriteGlyphRunAnalysis::CreateAlphaTexture,
 * expands the coverage to a straight-alpha SDL texture, and lets shim.c
 * composite it through the SDL3 renderer. No SDL3_ttf, GDI, Direct2D,
 * Direct3D, WinRT, or C++ is used.
 *
 * <dwrite.h> is a C++-only header, so the minimal ABI-compatible C interfaces
 * and DirectWrite structs/enums needed here are declared locally. All
 * DirectWrite calls live in this file; the rest of ptx sees only the
 * GTK/Pango-shaped ptx_text.h API and the small internal hooks in
 * src/text_backend.h.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dcommon.h>
#include <objbase.h>

#include "ptx.h"
#include "text_backend.h"
#include "win32_compat.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PTX_SHAPE_CACHE_BUCKETS 64
#define PTX_SHAPE_CACHE_MAX     2048
#define PTX_TEXT_CACHE_BUCKETS  128
#define PTX_TEXT_CACHE_MAX      2048

/* ---- Minimal DirectWrite C ABI declarations -------------------------- */

typedef struct PtxDWriteFontFile PtxDWriteFontFile;
typedef struct PtxDWriteFontFace PtxDWriteFontFace;
typedef struct PtxDWriteGlyphRunAnalysis PtxDWriteGlyphRunAnalysis;
typedef struct PtxDWriteFactory2 PtxDWriteFactory2;

typedef struct PtxDWriteIUnknownVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
} PtxDWriteIUnknownVtbl;

typedef struct PtxDWriteIUnknown {
    const PtxDWriteIUnknownVtbl *lpVtbl;
} PtxDWriteIUnknown;

typedef struct PtxDWriteFontMetrics {
    UINT16 designUnitsPerEm;
    UINT16 ascent;
    UINT16 descent;
    INT16  lineGap;
    UINT16 capHeight;
    UINT16 xHeight;
    INT16  underlinePosition;
    UINT16 underlineThickness;
    INT16  strikethroughPosition;
    UINT16 strikethroughThickness;
} PtxDWriteFontMetrics;

typedef struct PtxDWriteGlyphMetrics {
    INT32  leftSideBearing;
    UINT32 advanceWidth;
    INT32  rightSideBearing;
    INT32  topSideBearing;
    UINT32 advanceHeight;
    INT32  bottomSideBearing;
    INT32  verticalOriginY;
} PtxDWriteGlyphMetrics;

typedef struct PtxDWriteMatrix {
    FLOAT m11, m12, m21, m22, dx, dy;
} PtxDWriteMatrix;

typedef struct PtxDWriteGlyphRun {
    void *fontFace;
    FLOAT fontEmSize;
    UINT32 glyphCount;
    const UINT16 *glyphIndices;
    const FLOAT *glyphAdvances;
    const void *glyphOffsets;
    BOOL isSideways;
    UINT32 bidiLevel;
} PtxDWriteGlyphRun;

typedef struct PtxDWriteFontFileVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    void *GetReferenceKey;
    void *GetLoader;
    HRESULT (STDMETHODCALLTYPE *Analyze)(void *self, BOOL *is_supported,
                                         int *file_type, int *face_type,
                                         UINT32 *number_of_faces);
} PtxDWriteFontFileVtbl;

struct PtxDWriteFontFile {
    const PtxDWriteFontFileVtbl *lpVtbl;
};

typedef struct PtxDWriteFontFaceVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    void *GetType;
    void *GetFiles;
    void *GetIndex;
    void *GetSimulations;
    void *IsSymbolFont;
    void (STDMETHODCALLTYPE *GetMetrics)(void *self,
                                         PtxDWriteFontMetrics *metrics);
    void *GetGlyphCount;
    HRESULT (STDMETHODCALLTYPE *GetDesignGlyphMetrics)(
        void *self, const UINT16 *glyph_indices, UINT32 glyph_count,
        PtxDWriteGlyphMetrics *metrics, BOOL is_sideways);
    HRESULT (STDMETHODCALLTYPE *GetGlyphIndices)(
        void *self, const UINT32 *codepoints, UINT32 count, UINT16 *glyphs);
    void *TryGetFontTable;
    void *ReleaseFontTable;
    void *GetGlyphRunOutline;
    void *GetRecommendedRenderingMode;
    void *GetGdiCompatibleMetrics;
    void *GetGdiCompatibleGlyphMetrics;
} PtxDWriteFontFaceVtbl;

struct PtxDWriteFontFace {
    const PtxDWriteFontFaceVtbl *lpVtbl;
};

typedef struct PtxDWriteGlyphRunAnalysisVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    HRESULT (STDMETHODCALLTYPE *GetAlphaTextureBounds)(
        void *self, int texture_type, RECT *bounds);
    HRESULT (STDMETHODCALLTYPE *CreateAlphaTexture)(
        void *self, int texture_type, const RECT *bounds, BYTE *values,
        UINT32 size);
    void *GetAlphaBlendParams;
} PtxDWriteGlyphRunAnalysisVtbl;

struct PtxDWriteGlyphRunAnalysis {
    const PtxDWriteGlyphRunAnalysisVtbl *lpVtbl;
};

/* IDWriteFactory2 inherits IDWriteFactory1, which inherits IDWriteFactory.
 * Slots up to CreateGlyphRunAnalysis are listed in exact SDK order; unused
 * slots are opaque pointers. */
typedef struct PtxDWriteFactory2Vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    /* IDWriteFactory */
    void *GetSystemFontCollection;
    void *CreateCustomFontCollection;
    void *RegisterFontCollectionLoader;
    void *UnregisterFontCollectionLoader;
    HRESULT (STDMETHODCALLTYPE *CreateFontFileReference)(
        void *self, const WCHAR *file_path, const FILETIME *last_write_time,
        PtxDWriteFontFile **font_file);
    void *CreateCustomFontFileReference;
    HRESULT (STDMETHODCALLTYPE *CreateFontFace)(
        void *self, int font_face_type, UINT32 number_of_files,
        PtxDWriteFontFile *const *font_files, UINT32 face_index,
        int font_face_simulations, PtxDWriteFontFace **font_face);
    void *CreateRenderingParams;
    void *CreateMonitorRenderingParams;
    void *CreateCustomRenderingParams;
    void *RegisterFontFileLoader;
    void *UnregisterFontFileLoader;
    void *CreateTextFormat;
    void *CreateTypography;
    void *GetGdiInterop;
    void *CreateTextLayout;
    void *CreateGdiCompatibleTextLayout;
    void *CreateEllipsisTrimmingSign;
    void *CreateTextAnalyzer;
    void *CreateNumberSubstitution;
    void *CreateGlyphRunAnalysis1;
    /* IDWriteFactory1 */
    void *GetEudcFontCollection;
    void *CreateCustomRenderingParams1;
    /* IDWriteFactory2 */
    void *GetSystemFontFallback;
    void *CreateFontFallbackBuilder;
    void *TranslateColorGlyphRun;
    void *CreateCustomRenderingParams2;
    HRESULT (STDMETHODCALLTYPE *CreateGlyphRunAnalysis2)(
        void *self, const PtxDWriteGlyphRun *glyph_run,
        const PtxDWriteMatrix *transform, int rendering_mode,
        int measuring_mode, int grid_fit_mode, int antialias_mode,
        FLOAT baseline_x, FLOAT baseline_y,
        PtxDWriteGlyphRunAnalysis **analysis);
} PtxDWriteFactory2Vtbl;

struct PtxDWriteFactory2 {
    const PtxDWriteFactory2Vtbl *lpVtbl;
};

__declspec(dllimport) HRESULT WINAPI DWriteCreateFactory(
    UINT32 factory_type, const IID *iid, void **factory);

static const IID kIID_IDWriteFactory = {
    0xb859ee5a, 0xd838, 0x4b5b,
    { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 }
};
static const IID kIID_IDWriteFactory2 = {
    0x0439fc60, 0xca44, 0x4994,
    { 0x8d, 0xee, 0x3a, 0x9a, 0xf7, 0xb7, 0x32, 0xec }
};

/* DirectWrite enum values used by this backend. */
enum {
    PTX_DWRITE_FACTORY_TYPE_SHARED = 0,
    PTX_DWRITE_FONT_SIMULATIONS_NONE = 0,
    PTX_DWRITE_RENDERING_MODE_NATURAL = 4,
    PTX_DWRITE_GRID_FIT_MODE_DEFAULT = 0,
    PTX_DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE = 1,
    PTX_DWRITE_TEXTURE_ALIASED_1x1 = 0
};

/* ---- Backend state --------------------------------------------------- */

typedef struct PtxFont PtxFont;

/* Immutable shaped line shared between layouts and the per-font cache. */
typedef struct ShapedText {
    int      refs;
    UINT16  *glyphs;
    FLOAT   *advances;
    UINT32   glyph_count;
    int      width, height;
} ShapedText;

typedef struct ShapeCacheEntry {
    struct ShapeCacheEntry *next;
    char                   *text;
    int                     length;
    ShapedText             *shaped;
} ShapeCacheEntry;

struct PtxFont {
    PtxDWriteFontFace *face;
    float              size;
    float              scale;
    int                baseline;
    int                line_height;
    ShapeCacheEntry   *shape_buckets[PTX_SHAPE_CACHE_BUCKETS];
    int                shape_count;
};

struct PtxLayout {
    int         refs;
    PtxFont    *font;        /* borrowed; owned by the application */
    char       *text;
    int         length;
    ShapedText *shaped;
};

static PtxDWriteFactory2 *g_factory;
static bool               g_text_ready;
static bool               g_com_owned;

static void set_error(PtxError **error, PtxErrorDomain domain,
                      const char *message) {
    if (error && !*error) *error = ptx_error_new(domain, message);
}

static void set_hresult_error(PtxError **error, PtxErrorDomain domain,
                              const char *context, HRESULT hr) {
    if (!error || *error) return;
    char *detail = ptx_win32_format_hresult((long)hr);
    char message[512];
    if (detail && detail[0]) {
        snprintf(message, sizeof(message), "%s (0x%08lX: %s)", context,
                 (unsigned long)hr, detail);
    } else {
        snprintf(message, sizeof(message), "%s (0x%08lX)", context,
                 (unsigned long)hr);
    }
    free(detail);
    *error = ptx_error_new(domain, message);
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

/* ---- Shaped-text cache (per font) ----------------------------------- */

static void shaped_ref(ShapedText *shaped) {
    if (shaped) shaped->refs++;
}

static void shaped_unref(ShapedText *shaped) {
    if (!shaped) return;
    if (--shaped->refs > 0) return;
    free(shaped->glyphs);
    free(shaped->advances);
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
    UINT32 *codepoints = NULL;
    UINT16 *glyphs = NULL;
    FLOAT *advances = NULL;
    PtxDWriteGlyphMetrics *metrics = NULL;
    UINT32 count = 0;

    if (length > 0) {
        codepoints = malloc((size_t)length * sizeof(*codepoints));
        if (!codepoints) return NULL;
        int pos = 0;
        while (pos < length) {
            uint32_t cp = utf8_next(text, length, &pos);
            codepoints[count++] = cp;
        }
    }

    if (count > 0) {
        glyphs = malloc((size_t)count * sizeof(*glyphs));
        advances = malloc((size_t)count * sizeof(*advances));
        metrics = malloc((size_t)count * sizeof(*metrics));
        if (!glyphs || !advances || !metrics) goto fail;

        HRESULT hr = font->face->lpVtbl->GetGlyphIndices(
            font->face, codepoints, count, glyphs);
        if (FAILED(hr)) goto fail;

        memset(metrics, 0, (size_t)count * sizeof(*metrics));
        hr = font->face->lpVtbl->GetDesignGlyphMetrics(
            font->face, glyphs, count, metrics, FALSE);
        if (FAILED(hr)) goto fail;
    }
    free(codepoints);
    codepoints = NULL;

    float x = 0.0f;
    for (UINT32 i = 0; i < count; i++) {
        advances[i] = (FLOAT)metrics[i].advanceWidth * font->scale;
        x += advances[i];
    }
    free(metrics);
    metrics = NULL;

    ShapedText *shaped = calloc(1, sizeof(*shaped));
    if (!shaped) goto fail;
    shaped->refs = 1;
    shaped->glyphs = glyphs;
    shaped->advances = advances;
    shaped->glyph_count = count;
    int width = (int)ceilf(x - 0.001f);
    if (width < 0) width = 0;
    shaped->width = width;
    shaped->height = font->line_height;
    return shaped;

fail:
    free(codepoints);
    free(glyphs);
    free(advances);
    free(metrics);
    return NULL;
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
    SDL_Renderer   *renderer;
    TextCacheEntry *buckets[PTX_TEXT_CACHE_BUCKETS];
    int             count;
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
    if (g_text_ready) return true;

    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        g_com_owned = true;
    } else if (hr == RPC_E_CHANGED_MODE) {
        g_com_owned = false;   /* COM already initialized by SDL/host */
    } else {
        set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                          "COM initialization failed", hr);
        return false;
    }

    PtxDWriteIUnknown *base = NULL;
    hr = DWriteCreateFactory(PTX_DWRITE_FACTORY_TYPE_SHARED,
                             &kIID_IDWriteFactory, (void **)&base);
    if (FAILED(hr) || !base) {
        if (g_com_owned) {
            CoUninitialize();
            g_com_owned = false;
        }
        set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                          "Cannot create DirectWrite factory", hr);
        return false;
    }

    PtxDWriteFactory2 *factory2 = NULL;
    hr = base->lpVtbl->QueryInterface(base, &kIID_IDWriteFactory2,
                                      (void **)&factory2);
    base->lpVtbl->Release(base);
    if (FAILED(hr) || !factory2) {
        if (g_com_owned) {
            CoUninitialize();
            g_com_owned = false;
        }
        set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                          "DirectWrite IDWriteFactory2 is unavailable", hr);
        return false;
    }

    g_factory = factory2;
    g_text_ready = true;
    return true;
}

void ptx_text_shutdown(void) {
    cache_clear_all();
    free(g_targets);
    g_targets = NULL;
    g_n_targets = 0;
    g_cap_targets = 0;
    if (g_factory) {
        g_factory->lpVtbl->Release(g_factory);
        g_factory = NULL;
    }
    if (g_com_owned) {
        CoUninitialize();
        g_com_owned = false;
    }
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

    wchar_t *wpath = ptx_win32_utf8_to_utf16(font_file);
    if (!wpath) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, "Invalid font path");
        return NULL;
    }
    PtxDWriteFontFile *file = NULL;
    HRESULT hr = g_factory->lpVtbl->CreateFontFileReference(
        g_factory, wpath, NULL, &file);
    free(wpath);
    if (FAILED(hr) || !file) {
        set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                          "Cannot open font file", hr);
        return NULL;
    }

    BOOL supported = FALSE;
    int file_type = 0, face_type = 0;
    UINT32 face_count = 0;
    hr = file->lpVtbl->Analyze(file, &supported, &file_type, &face_type,
                               &face_count);
    (void)file_type;
    if (FAILED(hr) || !supported || face_count == 0) {
        file->lpVtbl->Release(file);
        if (FAILED(hr)) {
            set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                              "Cannot analyze font file", hr);
        } else {
            set_error(error, PTX_ERROR_DOMAIN_FONT,
                      "Font file is not a supported font");
        }
        return NULL;
    }

    PtxDWriteFontFace *face = NULL;
    hr = g_factory->lpVtbl->CreateFontFace(
        g_factory, face_type, 1, &file, 0, PTX_DWRITE_FONT_SIMULATIONS_NONE,
        &face);
    file->lpVtbl->Release(file);
    if (FAILED(hr) || !face) {
        set_hresult_error(error, PTX_ERROR_DOMAIN_FONT,
                          "Cannot create font face", hr);
        return NULL;
    }

    PtxDWriteFontMetrics metrics;
    memset(&metrics, 0, sizeof(metrics));
    face->lpVtbl->GetMetrics(face, &metrics);
    if (metrics.designUnitsPerEm == 0) {
        face->lpVtbl->Release(face);
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Font has invalid vertical metrics");
        return NULL;
    }

    float scale = size / (float)metrics.designUnitsPerEm;
    if (!(scale > 0.0f) || !isfinite(scale)) {
        face->lpVtbl->Release(face);
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "Font has invalid vertical metrics");
        return NULL;
    }

    float ascent = (float)metrics.ascent * scale;
    float descent = (float)metrics.descent * scale;
    int baseline = (int)ceilf(ascent - 0.001f);
    if (baseline < 1) baseline = 1;
    int height = (int)ceilf(ascent + descent - 0.001f);
    if (height < baseline + 1) height = baseline + 1;

    PtxFont *font = calloc(1, sizeof(*font));
    if (!font) {
        face->lpVtbl->Release(face);
        set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
        return NULL;
    }
    font->face = face;
    font->size = size;
    font->scale = scale;
    font->baseline = baseline;
    font->line_height = height;
    return font;
}

void ptx_font_free(void *font_ptr) {
    if (!font_ptr) return;
    PtxFont *font = font_ptr;
    cache_clear_font(font);
    shape_cache_clear(font);
    if (font->face) font->face->lpVtbl->Release(font->face);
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
    PtxFont *font = layout->font;
    const ShapedText *shaped = layout->shaped;
    int w = shaped->width > 0 ? shaped->width : 1;
    int h = shaped->height > 0 ? shaped->height : 1;
    size_t pixels = (size_t)w * (size_t)h;

    unsigned char *coverage = calloc(pixels, 1);
    if (!coverage) return NULL;

    if (shaped->glyph_count > 0) {
        PtxDWriteGlyphRun run;
        memset(&run, 0, sizeof(run));
        run.fontFace = font->face;
        run.fontEmSize = font->size;
        run.glyphCount = shaped->glyph_count;
        run.glyphIndices = shaped->glyphs;
        run.glyphAdvances = shaped->advances;
        run.glyphOffsets = NULL;
        run.isSideways = FALSE;
        run.bidiLevel = 0;

        PtxDWriteMatrix transform = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
        PtxDWriteGlyphRunAnalysis *analysis = NULL;
        HRESULT hr = g_factory->lpVtbl->CreateGlyphRunAnalysis2(
            g_factory, &run, &transform, PTX_DWRITE_RENDERING_MODE_NATURAL,
            DWRITE_MEASURING_MODE_NATURAL, PTX_DWRITE_GRID_FIT_MODE_DEFAULT,
            PTX_DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 0.0f, 0.0f, &analysis);
        if (SUCCEEDED(hr) && analysis) {
            RECT bounds;
            memset(&bounds, 0, sizeof(bounds));
            hr = analysis->lpVtbl->GetAlphaTextureBounds(
                analysis, PTX_DWRITE_TEXTURE_ALIASED_1x1, &bounds);
            if (SUCCEEDED(hr) && bounds.right > bounds.left &&
                bounds.bottom > bounds.top) {
                long bw_long = bounds.right - bounds.left;
                long bh_long = bounds.bottom - bounds.top;
                if (bw_long > 0 && bh_long > 0 &&
                    bw_long <= 16384 && bh_long <= 16384) {
                    int bw = (int)bw_long;
                    int bh = (int)bh_long;
                    size_t alpha_size = (size_t)bw * (size_t)bh;
                    unsigned char *alpha = calloc(alpha_size, 1);
                    if (alpha) {
                        hr = analysis->lpVtbl->CreateAlphaTexture(
                            analysis, PTX_DWRITE_TEXTURE_ALIASED_1x1, &bounds,
                            alpha, (UINT32)alpha_size);
                        if (SUCCEEDED(hr)) {
                            /* DirectWrite bounds are relative to the baseline
                             * origin (0, 0); the layout box puts the baseline
                             * at font->baseline pixels from its top. */
                            int dst_x = (int)bounds.left;
                            int dst_y = font->baseline + (int)bounds.top;
                            for (int row = 0; row < bh; row++) {
                                int ty = dst_y + row;
                                if (ty < 0 || ty >= h) continue;
                                int sx0 = dst_x < 0 ? -dst_x : 0;
                                int sx1 = dst_x + bw > w ? w - dst_x : bw;
                                if (sx1 <= sx0) continue;
                                memcpy(coverage + (size_t)ty * (size_t)w +
                                           (size_t)(dst_x + sx0),
                                       alpha + (size_t)row * (size_t)bw +
                                           (size_t)sx0,
                                       (size_t)(sx1 - sx0));
                            }
                        }
                        free(alpha);
                    }
                }
            }
            analysis->lpVtbl->Release(analysis);
        }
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
