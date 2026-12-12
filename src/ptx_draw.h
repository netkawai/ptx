#ifndef PTX_DRAW_H
#define PTX_DRAW_H

/*
 * ptx toolkit: path and rounded-rectangle helpers.
 *
 * Stands in for the GSK helpers the Adwaita stylesheet relies on
 * (`gtk_snapshot_push_rounded_clip()` and caïro paths).    Widgets build their
 * shape here and append it to a `PtxScene`; nothing in this header names the
 * backend.
 */

#include "ptx_scene.h"

/** The corner radii of a `PtxRoundedRect`, in gtk_css border-radius order. */
typedef struct {
    float top_left;
    float top_right;
    float bottom_right;
    float bottom_left;
} PtxCornerRadii;

/**
 * ptx_rounded_rect_init:
 * @rounded: a `PtxRoundedRect` to fill in
 * @x: left edge
 * @y: top edge
 * @w: width
 * @h: height
 * @radius: the radius of every corner
 *
 * Makes a rectangle with uniform rounded corners.
 *
 * Equivalent of: graphene_rect_init() + gsk_rounded_rect_init_from_rect()
 */
void ptx_rounded_rect_init(PtxRoundedRect *rounded, float x, float y,
                           float w, float h, float radius);

/**
 * ptx_snapshot_fill_rounded:
 * @scene: a `PtxScene`
 * @x: left edge
 * @y: top edge
 * @w: width
 * @h: height
 * @radii: corner radii
 * @color: fill colour
 *
 * Fills a rounded rectangle. The radius never exceeds half of the shorter
 * side (GTK's `min-width/2` clamp).
 *
 * Equivalent of: gtk_snapshot_push_rounded_clip() + a colour node + pop
 */
void ptx_snapshot_fill_rounded(PtxScene *scene, float x, float y,
                               float w, float h, const PtxCornerRadii *radii,
                               const PtxColor *color);

#endif /* PTX_DRAW_H */
