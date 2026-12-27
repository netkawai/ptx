---
title: "Linux text backend uses vendored stb_truetype; SDL3_ttf dependency removed"
date: 2026-12-26T00:00:00
category: portability
related: [linux]
sources: [N]
original_query: "for Linux, remove SDL3_ttf dependency, use a public-domain single-header TrueType glyph renderer instead"
---

# Linux text backend: stb_truetype

## Decision

Remove `SDL3_ttf` from the default Linux build and replace it with
`stb_truetype`, the public-domain single-header TrueType parser and glyph
rasterizer. The header is vendored unmodified at
`third_party/stb/stb_truetype.h` (v1.28, public domain / MIT dual-licensed;
see `third_party/stb/README.md`).

`PTX_TEXT_BACKEND=auto` now resolves to:

- macOS: `coretext` (native CoreText/CoreGraphics/CoreFoundation)
- Linux/POSIX: `stb_truetype`
- Windows: `sdl3_ttf` (unchanged)

## Implementation

- `src/text_stbtt.c` — new text backend. Loads a TrueType/TTC face from disk
  (preferring the Regular face in collections), measures UTF-8 runs with
  `stbtt_GetCodepointHMetrics()`/kerning, rasterizes glyphs into an alpha
  coverage bitmap with subpixel x positioning, expands it to a straight-alpha
  white RGBA `SDL_Texture`, and caches textures per renderer/font/text like
  the CoreText backend.
- `CMakeLists.txt` — `PTX_TEXT_BACKEND` accepts `stb_truetype`; `auto` picks
  it on Linux and no longer searches for or links `SDL3_ttf` there. The
  vendored header is exposed through an interface target
  (`ptx_stb_truetype_headers`) and the Linux binary links `m` for rasterizer
  math. Windows keeps its vcpkg `SDL3_ttf` dependency; `sdl3_ttf` remains an
  explicit fallback option.
- `src/text_sdlttf.c` is unchanged and still used on Windows or when
  `-DPTX_TEXT_BACKEND=sdl3_ttf` is requested.

## Verification

- `./build-ptx.sh`: configures with `ptx text backend: stb_truetype` and
  builds without `SDL3_ttf` installed.
- `ctest --test-dir build --output-on-failure`: 11/11 pass.
- `ldd build/ptx` has no `SDL3_ttf` entry.
