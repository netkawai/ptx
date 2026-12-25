#ifndef PTX_PTX_CORE_H
#define PTX_PTX_CORE_H

/*
 * ptx toolkit: the application object and its event loop.
 *
 *   GApplication          -> PtxApplication (ptx_application_*)
 *   GtkApplicationWindow  -> part of the same object (ptx_application_get_*)
 *   GMainLoop / g_main_*  -> ptx_main_* (ptx_main_context_new/iteration/quit)
 *   g_poll               -> ptx_main_context_iteration(poll_ms)
 *
 * A `PtxApplication` owns everything below the widget layer: the main context,
 * the window surface, the renderer root, the text machinery and the
 * clipboard objects. High-level ptx code creates one with
 * ptx_application_new() and talks to it only through ptx_* functions.
 */

#include "ptx_error.h"
#include "ptx_geometry.h"
#include "ptx_scene.h"
#include "ptx_text.h"
#include "ptx_types.h"

#include <stdbool.h>
#include <stddef.h>

/** PtxEvent: a flattened event (GdkEvent); see ptx_types.h. */
typedef struct PtxEvent PtxEvent;

/* ---- References (GObject ref-counting) ------------------------------- */

/**
 * ptx_application_ref:
 * @self: (nullable): a `PtxApplication`
 *
 * Returns: (transfer full): @self
 *
 * Equivalent of: g_object_ref()
 */
PtxApplication *ptx_application_ref(PtxApplication *self);

/**
 * ptx_application_unref:
 * @self: (nullable): a `PtxApplication`
 *
 * Releases a reference; the last one tears every resource down.
 *
 * Equivalent of: g_object_unref()
 */
void ptx_application_unref(PtxApplication *self);

/* ---- Application settings (GApplication property table) -------------- */

/**
 * PtxApplicationFlags:
 * @PTX_APPLICATION_FLAGS_NONE: no flags
 * @PTX_APPLICATION_CAN_QUIT: the app quits when its last window closes
 *
 * Equivalent of: GApplicationFlags
 */
typedef enum {
    PTX_APPLICATION_FLAGS_NONE = 0,
    PTX_APPLICATION_CAN_QUIT   = 1u << 0
} PtxApplicationFlags;

/**
 * ptx_application_new:
 * @app_id: a unique application id
 * @flags: application flags
 * @error: return location for a `PtxError`, or %NULL
 *
 * Creates the application object and initializes the toolkit (window system,
 * renderer, text machinery) but does not show a window yet.
 *
 * Returns: (transfer full) (nullable): the new application, or %NULL on error
 *
 * Equivalent of: gtk_application_new()
 */
PtxApplication *ptx_application_new(const char *app_id,
                                    PtxApplicationFlags flags,
                                    PtxError **error);

/**
 * PtxWindow:
 * @PTX_APPLICATION_WINDOW: a top-level window with a title and a size
 *
 * Equivalent of: GtkApplicationWindow
 */
typedef struct {
    const char *title;
    int         width;
    int         height;
} PtxWindow;

/**
 * ptx_application_add_window:
 * @self: a `PtxApplication`
 * @window: the window description
 * @error: return location for a `PtxError`, or %NULL
 *
 * Creates the window surface for this application.
 *
 * Returns: %TRUE on success
 *
 * Equivalent of: gtk_application_add_window() + gtk_window_realize()
 */
bool ptx_application_add_window(PtxApplication *self,
                                const PtxWindow *window,
                                PtxError **error);

/**
 * ptx_application_present:
 * @self: a `PtxApplication`
 *
 * Shows the window and starts accepting keyboard input.
 *
 * Equivalent of: gtk_window_present()
 */
void ptx_application_present(PtxApplication *self);

/**
 * ptx_application_set_title:
 * @self: a `PtxApplication`
 * @title: the new window title, in UTF-8
 *
 * Updates the top-level window title.
 *
 * Equivalent of: gtk_window_set_title()
 */
void ptx_application_set_title(PtxApplication *self, const char *title);

/* ---- Window queries -------------------------------------------------- */

/**
 * ptx_application_get_width:
 * @self: a `PtxApplication`
 *
 * Returns: the window's width in pixels
 *
 * Equivalent of: gdk_surface_get_width()
 */
int ptx_application_get_width(PtxApplication *self);

/**
 * ptx_application_get_height:
 * @self: a `PtxApplication`
 *
 * Returns: the window's height in pixels
 *
 * Equivalent of: gdk_surface_get_height()
 */
int ptx_application_get_height(PtxApplication *self);

/**
 * ptx_application_resize:
 * @self: a `PtxApplication`
 * @width: new client width in pixels
 * @height: new client height in pixels
 *
 * Resizes the top-level window.
 *
 * Equivalent of: gtk_window_resize()
 */
void ptx_application_resize(PtxApplication *self, int width, int height);

/**
 * ptx_application_get_usable_size:
 * @self: a `PtxApplication`
 * @width: (out) (optional): usable display width
 * @height: (out) (optional): usable display height
 *
 * Gets the usable work area of the display the window is on, excluding
 * system panels/dock and window decorations. Returns 0 for unknown values.
 *
 * Equivalent of: gdk_monitor_get_workarea()
 */
void ptx_application_get_usable_size(PtxApplication *self,
                                     int *width, int *height);

/* ---- Main context (GMainContext) ------------------------------------ */

/** PtxMainContext: an event loop context (GMainContext). Opaque. */
typedef struct PtxMainContext PtxMainContext;

/**
 * ptx_main_context_new:
 * @app: (nullable): the application whose events this context delivers
 *
 * Creates a main context. One app-wide context is enough; it exists as a
 * separate object so the event pump can be used without an application.
 *
 * Returns: (transfer full) (nullable): the new context
 *
 * Equivalent of: g_main_context_new()
 */
PtxMainContext *ptx_main_context_new(PtxApplication *app);

/**
 * ptx_main_context_free:
 * @context: (nullable): a `PtxMainContext`
 *
 * Releases a main context.
 *
 * Equivalent of: g_main_context_unref()
 */
void ptx_main_context_free(PtxMainContext *context);

/**
 * ptx_main_context_iteration:
 * @context: a `PtxMainContext`
 * @may_block: %TRUE to sleep briefly after pumping, rather than spin
 * @poll_ms: how long to sleep when @may_block is %TRUE, in milliseconds
 *
 * Runs due sources, then pumps the window system's input into the
 * application (through its event handler), then returns.
 *
 * Equivalent of: g_main_context_iteration()
 */
void ptx_main_context_iteration(PtxMainContext *context, bool may_block,
                                int poll_ms);

/* ---- Event delivery (GdkEvent -> GtkWidget) --------------------------- */

/**
 * PtxEventHandler:
 * @app: the application
 * @event: the event
 *
 * Receives one translated event. Equivalent to a GtkEventController or an
 * `event` signal handler; like `GtkWidget::event`, it gets the object that
 * emitted it, so the handler can find its application state.
 */
typedef void (*PtxEventHandler)(PtxApplication *app, const PtxEvent *event,
                                void *user_data);

/**
 * ptx_application_set_event_handler:
 * @self: a `PtxApplication`
 * @handler: (nullable): the function that receives input events
 * @user_data: data passed to @handler
 *
 * Installs the application's input handler. GTK installs event controllers on
 * widgets; ptx's application owns the window, so it owns the handler.
 *
 * Equivalent of: gtk_widget_add_controller() / the `GtkWidget::event` signal
 */
void ptx_application_set_event_handler(PtxApplication *self,
                                       PtxEventHandler handler,
                                       void *user_data);

/**
 * ptx_application_handle_event:
 * @self: a `PtxApplication`
 * @event: an event
 *
 * Delivers @event to the installed handler (no-op when none is set).
 *
 * ptx extension: exposed so tests can drive the app without a window system.
 */
void ptx_application_handle_event(PtxApplication *self, const PtxEvent *event);

/* ---- Event sources (GSource) ----------------------------------------- */

/**
 * PtxSourceFunc:
 * @user_data: the data given to the source
 *
 * A source callback. Returns %TRUE to keep the source.
 *
 * Equivalent of: GSourceFunc
 */
typedef bool (*PtxSourceFunc)(void *user_data);

/**
 * ptx_main_context_timeout_add:
 * @context: a `PtxMainContext`
 * @interval_ms: the period
 * @func: the callback
 * @user_data: data for @func
 *
 * Repeats @func every @interval_ms milliseconds while it returns %TRUE.
 *
 * Returns: the source id, or 0 on error
 *
 * Equivalent of: g_timeout_add()
 */
unsigned int ptx_main_context_timeout_add(PtxMainContext *context,
                                          unsigned int interval_ms,
                                          PtxSourceFunc func,
                                          void *user_data);

/**
 * ptx_main_context_source_remove:
 * @context: a `PtxMainContext`
 * @source_id: an id returned by ptx_main_context_timeout_add()
 *
 * Drops a source. Safe with an unknown id.
 *
 * Equivalent of: g_source_remove()
 */
void ptx_main_context_source_remove(PtxMainContext *context,
                                    unsigned int source_id);

/**
 * ptx_application_timeout_add:
 * @self: a `PtxApplication`
 * @interval_ms: the period
 * @func: the callback
 * @user_data: data for @func
 *
 * Repeats @func every @interval_ms milliseconds while it returns %TRUE. The
 * source lives on the application, so it survives a main context swap.
 *
 * Returns: the source id, or 0 on error
 *
 * Equivalent of: g_timeout_add()
 */
unsigned int ptx_application_timeout_add(PtxApplication *self,
                                         unsigned int interval_ms,
                                         PtxSourceFunc func,
                                         void *user_data);

/**
 * ptx_application_source_remove:
 * @self: a `PtxApplication`
 * @source_id: a source id
 *
 * Equivalent of: g_source_remove()
 */
void ptx_application_source_remove(PtxApplication *self,
                                   unsigned int source_id);

/**
 * ptx_application_run_sources:
 * @self: a `PtxApplication`
 *
 * Runs the application's sources that are due. Exposed so the main loop can
 * be driven without a `PtxMainContext` (tests, embedders).
 *
 * ptx extension
 */
void ptx_application_run_sources(PtxApplication *self);

/* ---- Frame drawing (GtkWidget::snapshot + GskRenderer) --------------- */

/**
 * ptx_renderer_begin:
 * @self: a `PtxApplication`
 *
 * Starts a frame: hands out the scene the frame is built in.
 *
 * Returns: (transfer none) (nullable): the frame's GPU scene
 *
 * Equivalent of: the GtkSnapshot passed to gtk_widget_snapshot()
 */
PtxScene *ptx_renderer_begin(PtxApplication *self);

/**
 * ptx_renderer_clear:
 * @self: a `PtxApplication`
 * @color: the background colour
 *
 * Clears the frame into @color (call after ptx_renderer_begin()).
 *
 * Equivalent of: gtk_snapshot_append_color() over the whole surface
 */
void ptx_renderer_clear(PtxApplication *self, const PtxColor *color);

/**
 * ptx_renderer_end:
 * @self: a `PtxApplication`
 *
 * Draws the frame's scene and presents it.
 *
 * Equivalent of: gsk_renderer_render()
 */
void ptx_renderer_end(PtxApplication *self);

/**
 * ptx_application_set_presentation_paused:
 * @self: a `PtxApplication`
 * @paused: %TRUE to hold the next frame, %FALSE to show it
 *
 * While paused, ptx_renderer_end() still draws the frame into the back buffer
 * but does not present it; resuming presents the most recent held frame. This
 * is how ptx honours terminal synchronized output (?2026): the terminal state
 * keeps advancing, only the visible update is batched.
 *
 * Equivalent of: a frame clock that skips `GdkFrameClock::update` /
 * `gsk_renderer_render()` while a batch is open; ptx extension
 */
void ptx_application_set_presentation_paused(PtxApplication *self, bool paused);

/**
 * ptx_renderer_new_cpu_target:
 * @self: a `PtxApplication`
 * @width: surface width
 * @height: surface height
 * @error: return location for a `PtxError`, or %NULL
 *
 * Builds a CPU-rendered scene from @self (the current frame's nodes) at the
 * given size, for inspection or saving.
 *
 * Returns: (transfer full) (nullable): the scene, or %NULL on error
 *
 * ptx extension: the GdkTexture side of taking a screenshot.
 */
PtxScene *ptx_renderer_new_cpu_target(PtxApplication *self,
                                      int width, int height,
                                      PtxError **error);

/* ---- Screenshots (GdkTexture) ---------------------------------------- */

/**
 * ptx_take_screenshot:
 * @self: a `PtxApplication`
 * @path: where to write the image (a .bmp file)
 * @error: return location for a `PtxError`, or %NULL
 *
 * Reads the presented frame back from the renderer and saves it as an image,
 * so an automated test can inspect the exact pixels a user saw.
 *
 * Returns: %TRUE on success
 *
 * Equivalent of: GdkPaintable -> gdk_texture_save_to_png(); ptx extension
 * (and currently BMP, which the backend can write without an image encoder).
 */
bool ptx_take_screenshot(PtxApplication *self, const char *path,
                         PtxError **error);

/* ---- Diagnostics (g_log) --------------------------------------------- */

/**
 * ptx_message:
 * @format: printf-style format
 * @...: arguments
 *
 * Logs an informational message.
 *
 * Equivalent of: g_message()
 */
void ptx_message(const char *format, ...);

/**
 * ptx_warning:
 * @format: printf-style format
 * @...: arguments
 *
 * Logs a warning.
 *
 * Equivalent of: g_warning()
 */
void ptx_warning(const char *format, ...);

/**
 * ptx_debug:
 * @format: printf-style format
 * @...: arguments
 *
 * Logs a debug message, but only when the @PTX_DEBUG environment variable is
 * set (any non-empty value, or a comma-separated category list such as
 * `ptx_debug_enabled("serial")`). Off by default so normal runs stay quiet.
 *
 * Equivalent of: g_debug()
 */
void ptx_debug(const char *format, ...);

/**
 * ptx_debug_enabled:
 * @category: (nullable): a short tag such as "serial" or "pty"
 *
 * Whether @PTX_DEBUG enables @category. An empty/unset @PTX_DEBUG disables
 * everything; `PTX_DEBUG=1` enables all categories; `PTX_DEBUG=serial,pty`
 * enables just those two.
 *
 * Returns: %TRUE if logging for @category is on
 */
bool ptx_debug_enabled(const char *category);

/**
 * ptx_debug_bytes:
 * @category: a tag for ptx_debug_enabled()
 * @direction: "->" or "<-" to say which way the bytes went
 * @data: the bytes
 * @size: how many
 *
 * Logs a length-prefixed, printable-escaped hexdump of a buffer when
 * @category is enabled. This is the trace used to see exactly what crosses a
 * PTY/UART.
 *
 * ptx extension: GLib has no direct g_debug() equivalent for buffers.
 */
void ptx_debug_bytes(const char *category, const char *direction,
                     const void *data, size_t size);

#endif /* PTX_PTX_CORE_H */
