#ifndef PTX_TYPES_H
#define PTX_TYPES_H

/*
 * ptx toolkit: shared value types.
 *
 * The ptx_* layer is ptx's stand-in for the GTK stack. It is split the same
 * way the upstream stack is, so a call reads like its upstream equivalent:
 *
 *   glib-2.0.h        -> ptx_core.h  (ptx_main_*), ptx_io.h (GMutex/GThread/
 *                                     GBytes/device fd), ptx_error.h (GError)
 *   gdk/gdk.h         -> ptx_geometry.h (GdkRGBA), ptx_types.h (fwd decls,
 *                                     PtxEvent = GdkEvent), ptx_input.h
 *                                     (GdkModifierType, GDK_KEY_*)
 *   gsk/gsk.h         -> ptx_geometry.h (GskRenderNode), ptx_scene.h
 *                                     (GtkSnapshot = GskRenderNode builder)
 *   pango/pango.h     -> ptx_text.h (PangoLayout, PangoFontMap)
 *   gdk/gdkdevice.h   -> ptx_io.h (GdkClipboard)
 *   gtk/gtk.h         -> adwaita.h (the widget umbrella)
 *
 * This header only holds the forward declarations and small value types the
 * layer's public APIs pass around. It includes no vendor header: high-level
 * ptx code never sees a type from SDL, and the vendor is named only in
 * src/shim.c.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- Framework (GApplication / GMainContext) ------------------------ */

/** PtxApplication: the application object (GApplication). */
typedef struct PtxApplication PtxApplication;

/* ---- GIO / GLib (ptx_io.h) ------------------------------------------ */

/** PtxMutex: a mutual-exclusion lock (GMutex). */
typedef struct PtxMutex PtxMutex;

/** PtxThread: a running worker thread (GThread). */
typedef struct PtxThread PtxThread;

/** PtxClipboard: the system clipboard or the primary selection
 *  (GdkClipboard). */
typedef struct PtxClipboard PtxClipboard;

/* ---- GDK / GSK (ptx_geometry.h, ptx_scene.h) ------------------------- */

/** PtxColor: a colour with alpha, components in 0.0..1.0 (GdkRGBA). */
typedef struct PtxColor PtxColor;

/** PtxScene: a render node tree (GskRenderNode). */
typedef struct PtxScene PtxScene;

/** PtxPoint: a 2D position (graphene_point_t). */
typedef struct PtxPoint PtxPoint;

/** PtxSize: a 2D size (graphene_size_t). */
typedef struct PtxSize PtxSize;

/** PtxRect: an axis-aligned rectangle (graphene_rect_t). */
typedef struct PtxRect PtxRect;

/** PtxRoundedRect: a rectangle whose four corners can be rounded
 *  (GskRoundedRect / the gsk path builders). */
typedef struct PtxRoundedRect PtxRoundedRect;

/* ---- Pango (ptx_text.h) --------------------------------------------- */

/** PtxFont: one face at one size (PangoFont). */
typedef struct PtxFont PtxFont;

/** PtxLayout: a shaped run of text with its attributes
 *  (PangoLayout). Opaque. */
typedef struct PtxLayout PtxLayout;

/* ---- GDK events (GdkEvent) ------------------------------------------ */

/* Event kinds first: PtxEvent refers to them. */
/**
 * PtxEventType:
 * @PTX_EVENT_NOTHING: an event that is not delivered (GDK_NOTHING)
 * @PTX_EVENT_CLOSE_REQUEST: the window close button was pressed
 *   (GDK_DELETE / `GtkWindow::close-request`)
 * @PTX_EVENT_CONFIGURE: the window was resized. GTK4 has no configure event
 *   (GTK3's `GDK_CONFIGURE` was removed); GtkWindow reacts to the surface
 *   size change and re-allocates its child, which ptx models as this event.
 * @PTX_EVENT_EXPOSE: the window's contents must be repainted, e.g. after it
 *   is uncovered, restored or moved between displays. GTK4 likewise has no
 *   expose event: `gdk_surface_queue_render()` schedules a frame, and
 *   `GtkWidget::draw` (with a `GtkSnapshot`) repaints the widget. ptx models
 *   the requirement to repaint as this event.
 * @PTX_EVENT_KEY_PRESS: a key went down (GDK_KEY_PRESS)
 * @PTX_EVENT_KEY_RELEASE: a key went up (GDK_KEY_RELEASE)
 * @PTX_EVENT_BUTTON_PRESS: a pointer button went down (GDK_BUTTON_PRESS)
 * @PTX_EVENT_BUTTON_RELEASE: a pointer button went up (GDK_BUTTON_RELEASE)
 * @PTX_EVENT_MOTION_NOTIFY: the pointer moved (GDK_MOTION_NOTIFY)
 * @PTX_EVENT_SCROLL: a scroll wheel or touchpad scroll (GDK_SCROLL)
 * @PTX_EVENT_TEXT: typed text entered the window (GtkText input; no
 *   matching GdkEventType, declared as a ptx extension)
 *
 * Event kinds ptx delivers.
 */
typedef enum {
    PTX_EVENT_NOTHING = 0,
    PTX_EVENT_CLOSE_REQUEST,
    PTX_EVENT_CONFIGURE,
    PTX_EVENT_EXPOSE,
    PTX_EVENT_KEY_PRESS,
    PTX_EVENT_KEY_RELEASE,
    PTX_EVENT_BUTTON_PRESS,
    PTX_EVENT_BUTTON_RELEASE,
    PTX_EVENT_MOTION_NOTIFY,
    PTX_EVENT_SCROLL,
    PTX_EVENT_TEXT
} PtxEventType;

/* ---- GDK input values (GdkModifierType / GdkButton) ------------------- */

/**
 * PtxModifierType:
 * @PTX_MOD_SHIFT: Shift is held (GDK_SHIFT_MASK)
 * @PTX_MOD_CONTROL: Control is held (GDK_CONTROL_MASK)
 * @PTX_MOD_ALT: Alt is held (GDK_ALT_MASK)
 * @PTX_MOD_META: the Super/Command key is held (GDK_META_MASK /
 *   GDK_SUPER_MASK)
 *
 * Modifier bits, as a value object rather than raw vendor flags.
 */
typedef enum {
    PTX_MOD_SHIFT   = 1u << 0,
    PTX_MOD_CONTROL = 1u << 1,
    PTX_MOD_ALT     = 1u << 2,
    PTX_MOD_META    = 1u << 3
} PtxModifierType;

/**
 * PtxButton:
 * @PTX_BUTTON_PRIMARY: the primary (left) mouse button (GDK_BUTTON_PRIMARY)
 * @PTX_BUTTON_MIDDLE: the middle button (GDK_BUTTON_MIDDLE)
 * @PTX_BUTTON_SECONDARY: the secondary (right) button (GDK_BUTTON_SECONDARY)
 *
 * Mouse button numbers, in this order, matching GDK's.
 */
enum { PTX_BUTTON_PRIMARY = 1, PTX_BUTTON_MIDDLE, PTX_BUTTON_SECONDARY };

/**
 * PtxScrollDirection:
 * @PTX_SCROLL_DIRECTION_UP: towards the start of the document (GDK_SCROLL_UP)
 * @PTX_SCROLL_DIRECTION_DOWN: towards the end (GDK_SCROLL_DOWN)
 * @PTX_SCROLL_DIRECTION_LEFT: (GDK_SCROLL_LEFT)
 * @PTX_SCROLL_DIRECTION_RIGHT: (GDK_SCROLL_RIGHT)
 *
 * The dominant direction of a scroll event.
 *
 * Equivalent of: GdkScrollDirection
 */
typedef enum {
    PTX_SCROLL_DIRECTION_UP,
    PTX_SCROLL_DIRECTION_DOWN,
    PTX_SCROLL_DIRECTION_LEFT,
    PTX_SCROLL_DIRECTION_RIGHT
} PtxScrollDirection;

/**
 * PtxScrollEvent:
 * @x: pointer x
 * @y: pointer y
 * @direction: the dominant scroll direction
 * @delta_x: precise horizontal amount (positive to the right)
 * @delta_y: precise vertical amount (positive upwards, away from the user)
 *
 * A scroll wheel or touchpad scroll.
 *
 * Equivalent of: GdkEventScroll
 */
typedef struct {
    float              x, y;
    PtxScrollDirection direction;
    float              delta_x, delta_y;
} PtxScrollEvent;

/**
 * PtxButtonEvent:
 * @x: x of the pointer
 * @y: y of the pointer
 * @button: the button (`PtxButton`)
 * @state: the modifier state (`PtxModifierType` bits)
 *
 * A button press or release.
 *
 * Equivalent of: GdkEventButton
 */
typedef struct {
    float    x, y;
    int      button;
    uint32_t state;
} PtxButtonEvent;

/**
 * PtxKeyEvent:
 * @key: the key symbol (`PTX_KEY_*`)
 * @state: the modifier state (`PtxModifierType` bits)
 *
 * A key press or release.
 *
 * Equivalent of: GdkEventKey
 */
typedef struct {
    uint32_t key;
    uint32_t state;
} PtxKeyEvent;

/**
 * PtxMotionEvent:
 * @x: x of the pointer
 * @y: y of the pointer
 * @button: whether the primary button is held (a drag)
 * @state: the modifier state
 *
 * A pointer motion.
 *
 * Equivalent of: GdkEventMotion
 */
typedef struct {
    float    x, y;
    bool     button;
    uint32_t state;
} PtxMotionEvent;

/**
 * PtxConfigureEvent:
 * @width: the new surface width in pixels
 * @height: the new surface height in pixels
 *
 * A window resize.
 *
 * Equivalent of: GdkEventConfigure
 */
typedef struct {
    int width, height;
} PtxConfigureEvent;

/**
 * PtxEvent:
 * @type: the event kind (`PtxEventType`); it selects which union member is
 *   valid
 * @button: a button press/release (PTX_EVENT_BUTTON_*)
 * @motion: a pointer move (PTX_EVENT_MOTION_NOTIFY)
 * @scroll: a scroll (PTX_EVENT_SCROLL)
 * @key: a key press/release (PTX_EVENT_KEY_*)
 * @configure: a resize (PTX_EVENT_CONFIGURE)
 * @text: typed text (PTX_EVENT_TEXT); only the first bytes are significant
 *
 * A single delivered event, mirroring `GdkEvent`'s tagged union.
 */
struct PtxEvent {
    PtxEventType       type;
    PtxButtonEvent     button;
    PtxMotionEvent     motion;
    PtxScrollEvent     scroll;
    PtxKeyEvent        key;
    PtxConfigureEvent  configure;
    char               text[32];
};

#endif /* PTX_TYPES_H */
