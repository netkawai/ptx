#ifndef PTX_GEOMETRY_H
#define PTX_GEOMETRY_H

/*
 * ptx toolkit: geometry and colours.
 *
 * Stands in for the parts of GDK and GSK that the widgets use: a colour with
 * alpha (GdkRGBA), the graphene value types (PtxPoint / PtxSize / PtxRect /
 * PtxRoundedRect) and the helpers that replace GDK's raw drawing calls.
 *
 * Upstream drawing goes `gtk_widget_snapshot()` -> `gtk_snapshot_append_color
 * (snapshot, &color, &bounds)` -> GSK render node; the ptx equivalent is
 * `ptx_snapshot_append_color(PtxScene *)`. See ptx_scene.h for the builder.
 */

#include "ptx_types.h"

#include <stdbool.h>

/**
 * PtxColor:
 * @red: red, 0.0..1.0
 * @green: green, 0.0..1.0
 * @blue: blue, 0.0..1.0
 * @alpha: opacity, 0.0..1.0
 *
 * A colour with alpha.
 *
 * Equivalent of: GdkRGBA
 */
struct PtxColor {
    float red, green, blue, alpha;
};

/**
 * PtxPoint:
 * @x: x
 * @y: y
 *
 * A 2D position.
 *
 * Equivalent of: graphene_point_t
 */
struct PtxPoint {
    float x, y;
};

/**
 * PtxSize:
 * @width: width
 * @height: height
 *
 * A 2D size.
 *
 * Equivalent of: graphene_size_t
 */
struct PtxSize {
    float width, height;
};

/**
 * PtxRect:
 * @origin: top-left corner
 * @size: extent
 *
 * An axis-aligned rectangle.
 *
 * Equivalent of: graphene_rect_t. The field names differ from the call sites
 * of the old float-only struct; use PTX_RECT_INIT() and the helpers below to
 * build and query one.
 */
struct PtxRect {
    PtxPoint origin;
    PtxSize  size;
};

/**
 * PtxRoundedRect:
 * @bounds: the rectangle
 * @corner: radius of the four corners, in the same order as GTK's
 *   CSS `border-radius`: top-left, top-right, bottom-right, bottom-left
 *
 * A rectangle whose corners can be rounded independently.
 *
 * Equivalent of: GskRoundedRect
 */
struct PtxRoundedRect {
    PtxRect bounds;
    PtxSize corner[4];
};

/**
 * PTX_RECT_INIT:
 * @x: x of the top-left corner
 * @y: y of the top-left corner
 * @w: width
 * @h: height
 *
 * Builds a `PtxRect` literal.
 *
 * Equivalent of: GRAPHENE_RECT_INIT()
 */
#define PTX_RECT_INIT(x_, y_, w_, h_) \
    ((PtxRect){ .origin = { (x_), (y_) }, .size = { (w_), (h_) } })

/**
 * PTX_RECT_UNIT:
 * @x: x
 * @y: y
 *
 * A 1x1 `PtxRect` at (@x, @y).
 */
#define PTX_RECT_UNIT(x_, y_) \
    ((PtxRect){ .origin = { (x_), (y_) }, .size = { 1.0f, 1.0f } })

/* Colours ------------------------------------------------------------ */

/**
 * ptx_color_init:
 * @color: a `PtxColor` to fill in
 * @red: red, 0.0..1.0
 * @green: green, 0.0..1.0
 * @blue: blue, 0.0..1.0
 * @alpha: opacity, 0.0..1.0
 *
 * Initializes @color in place.
 *
 * Equivalent of: gdk_rgba_init()
 */
void ptx_color_init(PtxColor *color, float red, float green,
                    float blue, float alpha);

/**
 * ptx_color_from_rgba8:
 * @color: a `PtxColor` to fill in
 * @r: red, 0..255
 * @g: green, 0..255
 * @b: blue, 0..255
 * @a: opacity, 0..255
 *
 * Initializes @color from 8-bit components, the form terminal colours arrive
 * in.
 *
 * ptx extension: GDK parses strings instead; terminals need the 8-bit form.
 */
void ptx_color_from_rgba8(PtxColor *color, uint8_t r, uint8_t g,
                          uint8_t b, uint8_t a);

/**
 * ptx_rgba_to_pixel:
 * @color: a `PtxColor`
 *
 * Packs a `PtxColor` into a 0xRRGGBB value, ignoring alpha. Used for the
 * geometry primitives that want a packed colour.
 *
 * ptx extension
 */
uint32_t ptx_rgba_to_pixel(const PtxColor *color);

/* Rectangles ---------------------------------------------------------- */

/** Equivalent of: graphene_rect_get_x() */
float ptx_rect_get_x(const PtxRect *rect);
/** Equivalent of: graphene_rect_get_y() */
float ptx_rect_get_y(const PtxRect *rect);
/** Equivalent of: graphene_rect_get_width() */
float ptx_rect_get_width(const PtxRect *rect);
/** Equivalent of: graphene_rect_get_height() */
float ptx_rect_get_height(const PtxRect *rect);

/**
 * ptx_rect_contains_point:
 * @rect: a `PtxRect`
 * @x: x in viewport coordinates
 * @y: y in viewport coordinates
 *
 * Whether (@x, @y) lies inside @rect.
 *
 * Equivalent of: graphene_rect_contains_point()
 */
bool ptx_rect_contains_point(const PtxRect *rect, float x, float y);

#endif /* PTX_GEOMETRY_H */
