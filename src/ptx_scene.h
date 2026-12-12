#ifndef PTX_SCENE_H
#define PTX_SCENE_H

/*
 * ptx toolkit: the render-node builder.
 *
 * The ptx equivalent of GTK4's snapshot API
 * (`gtk_widget_snapshot()` receives a `GtkSnapshot`, which appends GSK render
 * nodes). A `PtxScene` is that snapshot: widgets and renderers append
 * primitives to it, and the frame "root" draws the finished node tree.
 *
 *   GtkSnapshot                    -> PtxScene (ptx_scene.h)
 *   gtk_snapshot_append_color()        -> ptx_snapshot_append_color()
 *   gtk_snapshot_append_border()       -> ptx_snapshot_append_border()
 *   gtk_snapshot_push_rounded_clip()   -> ptx_snapshot_push_rounded_clip()
 *   gtk_snapshot_push_translate()      -> ptx_snapshot_push_translate()
 *   gtk_snapshot_pop()                 -> ptx_snapshot_pop()
 *
 * Two scene flavours exist, because the toolkit has two consumers:
 *
 *   - A GPU scene (ptx_scene_gpu_new()) records commands and is drawn by the
 *     toolkit's renderer root in one shot. Nothing inside it can fail.
 *   - A CPU scene (ptx_scene_cpu_new()) paints immediately into a pixel
 *     surface. It is what ptx_take_screenshot() and the rendering tests use.
 *     Drawing into a CPU scene can fail (allocation); failures are sticky and
 *     reported by ptx_scene_get_error().
 */

#include "ptx_error.h"
#include "ptx_geometry.h"

#include <stdbool.h>

/** PtxScene: a render node tree (GskRenderNode). Opaque. */
typedef struct PtxScene PtxScene;

/** PtxSnapshotState: the states a snapshot can push. */
typedef enum {
    /** Offset all subsequent drawing by a point (gtk_snapshot_translate()). */
    PTX_SNAPSHOT_TRANSLATE,
    /** Clip all subsequent drawing to a rounded rectangle
     *  (gtk_snapshot_push_rounded_clip()). */
    PTX_SNAPSHOT_ROUNDED_CLIP
} PtxSnapshotState;

/**
 * ptx_scene_gpu_new:
 *
 * Creates an empty GPU scene for a toolkit renderer root to fill and draw.
 *
 * Returns: (transfer full) (nullable): a new `PtxScene`, or %NULL when out of
 *   memory. (Nullable because, like the rest of the toolkit, it can fail;
 *   use ptx_scene_cpu_new() when you want a `GError`.)
 *
 * Equivalent of: the `GtkSnapshot` GTK creates per frame
 */
PtxScene *ptx_scene_gpu_new(void);

/**
 * ptx_scene_cpu_new:
 * @width: surface width in pixels
 * @height: surface height in pixels
 * @error: return location for a `PtxError`, or %NULL
 *
 * Creates an empty CPU scene that paints into an opaque pixel surface.
 *
 * Returns: (transfer full) (nullable): a new `PtxScene`, or %NULL on error
 *
 * ptx extension: for screenshots and rendering tests.
 */
PtxScene *ptx_scene_cpu_new(int width, int height, PtxError **error);

/**
 * ptx_scene_free:
 * @scene: (nullable): a `PtxScene`
 *
 * Releases a scene and everything recorded in it.
 *
 * Equivalent of: g_object_unref() on a `GtkSnapshot`
 */
void ptx_scene_free(PtxScene *scene);

/* Drawing commands ---------------------------------------------------- */

/**
 * ptx_snapshot_append_color:
 * @scene: a `PtxScene`
 * @color: the fill colour
 * @bounds: the area to fill
 *
 * Appends a filled rectangle; @color's alpha selects the blend mode, as in
 * GSK (translucent colours composite over what is below).
 *
 * Equivalent of: gtk_snapshot_append_color()
 */
void ptx_snapshot_append_color(PtxScene *scene, const PtxColor *color,
                               const PtxRect *bounds);

/**
 * ptx_snapshot_append_border:
 * @scene: a `PtxScene`
 * @bounds: the rectangle
 * @width: the stroke width in pixels
 * @color: the stroke colour
 *
 * Appends a rectangle outline drawn inside @bounds.
 *
 * Equivalent of: gtk_snapshot_append_border()
 */
void ptx_snapshot_append_border(PtxScene *scene, const PtxRect *bounds,
                                float width, const PtxColor *color);

/**
 * ptx_snapshot_append_colored_text:
 * @scene: a `PtxScene`
 * @layout: the shaped text
 * @color: the text colour; overrides the layout's own colour
 * @x: left edge of the layout, in scene coordinates
 * @y: top edge of the layout, in scene coordinates
 * @width: (out) (optional): return location for the run width
 * @height: (out) (optional): return location for the run height
 *
 * Appends a text run in @color.
 *
 * Equivalent of: gtk_snapshot_append_layout() with a Pango colour attribute
 */
void ptx_snapshot_append_colored_text(PtxScene *scene, PtxLayout *layout,
                                      const PtxColor *color,
                                      float x, float y,
                                      int *width, int *height);

/* State stack --------------------------------------------------------- */

/**
 * ptx_snapshot_push_translate:
 * @scene: a `PtxScene`
 * @dx: horizontal offset
 * @dy: vertical offset
 *
 * Offsets all subsequent drawing until the matching ptx_snapshot_pop().
 *
 * Equivalent of: gtk_snapshot_save() + gtk_snapshot_translate()
 */
void ptx_snapshot_push_translate(PtxScene *scene, float dx, float dy);

/**
 * ptx_snapshot_push_rounded_clip:
 * @scene: a `PtxScene`
 * @rounded: the clip shape
 *
 * Clips all subsequent drawing to @rounded until the matching
 * ptx_snapshot_pop().
 *
 * Equivalent of: gtk_snapshot_push_rounded_clip()
 */
void ptx_snapshot_push_rounded_clip(PtxScene *scene,
                                    const PtxRoundedRect *rounded);

/**
 * ptx_snapshot_pop:
 * @scene: a `PtxScene`
 *
 * Ends the most recent push.
 *
 * Equivalent of: gtk_snapshot_pop()
 */
void ptx_snapshot_pop(PtxScene *scene);

/* Scene queries ------------------------------------------------------- */

/**
 * ptx_scene_sample:
 * @scene: a `PtxScene`
 * @x: x in scene coordinates
 * @y: y in scene coordinates
 *
 * Whether the scene would paint (@x, @y): inside every rounded clip pushed so
 * far and inside some recorded rectangle, in drawing order.
 *
 * Equivalent of: gsk_render_node_hit_test()
 *
 * ptx extension: used to hit-test widgets that draw themselves (the context
 * menu) instead of keeping a parallel rectangle model.
 */
bool ptx_scene_sample(const PtxScene *scene, float x, float y);

/**
 * ptx_scene_get_error:
 * @scene: a `PtxScene`
 *
 * Returns the first error the scene recorded, if any (CPU scenes only).
 *
 * Returns: (transfer none) (nullable): the error, or %NULL
 *
 * ptx extension
 */
const PtxError *ptx_scene_get_error(const PtxScene *scene);

/**
 * ptx_scene_get_pixels:
 * @scene: a CPU `PtxScene`
 * @width: (out) (optional): return location for the surface width
 * @height: (out) (optional): return location for the surface height
 *
 * Exposes the painted pixel buffer for tests and screenshot inspection. The
 * returned pointer is backend-private; code only ever inspects its bytes.
 *
 * ptx extension
 */
void *ptx_scene_get_pixels(PtxScene *scene, int *width, int *height);

#endif /* PTX_SCENE_H */
