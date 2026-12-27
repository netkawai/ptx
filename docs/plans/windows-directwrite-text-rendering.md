# Plan: make SDL3_ttf optional with native DirectWrite text rendering on Windows

Status: **implemented** (native backend in `ms-windows/src/text_dwrite.c`)
Date: 2026-12-26
Target: Windows 11 x64 (DirectWrite backend), Linux continues using stb_truetype, macOS continues using CoreText

## 1. Goal and scope

Today `SDL3_ttf` is the default text backend on Windows:

- `CMakeLists.txt` resolves `PTX_TEXT_BACKEND=auto` to `sdl3_ttf` on
  Windows, calls `find_package(SDL3_ttf CONFIG REQUIRED)`, and links
  `SDL3_ttf::SDL3_ttf` into `ptx` and every test target that compiles
  `src/shim.c`.
- `ms-windows/vcpkg.json` lists `sdl3-ttf` as a direct dependency.
- `src/text_sdlttf.c` implements the `ptx_text.h` API on Windows.

The goal is to make the text backend selectable and use **native Windows
DirectWrite APIs** for font loading, shaping/measurement, and glyph
rasterization on Windows 11 x64, so a Windows build does **not** require or
link `SDL3_ttf`. SDL3 still owns windows, renderers, scenes, input, clipboard,
composition, presentation, and the final text compositing: DirectWrite only
produces an alpha coverage bitmap that is uploaded as an `SDL_Texture` and
drawn with `SDL_RenderTexture()`, exactly like the macOS CoreText and Linux
stb_truetype backends.

Non-goals for this change:

- Replacing SDL3 for windows, input, clipboard, or 2D drawing.
- Removing `SDL3_ttf` as an explicit fallback (`-DPTX_TEXT_BACKEND=sdl3_ttf`).
- Direct2D, Direct3D, GDI, WinRT, XAML, C++/ATL/WRL, or Objective-C.
- Implementing complex text shaping/ligatures/font fallback (the terminal grid
  draws monospace cells; box-drawing/braille still go through `boxdraw.c`).
- Changing the public `ptx_text.h` API or the high-level rendering model.

## 2. Architecture

`src/text_backend.h` already defines the internal hooks:

- `ptx_text_backend_attach_renderer()` / `ptx_text_backend_detach_renderer()`
- `ptx_text_backend_layout_ref()`
- `ptx_text_backend_draw_layout()`

The public `ptx_text.h` functions are implemented by the selected backend:

- `src/text_stbtt.c` — Linux/POSIX default (vendored stb_truetype).
- `macos/src/text_coretext.c` — macOS default (CoreText/CoreGraphics).
- `ms-windows/src/text_dwrite.c` — **new** Windows default (DirectWrite).
- `src/text_sdlttf.c` — optional fallback on all platforms
  (`-DPTX_TEXT_BACKEND=sdl3_ttf`).

`src/shim.c` stays free of DirectWrite and SDL3_ttf includes. It calls the
backend hooks for attaching/detaching renderers and drawing layouts, and the
backend composites through the SDL3 renderer.

### 2.1 Font loading and metrics (`ms-windows/src/text_dwrite.c`)

- `ptx_text_init()`:
  - `CoInitializeEx(NULL, COINIT_APARTMENTTHREADED)` (tolerating `S_FALSE` and
    `RPC_E_CHANGED_MODE`, matching SDL's COM initialization).
  - `DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, IID_IDWriteFactory, ...)`
    to create the base `IDWriteFactory`.
  - `IUnknown::QueryInterface(IID_IDWriteFactory2, ...)` to get
    `IDWriteFactory2`, which exposes the antialias mode parameter on
    `CreateGlyphRunAnalysis()`.
- `ptx_font_new(path, size)`:
  - Convert the UTF-8 path to UTF-16 with `MultiByteToWideChar`
    (`ptx_win32_utf8_to_utf16`).
  - `IDWriteFactory::CreateFontFileReference()` -> `IDWriteFontFile`.
  - `IDWriteFontFile::Analyze()` to validate the file and obtain the face type
    and face count.
  - `IDWriteFactory::CreateFontFace()` with `DWRITE_FONT_SIMULATIONS_NONE` and
    face index `0` -> `IDWriteFontFace`.
  - `IDWriteFontFace::GetMetrics()` for `designUnitsPerEm`, `ascent`,
    `descent`; derive `scale = size / designUnitsPerEm`, baseline, and line
    height in whole pixels.
- `ptx_text_get_layout()` / `ptx_layout_set_text()`:
  - Decode UTF-8 to UTF-32 code points (local decoder).
  - `IDWriteFontFace::GetGlyphIndices()` maps code points to glyph indices.
  - `IDWriteFontFace::GetDesignGlyphMetrics()` supplies advance widths in
    design units; multiply by `scale` and round up the total width.
  - Shaped runs (glyph indices, advances, width/height) are cached per font
    (bounded cache), mirroring the CoreText backend.

### 2.2 Rasterization and SDL3 drawing

- `ptx_text_backend_draw_layout()` builds a `DWRITE_GLYPH_RUN` from the shaped
  run (font face, em size = font size, glyph indices, advances in DIPs,
  left-to-right, not sideways) and calls
  `IDWriteFactory2::CreateGlyphRunAnalysis()` with:
  - identity `DWRITE_MATRIX` transform (1 pixel per DIP),
  - `DWRITE_RENDERING_MODE_NATURAL` (subpixel positioning),
  - `DWRITE_MEASURING_MODE_NATURAL`,
  - `DWRITE_GRID_FIT_MODE_DEFAULT`,
  - `DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE`,
  - baseline origin `(0, 0)`.
- `IDWriteGlyphRunAnalysis::GetAlphaTextureBounds(DWRITE_TEXTURE_ALIASED_1x1)`
  returns the pixel bounds relative to the baseline origin.
- `IDWriteGlyphRunAnalysis::CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1)`
  produces a 1-byte-per-pixel grayscale coverage bitmap. (Despite the
  `ALIASED_1x1` name, DirectWrite uses it for grayscale antialiased output;
  with `DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE` no ClearType subpixel fringes
  are produced.)
- The coverage is copied into a layout-sized buffer at
  `(bounds.left, baseline + bounds.top)` (clipped to the layout box),
  expanded to straight-alpha white RGBA, and uploaded to an
  `SDL_Texture` (`SDL_PIXELFORMAT_RGBA32`, `SDL_TEXTUREACCESS_STATIC`).
- Rasterized textures are cached per renderer/font/text (bounded LRU-style
  cache, max 2048 entries) and invalidated on font free, renderer detach, or
  text shutdown.
- Drawing sets `SDL_SetTextureBlendMode(SDL_BLENDMODE_BLEND)`, tints with
  `SDL_SetTextureColorMod` / `SDL_SetTextureAlphaMod`, and composites with
  `SDL_RenderTexture()` at the scene coordinates. The same path serves GPU
  frames and CPU scenes.
- `ptx_text_shutdown()` releases all cached textures, the font collection
  caches, the DirectWrite factory, and calls `CoUninitialize()` if this
  backend initialized COM.

### 2.3 Exact native API set

Only these native APIs are used (no optional/extra APIs). Because
`<dwrite.h>` is a C++-only header, `ms-windows/src/text_dwrite.c` declares the
minimal ABI-compatible C interfaces/vtables and DirectWrite structs/enums it
needs; `<dcommon.h>` (C-compatible) supplies `DWRITE_MEASURING_MODE`.

| Library | API | Purpose |
| --- | --- | --- |
| DirectWrite | `DWriteCreateFactory()` | Create the shared `IDWriteFactory` (`dwrite.dll` / `dwrite.lib`) |
| DirectWrite | `IUnknown::QueryInterface()` | Obtain `IDWriteFactory2` from the base factory |
| DirectWrite | `IDWriteFactory::CreateFontFileReference()` | UTF-16 font path -> `IDWriteFontFile` |
| DirectWrite | `IDWriteFontFile::Analyze()` | Validate font file; get face type and face count |
| DirectWrite | `IDWriteFactory::CreateFontFace()` | Create `IDWriteFontFace` at the requested size (face 0) |
| DirectWrite | `IDWriteFontFace::GetMetrics()` | `designUnitsPerEm`, ascent, descent for cell metrics |
| DirectWrite | `IDWriteFontFace::GetGlyphIndices()` | UTF-32 code points -> glyph indices |
| DirectWrite | `IDWriteFontFace::GetDesignGlyphMetrics()` | Advance widths for layout measurement |
| DirectWrite | `IDWriteFactory2::CreateGlyphRunAnalysis()` | Rasterization analysis with grayscale AA and grid-fit mode |
| DirectWrite | `IDWriteGlyphRunAnalysis::GetAlphaTextureBounds()` | Bounds of the coverage bitmap (`DWRITE_TEXTURE_ALIASED_1x1`) |
| DirectWrite | `IDWriteGlyphRunAnalysis::CreateAlphaTexture()` | 8-bit grayscale coverage bitmap (`DWRITE_TEXTURE_ALIASED_1x1`) |
| DirectWrite | `IUnknown::Release()` | Release factory, font file, font face, glyph run analysis |
| Ole32 | `CoInitializeEx()` / `CoUninitialize()` | COM initialization on the main thread |
| Kernel32 | `MultiByteToWideChar()` | UTF-8 path -> UTF-16 (via `ptx_win32_utf8_to_utf16`) |
| Kernel32 | `FormatMessageW()` | Error text for HRESULT failures (via `ptx_win32_format_hresult`) |

Constants/enums used: `DWRITE_FACTORY_TYPE_SHARED`,
`IID_IDWriteFactory`, `IID_IDWriteFactory2`, `DWRITE_FONT_SIMULATIONS_NONE`,
`DWRITE_FONT_FACE_TYPE_*` (returned by `Analyze`), `DWRITE_RENDERING_MODE_NATURAL`,
`DWRITE_MEASURING_MODE_NATURAL`, `DWRITE_GRID_FIT_MODE_DEFAULT`,
`DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE`, `DWRITE_TEXTURE_ALIASED_1x1`.

SDL3 APIs used for compositing (all already used by the other backends):
`SDL_CreateTexture`, `SDL_UpdateTexture`, `SDL_SetTextureBlendMode`,
`SDL_SetTextureColorMod`, `SDL_SetTextureAlphaMod`, `SDL_RenderTexture`,
`SDL_DestroyTexture`.

Explicitly not needed: Direct2D, Direct3D, GDI/`IDWriteGdiInterop`,
`IDWriteBitmapRenderTarget`, `IDWriteTextLayout`/`IDWriteTextFormat`,
`IDWriteTextAnalyzer`, `IDWriteFontCollection`/`IDWriteFont`,
`IDWriteFontFileLoader`, DWrite font fallback, color-glyph APIs, WinRT, C++,
`<dwrite.h>`.

### Relationship to WinRT and newer DirectWrite interfaces

DirectWrite is still the native font/text layer on Windows 10/11. The newer
WinRT text/graphics APIs (`Windows.UI.Text`, `Windows.Graphics.DirectX.
Direct2D1`, `Windows.UI.Composition`, XAML text, Win2D) are C++/WinRT
projections implemented on top of the same DirectWrite + Direct2D stack; they
do not expose a lower-level or newer glyph rasterizer. Their ABI is COM and
could technically be called from raw C via activation factories and vtables,
but their headers/projections are C++ and many entry points are async/UI-bound,
so they would add complexity without giving a different rasterization path.

Likewise `<dwrite.h>` and the newer `<dwrite_1.h>`/`<dwrite_2.h>`/... headers
are C++-only declarations of a COM ABI. The backend declares just the vtables
it calls in C. `IDWriteFactory2` is used because it added the explicit
`DWRITE_TEXT_ANTIALIAS_MODE` parameter to `CreateGlyphRunAnalysis()` (needed
for deterministic grayscale AA); newer DirectWrite interfaces add font
sets/color glyphs and can be declared the same way later if needed.

### 2.4 Rendering choices

- Grayscale antialiasing with `DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE` and
  `DWRITE_TEXTURE_ALIASED_1x1` (1 byte/pixel coverage). ClearType/LCD
  subpixel AA is deliberately off: the alpha texture is tinted over arbitrary
  terminal backgrounds and RGB fringes would break tinting, matching the
  macOS backend's decision.
- `DWRITE_RENDERING_MODE_NATURAL` keeps subpixel glyph positioning for
  natural spacing; layout metrics stay in logical pixels.
- Box-drawing, block, and braille cells still bypass the font via
  `src/boxdraw.c`.
- Missing glyphs map to glyph 0 (`.notdef`) via `GetGlyphIndices`; there is
  no DirectWrite font fallback (terminal cells are monospace; the chosen
  Windows fonts cover the ordinary text range).

## 3. Build system changes (`CMakeLists.txt`)

1. `PTX_TEXT_BACKEND` accepts `auto`, `coretext`, `dwrite`, `sdl3_ttf`, and
   `stb_truetype`.
2. `auto` resolves to:
   - Apple/macOS -> `coretext`
   - Windows -> `dwrite`
   - Linux/POSIX -> `stb_truetype`
3. Reject `coretext` on non-Apple and `dwrite` on non-Windows.
4. On Windows:
   - `dwrite` -> compile `ms-windows/src/text_dwrite.c`, link `dwrite`
     (`dwrite.lib`), do **not** call `find_package(SDL3_ttf)`.
   - `sdl3_ttf` -> existing `find_package(SDL3_ttf CONFIG REQUIRED)` and
     `src/text_sdlttf.c` fallback.
   - `stb_truetype` -> existing vendored-header path.
5. Add `PTX_TEXT_BACKEND_DWRITE=1` to the shared target compile definitions
   when the DirectWrite backend is selected.
6. All existing test targets already use `${PTX_TEXT_SOURCES}` /
   `${PTX_TEXT_LIBS}`, so they pick up `text_dwrite.c` and `dwrite` without
   per-test changes. `ole32` is already linked on Windows.
7. `ms-windows/vcpkg.json`: remove `sdl3-ttf` from the default dependencies
   and expose it as an opt-in vcpkg feature (`sdl3-ttf`) for the optional
   `PTX_TEXT_BACKEND=sdl3_ttf` fallback.

## 4. Test updates

- `tests/test_text.c` comment: DirectWrite is the Windows default.
- The existing backend-neutral text test already exercises font load error,
  metrics, UTF-8, colored text, translucent alpha, and translation through a
  CPU scene; it must pass with the DirectWrite backend and no `SDL3_ttf`
  linked.
- Build/test matrix:
  - Windows x64, default (`dwrite`): configure/build/tests pass; binary does
    not link `SDL3_ttf`.
  - Windows x64, `-DPTX_TEXT_BACKEND=sdl3_ttf`: fallback still builds and
    passes (when `sdl3-ttf` is installed).
  - Linux/macOS defaults unchanged.

## 5. Documentation updates

- `AGENTS.md`: dependencies and backend file list.
- `src/text_backend.h`, `src/text_sdlttf.c`, `src/shim.c` comments.
- `ms-windows/README.md`, `architecture.md`, `build-system.md`,
  `porting-plan.md`: DirectWrite default, optional SDL3_ttf, exact native API
  boundary, vcpkg manifest/feature.
- `docs/rendering/render-pipeline.md`: mention DirectWrite on Windows.
- `docs/sessions/memory/2026-12-26-windows-directwrite-text-backend.md`:
  decision and verification results.

## 6. Risks and open items

1. **C header limitation.** `<dwrite.h>` cannot be compiled as C, so the
   backend carries minimal ABI-compatible interface/vtable declarations. They
   must match the Windows SDK layout exactly (verified against the SDK header
   and exercised by tests).
2. **Metric differences.** DirectWrite and SDL3_ttf/FreeType report slightly
   different widths/heights for the same font. Tests avoid exact pixel
   assertions; cell metrics derive from `GetMetrics()`/`GetDesignGlyphMetrics()`.
3. **No shaping/fallback.** Simple cmap + design advances matches the Linux
   stb_truetype approach; ligatures, complex scripts, and automatic fallback
   are out of scope for monospace terminal cells.
4. **Color glyphs/emoji.** Coverage-only path tints monochrome glyphs;
   color emoji are not rendered in color (same limitation as macOS first
   backend).
5. **HiDPI.** SDL logical coordinates are kept; rasterization happens at the
   logical font size like the other backends.
6. **Threading.** All DirectWrite calls stay on the main thread, matching the
   renderer/font usage; never called from the PTY reader thread.

## 7. Acceptance criteria

- On Windows 11 x64, `PTX_TEXT_BACKEND=auto` resolves to `dwrite`, the build
  succeeds without `SDL3_ttf` found/linked, and all Windows tests pass.
- `ms-windows/src/text_dwrite.c` is the only file that names DirectWrite;
  high-level sources and `src/shim.c` stay backend-neutral.
- Rendering is composited through SDL3 (`SDL_Texture` + `SDL_RenderTexture`).
- `-DPTX_TEXT_BACKEND=sdl3_ttf` remains selectable as a fallback.
- Linux/macOS builds and tests are unaffected.

## 8. Verification on Windows

- Portable MSVC 14.44 + Windows SDK 10.0.26100 (Ninja, Release):
  `cmake` configures with `-- ptx text backend: dwrite`, builds cleanly, and
  `ctest --test-dir ms-windows/build-portable-release --output-on-failure`
  passes **10/10** (widgets, scrollbar, boxdraw, text, title, buffer, config,
  conpty, blink, utf8).
- `dumpbin /dependents build-portable-release/bin/ptx.exe` lists `DWrite.dll`
  and no `SDL3_ttf.dll`; the default configure does not call
  `find_package(SDL3_ttf)`.
- Fallback `-DPTX_TEXT_BACKEND=sdl3_ttf` (with the still-installed
  `sdl3-ttf` vcpkg package) configures with `-- ptx text backend: sdl3_ttf`,
  builds cleanly, and passes **10/10** tests as well.
- The DirectWrite backend was exercised by `test_text` (font loading and
  missing-file error, measurement, UTF-8, CPU-scene white/red/translucent
  text and translation) and `test_blink` (terminal cell rendering).
- DirectWrite glyph run probe (`scripts/diagnostics/dwrite/probe.c`) confirmed
  `IDWriteFactory2::CreateGlyphRunAnalysis` with
  `DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE` and
  `DWRITE_TEXTURE_ALIASED_1x1` yields 8-bit grayscale antialiased coverage and
  baseline-relative bounds (e.g. Consolas `M` at 16 px: advance 8.796875 px,
  bounds `left=0 top=-10 right=9 bottom=0`).
