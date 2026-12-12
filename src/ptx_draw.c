#include "ptx_draw.h"

void ptx_rounded_rect_init(PtxRoundedRect *rounded, float x, float y,
                           float w, float h, float radius) {
    if (!rounded) return;
    rounded->bounds = PTX_RECT_INIT(x, y, w, h);
    for (int i = 0; i < 4; i++)
        rounded->corner[i] = (PtxSize){ radius, radius };
}

void ptx_snapshot_fill_rounded(PtxScene *scene, float x, float y,
                               float w, float h, const PtxCornerRadii *radii,
                               const PtxColor *color) {
    if (!scene || !color || w <= 0.0f || h <= 0.0f) return;

    /* The scene clips with one radius; the Adwaita shapes ptx draws use a
     * uniform radius, so the largest requested corner is the right one. */
    float radius = 0.0f;
    if (radii) {
        radius = radii->top_left;
        if (radii->top_right > radius) radius = radii->top_right;
        if (radii->bottom_right > radius) radius = radii->bottom_right;
        if (radii->bottom_left > radius) radius = radii->bottom_left;
    }

    PtxRoundedRect rounded;
    ptx_rounded_rect_init(&rounded, x, y, w, h, radius);

    ptx_snapshot_push_rounded_clip(scene, &rounded);
    PtxRect bounds = PTX_RECT_INIT(x, y, w, h);
    ptx_snapshot_append_color(scene, color, &bounds);
    ptx_snapshot_pop(scene);
}
