#include "scrollbar.h"
#include "ptx.h"
#include "ptx_draw.h"

#include <stdlib.h>

/* Geometry of the libadwaita scrollbar at 1x scale, in pixels: a 6 px
 * slider centred in the gutter, widening to 9 px while hovered or dragged. */
#define THUMB_WIDTH       6.0f
#define THUMB_WIDTH_HOVER 9.0f
#define THUMB_MARGIN      2.0f

/* A scrollbar owns the adjustment only when it created it (GTK passes the
 * adjustment straight through when the caller supplies one). */
static PtxAdjustment *scrollbar_default_adjustment(void) {
    return ptx_adjustment_new(0.0, 0.0, 0.0, 1.0, 1.0, 0.0);
}

PtxScrollbar *ptx_scrollbar_new(PtxOrientation orientation,
                                PtxAdjustment *adjustment) {
    PtxScrollbar *self = calloc(1, sizeof(*self));
    if (!self) return NULL;

    if (!adjustment) adjustment = scrollbar_default_adjustment();
    ptx_range_init(&self->range, adjustment, orientation);
    return self;
}

void ptx_scrollbar_free(PtxScrollbar *self) {
    free(self);
}

PtxAdjustment *ptx_scrollbar_get_adjustment(PtxScrollbar *self) {
    return ptx_range_get_adjustment(&self->range);
}

void ptx_scrollbar_set_adjustment(PtxScrollbar *self,
                                  PtxAdjustment *adjustment) {
    if (!adjustment) adjustment = scrollbar_default_adjustment();
    ptx_range_set_adjustment(&self->range, adjustment);
    if (self->range.value_changed) self->range.value_changed(&self->range);
}

void ptx_scrollbar_allocate(PtxScrollbar *self, float x, float y,
                            float w, float h) {
    ptx_range_set_allocation(&self->range, x, y, w, h);
}

bool ptx_scrollbar_is_visible(PtxScrollbar *self) {
    PtxAdjustment *adj = ptx_scrollbar_get_adjustment(self);
    return ptx_adjustment_get_upper(adj) - ptx_adjustment_get_lower(adj) >
           ptx_adjustment_get_page_size(adj);
}

bool ptx_scrollbar_is_active(PtxScrollbar *self) {
    return self->hovering || self->dragging;
}

bool ptx_scrollbar_get_slider(PtxScrollbar *self, PtxRect *slider) {
    if (!ptx_scrollbar_is_visible(self)) {
        *slider = PTX_RECT_INIT(0, 0, 0, 0);
        return false;
    }
    float spread = ptx_scrollbar_is_active(self) ? THUMB_WIDTH_HOVER
                                                  : THUMB_WIDTH;
    return ptx_range_slider_geometry(&self->range, spread, NULL, slider);
}

bool ptx_scrollbar_hit(PtxScrollbar *self, float x, float y) {
    return ptx_rect_contains_point(&self->range.allocation, x, y);
}

bool ptx_scrollbar_hit_slider(PtxScrollbar *self, float x, float y) {
    PtxRect slider;
    if (!ptx_scrollbar_get_slider(self, &slider)) return false;
    /* Keep the full gutter width as the grab area: Adwaita widens the slider
     * on hover, so hit-testing the thin idle shape would feel inconsistent. */
    PtxRect a = self->range.allocation;
    return x >= ptx_rect_get_x(&a) && x < ptx_rect_get_x(&a) + ptx_rect_get_width(&a) &&
           y >= ptx_rect_get_y(&slider) &&
           y < ptx_rect_get_y(&slider) + ptx_rect_get_height(&slider);
}

/* Value that a pointer coordinate (y for vertical, x for horizontal) maps to,
 * mirroring GtkRange's coord_to_value(): normalise the coordinate over the
 * distance the slider can travel and flip it for an inverted range. */
static double scrollbar_coord_to_value(PtxScrollbar *self, float coord) {
    PtxRange *range = &self->range;
    bool vertical = ptx_orientable_get_orientation(&range->orientable)
                    == PTX_ORIENTATION_VERTICAL;
    PtxRect a = range->allocation;
    PtxRect slider;
    if (!ptx_range_slider_geometry(range, 0.0f, NULL, &slider)) return 0.0;

    float trough_length = vertical ? ptx_rect_get_height(&a)
                                   : ptx_rect_get_width(&a);
    float slider_length  = vertical ? ptx_rect_get_height(&slider)
                                    : ptx_rect_get_width(&slider);
    float start          = vertical ? ptx_rect_get_y(&a) : ptx_rect_get_x(&a);

    double frac = trough_length == slider_length
                      ? 1.0
                      : (double)(coord - start) / (trough_length - slider_length);
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    if (ptx_range_get_inverted(range)) frac = 1.0 - frac;

    PtxAdjustment *adj = ptx_range_get_adjustment(range);
    return ptx_adjustment_get_lower(adj) +
           frac * (ptx_adjustment_get_upper(adj) -
                   ptx_adjustment_get_lower(adj) -
                   ptx_adjustment_get_page_size(adj));
}

void ptx_scrollbar_click_trough(PtxScrollbar *self, float x, float y) {
    bool vertical = ptx_orientable_get_orientation(&self->range.orientable)
                    == PTX_ORIENTATION_VERTICAL;
    PtxRect slider;
    if (!ptx_scrollbar_get_slider(self, &slider)) return;
    /* A click on the slider itself is a drag, not a page move. */
    if (vertical &&
        y >= ptx_rect_get_y(&slider) &&
        y < ptx_rect_get_y(&slider) + ptx_rect_get_height(&slider))
        return;
    if (!vertical &&
        x >= ptx_rect_get_x(&slider) &&
        x < ptx_rect_get_x(&slider) + ptx_rect_get_width(&slider))
        return;

    /* GtkRange: the click is "forward" when it maps to a value past the
     * current one. Comparing values (rather than the pointer against the
     * slider's screen position) is what makes an inverted range work. */
    double click_value = scrollbar_coord_to_value(self, vertical ? y : x);
    bool forward = click_value > ptx_range_get_value(&self->range);
    ptx_range_move_slider(&self->range, forward ? PTX_SCROLL_PAGE_FORWARD
                                                : PTX_SCROLL_PAGE_BACKWARD);
}

void ptx_scrollbar_drag(PtxScrollbar *self, float start_x, float start_y,
                        float x, float y, double start_value) {
    PtxRect a = self->range.allocation;
    bool vertical = ptx_orientable_get_orientation(&self->range.orientable)
                    == PTX_ORIENTATION_VERTICAL;

    float length = vertical ? ptx_rect_get_height(&a) : ptx_rect_get_width(&a);
    if (length <= 0.0f) return;

    PtxAdjustment *adj = ptx_scrollbar_get_adjustment(self);
    double page = ptx_adjustment_get_page_size(adj);
    double lower = ptx_adjustment_get_lower(adj);
    double upper = ptx_adjustment_get_upper(adj);
    double span = upper - lower;
    if (span <= 0.0) return;

    /* The slider travels `length - slider_size` pixels for `span - page`
     * units of value, so dragging 1:1 tracks the pointer. */
    float slider_size = (float)(length * page / span);
    float travel = length - slider_size;
    if (travel < 1.0f) travel = 1.0f;

    float delta = vertical ? (y - start_y) : (x - start_x);

    /* On an inverted range the slider sits lower for smaller values, so a
     * downward drag has to *decrease* the value. */
    if (ptx_range_get_inverted(&self->range)) delta = -delta;

    /* GtkRange fine-tuning: holding Shift while dragging moves at one tenth
     * of the pointer speed. */
    if (self->fine_tune) delta /= 10.0f;

    double value = start_value + (double)delta * (span - page) / travel;
    ptx_range_set_value(&self->range, value);
}

void ptx_scrollbar_render(PtxScrollbar *self, PtxScene *scene) {
    if (!scene) return;

    /* GtkScrollbar draws nothing when the page covers the whole range; with
     * overlay scrolling Adwaita additionally fades out when idle. ptx keeps
     * it drawn so the gutter never jumps. */
    if (!ptx_scrollbar_is_visible(self)) return;

    /* The slider is a pill as wide as the gutter's thumb; the trough spans
     * only that width too, centred in the gutter. Passing the spread here is
     * what gives the slider its width -- geometry computed with a spread of
     * 0 yields a zero-width slider that would never be seen. */
    float spread = ptx_scrollbar_is_active(self) ? THUMB_WIDTH_HOVER
                                                  : THUMB_WIDTH;
    PtxRect trough, slider;
    if (!ptx_range_slider_geometry(&self->range, spread, &trough, &slider))
        return;

    PtxRect a = self->range.allocation;
    bool active = ptx_scrollbar_is_active(self);
    float cx = ptx_rect_get_x(&a) + ptx_rect_get_width(&a) / 2.0f;

    /* Both the trough and the slider are centred in the gutter: geometry
     * places them at the allocation's left edge, so shift by `cx` here. */
    trough.origin.x = cx - ptx_rect_get_width(&trough) / 2.0f;
    slider.origin.x = cx - ptx_rect_get_width(&slider) / 2.0f;

    /* Trough: nearly transparent, as in Adwaita (it exists for hit-testing). */
    PtxColor trough_color;
    ptx_color_init(&trough_color, 0.0f, 0.0f, 0.0f, 25.0f / 255.0f);
    ptx_snapshot_append_color(scene, &trough_color, &trough);

    /* Slider: a translucent pill, thicker while active. */
    PtxColor slider_color;
    ptx_color_init(&slider_color, 120.0f / 255.0f, 120.0f / 255.0f,
                   120.0f / 255.0f, active ? 210.0f / 255.0f
                                           : 140.0f / 255.0f);
    float sw = ptx_rect_get_width(&slider);
    float sh = ptx_rect_get_height(&slider) - THUMB_MARGIN * 2.0f;
    if (sh < 2.0f) sh = 2.0f;

    PtxCornerRadii radii = { sw / 2.0f, sw / 2.0f, sw / 2.0f, sw / 2.0f };
    ptx_snapshot_fill_rounded(scene,
                              ptx_rect_get_x(&slider),
                              ptx_rect_get_y(&slider) + THUMB_MARGIN,
                              sw, sh, &radii, &slider_color);
}
