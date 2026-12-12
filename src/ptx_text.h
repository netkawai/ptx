#ifndef PTX_TEXT_H
#define PTX_TEXT_H

/*
 * ptx toolkit: text layout.
 *
 *   PangoFontMap            -> ptx_text_init() (the global face catalog)
 *   PangoFont + PangoContext-> PtxFont
 *   PangoLayout             -> PtxLayout (ptx_text_get_layout())
 *   pango_layout_set_text() -> ptx_layout_set_text()
 *   pango_layout_get_pixel_size() -> ptx_layout_get_pixel_size()
 */

#include "ptx_error.h"
#include "ptx_geometry.h"
#include "ptx_scene.h"

#include <stdbool.h>
#include <stddef.h>

/** PtxLayout: an opaque text layout. Opaque. */
struct PtxLayout;

/**
 * ptx_text_init:
 * @error: return location for a `PtxError`, or %NULL
 *
 * Initializes the global font machinery. Must be called once, after the
 * application is created and before ptx_font_new(). Safe to call again.
 *
 * Returns: %TRUE on success
 *
 * Equivalent of: pango_cairo_update_context() with the default font map; in
 * GTK it happens inside gtk_init().
 */
bool ptx_text_init(PtxError **error);

/**
 * ptx_text_shutdown:
 *
 * Releases the global font machinery. Safe to call if ptx_text_init() was
 * never called.
 *
 * ptx extension
 */
void ptx_text_shutdown(void);

/**
 * ptx_font_new:
 * @font_file: path to a font file
 * @size: pixel size
 * @error: return location for a `PtxError`, or %NULL
 *
 * Loads one face at one size.
 *
 * Returns: (transfer full) (nullable): the new font, or %NULL on error
 *
 * Equivalent of: pango_font_description_from_string() +
 * pango_font_map_load_font()
 */
void *ptx_font_new(const char *font_file, float size, PtxError **error);

/**
 * ptx_font_free:
 * @font: (nullable): a font returned by ptx_font_new()
 *
 * Releases a font. Layouts created from it must be freed first.
 *
 * Equivalent of: g_object_unref() on a `PangoFont`
 */
void ptx_font_free(void *font);

/**
 * ptx_text_get_layout:
 * @text: a UTF-8 string
 * @length: its length, or -1 to use strlen()
 * @font: the font to shape with
 *
 * Lays out @text with @font.
 *
 * Returns: (transfer full) (nullable): a new layout, or %NULL when out of
 *   memory
 *
 * Equivalent of: pango_layout_new() + pango_layout_set_text()
 */
PtxLayout *ptx_text_get_layout(const char *text, int length, void *font);

/**
 * ptx_layout_set_text:
 * @layout: a `PtxLayout`
 * @text: a UTF-8 string
 * @length: its length, or -1 to use strlen()
 *
 * Equivalent of: pango_layout_set_text()
 */
void ptx_layout_set_text(PtxLayout *layout, const char *text, int length);

/**
 * ptx_layout_get_pixel_size:
 * @layout: a `PtxLayout`
 * @width: (out) (optional): return location for the width
 * @height: (out) (optional): return location for the height
 *
 * Gets the layout's logical size, rounded up to whole pixels.
 *
 * Equivalent of: pango_layout_get_pixel_size()
 */
void ptx_layout_get_pixel_size(PtxLayout *layout, int *width, int *height);

/**
 * ptx_layout_free:
 * @layout: (nullable): a layout
 *
 * Equivalent of: g_object_unref() on a `PangoLayout`
 */
void ptx_layout_free(PtxLayout *layout);

#endif /* PTX_TEXT_H */
