# Plan: make SDL3_ttf optional with native CoreText text rendering on macOS

Status: **implemented** (macOS native backend in `macos/src/text_coretext.c`)
Date: 2026-12-24
Target: macOS 11.0+ (CoreText/CoreGraphics backend), Linux continues using stb_truetype
Note: Windows later moved to native DirectWrite as well; see
`docs/plans/windows-directwrite-text-rendering.md`.

## 1. Goal and scope

Today `SDL3_ttf` is a hard dependency on every platform:

- `CMakeLists.txt` requires `SDL3_ttf` on Windows and POSIX, and links it into
  `ptx` and every test target that compiles `src/shim.c`.
- `src/shim.c` includes `<SDL3_ttf/SDL_ttf.h>` and owns all font loading,
  shaping/measurement, and text drawing through `TTF_*`.

The goal is to make the text backend selectable and use **native macOS
CoreText/CoreGraphics APIs** (with CoreFoundation for CF types) for font/text
rendering on macOS 11.0+, so a macOS build does **not** require or link
`SDL3_ttf`. Linux and Windows keep the existing SDL3_ttf backend unchanged
for now. No AppKit/Cocoa or Objective-C code is needed.

Non-goals for this change:

- Replacing SDL3 for windows, input, clipboard, or 2D drawing.
- Removing SDL3_ttf from Linux/Windows (`ms-windows/vcpkg.json` and the
  Windows/Linux CMake dependency logic stay as they are).
- Implementing native font backends for Linux (Pango/FreeType) or Windows
  (DirectWrite).
- Reworking box-drawing/braille rendering (`src/boxdraw.c` stays as is).
- Changing the public `ptx_text.h` API or the high-level rendering model.

## 2. Current coupling (what must be separated)

| Area | Current state |
| --- | --- |
| Public API | `src/ptx_text.h`: `ptx_text_init/shutdown`, `ptx_font_new/free`, `ptx_text_get_layout`, `ptx_layout_set_text/get_pixel_size/free` |
| Text implementation | All of it lives in `src/shim.c`, using `TTF_Font`, `TTF_TextEngine`, `TTF_Text`, `TTF_GetStringSize`, `TTF_DrawRendererText` |
| Font creation precondition | `ptx_font_new()` and `ptx_text_get_layout()` currently fail unless a global `TTF_TextEngine` was installed by `ptx_application_add_window()` |
| Scene rendering | `PtxCmd` stores a `TTF_Font *`; GPU frames draw text in `draw_scene()`; CPU scenes own a `TTF_TextEngine` and paint text immediately in `scene_append_text()` |
| Application | `PtxApplication` owns a `TTF_TextEngine`; `ptx_application_add_window()` fails if it cannot create one |
| Tests | All test targets that include `shim.c` link `${PTX_SDL3_TTF}` |
| Font discovery | `src/platform_posix.c` on macOS returns `Courier New.ttf`, `Menlo.ttc`, `Monaco.ttf`; tests use the same candidate chain |
| Docs | `AGENTS.md` says SDL3_ttf is a dependency and only `shim.c` includes `SDL_*`/`TTF_*` |

The key observation is that text rendering is already isolated behind
`ptx_text.h` and the scene's text append call. The backend can be extracted
without changing `render.c`, `menu.c`, or `main.c`.

## 3. Proposed architecture

### 3.1 Internal text-backend interface

Add an internal header, `src/text_backend.h`, and move text implementation out
of `src/shim.c` into one of two backend files selected at build time:

- `src/text_sdlttf.c` — the current SDL3_ttf implementation, moved nearly
  verbatim from `shim.c`. Used on Linux and Windows, and available on macOS as
  an explicit fallback for comparison/testing.
- `macos/src/text_coretext.c` — the new pure-C CoreText/CoreGraphics backend,
  used by default on macOS.

`src/shim.c` remains responsible for SDL3 windows, renderers, scenes, and
non-text primitives. It calls the internal text backend for:

- text machinery init/shutdown;
- font creation/free;
- layout creation/text update/measurement/free;
- attaching/detaching a renderer target (for the SDL3_ttf backend this creates
  and destroys the `TTF_TextEngine`; the CoreText backend can treat it as a
  cache invalidation hook);
- drawing a layout to an `SDL_Renderer` (used for both GPU frames and CPU
  scenes).

Suggested internal shape (names are illustrative; final names can follow
`ptx_*` conventions):

```c
/* src/text_backend.h — backend-internal, not included by app code */
bool ptx_text_backend_init(PtxError **error);
void ptx_text_backend_shutdown(void);

void *ptx_text_backend_font_new(const char *path, float size,
                                PtxError **error);
void  ptx_text_backend_font_free(void *font);

PtxLayout *ptx_text_backend_layout_new(const char *text, int length,
                                       void *font);
void  ptx_text_backend_layout_set_text(PtxLayout *layout, const char *text,
                                       int length);
void  ptx_text_backend_layout_get_size(PtxLayout *layout, int *width,
                                       int *height);
void  ptx_text_backend_layout_free(PtxLayout *layout);

bool ptx_text_backend_attach_renderer(SDL_Renderer *renderer,
                                      PtxError **error);
void ptx_text_backend_detach_renderer(SDL_Renderer *renderer);
bool ptx_text_backend_draw(PtxLayout *layout, const PtxColor *color,
                           float x, float y, SDL_Renderer *renderer);
```

Notes:

- The public `ptx_text_*` functions in `ptx_text.h` remain the only API used
  by `main.c`, `render.c`, `menu.c`, and tests. They can either be thin
  wrappers in `shim.c` or be implemented directly by each backend file; in
  either case their signatures and semantics do not change.
- `PtxScene` and `PtxApplication` no longer contain `TTF_TextEngine *`
  fields. Text commands store an opaque font handle (or a layout reference)
  and draw through the backend. `ptx_scene_cpu_new()` no longer requires a
  `TTF_TextEngine`.
- For the SDL3_ttf backend, preserve the existing requirement that
  `ptx_font_new()` has an application renderer/engine available, unless a
  small per-backend attach step makes it safe to defer. For the CoreText
  backend, fonts and layouts are independent of the SDL renderer and only need
  CoreText/CoreGraphics/CoreFoundation.
- `ptx_text_shutdown()` must release all backend caches, and detaching a
  renderer must release any textures associated with that renderer.

### 3.2 Native CoreText/CoreGraphics backend (`macos/src/text_coretext.c`)

Implement this backend in plain C11 using **CoreText + CoreGraphics +
CoreFoundation only**. No AppKit/Cocoa, Foundation, Objective-C runtime, or
`.m` files are needed. CoreText is the native macOS text layout/rasterization
engine; CoreGraphics provides the offscreen bitmap context; CoreFoundation
provides `CFURL`, `CFString`, `CFAttributedString`, and CF memory management.
No third-party libraries.

#### Font loading and metrics

- `ptx_font_new(path, size)`:
  - Create a `CFURLRef` from the UTF-8 path with
    `CFURLCreateFromFileSystemRepresentation()`.
  - Use `CTFontManagerCreateFontDescriptorsFromURL()` to support both
    `.ttf` (`Courier New.ttf`, `Monaco.ttf`) and `.ttc` (`Menlo.ttc`)
    candidates. (On macOS this CoreText function takes only the URL.) Select the first suitable descriptor (prefer a monospace face
    for collections if needed).
  - Create a `CTFontRef` at the requested size with
    `CTFontCreateWithFontDescriptor()`; store it in the opaque font object.
  - Return `NULL` with `PTX_ERROR_DOMAIN_FONT` and a useful message on
    failure (missing file, unreadable font, no descriptor).
- Font metrics for terminal cells:
  - `ptx_text_get_layout("M", 1, font)` continues to supply `glyph_w` and
    `glyph_h`.
  - Measure with CoreText typographic bounds/advances and convert to whole
    pixels consistently (document rounding; avoid zero width/height). The
    exact height choice (ascent + descent, with or without leading) should be
    tuned against the current SDL3_ttf macOS baseline so text does not clip
    and cells remain aligned.
  - Keep `ptx_layout_get_pixel_size()` returning the layout's logical size
    used by menu sizing and the terminal grid.

#### Layout and UTF-8 handling

- `ptx_text_get_layout(text, length, font)`:
  - Copy the UTF-8 bytes/length as today.
  - Convert UTF-8 to a `CFStringRef` with `CFStringCreateWithBytes()` using
    the exact byte length (`length < 0` means `strlen`) and
    `kCFStringEncodingUTF8`.
  - Build the attributes dictionary with `CFDictionaryCreate()` using
    `kCTFontAttributeName` -> `CTFontRef`, then create a
    `CFAttributedStringRef` with `CFAttributedStringCreate()`, create a
    `CTLineRef` with `CTLineCreateWithAttributedString()`, and measure
    width/height with `CTLineGetTypographicBounds()` (which returns width,
    ascent, descent, and leading).
  - Store the `CTLineRef` and metrics in `PtxLayout`.
- `ptx_layout_set_text()` rebuilds the `CTLineRef` and metrics after
  replacing the text copy.
- `ptx_layout_free()` releases the `CTLineRef` and text buffer.
- CoreText handles Unicode shaping and fallback glyphs (useful for CJK,
  emoji, etc.); box-drawing/braille still bypass the font via `boxdraw.c`.
  Record any known limitation for color glyphs/emoji (see Risks).

#### Rasterization and SDL drawing

- Render a layout into a CoreGraphics bitmap:
  - Create an alpha-only bitmap with `CGBitmapContextCreate(pixels, w, h, 8,
    w, NULL, kCGImageAlphaOnly)` using a caller-owned `w * h` byte buffer.
    No color space or fill-color APIs are needed: the default opaque fill
    draws coverage into the alpha-only context.
  - Set `CGContextSetTextMatrix(ctx, CGAffineTransformIdentity)`, enable
    grayscale antialiasing with `CGContextSetShouldAntialias(ctx, true)`, keep
    native-like spacing with
    `CGContextSetShouldSubpixelPositionFonts(ctx, true)`, set the baseline with
    `CGContextSetTextPosition(ctx, 0, descent)`, and draw with
    `CTLineDraw(line, ctx)`. Read coverage from the buffer directly.
  - Expand coverage to straight-alpha RGBA pixels (white RGB, coverage in
    alpha) for SDL. This lets SDL tint with `SDL_SetTextureColorMod` (text
    color) and `SDL_SetTextureAlphaMod` (color alpha) using
    `SDL_BLENDMODE_BLEND`, avoiding premultiplied-alpha tinting mistakes when
    alpha < 1. Keep the logical origin at `(x, y)` passed to
    `ptx_snapshot_append_colored_text()`; add padding only if needed to avoid
    clipping descenders/overhang.
- Create/cache an `SDL_Texture` from the bitmap, draw it with
  `SDL_RenderTexture()` at the scene coordinates, and set blend mode/color mod
  per draw. The same path works for the GPU application renderer and for a
  CPU scene's software renderer (`ptx_scene_get_pixels()` already flushes the
  software renderer before exposing pixels).
- HiDPI/Retina:
  - Determine the renderer/window pixel scale (for example from SDL's window
    pixel density or render output size vs window size).
  - Rasterize glyphs at `ceil(logical_size * scale)` pixels and draw the
    texture into the logical destination rectangle. Invalidate cached
    textures if the scale changes (moving between displays).
  - Verify both Retina and non-Retina behavior; keep scene/grid coordinates
    in logical pixels as the rest of the toolkit does.

#### Caching and performance

`render.c` creates a layout per cell on every frame, and `menu.c` creates
layouts for labels. Avoid paying full CoreText shaping and texture creation
for every cell on every frame:

- Keep a bounded cache (for example per-font/per-renderer LRU) of rasterized
  text or glyph coverage textures keyed by font, UTF-8 text, and pixel scale.
- Optionally cache shaped `CTLine`/metrics by `(font, text)` so repeated
  `ptx_text_get_layout()` calls for the same cell are cheap; if cached layout
  objects are returned, use internal reference counting so callers can still
  `ptx_layout_free()` normally.
- Cache entries must be invalidated when:
  - a font is freed (`ptx_font_free`);
  - a renderer is detached/destroyed (`ptx_application_unref`,
    `ptx_scene_free`);
  - the pixel scale changes;
  - `ptx_text_shutdown()` runs.
- Bound memory usage (entry count/bytes) and make sure no cache holds a
  dangling font or renderer pointer. Thread-safety: keep all text/font calls
  on the main thread, matching the current renderer and font-loading usage.
- All CoreText/CoreGraphics/CoreFoundation objects are released with
  `CFRelease()`/`CGContextRelease()`; there is no Objective-C memory
  management or autorelease pool.

#### Minimum required macOS API set

Use only these native APIs (no optional/extra APIs):

| Framework | API | Purpose |
| --- | --- | --- |
| CoreFoundation | `CFURLCreateFromFileSystemRepresentation()` | UTF-8 path -> `CFURLRef` |
| CoreFoundation | `CFArrayGetCount()` / `CFArrayGetValueAtIndex()` | Pick descriptor from font file |
| CoreFoundation | `CFStringCreateWithBytes()` | UTF-8 text -> `CFStringRef` |
| CoreFoundation | `CFDictionaryCreate()` | Attributes dictionary (`kCTFontAttributeName`) |
| CoreFoundation | `CFAttributedStringCreate()` | Attributed string with font |
| CoreFoundation | `CFStringCompare()` | Match the `Regular` face in multi-face files |
| CoreFoundation | `CFRelease()` | Release all CF/CoreText/CoreGraphics objects |
| CoreText | `CTFontManagerCreateFontDescriptorsFromURL()` | Load `.ttf`/`.ttc` descriptors from path |
| CoreText | `CTFontDescriptorCopyAttribute()` | Read `kCTFontStyleNameAttribute` to select Regular |
| CoreText | `CTFontCreateWithFontDescriptor()` | Create `CTFontRef` at size |
| CoreText | `CTLineCreateWithAttributedString()` | Shape/layout a line |
| CoreText | `CTLineGetTypographicBounds()` | Width/ascent/descent/leading |
| CoreText | `CTLineDraw()` | Rasterize line into bitmap context |
| CoreGraphics | `CGBitmapContextCreate()` | Alpha-only coverage bitmap (`kCGImageAlphaOnly`) |
| CoreGraphics | `CGContextSetTextMatrix()` | Set `CGAffineTransformIdentity` before drawing |
| CoreGraphics | `CGContextSetShouldAntialias()` | Enable grayscale antialiasing (`true`) |
| CoreGraphics | `CGContextSetShouldSubpixelPositionFonts()` | Preserve native glyph positioning (`true`) |
| CoreGraphics | `CGContextSetTextPosition()` | Place baseline (`0`, `descent`) |
| CoreGraphics | `CGContextRelease()` | Release bitmap context |

Constants used with those calls: `kCFStringEncodingUTF8`,
`kCFTypeDictionaryKeyCallBacks`, `kCFTypeDictionaryValueCallBacks`,
`kCTFontAttributeName`, `kCGImageAlphaOnly`, `CGAffineTransformIdentity`.

Explicitly not needed: AppKit/Cocoa, Foundation, Objective-C/ARC, `NS*`
classes, `CGColorSpace*`, `CGContextSet*Color`,
`CGContextSetShouldSmoothFonts`/`CGContextSetAllowsFontSmoothing` (alpha-only
bitmap cannot represent LCD/subpixel smoothing, and modern macOS native text
uses grayscale AA), `CGContextTranslateCTM`/`ScaleCTM`, `CGImage*`,
`CTFontGetAscent/Descent/Leading`, `CTFontGetAdvancesForGlyphs`,
`CTLineGetBoundsWithOptions`, `CFRetain`, `CFError*` (CoreText's
`CTFontManagerCreateFontDescriptorsFromURL()` takes only the URL on macOS; the
backend reports generic `PtxError` messages).

### 3.3 Keep SDL3_ttf as the Linux/Windows backend

Move the existing `shim.c` text code into `src/text_sdlttf.c` with minimal
behavioral changes:

- Keep `TTF_Init`/`TTF_Quit`, `TTF_OpenFont`/`TTF_CloseFont`,
  `TTF_GetStringSize`, `TTF_CreateText`/`TTF_DrawRendererText`, and
  `TTF_CreateRendererTextEngine` behavior.
- Preserve the existing `ptx_font_new()` requirement and error messages as
  closely as possible.
- The CPU-scene `TTF_TextEngine` and application `TTF_TextEngine` move inside
  this backend, created/destroyed through the attach/detach hooks.
- Linux and Windows CMake behavior remains unchanged: SDL3_ttf is still found
  and linked as required.

## 4. Build system changes (`CMakeLists.txt`)

1. **Backend selection**
   - Add a cache variable such as:
     ```cmake
     set(PTX_TEXT_BACKEND "auto" CACHE STRING
         "Text backend: auto, coretext, or sdl3_ttf")
     ```
   - Resolve `auto`:
     - Apple/macOS → `coretext`
     - Linux/Windows → `sdl3_ttf`
   - Reject `coretext` on non-Apple platforms.
   - Keep `sdl3_ttf` selectable on macOS (`-DPTX_TEXT_BACKEND=sdl3_ttf`) as
     a fallback/A-B comparison; Linux/Windows only use `sdl3_ttf` for now.

2. **macOS deployment target**
   - Default `CMAKE_OSX_DEPLOYMENT_TARGET` to `11.0` on Apple before the first
     language enablement/compiler check, preserving any user-provided value.
   - Keep `project(... LANGUAGES C)` unchanged; no Objective-C language,
     ARC, or `.m` files are needed.
   - Verify the built binary's minimum OS with `vtool -show-build build/ptx`
     (expect `minos 11.0`).

3. **CoreText backend dependencies**
   - When `PTX_TEXT_BACKEND STREQUAL "coretext"`:
     - Do **not** call `find_package(SDL3_ttf)` or `pkg_check_modules(... sdl3-ttf)`.
     - Add `macos/src/text_coretext.c` to text sources.
     - Link only the frameworks needed: `CoreText`, `CoreGraphics`,
       `CoreFoundation` (CMake `find_library(... REQUIRED)` or `-framework`).
       Do not link `Cocoa`/`AppKit` or `Foundation`.
     - Add a compile definition such as `PTX_TEXT_BACKEND_CORETEXT=1`.

4. **SDL3_ttf backend dependencies**
   - Keep the existing Windows `find_package(SDL3_ttf CONFIG REQUIRED)` and
     POSIX `find_package`/`pkg_check_modules` fallback.
   - Add `src/text_sdlttf.c` and define `PTX_TEXT_BACKEND_SDL3_TTF=1`.

5. **Shared target wiring**
   - Introduce variables:
     - `PTX_TEXT_SOURCES` (`macos/src/text_coretext.c` or `src/text_sdlttf.c`)
     - `PTX_TEXT_LIBS` (CoreText/CoreGraphics/CoreFoundation frameworks or
       `${PTX_SDL3_TTF}`)
   - Add `${PTX_TEXT_SOURCES}` to `ptx` and to every test target that compiles
     `src/shim.c` (`test_widgets`, `test_scrollbar`, `test_boxdraw`,
     `test_config`, `test_conpty`, `test_serial`, `test_uart_echo`,
     `test_cursor`, `test_blink`, plus the new text test).
   - Replace every `${PTX_SDL3_TTF}` link in those targets with
     `${PTX_TEXT_LIBS}`.
   - Keep `test_utf8` unchanged (it only links `vterm`).
   - Ensure `ms-windows/vcpkg.json` and Windows/Linux dependency docs remain
     unchanged.

6. **Header/includes cleanup**
   - Remove `#include <SDL3_ttf/SDL_ttf.h>` from `src/shim.c`.
   - `src/text_sdlttf.c` includes SDL3/SDL3_ttf; `macos/src/text_coretext.c`
     includes CoreText/CoreGraphics/CoreFoundation and SDL3 renderer APIs as
     needed.
   - Update the include guard/rule in `AGENTS.md`: SDL3_ttf is now only named
     in `src/text_sdlttf.c` (and diagnostic scripts), while
     CoreText/CoreGraphics is named in `macos/src/text_coretext.c`.

## 5. Application/scene lifecycle adjustments

- `ptx_application_new()` still calls `ptx_text_init()`; on CoreText this
  initializes the backend state and does not need an SDL renderer.
- `ptx_application_add_window()`:
  - Create the window/renderer as today.
  - Attach the renderer to the text backend; for SDL3_ttf this creates the
    `TTF_TextEngine` and reports font-domain errors as before. For CoreText it
    records the renderer/cache association and should not fail merely because
    a text engine is unavailable.
- `ptx_scene_cpu_new()`:
  - Create the surface and software renderer as today.
  - Do not require/create a `TTF_TextEngine` in `shim.c`; let the text backend
    attach to the scene's renderer when text is drawn.
- `ptx_scene_free()` / `ptx_application_unref()`:
  - Detach the renderer from the text backend before destroying it so cached
    textures are released.
- `ptx_snapshot_append_colored_text()`:
  - Keep the existing translation/clip behavior and output width/height
    semantics; route text drawing through the backend instead of
    `scene_append_text()`/`draw_text_cmd()`.
- `ptx_renderer_new_cpu_target()`:
  - Continue to replay the current GPU frame's commands into a CPU scene; text
    commands are drawn through the backend into the CPU scene's renderer.

## 6. Test updates

### 6.1 New `tests/test_text.c` (added to CTest for all platforms)

A backend-neutral text test that runs headless with SDL's dummy video driver
and exercises the public `ptx_text.h` API plus CPU-scene pixel output:

1. **Setup/lifecycle**
   - Set `SDL_HINT_VIDEO_DRIVER` to `dummy`.
   - Create `PtxApplication` and a hidden window (so both backends satisfy
     their renderer/engine requirements).
   - Call `ptx_text_init()` again if needed and verify idempotence.
2. **Font loading**
   - Walk `ptx_platform_font_candidate()` and load the first available font
     with `ptx_font_new(path, FONT_SIZE, &error)`.
   - Assert a font loads; print the chosen path for diagnostics.
   - Try a non-existent path and assert `NULL` plus a non-empty
     `PTX_ERROR_DOMAIN_FONT` error; free the error.
3. **Layout/measurement**
   - `ptx_text_get_layout("M", 1, font)`: assert width > 0 and height > 0.
   - Compare `"MM"` vs `"M"` width (monospace layout should be wider; avoid
     brittle exact-pixel assertions across fonts/backends).
   - `ptx_layout_set_text()` to a longer string and assert width grows.
   - Check `ptx_layout_get_pixel_size()` with `NULL` width/height pointers.
   - Exercise a multi-byte UTF-8 string (e.g. `"é"` or an arrow) and assert
     non-null layout with positive dimensions.
4. **CPU rendering**
   - Create a small `PtxScene` with `ptx_scene_cpu_new()`; fill black; draw
     a white `"M"` layout at `(0, 0)` via
     `ptx_snapshot_append_colored_text()`.
   - Assert no `ptx_scene_get_error()`.
   - Inspect `ptx_scene_get_pixels()`: count bright pixels > 0 (text actually
     painted), and verify background pixels remain dark.
   - Draw colored text (e.g. red) and assert lit pixels have the expected
     dominant channel.
   - Draw with a translucent color over black and verify alpha compositing
     does not produce fully opaque pixels.
   - Optionally draw text at an offset and assert ink appears in the expected
     region, confirming scene translation/placement is honored.
5. **Teardown**
   - Free layouts/scenes/fonts, unref the application, and verify clean exit
     (no leaked textures/fonts, no crash).

### 6.2 Existing tests

- Update CMake source/link lists as described in §4; on macOS, tests must
  build and pass without `SDL3_ttf` installed.
- `tests/test_blink.c` already uses `ptx_platform_font_candidate()` and
  exercises `render_terminal_cells()`; verify it still passes with the
  CoreText backend and that its rendered frame contains text (optionally
  inspect a CPU target/screenshot in the test or rely on `test_text` for pixel
  checks).
- `tests/test_boxdraw.c`, `test_scrollbar.c`, `test_widgets.c`: verify CPU
  scenes still work without text init/engine; box-drawing joins must be
  unchanged.
- `tests/test_config.c`, `test_serial.c`, `test_cursor.c`,
  `test_uart_echo.c`, `test_conpty.c`: only dependency wiring changes; verify
  they still compile/link and pass.
- Keep test sources free of backend-specific includes except where tests
  already inspect SDL pixels (`<SDL3/SDL.h>` is allowed for tests).

### 6.3 Verification matrix

| Platform | Backend | Required checks |
| --- | --- | --- |
| macOS 11+ (dev machine) | CoreText/CoreGraphics (default) | `./build-ptx.sh` with SDL3_ttf unavailable/uninstalled; `ctest --test-dir build --output-on-failure` (all tests including `text`); `otool -L build/ptx` has no `SDL3_ttf` and no AppKit/Cocoa/Foundation; `vtool -show-build build/ptx` reports minos 11.0; `build/ptx` smoke test |
| macOS | SDL3_ttf (`-DPTX_TEXT_BACKEND=sdl3_ttf`) | Build/tests pass as before; compare cell metrics/screenshot with CoreText backend; keep this as fallback |
| Linux | SDL3_ttf (required) | Configure/build/tests pass; no CMake regressions |
| Windows x64 | SDL3_ttf (required) | Existing Visual Studio preset build/tests pass; vcpkg manifest unchanged |

Manual macOS smoke test after switching:

- Shell prompt and colored output render with correct color/alpha.
- Cursor block and selection overlay composite correctly over text.
- Context menu labels render and measure correctly.
- Resize/scrollback/alternate screen still work.
- Check Retina and non-Retina scaling; check `Courier New`, `Menlo.ttc`,
  and `Monaco` font loading.
- Compare a screenshot against the current SDL3_ttf build for baseline,
  glyph clipping, cell spacing, and baseline alignment.

## 7. Documentation updates

After implementation:

- Update `AGENTS.md`:
  - Dependencies: SDL3 is required; SDL3_ttf is required on Linux/Windows and
    optional/fallback on macOS; macOS uses CoreText/CoreGraphics by default.
  - UI abstraction layer: name the backend files (`src/shim.c`,
    `src/text_sdlttf.c`, `macos/src/text_coretext.c`) and keep the rule that
    high-level code only calls `ptx_*`.
- Update comments in `src/ptx_text.h`, `src/ptx.h`, `src/ptx_scene.h`, and
  `src/ptx_core.h` where they say the backend is only `shim.c` or assume
  SDL3_ttf.
- Update `docs/rendering/` text-rendering notes to mention the selectable text
  backend.
- Record the final decision and verification results in
  `docs/sessions/memory/YYYY-MM-DD-macos-native-text.md` with the existing
  frontmatter shape.
- Leave `ms-windows/` docs and vcpkg manifest describing SDL3_ttf for Windows.
- `scripts/diagnostics/*` currently use SDL3_ttf directly and are Linux
  oriented; leave them unchanged in this change, or update them later if
  needed on macOS.

## 8. Risks and open items

1. **Metric differences.** CoreText and FreeType/SDL_ttf may report slightly
   different widths/heights for the same font. This affects the terminal grid,
   cursor cell size, and menu layout. Do not assert exact pixel metrics in
   tests; verify visually against the current macOS build and document the
   chosen rounding/height rule.
2. **Baseline and clipping.** CoreText's y-up coordinate system and glyph
   overhang can clip descenders/accents if the bitmap is sized only to the
   nominal cell. Use bounds/padding and verify with a screenshot; box-drawing
   geometry remains independent.
3. **HiDPI.** Retina scale changes must not make text blurry or shift the
   grid. Query SDL's scale/pixel density, rasterize at device scale, and
   invalidate cached textures on display changes.
4. **Performance.** Creating CoreText lines and SDL textures per cell per
   frame is too expensive for a terminal. The bounded cache described in §3.2
   is required, along with correct invalidation on font/renderer teardown.
5. **Color glyphs/emoji.** Tinting a coverage bitmap with the cell foreground
   color is correct for monochrome text; color emoji or multicolor glyphs may
   need a separate untinted path or can be documented as a limitation for the
   first implementation.
6. **Framework/link portability.** Linking CoreText/CoreGraphics/
   CoreFoundation only on Apple must not affect Linux/Windows compilation.
   Keep the project pure C (`LANGUAGES C`) with no Objective-C runtime/ARC
   dependency, and verify CMake generator behavior with the existing Windows
   preset and Linux build.
7. **Fallback behavior.** Keep `PTX_TEXT_BACKEND=sdl3_ttf` on macOS selectable
   so regressions can be bisected against the old backend and so users with a
   broken font file can compare behavior.
8. **Threading.** Keep all CoreText/CoreGraphics calls on the main thread,
   matching the current renderer and font-loading path; do not call them from
   the PTY reader thread.

## 9. Suggested implementation order

1. **Baseline and refactor (no behavior change):**
   - Capture current macOS cell metrics and a representative screenshot.
   - Extract SDL3_ttf code from `shim.c` into `src/text_backend.h` +
     `src/text_sdlttf.c`; make CMake select it everywhere first.
   - Verify all existing tests still pass on Linux/Windows/macOS.
2. **Add CoreText backend:**
   - Implement `macos/src/text_coretext.c` (font load, layout/measure, CPU/GPU draw,
     cache) using CoreText/CoreGraphics/CoreFoundation only.
   - Wire `shim.c` lifecycle changes and CMake backend selection.
   - Make macOS default to `coretext` without requiring SDL3_ttf.
3. **Tests and docs:**
   - Add `tests/test_text.c` and update test CMake wiring.
   - Run full verification matrix and smoke tests.
   - Update `AGENTS.md`, headers, rendering docs, and session memory note.

## 10. Acceptance criteria

- On macOS 11.0+, `./build-ptx.sh` configures and builds with **no SDL3_ttf
  installed/found**, and `build/ptx` renders terminal text, colored text,
  menus, cursor/selection, and scrollback correctly.
- `otool -L build/ptx` contains no SDL3_ttf library; `vtool -show-build`
  reports minimum macOS 11.0.
- All existing tests plus `tests/test_text.c` pass on macOS with the CoreText
  backend, and all existing tests still pass on Linux/Windows with SDL3_ttf.
- No high-level source (`main.c`, `render.c`, `menu.c`, widgets) names
  CoreText, CoreGraphics, SDL3_ttf, or SDL3 text APIs; only the backend files
  do.
- The macOS build links only CoreText/CoreGraphics/CoreFoundation (plus SDL3
  and libvterm); it does not link AppKit/Cocoa or Foundation.
- Documentation and memory notes describe the selectable backend and the
  macOS target.
