---
title: "Windows native DirectWrite text backend; SDL3_ttf optional"
date: 2026-12-26T00:00:00
category: portability
related: [windows, directwrite]
sources: [N]
original_query: "make SDL3_ttf optional; use native DirectWrite font rendering on Windows while compositing through SDL3"
---

# Windows native DirectWrite text backend

## Decision

Make `SDL3_ttf` optional and use native Windows **DirectWrite** for font
loading, shaping/measurement, and glyph rasterization on Windows 11 x64.
`PTX_TEXT_BACKEND=auto` now resolves to:

- macOS: `coretext` (CoreText/CoreGraphics/CoreFoundation)
- Windows: `dwrite` (DirectWrite)
- Linux/POSIX: `stb_truetype` (vendored stb_truetype header)

`SDL3_ttf` remains an explicit fallback via
`-DPTX_TEXT_BACKEND=sdl3_ttf` on every platform. On Windows it is no longer in
the default vcpkg manifest dependencies; it is an opt-in `sdl3-ttf` vcpkg
feature.

`SDL3` still owns windows, renderers, scenes, input, clipboard, composition,
presentation, and final text compositing. DirectWrite only rasterizes a glyph
run into an 8-bit grayscale alpha coverage bitmap; the backend expands it to a
straight-alpha white RGBA `SDL_Texture` that the SDL3 renderer tints, blends,
and presents.

## Implementation

- `ms-windows/src/text_dwrite.c` — new native backend. Loads a font from a
  UTF-8 path via `ptx_win32_utf8_to_utf16` +
  `IDWriteFactory::CreateFontFileReference` / `IDWriteFontFile::Analyze` /
  `IDWriteFactory::CreateFontFace` (face index 0,
  `DWRITE_FONT_SIMULATIONS_NONE`). Metrics come from
  `IDWriteFontFace::GetMetrics`; layouts map UTF-8 code points with
  `GetGlyphIndices` and sum `GetDesignGlyphMetrics` advances (scaled by
  `size / designUnitsPerEm`), with a bounded per-font shaped-run cache.
- Rasterization builds a `DWRITE_GLYPH_RUN` and calls
  `IDWriteFactory2::CreateGlyphRunAnalysis` with identity transform,
  `DWRITE_RENDERING_MODE_NATURAL`, `DWRITE_MEASURING_MODE_NATURAL`,
  `DWRITE_GRID_FIT_MODE_DEFAULT`, `DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE`, then
  `IDWriteGlyphRunAnalysis::GetAlphaTextureBounds` /
  `CreateAlphaTexture(DWRITE_TEXTURE_ALIASED_1x1, ...)`. Coverage is copied
  into a layout-sized buffer at `(bounds.left, baseline + bounds.top)` and
  uploaded as an SDL texture, cached per renderer/font/text (max 2048) like
  the CoreText and stb_truetype backends.
- `<dwrite.h>` is C++-only, so the backend declares the minimal
  ABI-compatible C COM interfaces/vtables and DirectWrite structs/enums
  locally (`<dcommon.h>` supplies `DWRITE_MEASURING_MODE`). It links
  `dwrite.lib`; `ole32` (already linked) supplies `CoInitializeEx` /
  `CoUninitialize`. No Direct2D, Direct3D, GDI, WinRT, or C++ is used.
- Grayscale antialiasing is used deliberately instead of ClearType: the
  coverage texture is tinted over arbitrary terminal backgrounds, so RGB
  subpixel fringes would break tinting (same rationale as macOS CoreText).
- `CMakeLists.txt` — `PTX_TEXT_BACKEND` accepts `dwrite`; `auto` selects it
  on Windows and does not search for `SDL3_ttf`; adds
  `PTX_TEXT_BACKEND_DWRITE=1`; Windows `dwrite` builds compile
  `ms-windows/src/text_dwrite.c` and link `dwrite`.
- `ms-windows/vcpkg.json` — `sdl3` only by default; `sdl3-ttf` moved to an
  optional `sdl3-ttf` feature.
- `src/text_sdlttf.c`, `src/text_backend.h`, `src/shim.c`, `AGENTS.md`,
  `ms-windows/{README,architecture,build-system,porting-plan}.md`, and
  `docs/rendering/render-pipeline.md` updated for the selectable backend.
- Plan: `docs/plans/windows-directwrite-text-rendering.md` documents the
  exact native API set and rendering flow.

## Verification on Windows

- Portable MSVC 14.44 + Windows SDK 10.0.26100 (Ninja, Release):
  configure reports `-- ptx text backend: dwrite`; build is clean;
  `ctest --test-dir ms-windows/build-portable-release --output-on-failure`
  passes **10/10** (widgets, scrollbar, boxdraw, text, title, buffer, config,
  conpty, blink, utf8).
- `dumpbin /dependents .../ptx.exe` lists `DWrite.dll` and no `SDL3_ttf.dll`.
- Fallback `-DPTX_TEXT_BACKEND=sdl3_ttf` configures as
  `-- ptx text backend: sdl3_ttf`, builds cleanly, and passes **10/10** tests.
- `scripts/diagnostics/dwrite/probe.c` confirmed `CreateGlyphRunAnalysis`
  with grayscale AA + `DWRITE_TEXTURE_ALIASED_1x1` yields 8-bit grayscale
  coverage and baseline-relative bounds (Consolas `M` at 16 px: advance
  8.796875 px, bounds `left=0 top=-10 right=9 bottom=0`).

## Notes

- `IDWriteFactory2` requires Windows 8.1+; ptx targets Windows 11 x64.
- Complex shaping, ligatures, font fallback, and color emoji are not
  implemented; glyphs map through `GetGlyphIndices` (missing glyphs become
  glyph 0), matching the Linux stb_truetype scope. Box-drawing/braille still
  bypass the font via `src/boxdraw.c`.
