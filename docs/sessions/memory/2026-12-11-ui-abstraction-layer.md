---
title: "UI toolkit abstraction layer mirrors GTK4 / GLib2 / libadwaita semantics"
date: 2026-12-11T00:00:00
category: ui-toolkit
related: [tech-other]
sources: [N]
original_query: "clean separation UI abstraction layer (mimic gtk4/glib2/libadwaita APIs semantics) on top of SDL3; high-level code must call only ptx_*"
---

# UI toolkit abstraction layer mirrors GTK4 / GLib2 / libadwaita

## Decision

ptx keeps its SDL3 implementation, but **no high-level code names the
backend**. A GLib/GTK4/libadwaita-shaped layer, with one function per upstream
call, sits between the terminal application and SDL3, so the backend can later
be swapped for the real GLib/GTK/libadwaita libraries by re-implementing one
file.

Layering (matches the upstream headers one-to-one):

| Upstream | ptx |
| --- | --- |
| `<gtk/gtk.h>` | `src/adwaita.h` (existing widget umbrella) |
| `GtkSnapshot` / `GskRenderNode` | `src/ptx_scene.h` — `PtxScene`, `ptx_snapshot_append_color/border/colored_text`, `ptx_snapshot_push_*`, `ptx_scene_sample` |
| `GskRoundedRect`, GSK path helpers | `src/ptx_draw.h` — `ptx_rounded_rect_init`, `ptx_snapshot_fill_rounded` |
| `GdkRGBA`, graphene (`GdkRectangle`, `GrapheneRect`) | `src/ptx_geometry.h` — `PtxColor`, `PtxRect`, `PtxRoundedRect`, `ptx_rect_*` |
| `GApplication`, `GtkApplicationWindow` | `src/ptx_core.h` — `PtxApplication`, `ptx_application_*`, `ptx_renderer_*` |
| `GMainContext`, `GSource` | `src/ptx_core.h` — `ptx_main_context_*`, `ptx_main_context_timeout_add`, `ptx_application_timeout_add` |
| `GError` | `src/ptx_error.h` |
| `PangoLayout` / `PangoFont` | `src/ptx_text.h` |
| `GMutex`, `GThread`, `GBytes`, `g_usleep`, `g_get_monotonic_time`, `g_atomic_int_*`, GIO pipe/fd | `src/ptx_io.h` |
| `GdkClipboard` | `src/ptx_io.h` |
| `GdkEvent` / `GdkEventType` / `GdkModifierType` / `GDK_KEY_*` / `GDK_BUTTON_*` | `src/ptx_types.h`, `src/ptx_input.h` |
| umbrella / umbrella include | `src/ptx.h` |

`src/shim.c` is the **only** source that includes `<SDL3/SDL.h>` or
`<SDL3_ttf/SDL_ttf.h>`. Program tests (`tests/`) may read backend types only to
inspect pixels.

## Rationale

- The user explicitly wants to be able to drop in real GLib/GTK/libadwaita
  later. Keeping names, arguments, return values, and event shapes identical
  to upstream makes that a rewrite of `shim.c`, not of the app.
- It removes the leak the user reported: `main.c` calling `SDL_CreateMutex`,
  `render.c` calling `SDL_RenderFillRect`, widgets calling `SDL_SetRenderDraw*`,
  etc.
- The event path now mirrors GDK's tagged union (`event->button.x`,
  `event->key.key`, `event->scroll.direction`, `event->motion.button`), not a
  flat struct, so an upstream migration is mechanical.

## Behaviour preserved / fixed along the way

- Rendering output is pixel-checked: a real frame (text, bold/green, blue
  background, box-drawing joins, scrollbar) was captured via
  `ptx_take_screenshot()` and inspected after the port.
- Wheel scrolling now goes through `PtxScrollDirection` (GDK semantics); the
  net direction is unchanged from the old `wheel.y` multiplication because
  SDL's `+y` and `GDK_SCROLL_UP` agree.
- Box-drawing and braille still join across cells (test pinned by
  `tests/test_boxdraw.c`).
- `ptx_adjustment_new()` clamps its initial value against the bounds that were
  just installed, not against a zeroed `upper` (constructor bug fixed).
- `combined_get_cell()` takes `app->vterm_lock` around live-screen reads, so
  rendering cannot race the PTY reader.

## Consequences

- New drawing primitives are added to `ptx_*.h` + `shim.c`, never called
  directly from app code. See the "UI abstraction layer" section in the root
  `AGENTS.md`.
- `libadwaita-sdl.c` / `libadwaita-sdl.h` at the repo root (an unused,
  non-compiling Clay-based sketch) were deleted; the supported widget layer is
  `src/adwaita.h`.
- Screenshots currently save BMP (no image encoder is pulled in yet); see
  `ptx_take_screenshot()`.

## Files

- `src/ptx.h`, `src/ptx_types.h`, `src/ptx_error.h`, `src/ptx_geometry.h`,
  `src/ptx_scene.h`, `src/ptx_text.h`, `src/ptx_core.h`, `src/ptx_io.h`,
  `src/ptx_input.h`, `src/ptx_draw.h`, `src/shim.c`
- `src/adwaita.h` (widget umbrella), `src/adjustment.*`, `src/range.*`,
  `src/scrollbar.*`
- Application: `src/main.c`, `src/render.c`, `src/menu.c`, `src/input.c`,
  `src/selection.c`, `src/layout.c`, `src/buffer.c`, `src/terminal.c`,
  `src/app.h`
- Tests: `tests/test_widgets.c`, `tests/test_boxdraw.c`
- `scripts/diagnostics/smoke-run.sh`

Reference: <https://docs.gtk.org/gtk4/>, <https://docs.gtk.org/glib/>,
<https://gnome.pages.gitlab.gnome.org/libadwaita/doc/main/>
