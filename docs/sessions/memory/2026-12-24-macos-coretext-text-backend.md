---
title: "macOS native CoreText/CoreGraphics text backend; SDL3_ttf optional"
date: 2026-12-24T00:00:00
category: portability
related: [apple-mac]
sources: [N]
original_query: "make SDL3_ttf optional; use native CoreText/CoreGraphics text rendering on macOS 11.0+"
---

# macOS native CoreText/CoreGraphics text backend

## Decision

Make `SDL3_ttf` optional and use native macOS **CoreText + CoreGraphics +
CoreFoundation** for font loading, shaping/measurement, and glyph
rasterization on macOS 11.0+. Linux and Windows keep SDL3_ttf as the required
text backend. The project stays pure C (`LANGUAGES C`); no AppKit/Cocoa,
Foundation, Objective-C, ARC, or `.m` files are used.

`SDL3` still owns windows, renderers, scenes, input, clipboard, composition,
and presentation. The CoreText backend only produces an alpha-only coverage
bitmap, expands it to a straight-alpha white RGBA `SDL_Texture`, and lets the
SDL3 renderer tint/blend/present it.

## Layout

- `src/text_backend.h` — internal scene/application hooks for the selected
  text backend.
- `src/text_sdlttf.c` — SDL3_ttf implementation (Linux/Windows; optional
  macOS fallback via `-DPTX_TEXT_BACKEND=sdl3_ttf`).
- `macos/src/text_coretext.c` — native macOS implementation; minimum APIs:
  `CFURLCreateFromFileSystemRepresentation`, `CFArrayGetCount`,
  `CFArrayGetValueAtIndex`, `CFStringCreateWithBytes`, `CFDictionaryCreate`,
  `CFAttributedStringCreate`, `CFStringCompare`, `CFRelease`,
  `CTFontManagerCreateFontDescriptorsFromURL`,
  `CTFontDescriptorCopyAttribute`, `CTFontCreateWithFontDescriptor`,
  `CTLineCreateWithAttributedString`, `CTLineGetTypographicBounds`,
  `CTLineDraw`, `CGBitmapContextCreate`, `CGContextSetTextMatrix`,
  `CGContextSetShouldAntialias`, `CGContextSetShouldSubpixelPositionFonts`,
  `CGContextSetTextPosition`, `CGContextRelease`.
- macOS terminal font: `/System/Library/Fonts/SFNSMono.ttf` (SF Mono), with
  the backend selecting the `Regular` face from the file's six faces; Menlo,
  Monaco, and Courier New remain fallbacks. Tests share the same candidate
  list.
- `src/shim.c` — no SDL3_ttf/CoreText includes; delegates text drawing to the
  text backend and attaches/detaches the application and CPU-scene renderers.
- `CMakeLists.txt` — `PTX_TEXT_BACKEND=auto|coretext|sdl3_ttf`; `auto` selects
  `coretext` on Apple and `sdl3_ttf` elsewhere; defaults
  `CMAKE_OSX_DEPLOYMENT_TARGET` to 11.0; CoreText build links only CoreText,
  CoreGraphics, and CoreFoundation and does not search for SDL3_ttf.
- `tests/test_text.c` — backend-neutral font/layout/CPU-render test (error
  handling, measurement, UTF-8, color/alpha tinting, translation).
- All existing test targets now use `${PTX_TEXT_SOURCES}` /
  `${PTX_TEXT_LIBS}` so macOS tests build without SDL3_ttf.

## Rendering choices

- Grayscale antialiasing on (`CGContextSetShouldAntialias(true)`).
- Subpixel glyph positioning on
  (`CGContextSetShouldSubpixelPositionFonts(true)`) to match native spacing.
- Font smoothing (LCD/RGB subpixel AA) deliberately off: the alpha-only bitmap
  cannot represent it, modern macOS native text is grayscale-antialiased, and
  RGB fringes would break SDL tinting over arbitrary terminal backgrounds.
- Rasterized textures are cached per renderer/font/text (bounded to 2048
  entries) and invalidated on font free, renderer detach, or text shutdown.
- Layouts are reference-counted internally so GPU scenes can retain them until
  the frame is drawn.

## Verification on macOS

- `./build-ptx.sh`: configures with `ptx text backend: coretext`, builds
  cleanly (only linker warnings about the locally installed SDL3 being built
  for a newer macOS version).
- `ctest --test-dir build --output-on-failure`: **9/9 pass** (widgets,
  scrollbar, boxdraw, text, config, serial, cursor, blink, utf8).
- `otool -L build/ptx`: no `SDL3_ttf`, no AppKit/Cocoa/Foundation; only SDL3,
  CoreText, CoreGraphics, CoreFoundation, vterm, libutil, libSystem.
- `vtool -show-build build/ptx`: `minos 11.0`.
- `-DPTX_TEXT_BACKEND=sdl3_ttf` fallback on macOS: builds and **9/9 tests
  pass**.
- Rendered `"F"` through a CPU scene and inspected the bitmap: upright,
  antialiased, unclipped.
- `SDL_VIDEODRIVER=dummy scripts/diagnostics/smoke-run.sh 2`: ok.

## Notes

- `CTFontManagerCreateFontDescriptorsFromURL()` on macOS takes only the URL
  argument (no error out-parameter).
- Linux/Windows CMake/vcpkg behavior is unchanged and still requires
  SDL3_ttf.
- The plan lives at `docs/plans/macos-native-text-rendering.md`.
