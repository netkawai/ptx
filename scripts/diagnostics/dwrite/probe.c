/*
 * Diagnostic probe: inspect DirectWrite glyph run analysis output on Windows.
 *
 * Build from a VS developer prompt (or after calling devcmd.bat):
 *   cl /nologo /TC /std:c11 /W4 probe.c /Fe:probe.exe /Fo:probe.obj /link dwrite.lib ole32.lib
 * Prints factory/font metrics, glyph-run bounds, and an ASCII view of the
 * grayscale coverage bitmap for Consolas "M" at 16 px.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dcommon.h>
#include <objbase.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct PtxFontFile PtxFontFile;
typedef struct PtxFontFace PtxFontFace;
typedef struct PtxGlyphRunAnalysis PtxGlyphRunAnalysis;
typedef struct PtxFactory2 PtxFactory2;

typedef struct PtxIUnknownVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                 void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
} PtxIUnknownVtbl;

typedef struct PtxIUnknown {
    const PtxIUnknownVtbl *lpVtbl;
} PtxIUnknown;

typedef struct {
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

typedef struct {
    INT32  leftSideBearing;
    UINT32 advanceWidth;
    INT32  rightSideBearing;
    INT32  topSideBearing;
    UINT32 advanceHeight;
    INT32  bottomSideBearing;
    INT32  verticalOriginY;
} PtxDWriteGlyphMetrics;

typedef struct {
    FLOAT m11, m12, m21, m22, dx, dy;
} PtxDWriteMatrix;

typedef struct {
    void *fontFace;
    FLOAT fontEmSize;
    UINT32 glyphCount;
    const UINT16 *glyphIndices;
    const FLOAT *glyphAdvances;
    const void *glyphOffsets;
    BOOL isSideways;
    UINT32 bidiLevel;
} PtxDWriteGlyphRun;

typedef struct PtxFontFileVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                 void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    void *GetReferenceKey;
    void *GetLoader;
    HRESULT (STDMETHODCALLTYPE *Analyze)(void *self, BOOL *is_supported,
                                         int *file_type, int *face_type,
                                         UINT32 *number_of_faces);
} PtxFontFileVtbl;

struct PtxFontFile {
    const PtxFontFileVtbl *lpVtbl;
};

typedef struct PtxFontFaceVtbl {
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
} PtxFontFaceVtbl;

struct PtxFontFace {
    const PtxFontFaceVtbl *lpVtbl;
};

typedef struct PtxGlyphRunAnalysisVtbl {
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
} PtxGlyphRunAnalysisVtbl;

struct PtxGlyphRunAnalysis {
    const PtxGlyphRunAnalysisVtbl *lpVtbl;
};

typedef struct PtxFactory2Vtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(void *self, const IID *riid,
                                                 void **out);
    ULONG (STDMETHODCALLTYPE *AddRef)(void *self);
    ULONG (STDMETHODCALLTYPE *Release)(void *self);
    /* IDWriteFactory: 21 methods */
    void *GetSystemFontCollection;
    void *CreateCustomFontCollection;
    void *RegisterFontCollectionLoader;
    void *UnregisterFontCollectionLoader;
    HRESULT (STDMETHODCALLTYPE *CreateFontFileReference)(
        void *self, const WCHAR *file_path, const FILETIME *last_write_time,
        PtxFontFile **font_file);
    void *CreateCustomFontFileReference;
    HRESULT (STDMETHODCALLTYPE *CreateFontFace)(
        void *self, int font_face_type, UINT32 number_of_files,
        PtxFontFile *const *font_files, UINT32 face_index,
        int font_face_simulations, PtxFontFace **font_face);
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
    /* IDWriteFactory1: 2 methods */
    void *GetEudcFontCollection;
    void *CreateCustomRenderingParams1;
    /* IDWriteFactory2: 5 methods */
    void *GetSystemFontFallback;
    void *CreateFontFallbackBuilder;
    void *TranslateColorGlyphRun;
    void *CreateCustomRenderingParams2;
    HRESULT (STDMETHODCALLTYPE *CreateGlyphRunAnalysis2)(
        void *self, const PtxDWriteGlyphRun *glyph_run,
        const PtxDWriteMatrix *transform, int rendering_mode,
        int measuring_mode, int grid_fit_mode, int antialias_mode,
        FLOAT baseline_x, FLOAT baseline_y, PtxGlyphRunAnalysis **analysis);
} PtxFactory2Vtbl;

struct PtxFactory2 {
    const PtxFactory2Vtbl *lpVtbl;
};

__declspec(dllimport) HRESULT WINAPI DWriteCreateFactory(
    UINT32 factory_type, const IID *iid, void **factory);

static const IID IID_Factory = {
    0xb859ee5a, 0xd838, 0x4b5b,
    { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 }
};
static const IID IID_Factory2 = {
    0x0439fc60, 0xca44, 0x4994,
    { 0x8d, 0xee, 0x3a, 0x9a, 0xf7, 0xb7, 0x32, 0xec }
};

static void print_hr(const char *what, HRESULT hr) {
    printf("%s: 0x%08lx\n", what, (unsigned long)hr);
}

int main(void) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    print_hr("CoInitializeEx", hr);

    PtxIUnknown *base = NULL;
    hr = DWriteCreateFactory(0 /* SHARED */, &IID_Factory, (void **)&base);
    print_hr("DWriteCreateFactory(IDWriteFactory)", hr);
    if (!base) return 1;
    PtxFactory2 *factory2 = NULL;
    hr = base->lpVtbl->QueryInterface(base, &IID_Factory2,
                                      (void **)&factory2);
    print_hr("QueryInterface(IDWriteFactory2)", hr);
    if (!factory2) return 1;

    WCHAR windir[MAX_PATH];
    GetWindowsDirectoryW(windir, MAX_PATH);
    WCHAR path[MAX_PATH + 64];
    swprintf(path, MAX_PATH + 64, L"%s\\Fonts\\consola.ttf", windir);
    printf("font: %ls\n", path);

    PtxFontFile *file = NULL;
    hr = factory2->lpVtbl->CreateFontFileReference(factory2, path, NULL, &file);
    print_hr("CreateFontFileReference", hr);
    if (!file) return 1;

    BOOL supported = FALSE;
    int file_type = 0, face_type = 0;
    UINT32 face_count = 0;
    hr = file->lpVtbl->Analyze(file, &supported, &file_type, &face_type,
                               &face_count);
    print_hr("Analyze", hr);
    printf("supported=%d file_type=%d face_type=%d faces=%lu\n",
           (int)supported, file_type, face_type, (unsigned long)face_count);

    PtxFontFace *face = NULL;
    hr = factory2->lpVtbl->CreateFontFace(factory2, face_type, 1, &file, 0,
                                          0 /* NONE */, &face);
    print_hr("CreateFontFace", hr);
    if (!face) return 1;

    PtxDWriteFontMetrics fm;
    memset(&fm, 0, sizeof(fm));
    face->lpVtbl->GetMetrics(face, &fm);
    printf("metrics: upem=%u ascent=%u descent=%u lineGap=%d capHeight=%u xHeight=%u\n",
           fm.designUnitsPerEm, fm.ascent, fm.descent, fm.lineGap,
           fm.capHeight, fm.xHeight);

    UINT32 cp = 'M';
    UINT16 glyph = 0;
    hr = face->lpVtbl->GetGlyphIndices(face, &cp, 1, &glyph);
    print_hr("GetGlyphIndices", hr);
    PtxDWriteGlyphMetrics gm;
    memset(&gm, 0, sizeof(gm));
    hr = face->lpVtbl->GetDesignGlyphMetrics(face, &glyph, 1, &gm, FALSE);
    print_hr("GetDesignGlyphMetrics", hr);
    printf("glyph=%u advanceWidth=%u lsb=%d rsb=%d\n", glyph, gm.advanceWidth,
           gm.leftSideBearing, gm.rightSideBearing);

    float em = 16.0f;
    float scale = em / (float)fm.designUnitsPerEm;
    float advance = (float)gm.advanceWidth * scale;
    printf("scale=%f advance=%f ascent_px=%f descent_px=%f\n", scale, advance,
           fm.ascent * scale, fm.descent * scale);

    for (int mode = 0; mode < 2; mode++) {
        int rendering_mode = mode == 0 ? 4 /* NATURAL */ : 3 /* GDI_NATURAL */;
        int grid_fit = 0;
        PtxDWriteGlyphRun run;
        memset(&run, 0, sizeof(run));
        run.fontFace = face;
        run.fontEmSize = em;
        run.glyphCount = 1;
        run.glyphIndices = &glyph;
        run.glyphAdvances = &advance;
        run.glyphOffsets = NULL;
        run.isSideways = FALSE;
        run.bidiLevel = 0;

        PtxDWriteMatrix xform = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f };
        PtxGlyphRunAnalysis *analysis = NULL;
        hr = factory2->lpVtbl->CreateGlyphRunAnalysis2(
            factory2, &run, &xform, rendering_mode, 0 /* NATURAL */, grid_fit,
            1 /* GRAYSCALE */, 0.0f, 0.0f, &analysis);
        print_hr(mode == 0 ? "CreateGlyphRunAnalysis(NATURAL)" :
                             "CreateGlyphRunAnalysis(GDI_NATURAL)", hr);
        if (!analysis) continue;

        RECT bounds = { 0, 0, 0, 0 };
        hr = analysis->lpVtbl->GetAlphaTextureBounds(analysis, 0 /* ALIASED_1x1 */,
                                                     &bounds);
        print_hr("GetAlphaTextureBounds", hr);
        printf("bounds: left=%ld top=%ld right=%ld bottom=%ld (w=%ld h=%ld)\n",
               bounds.left, bounds.top, bounds.right, bounds.bottom,
               bounds.right - bounds.left, bounds.bottom - bounds.top);
        int w = bounds.right - bounds.left;
        int h = bounds.bottom - bounds.top;
        if (w > 0 && h > 0 && w < 200 && h < 200) {
            BYTE *pixels = calloc((size_t)w * (size_t)h, 1);
            hr = analysis->lpVtbl->CreateAlphaTexture(
                analysis, 0, &bounds, pixels, (UINT32)(w * h));
            print_hr("CreateAlphaTexture", hr);
            int maxv = 0, nonzero = 0, partial = 0;
            for (int i = 0; i < w * h; i++) {
                if (pixels[i]) nonzero++;
                if (pixels[i] > 0 && pixels[i] < 255) partial++;
                if (pixels[i] > maxv) maxv = pixels[i];
            }
            printf("pixels: nonzero=%d partial=%d max=%d\n", nonzero, partial,
                   maxv);
            for (int y = 0; y < h; y++) {
                for (int x = 0; x < w; x++) {
                    int v = pixels[y * w + x];
                    putchar(v > 200 ? '#' : v > 120 ? '+' : v > 40 ? '.' : ' ');
                }
                putchar('\n');
            }
            free(pixels);
        }
        analysis->lpVtbl->Release(analysis);
    }

    face->lpVtbl->Release(face);
    file->lpVtbl->Release(file);
    factory2->lpVtbl->Release(factory2);
    base->lpVtbl->Release(base);
    CoUninitialize();
    return 0;
}
