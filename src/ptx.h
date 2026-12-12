#ifndef PTX_H
#define PTX_H

/*
 * ptx toolkit umbrella, the stand-in for <gtk/gtk.h> + <glib.h> + <gdk.h>
 * + <gsk.h> + <pango.h>.
 *
 * The toolkit is a port of the GObject/GTK4/libadwaita semantics onto the
 * SDL3 backend. High-level ptx code (the terminal application, its widgets,
 * the PTY plumbing) includes this header and calls only ptx_* functions; the
 * backend is named in exactly one file, src/shim.c, which implements every
 * ptx_* function below.
 *
 * Layering (see src/adwaita.h for the widget layer):
 *
 *   GTK stack                     ptx toolkit
 *   --------------------------    ---------------------------------------
 *   gtk/gtk.h                     adwaita.h   widgets: PtxAdjustment,
 *                                             PtxRange, PtxScrollbar, ...
 *   GtkSnapshot / GskRenderNode   ptx_scene.h PtxScene builder
 *   GdkRGBA / graphene            ptx_geometry.h
 *   GApplication / GMainContext   ptx_core.h  app + event loop + frames
 *   PangoLayout                   ptx_text.h
 *   GMutex / GThread / GBytes /   ptx_io.h
 *   GdkClipboard / GIOStream
 *   GError                        ptx_error.h
 *   GdkEvent / GdkModifierType    ptx_types.h, ptx_input.h
 *
 * GTK widgets talk to the toolkit objects, never to the backend directly, and
 * neither does the terminal application.
 */

#include "ptx_types.h"
#include "ptx_error.h"
#include "ptx_geometry.h"
#include "ptx_input.h"
#include "ptx_text.h"
#include "ptx_scene.h"
#include "ptx_core.h"
#include "ptx_io.h"

#endif /* PTX_H */