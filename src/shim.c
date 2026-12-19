/*
 * ptx toolkit backend.
 *
 * This is the only file in ptx that includes the vendor headers. It
 * implements every ptx_* function declared in ptx.h, so high-level code is
 * written against GTK4/libadwaita semantics and the backend can be replaced
 * by changing this file alone. *
 * Each ptx_* function maps one-to-one onto the upstream call it ports, so a
 * future swap to the real libraries is mechanical:
 *
 *   ptx_error_*                   GError
 *   ptx_mutex_*                   GMutex
 *   ptx_thread_*                  GThread
 *   ptx_usleep                    g_usleep
 *   ptx_get_monotonic_time        g_get_monotonic_time
 *   ptx_bytes_*                   GBytes
 *   ptx_io_*                      GIOStream / g_unix_output_stream
 *   ptx_clipboard_*               GdkClipboard
 *   ptx_input_get_modifier_state  gdk_device_get_modifier_state
 *   ptx_application_*             GtkApplication / GtkApplicationWindow
 *   ptx_main_context_*            GMainContext
 *   ptx_source_*                  GSource
 *   ptx_snapshot_*                GtkSnapshot
 *   ptx_scene_free                g_object_unref (GskRenderNode)
 *   ptx_text_* / ptx_layout_*     Pango
 */

#define _POSIX_C_SOURCE 200809L

#include "ptx.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* PtxError                                                            */
/* ------------------------------------------------------------------ */

struct PtxError {
    PtxErrorDomain domain;
    char          *message;
};

PtxError *ptx_error_new(PtxErrorDomain domain, const char *message) {
    PtxError *error = calloc(1, sizeof(*error));
    if (!error) return NULL;
    error->domain = domain;
    error->message = strdup(message ? message : "");
    if (!error->message) { free(error); return NULL; }
    return error;
}

void ptx_error_free(PtxError *error) {
    if (!error) return;
    free(error->message);
    free(error);
}

PtxErrorDomain ptx_error_get_domain(const PtxError *error) {
    return error ? error->domain : PTX_ERROR_DOMAIN_CORE;
}

const char *ptx_error_get_message(const PtxError *error) {
    return error ? error->message : "";
}

static void set_error(PtxError **error, PtxErrorDomain domain,
                      const char *message) {
    if (error && !*error) *error = ptx_error_new(domain, message);
}

/* ------------------------------------------------------------------ */
/* Colours and rectangles                                              */
/* ------------------------------------------------------------------ */

void ptx_color_init(PtxColor *color, float red, float green,
                    float blue, float alpha) {
    if (!color) return;
    color->red = red;
    color->green = green;
    color->blue = blue;
    color->alpha = alpha;
}

void ptx_color_from_rgba8(PtxColor *color, uint8_t r, uint8_t g,
                          uint8_t b, uint8_t a) {
    ptx_color_init(color, r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
}

uint32_t ptx_rgba_to_pixel(const PtxColor *color) {
    if (!color) return 0;
    uint32_t r = (uint32_t)(color->red * 255.0f + 0.5f) & 0xFF;
    uint32_t g = (uint32_t)(color->green * 255.0f + 0.5f) & 0xFF;
    uint32_t b = (uint32_t)(color->blue * 255.0f + 0.5f) & 0xFF;
    return (r << 16) | (g << 8) | b;
}

float ptx_rect_get_x(const PtxRect *rect)      { return rect ? rect->origin.x : 0.0f; }
float ptx_rect_get_y(const PtxRect *rect)      { return rect ? rect->origin.y : 0.0f; }
float ptx_rect_get_width(const PtxRect *rect)  { return rect ? rect->size.width : 0.0f; }
float ptx_rect_get_height(const PtxRect *rect) { return rect ? rect->size.height : 0.0f; }

bool ptx_rect_contains_point(const PtxRect *rect, float x, float y) {
    if (!rect) return false;
    return x >= rect->origin.x && x < rect->origin.x + rect->size.width &&
           y >= rect->origin.y && y < rect->origin.y + rect->size.height;
}

/* ------------------------------------------------------------------ */
/* Fonts and layouts (Pango)                                           */
/* ------------------------------------------------------------------ */

/* The engine layouts are measured against; also used to draw text nodes. */
static TTF_TextEngine *g_text_engine;
static bool            g_text_ready;

struct PtxLayout {
    TTF_Font *font;
    char     *text;
    int       length;
    int       width, height;
};

bool ptx_text_init(PtxError **error) {
    if (g_text_ready) return true;
    if (!TTF_Init()) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return false;
    }
    g_text_ready = true;
    return true;
}

void ptx_text_shutdown(void) {
    if (g_text_engine) {
        TTF_DestroyRendererTextEngine(g_text_engine);
        g_text_engine = NULL;
    }
    if (g_text_ready) {
        TTF_Quit();
        g_text_ready = false;
    }
}

/* Installed by ptx_application_add_window() once the renderer exists. */
static void text_engine_install(TTF_TextEngine *engine) {
    g_text_engine = engine;
}

void *ptx_font_new(const char *font_file, float size, PtxError **error) {
    if (!g_text_engine) {
        set_error(error, PTX_ERROR_DOMAIN_FONT,
                  "No application renderer to shape text with");
        return NULL;
    }
    TTF_Font *font = TTF_OpenFont(font_file, size);
    if (!font) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return NULL;
    }
    return font;
}

void ptx_font_free(void *font) {
    if (font) TTF_CloseFont((TTF_Font *)font);
}

static void layout_measure(PtxLayout *layout) {
    TTF_GetStringSize(layout->font, layout->text, 0,
                      &layout->width, &layout->height);
}

PtxLayout *ptx_text_get_layout(const char *text, int length, void *font) {
    if (!text || !font || !g_text_engine) return NULL;
    if (length < 0) length = (int)strlen(text);

    PtxLayout *layout = calloc(1, sizeof(*layout));
    if (!layout) return NULL;
    layout->text = malloc((size_t)length + 1);
    if (!layout->text) { free(layout); return NULL; }
    memcpy(layout->text, text, (size_t)length);
    layout->text[length] = '\0';
    layout->length = length;
    layout->font = font;
    layout_measure(layout);
    return layout;
}

void ptx_layout_set_text(PtxLayout *layout, const char *text, int length) {
    if (!layout || !text) return;
    if (length < 0) length = (int)strlen(text);
    char *copy = malloc((size_t)length + 1);
    if (!copy) return;
    memcpy(copy, text, (size_t)length);
    copy[length] = '\0';
    free(layout->text);
    layout->text = copy;
    layout->length = length;
    layout_measure(layout);
}

void ptx_layout_get_pixel_size(PtxLayout *layout, int *width, int *height) {
    if (width) *width = layout ? layout->width : 0;
    if (height) *height = layout ? layout->height : 0;
}

void ptx_layout_free(PtxLayout *layout) {
    if (!layout) return;
    free(layout->text);
    free(layout);
}

/* ------------------------------------------------------------------ */
/* PtxScene (GtkSnapshot / GskRenderNode)                              */
/* ------------------------------------------------------------------ */

typedef enum {
    PTX_CMD_COLOR,
    PTX_CMD_BORDER,
    PTX_CMD_TEXT
} PtxCmdKind;

typedef struct {
    PtxCmdKind kind;
    PtxRect    bounds;      /* colour and border */
    PtxColor   color;
    float      width;       /* border */
    TTF_Font  *font;        /* text */
    char      *text;        /* text, owned */
    float      x, y;        /* text origin */
} PtxCmd;

typedef struct {
    PtxSnapshotState state;
    float            x, y;  /* translate offset, or clip origin */
    float            w, h;  /* clip size (rounded clip only) */
    float            radius;
} PtxPush;

struct PtxScene {
    bool            gpu;
    SDL_Renderer   *renderer;   /* CPU scenes only, owned */
    SDL_Surface    *surface;    /* CPU scenes only, owned */
    TTF_TextEngine *engine;     /* CPU scenes only, owned */
    int             width, height;

    PtxPush        *stack;
    int             depth;
    int             cap_stack;

    PtxCmd         *cmds;
    size_t          n_cmds;
    size_t          cap_cmds;

    PtxError       *error;
};

PtxScene *ptx_scene_gpu_new(void) {
    PtxScene *scene = calloc(1, sizeof(*scene));
    if (!scene) return NULL;
    scene->gpu = true;
    return scene;
}

PtxScene *ptx_scene_cpu_new(int width, int height, PtxError **error) {
    PtxScene *scene = calloc(1, sizeof(*scene));
    if (!scene) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER, "Out of memory");
        return NULL;
    }
    if (width < 1) width = 1;
    if (height < 1) height = 1;

    scene->surface = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_RGBA32);
    scene->renderer = scene->surface
                          ? SDL_CreateSoftwareRenderer(scene->surface) : NULL;
    scene->engine = scene->renderer
                        ? TTF_CreateRendererTextEngine(scene->renderer) : NULL;
    if (!scene->surface || !scene->renderer || !scene->engine) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER, SDL_GetError());
        if (scene->engine) TTF_DestroyRendererTextEngine(scene->engine);
        if (scene->renderer) SDL_DestroyRenderer(scene->renderer);
        if (scene->surface) SDL_DestroySurface(scene->surface);
        free(scene);
        return NULL;
    }
    scene->width = width;
    scene->height = height;
    return scene;
}

static void scene_fail(PtxScene *scene, const char *message) {
    if (scene && !scene->error)
        scene->error = ptx_error_new(PTX_ERROR_DOMAIN_RENDERER, message);
}

void ptx_scene_free(PtxScene *scene) {
    if (!scene) return;
    for (size_t i = 0; i < scene->n_cmds; i++) free(scene->cmds[i].text);
    if (scene->engine) TTF_DestroyRendererTextEngine(scene->engine);
    if (scene->renderer) SDL_DestroyRenderer(scene->renderer);
    if (scene->surface) SDL_DestroySurface(scene->surface);
    free(scene->stack);
    free(scene->cmds);
    ptx_error_free(scene->error);
    free(scene);
}

const PtxError *ptx_scene_get_error(const PtxScene *scene) {
    return scene ? scene->error : NULL;
}

void *ptx_scene_get_pixels(PtxScene *scene, int *width, int *height) {
    if (width) *width = scene ? scene->width : 0;
    if (height) *height = scene ? scene->height : 0;
    if (!scene) return NULL;
    /* A software renderer batches its commands; flush so the surface the
     * caller inspects already holds every pixel that was drawn. */
    if (scene->renderer) SDL_FlushRenderer(scene->renderer);
    return scene->surface;
}

static void scene_push(PtxScene *scene, PtxPush push) {
    if (scene->depth == scene->cap_stack) {
        int cap = scene->cap_stack ? scene->cap_stack * 2 : 8;
        void *tmp = realloc(scene->stack, (size_t)cap * sizeof(*scene->stack));
        if (!tmp) return;
        scene->stack = tmp;
        scene->cap_stack = cap;
    }
    scene->stack[scene->depth++] = push;
}

static bool scene_record(PtxScene *scene, PtxCmd cmd) {
    if (scene->n_cmds == scene->cap_cmds) {
        size_t cap = scene->cap_cmds ? scene->cap_cmds * 2 : 64;
        void *tmp = realloc(scene->cmds, cap * sizeof(*scene->cmds));
        if (!tmp) return false;
        scene->cmds = tmp;
        scene->cap_cmds = cap;
    }
    scene->cmds[scene->n_cmds++] = cmd;
    return true;
}

static void scene_translation(const PtxScene *scene, float *dx, float *dy) {
    *dx = 0.0f;
    *dy = 0.0f;
    for (int i = 0; i < scene->depth; i++) {
        if (scene->stack[i].state == PTX_SNAPSHOT_TRANSLATE) {
            *dx += scene->stack[i].x;
            *dy += scene->stack[i].y;
        }
    }
}

/* Rounding of the innermost open clip, or 0 when drawing unclipped. */
static float scene_clip_radius(const PtxScene *scene) {
    for (int i = scene->depth - 1; i >= 0; i--)
        if (scene->stack[i].state == PTX_SNAPSHOT_ROUNDED_CLIP)
            return scene->stack[i].radius;
    return 0.0f;
}

static void set_sdl_color(SDL_Renderer *renderer, const PtxColor *color) {
    uint8_t r = (uint8_t)(color->red * 255.0f + 0.5f);
    uint8_t g = (uint8_t)(color->green * 255.0f + 0.5f);
    uint8_t b = (uint8_t)(color->blue * 255.0f + 0.5f);
    uint8_t a = (uint8_t)(color->alpha * 255.0f + 0.5f);
    SDL_SetRenderDrawBlendMode(renderer,
                               a < 255 ? SDL_BLENDMODE_BLEND
                                       : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
}

/* Fill a rectangle with rounded corners. SDL has no such primitive; GTK
 * draws these as GSK rounded-clip nodes. Kept private to the backend. */
static void fill_rounded(SDL_Renderer *renderer, SDL_FRect rect, float radius) {
    if (rect.w <= 0.0f || rect.h <= 0.0f) return;
    float half = (rect.w < rect.h ? rect.w : rect.h) / 2.0f;
    if (radius > half) radius = half;
    if (radius <= 0.5f) {
        SDL_RenderFillRect(renderer, &rect);
        return;
    }

    SDL_FRect body = { rect.x, rect.y + radius, rect.w,
                       rect.h - radius * 2.0f };
    if (body.h > 0.0f) SDL_RenderFillRect(renderer, &body);

    int rows = (int)(radius + 0.5f);
    for (int i = 0; i < rows; i++) {
        float dy = radius - (float)i - 0.5f;
        float sq = radius * radius - dy * dy;
        float inset = radius - (sq > 0.0f ? SDL_sqrtf(sq) : 0.0f);
        SDL_FRect top = { rect.x + inset, rect.y + (float)i,
                          rect.w - inset * 2.0f, 1.0f };
        SDL_FRect bottom = { top.x, rect.y + rect.h - (float)i - 1.0f,
                             top.w, 1.0f };
        if (top.w > 0.0f) SDL_RenderFillRect(renderer, &top);
        if (bottom.w > 0.0f) SDL_RenderFillRect(renderer, &bottom);
    }
}

/* Draws one recorded text node with the given engine. */
static void draw_text_cmd(TTF_TextEngine *engine, const PtxCmd *cmd) {
    if (!engine) return;
    TTF_Text *text = TTF_CreateText(engine, cmd->font, cmd->text, 0);
    if (!text) return;
    TTF_SetTextColor(text,
                     (Uint8)(cmd->color.red * 255.0f + 0.5f),
                     (Uint8)(cmd->color.green * 255.0f + 0.5f),
                     (Uint8)(cmd->color.blue * 255.0f + 0.5f),
                     (Uint8)(cmd->color.alpha * 255.0f + 0.5f));
    TTF_DrawRendererText(text, cmd->x, cmd->y);
    TTF_DestroyText(text);
}

static void draw_scene(SDL_Renderer *renderer, TTF_TextEngine *engine,
                       const PtxScene *scene) {
    for (size_t i = 0; i < scene->n_cmds; i++) {
        const PtxCmd *cmd = &scene->cmds[i];
        switch (cmd->kind) {
        case PTX_CMD_COLOR: {
            set_sdl_color(renderer, &cmd->color);
            SDL_FRect rect = { cmd->bounds.origin.x, cmd->bounds.origin.y,
                               cmd->bounds.size.width,
                               cmd->bounds.size.height };
            SDL_RenderFillRect(renderer, &rect);
            break;
        }
        case PTX_CMD_BORDER: {
            set_sdl_color(renderer, &cmd->color);
            float x = cmd->bounds.origin.x, y = cmd->bounds.origin.y;
            float w = cmd->bounds.size.width, h = cmd->bounds.size.height;
            SDL_FRect bars[4] = {
                { x, y, w, cmd->width },
                { x, y + h - cmd->width, w, cmd->width },
                { x, y + cmd->width, cmd->width, h - cmd->width * 2.0f },
                { x + w - cmd->width, y + cmd->width, cmd->width,
                  h - cmd->width * 2.0f },
            };
            for (int b = 0; b < 4; b++)
                if (bars[b].w > 0.0f && bars[b].h > 0.0f)
                    SDL_RenderFillRect(renderer, &bars[b]);
            break;
        }
        case PTX_CMD_TEXT:
            draw_text_cmd(engine, cmd);
            break;
        }
    }
}

static void scene_append_text(PtxScene *scene, TTF_Font *font,
                              const char *text, const PtxColor *color,
                              float x, float y) {
    if (scene->gpu) {
        char *copy = text ? strdup(text) : NULL;
        if (!copy) {
            scene_fail(scene, "Out of memory recording a scene node");
            return;
        }
        if (!scene_record(scene, (PtxCmd){ .kind = PTX_CMD_TEXT,
                                           .font = font,
                                           .text = copy,
                                           .color = *color,
                                           .x = x, .y = y })) {
            free(copy);
            scene_fail(scene, "Out of memory recording a scene node");
        }
        return;
    }

    /* CPU scenes paint immediately: render the text straight away. */
    if (!scene->engine) { scene_fail(scene, "Scene has no text engine"); return; }
    TTF_Text *t = TTF_CreateText(scene->engine, font, text, 0);
    if (!t) { scene_fail(scene, SDL_GetError()); return; }
    TTF_SetTextColor(t,
                     (Uint8)(color->red * 255.0f + 0.5f),
                     (Uint8)(color->green * 255.0f + 0.5f),
                     (Uint8)(color->blue * 255.0f + 0.5f),
                     (Uint8)(color->alpha * 255.0f + 0.5f));
    if (!TTF_DrawRendererText(t, x, y)) scene_fail(scene, SDL_GetError());
    TTF_DestroyText(t);
}

void ptx_snapshot_append_color(PtxScene *scene, const PtxColor *color,
                               const PtxRect *bounds) {
    if (!scene || !color || !bounds) return;

    float dx, dy;
    scene_translation(scene, &dx, &dy);
    PtxRect moved = *bounds;
    moved.origin.x += dx;
    moved.origin.y += dy;

    if (scene->gpu) {
        if (!scene_record(scene, (PtxCmd){ .kind = PTX_CMD_COLOR,
                                           .bounds = moved,
                                           .color = *color }))
            scene_fail(scene, "Out of memory recording a scene node");
        return;
    }

    SDL_FRect rect = { moved.origin.x, moved.origin.y,
                       moved.size.width, moved.size.height };
    set_sdl_color(scene->renderer, color);
    float radius = scene_clip_radius(scene);
    if (radius > 0.0f)
        fill_rounded(scene->renderer, rect, radius);
    else
        SDL_RenderFillRect(scene->renderer, &rect);
}

void ptx_snapshot_append_border(PtxScene *scene, const PtxRect *bounds,
                                float width, const PtxColor *color) {
    if (!scene || !color || !bounds || width <= 0.0f) return;

    float dx, dy;
    scene_translation(scene, &dx, &dy);
    PtxRect moved = *bounds;
    moved.origin.x += dx;
    moved.origin.y += dy;

    if (scene->gpu) {
        if (!scene_record(scene, (PtxCmd){ .kind = PTX_CMD_BORDER,
                                           .bounds = moved,
                                           .color = *color,
                                           .width = width }))
            scene_fail(scene, "Out of memory recording a scene node");
        return;
    }

    set_sdl_color(scene->renderer, color);
    float x = moved.origin.x, y = moved.origin.y;
    float w = moved.size.width, h = moved.size.height;
    SDL_FRect bars[4] = {
        { x, y, w, width },
        { x, y + h - width, w, width },
        { x, y + width, width, h - width * 2.0f },
        { x + w - width, y + width, width, h - width * 2.0f },
    };
    for (int i = 0; i < 4; i++)
        if (bars[i].w > 0.0f && bars[i].h > 0.0f)
            SDL_RenderFillRect(scene->renderer, &bars[i]);
}

void ptx_snapshot_append_colored_text(PtxScene *scene, PtxLayout *layout,
                                      const PtxColor *color,
                                      float x, float y,
                                      int *width, int *height) {
    if (width) *width = layout ? layout->width : 0;
    if (height) *height = layout ? layout->height : 0;
    if (!scene || !layout || !layout->text) return;

    float dx, dy;
    scene_translation(scene, &dx, &dy);
    if (!color) return;
    scene_append_text(scene, layout->font, layout->text, color, x + dx, y + dy);
}

void ptx_snapshot_push_translate(PtxScene *scene, float dx, float dy) {
    if (!scene) return;
    scene_push(scene, (PtxPush){ .state = PTX_SNAPSHOT_TRANSLATE,
                                 .x = dx, .y = dy });
}

void ptx_snapshot_push_rounded_clip(PtxScene *scene,
                                    const PtxRoundedRect *rounded) {
    if (!scene || !rounded) return;
    scene_push(scene, (PtxPush){
        .state = PTX_SNAPSHOT_ROUNDED_CLIP,
        .x = rounded->bounds.origin.x,
        .y = rounded->bounds.origin.y,
        .w = rounded->bounds.size.width,
        .h = rounded->bounds.size.height,
        .radius = rounded->corner[0].width,
    });
}

void ptx_snapshot_pop(PtxScene *scene) {
    if (scene && scene->depth > 0) scene->depth--;
}

static bool inside_rounded(float x, float y, float x0, float y0,
                           float x1, float y1, float radius) {
    if (x < x0 || x >= x1 || y < y0 || y >= y1) return false;
    if (radius <= 0.5f) return true;
    float cx = (x0 + x1) / 2.0f, cy = (y0 + y1) / 2.0f;
    float dx = 0.0f, dy = 0.0f;
    if (x < cx && x < x0 + radius) dx = x0 + radius - x;
    if (x > cx && x > x1 - radius) dx = x - (x1 - radius);
    if (y < cy && y < y0 + radius) dy = y0 + radius - y;
    if (y > cy && y > y1 - radius) dy = y - (y1 - radius);
    return dx * dx + dy * dy <= radius * radius;
}

bool ptx_scene_sample(const PtxScene *scene, float x, float y) {
    if (!scene) return false;

    /* Honour every open clip, then accept if any node covers the point. */
    for (int i = scene->depth - 1; i >= 0; i--) {
        const PtxPush *push = &scene->stack[i];
        if (push->state != PTX_SNAPSHOT_ROUNDED_CLIP) continue;
        if (!inside_rounded(x, y, push->x, push->y,
                            push->x + push->w, push->y + push->h,
                            push->radius))
            return false;
    }

    for (size_t i = scene->n_cmds; i-- > 0;)
        if (ptx_rect_contains_point(&scene->cmds[i].bounds, x, y)) return true;
    return false;
}

/* ------------------------------------------------------------------ */
/* GMutex                                                              */
/* ------------------------------------------------------------------ */

struct PtxMutex {
    SDL_Mutex *mutex;
};

PtxMutex *ptx_mutex_new(void) {
    PtxMutex *self = calloc(1, sizeof(*self));
    if (!self) return NULL;
    self->mutex = SDL_CreateMutex();
    if (!self->mutex) { free(self); return NULL; }
    return self;
}

void ptx_mutex_free(PtxMutex *mutex) {
    if (!mutex) return;
    SDL_DestroyMutex(mutex->mutex);
    free(mutex);
}

void ptx_mutex_lock(PtxMutex *mutex) {
    if (mutex) SDL_LockMutex(mutex->mutex);
}

void ptx_mutex_unlock(PtxMutex *mutex) {
    if (mutex) SDL_UnlockMutex(mutex->mutex);
}

/* ------------------------------------------------------------------ */
/* GThread and scheduling                                              */
/* ------------------------------------------------------------------ */

struct PtxThread {
    SDL_Thread *thread;
};

static uint64_t g_main_thread_id;

PtxThread *ptx_thread_new(const char *name, PtxThreadFunc func,
                          void *user_data) {
    PtxThread *self = calloc(1, sizeof(*self));
    if (!self) return NULL;
    self->thread = SDL_CreateThread((SDL_ThreadFunction)func,
                                    name ? name : "ptx", user_data);
    if (!self->thread) { free(self); return NULL; }
    return self;
}

void ptx_thread_join(PtxThread *thread) {
    if (!thread) return;
    SDL_WaitThread(thread->thread, NULL);
    free(thread);
}

bool ptx_thread_is_main_thread(void) {
    return (uint64_t)SDL_GetCurrentThreadID() == g_main_thread_id;
}

void ptx_usleep(uint64_t useconds) {
    SDL_Delay((uint32_t)((useconds + 999) / 1000));
}

int64_t ptx_get_monotonic_time(void) {
    return (int64_t)SDL_GetTicksNS() / 1000;
}

/* ------------------------------------------------------------------ */
/* GBytes                                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    size_t        size;
    unsigned char data[];
} PtxBytes;

void *ptx_bytes_new(const void *data, size_t size) {
    PtxBytes *bytes = malloc(sizeof(*bytes) + size + 1);
    if (!bytes) return NULL;
    bytes->size = size;
    if (size && data) memcpy(bytes->data, data, size);
    bytes->data[size] = 0;
    return bytes;
}

const void *ptx_bytes_get_data(const void *bytes, size_t *size) {
    const PtxBytes *b = bytes;
    if (size) *size = b ? b->size : 0;
    return b ? b->data : NULL;
}

void ptx_bytes_unref(void *bytes) {
    free(bytes);
}

/* ------------------------------------------------------------------ */
/* Pipes and descriptors (GIOStream)                                   */
/* ------------------------------------------------------------------ */

bool ptx_io_open_pipe(int *read_fd, int *write_fd) {
    int fds[2];
    if (pipe(fds) != 0) return false;
    for (int i = 0; i < 2; i++) {
        fcntl(fds[i], F_SETFL, fcntl(fds[i], F_GETFL, 0) | O_NONBLOCK);
        fcntl(fds[i], F_SETFD, FD_CLOEXEC);
    }
    if (read_fd) *read_fd = fds[0];
    if (write_fd) *write_fd = fds[1];
    return true;
}

int ptx_io_open(const char *host, PtxError **error) {
    int fd = open(host, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd < 0) set_error(error, PTX_ERROR_DOMAIN_IO, strerror(errno));
    return fd;
}

void ptx_io_close(int fd) {
    if (fd >= 0) close(fd);
}

void ptx_io_set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags != -1) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

bool ptx_io_set_winsize(int fd, int rows, int cols, int width_px,
                        int height_px) {
    struct winsize ws = {
        .ws_row = (unsigned short)rows,
        .ws_col = (unsigned short)cols,
        .ws_xpixel = (unsigned short)width_px,
        .ws_ypixel = (unsigned short)height_px,
    };
    return ioctl(fd, TIOCSWINSZ, &ws) == 0;
}

void *ptx_io_read(int fd, size_t max) {
    PtxBytes *bytes = malloc(sizeof(*bytes) + max + 1);
    if (!bytes) return NULL;

    ssize_t n;
    do {
        n = read(fd, bytes->data, max);
    } while (n < 0 && errno == EINTR);

    if (n <= 0) { free(bytes); return NULL; }
    bytes->size = (size_t)n;
    bytes->data[n] = 0;
    return bytes;
}

size_t ptx_io_write_all(int fd, const void *data, size_t size) {
    const char *p = data;
    size_t written = 0;
    int eagain = 0;
    while (written < size) {
        ssize_t n = write(fd, p + written, size - written);
        if (n > 0) { written += (size_t)n; eagain = 0; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            /* A serial peer or child may be slow, but if it never drains
             * (gone, or the feed is not running) give up instead of
             * spinning forever. ~5 s with 1 ms backoff. */
            if (++eagain > 5000) break;
            ptx_usleep(1000);
            continue;
        }
        break;
    }
    return written;
}

/* ------------------------------------------------------------------ */
/* GdkClipboard                                                        */
/* ------------------------------------------------------------------ */

struct PtxClipboard {
    bool primary;
};

static PtxClipboard g_clipboard_default = { .primary = false };
static PtxClipboard g_clipboard_primary = { .primary = true };

PtxClipboard *ptx_clipboard_get_default(void) { return &g_clipboard_default; }
PtxClipboard *ptx_clipboard_get_primary(void) { return &g_clipboard_primary; }

void *ptx_clipboard_get_content(PtxClipboard *clipboard) {
    char *text = (clipboard && clipboard->primary)
                     ? SDL_GetPrimarySelectionText()
                     : SDL_GetClipboardText();
    if (!text) return NULL;
    void *bytes = ptx_bytes_new(text, strlen(text));
    SDL_free(text);
    return bytes;
}

bool ptx_clipboard_set_content(PtxClipboard *clipboard, const char *text) {
    if (!text) text = "";
    if (clipboard && clipboard->primary)
        return SDL_SetPrimarySelectionText(text);
    return SDL_SetClipboardText(text);
}

/* Map an SDL3 keycode (SDLK_*) onto the abstract, GDK-style PTX_KEY_* the
 * application switches on.  Returns 0 for keys ptx does not interpret; those
 * arrive as typed text through PTX_EVENT_TEXT instead. */
static uint32_t translate_key(SDL_Keycode key) {
    switch (key) {
        case SDLK_ESCAPE:    return PTX_KEY_ESCAPE;
        case SDLK_RETURN:    return PTX_KEY_RETURN;
        case SDLK_KP_ENTER:  return PTX_KEY_KP_ENTER;
        case SDLK_BACKSPACE: return PTX_KEY_BACKSPACE;
        case SDLK_TAB:       return PTX_KEY_TAB;
        case SDLK_SPACE:     return PTX_KEY_SPACE;
        case SDLK_UP:        return PTX_KEY_UP;
        case SDLK_DOWN:      return PTX_KEY_DOWN;
        case SDLK_LEFT:      return PTX_KEY_LEFT;
        case SDLK_RIGHT:     return PTX_KEY_RIGHT;
        case SDLK_HOME:      return PTX_KEY_HOME;
        case SDLK_END:       return PTX_KEY_END;
        case SDLK_INSERT:    return PTX_KEY_INSERT;
        case SDLK_DELETE:    return PTX_KEY_DELETE;
        case SDLK_PAGEUP:    return PTX_KEY_PAGE_UP;
        case SDLK_PAGEDOWN:  return PTX_KEY_PAGE_DOWN;
        case SDLK_F1:        return PTX_KEY_F1;
        case SDLK_F2:        return PTX_KEY_F2;
        case SDLK_F3:        return PTX_KEY_F3;
        case SDLK_F4:        return PTX_KEY_F4;
        case SDLK_F5:        return PTX_KEY_F5;
        case SDLK_F6:        return PTX_KEY_F6;
        case SDLK_F7:        return PTX_KEY_F7;
        case SDLK_F8:        return PTX_KEY_F8;
        case SDLK_F9:        return PTX_KEY_F9;
        case SDLK_F10:       return PTX_KEY_F10;
        case SDLK_F11:       return PTX_KEY_F11;
        case SDLK_F12:       return PTX_KEY_F12;
        case SDLK_AT:            return PTX_KEY_AT;
        case SDLK_LEFTBRACKET:   return PTX_KEY_LEFT_BRACKET;
        case SDLK_BACKSLASH:     return PTX_KEY_BACKSLASH;
        case SDLK_RIGHTBRACKET:  return PTX_KEY_RIGHT_BRACKET;
        case SDLK_CARET:         return PTX_KEY_CARET;
        case SDLK_UNDERSCORE:    return PTX_KEY_UNDERSCORE;
        default: break;
    }
    /* Letter keys: SDL keycodes for a..z are the lowercase ASCII values. */
    if (key >= SDLK_A && key <= SDLK_Z)
        return PTX_KEY_a + (uint32_t)(key - SDLK_A);
    return 0;
}

uint32_t ptx_input_get_modifier_state(void) {
    SDL_Keymod mod = SDL_GetModState();
    uint32_t state = 0;
    if (mod & SDL_KMOD_SHIFT) state |= PTX_MOD_SHIFT;
    if (mod & SDL_KMOD_CTRL)  state |= PTX_MOD_CONTROL;
    if (mod & SDL_KMOD_ALT)   state |= PTX_MOD_ALT;
    if (mod & SDL_KMOD_GUI) state |= PTX_MOD_META;
    return state;
}

/* ---- Atomic integers ------------------------------------------------ */

void ptx_atomic_int_set(int *value, int new_value) {
    SDL_SetAtomicInt((SDL_AtomicInt *)value, new_value);
}

int ptx_atomic_int_get(const int *value) {
    /* SDL wants a non-const pointer for the read; the value object is not
     * modified by g_atomic_int_get() either. */
    return SDL_GetAtomicInt((SDL_AtomicInt *)value);
}

int ptx_atomic_int_exchange(int *value, int new_value) {
    return SDL_SetAtomicInt((SDL_AtomicInt *)value, new_value);
}

int ptx_atomic_int_add(int *value, int delta) {
    return SDL_AddAtomicInt((SDL_AtomicInt *)value, delta);
}

/* ------------------------------------------------------------------ */
/* GApplication / GtkApplicationWindow                                 */
/* ------------------------------------------------------------------ */

#define PTX_MAX_SOURCES 8

typedef struct {
    unsigned int  id;
    int64_t       interval_us;
    int64_t       next_fire;
    PtxSourceFunc func;
    void         *user_data;
} PtxSource;

struct PtxApplication {
    int                 refs;
    PtxApplicationFlags flags;
    char               *app_id;

    SDL_Window     *window;
    SDL_Renderer   *renderer;
    TTF_TextEngine *engine;        /* owned */

    PtxScene       *frame;
    int             width, height;

    /* Whether ptx_renderer_end() presents the frame or holds it back. Used by
     * synchronized output (?2026): the frame is still drawn into the back
     * buffer, but not shown until presentation resumes. */
    bool            present_paused;
    bool            present_pending;   /* a held frame is waiting */

    PtxEventHandler event_handler;
    void           *event_user_data;

    PtxSource       sources[PTX_MAX_SOURCES];
    size_t          n_sources;
    unsigned int    next_source_id;
};

PtxApplication *ptx_application_ref(PtxApplication *self) {
    if (self) self->refs++;
    return self;
}

void ptx_application_unref(PtxApplication *self) {
    if (!self || --self->refs > 0) return;

    ptx_scene_free(self->frame);
    if (self->engine) {
        text_engine_install(NULL);
        TTF_DestroyRendererTextEngine(self->engine);
    }
    if (self->renderer) SDL_DestroyRenderer(self->renderer);
    if (self->window) SDL_DestroyWindow(self->window);
    ptx_text_shutdown();
    SDL_Quit();
    free(self->app_id);
    free(self);
}

PtxApplication *ptx_application_new(const char *app_id,
                                    PtxApplicationFlags flags,
                                    PtxError **error) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        set_error(error, PTX_ERROR_DOMAIN_CORE, SDL_GetError());
        return NULL;
    }
    if (!ptx_text_init(error)) {
        SDL_Quit();
        return NULL;
    }

    PtxApplication *self = calloc(1, sizeof(*self));
    if (!self) {
        set_error(error, PTX_ERROR_DOMAIN_CORE, "Out of memory");
        ptx_text_shutdown();
        SDL_Quit();
        return NULL;
    }
    self->refs = 1;
    self->flags = flags;
    self->app_id = strdup(app_id ? app_id : "ptx");
    g_main_thread_id = (uint64_t)SDL_GetCurrentThreadID();
    return self;
}

bool ptx_application_add_window(PtxApplication *self,
                                const PtxWindow *window,
                                PtxError **error) {
    if (!self || !window) return false;

    const char *title = window->title ? window->title : "ptx";
    int width = window->width > 0 ? window->width : 720;
    int height = window->height > 0 ? window->height : 400;

    self->window = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE);
    if (!self->window) {
        set_error(error, PTX_ERROR_DOMAIN_WINDOW, SDL_GetError());
        return false;
    }
    self->renderer = SDL_CreateRenderer(self->window, NULL);
    if (!self->renderer) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER, SDL_GetError());
        return false;
    }
    self->engine = TTF_CreateRendererTextEngine(self->renderer);
    if (!self->engine) {
        set_error(error, PTX_ERROR_DOMAIN_FONT, SDL_GetError());
        return false;
    }

    text_engine_install(self->engine);
    self->width = width;
    self->height = height;
    SDL_GetWindowSize(self->window, &self->width, &self->height);
    return true;
}

void ptx_application_present(PtxApplication *self) {
    if (self && self->window) SDL_StartTextInput(self->window);
}

int ptx_application_get_width(PtxApplication *self) {
    if (!self || !self->window) return 0;
    SDL_GetWindowSize(self->window, &self->width, &self->height);
    return self->width;
}

int ptx_application_get_height(PtxApplication *self) {
    if (!self || !self->window) return 0;
    SDL_GetWindowSize(self->window, &self->width, &self->height);
    return self->height;
}

/* ---- Event dispatch ------------------------------------------------- */

void ptx_application_set_event_handler(PtxApplication *self,
                                       PtxEventHandler handler,
                                       void *user_data) {
    if (!self) return;
    self->event_handler = handler;
    self->event_user_data = user_data;
}

void ptx_application_handle_event(PtxApplication *self, const PtxEvent *event) {
    if (self && event && self->event_handler)
        self->event_handler(self, event, self->event_user_data);
}

/* ---- Sources -------------------------------------------------------- */

unsigned int ptx_application_timeout_add(PtxApplication *self,
                                         unsigned int interval_ms,
                                         PtxSourceFunc func,
                                         void *user_data) {
    if (!self || !func || self->n_sources == PTX_MAX_SOURCES) return 0;
    PtxSource *source = &self->sources[self->n_sources++];
    source->id = ++self->next_source_id;
    source->interval_us = (int64_t)interval_ms * 1000;
    source->next_fire = ptx_get_monotonic_time() + source->interval_us;
    source->func = func;
    source->user_data = user_data;
    return source->id;
}

void ptx_application_source_remove(PtxApplication *self, unsigned int id) {
    if (!self || id == 0) return;
    for (size_t i = 0; i < self->n_sources; i++) {
        if (self->sources[i].id != id) continue;
        memmove(&self->sources[i], &self->sources[i + 1],
                (self->n_sources - i - 1) * sizeof(self->sources[0]));
        self->n_sources--;
        return;
    }
}

void ptx_application_run_sources(PtxApplication *self) {
    if (!self) return;
    int64_t now = ptx_get_monotonic_time();
    for (size_t i = 0; i < self->n_sources;) {
        PtxSource *source = &self->sources[i];
        if (now < source->next_fire) { i++; continue; }
        source->next_fire = now + source->interval_us;
        unsigned int id = source->id;
        bool keep = source->func(source->user_data);
        if (keep) { i++; continue; }
        ptx_application_source_remove(self, id);
    }
}

/* ---- Frame drawing -------------------------------------------------- */

PtxScene *ptx_renderer_begin(PtxApplication *self) {
    if (!self) return NULL;
    ptx_scene_free(self->frame);
    self->frame = ptx_scene_gpu_new();
    return self->frame;
}

void ptx_renderer_clear(PtxApplication *self, const PtxColor *color) {
    if (!self || !self->renderer || !color) return;
    SDL_SetRenderDrawColor(self->renderer,
                           (Uint8)(color->red * 255.0f + 0.5f),
                           (Uint8)(color->green * 255.0f + 0.5f),
                           (Uint8)(color->blue * 255.0f + 0.5f),
                           255);
    SDL_RenderClear(self->renderer);
}

void ptx_renderer_end(PtxApplication *self) {
    if (!self || !self->renderer) return;
    if (self->frame) draw_scene(self->renderer, self->engine, self->frame);
    if (self->present_paused) {
        self->present_pending = true;   /* held until presentation resumes */
        return;
    }
    SDL_RenderPresent(self->renderer);
}

void ptx_application_set_presentation_paused(PtxApplication *self, bool paused) {
    if (!self || self->present_paused == paused) return;
    self->present_paused = paused;
    if (!paused && self->present_pending && self->renderer) {
        self->present_pending = false;
        SDL_RenderPresent(self->renderer);
    }
}

PtxScene *ptx_renderer_new_cpu_target(PtxApplication *self,
                                      int width, int height,
                                      PtxError **error) {
    if (!self) return NULL;
    PtxScene *scene = ptx_scene_cpu_new(width, height, error);
    if (!scene) return NULL;
    if (self->frame) draw_scene(scene->renderer, scene->engine, self->frame);
    return scene;
}

bool ptx_take_screenshot(PtxApplication *self, const char *path,
                         PtxError **error) {
    if (!self || !self->renderer) return false;

    SDL_Surface *shot = SDL_RenderReadPixels(self->renderer, NULL);
    if (!shot) {
        set_error(error, PTX_ERROR_DOMAIN_RENDERER, SDL_GetError());
        return false;
    }
    bool ok = SDL_SaveBMP(shot, path);
    if (!ok) set_error(error, PTX_ERROR_DOMAIN_RENDERER, SDL_GetError());
    SDL_DestroySurface(shot);
    return ok;
}

/* ------------------------------------------------------------------ */
/* GMainContext                                                        */
/* ------------------------------------------------------------------ */

struct PtxMainContext {
    PtxApplication *app;
};

PtxMainContext *ptx_main_context_new(PtxApplication *app) {
    PtxMainContext *self = calloc(1, sizeof(*self));
    if (!self) return NULL;
    self->app = app;
    return self;
}

void ptx_main_context_free(PtxMainContext *context) {
    free(context);
}

static void translate_event(const SDL_Event *e, PtxEvent *out) {
    memset(out, 0, sizeof(*out));
    uint32_t mods = ptx_input_get_modifier_state();

    switch (e->type) {
    case SDL_EVENT_QUIT:
        out->type = PTX_EVENT_CLOSE_REQUEST;
        break;
    case SDL_EVENT_WINDOW_RESIZED:
        out->type = PTX_EVENT_CONFIGURE;
        out->configure.width = e->window.data1;
        out->configure.height = e->window.data2;
        break;
    /* The backbuffer is undefined after the window is exposed, unminimised
     * or moved between displays: repaint it, like GDK's expose. */
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
        out->type = PTX_EVENT_EXPOSE;
        break;
    case SDL_EVENT_TEXT_INPUT: {
        size_t len = strlen(e->text.text);
        if (len >= sizeof(out->text)) len = sizeof(out->text) - 1;
        memcpy(out->text, e->text.text, len);
        out->text[len] = '\0';
        out->type = PTX_EVENT_TEXT;
        break;
    }
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        out->type = e->type == SDL_EVENT_KEY_DOWN ? PTX_EVENT_KEY_PRESS
                                                  : PTX_EVENT_KEY_RELEASE;
        out->key.key = translate_key(e->key.key);
        out->key.state = mods;
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        out->type = PTX_EVENT_SCROLL;
        out->scroll.x = e->wheel.mouse_x;
        out->scroll.y = e->wheel.mouse_y;
        out->scroll.delta_x = e->wheel.x;
        out->scroll.delta_y = e->wheel.y;
        /* SDL's y is positive away from the user, the same sense as
         * GDK_SCROLL_UP. */
        out->scroll.direction = e->wheel.y > 0.0f ? PTX_SCROLL_DIRECTION_UP
                               : e->wheel.y < 0.0f ? PTX_SCROLL_DIRECTION_DOWN
                               : e->wheel.x > 0.0f ? PTX_SCROLL_DIRECTION_RIGHT
                               : PTX_SCROLL_DIRECTION_LEFT;
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        out->type = e->type == SDL_EVENT_MOUSE_BUTTON_DOWN
                        ? PTX_EVENT_BUTTON_PRESS
                        : PTX_EVENT_BUTTON_RELEASE;
        out->button.x = e->button.x;
        out->button.y = e->button.y;
        out->button.button = e->button.button;
        out->button.state = mods;
        break;
    case SDL_EVENT_MOUSE_MOTION:
        out->type = PTX_EVENT_MOTION_NOTIFY;
        out->motion.x = e->motion.x;
        out->motion.y = e->motion.y;
        /* `button` reports whether the primary button is held (drag vs
         * hover); SDL keeps that in the motion mask, not the modifiers. */
        out->motion.button = (e->motion.state & SDL_BUTTON_LMASK) != 0;
        out->motion.state = mods;
        break;
    default:
        out->type = PTX_EVENT_NOTHING;
        break;
    }
}

void ptx_main_context_iteration(PtxMainContext *context, bool may_block,
                                int poll_ms) {
    if (!context) return;

    if (context->app) ptx_application_run_sources(context->app);

    SDL_Event raw;
    while (SDL_PollEvent(&raw)) {
        PtxEvent event;
        translate_event(&raw, &event);
        if (event.type == PTX_EVENT_NOTHING) continue;
        if (context->app) ptx_application_handle_event(context->app, &event);
    }

    if (may_block) ptx_usleep((uint64_t)(poll_ms > 0 ? poll_ms : 1) * 1000);
}

unsigned int ptx_main_context_timeout_add(PtxMainContext *context,
                                          unsigned int interval_ms,
                                          PtxSourceFunc func,
                                          void *user_data) {
    if (!context) return 0;
    return ptx_application_timeout_add(context->app, interval_ms, func,
                                       user_data);
}

void ptx_main_context_source_remove(PtxMainContext *context,
                                    unsigned int source_id) {
    if (context) ptx_application_source_remove(context->app, source_id);
}

/* ---- Diagnostics ---------------------------------------------------- */

void ptx_message(const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void ptx_warning(const char *format, ...) {
    va_list ap;
    fputs("ptx-warning: ", stderr);
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
    fputc('\n', stderr);
}

bool ptx_debug_enabled(const char *category) {
    static int cached = -1;
    static char spec[256];
    if (cached < 0) {
        const char *env = getenv("PTX_DEBUG");
        if (env) snprintf(spec, sizeof(spec), "%s", env);
        cached = (env && *env) ? 1 : 0;
    }
    if (!cached) return false;
    if (!category || spec[0] == '1') return true;
    /* Match a comma-separated category list, or the "*" wildcard. */
    size_t len = strlen(category);
    const char *p = spec;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        const char *start = p;
        while (*p && *p != ',') p++;
        size_t n = (size_t)(p - start);
        while (n && start[n - 1] == ' ') n--;
        if ((n == 1 && start[0] == '*') ||
            (n == len && strncmp(start, category, len) == 0))
            return true;
    }
    return false;
}

void ptx_debug(const char *format, ...) {
    /* Silent unless PTX_DEBUG is set at all; callers that need per-category
     * filtering check ptx_debug_enabled("tag") first. */
    if (!ptx_debug_enabled(NULL)) return;
    va_list ap;
    fputs("ptx-debug: ", stderr);
    va_start(ap, format);
    vfprintf(stderr, format, ap);
    va_end(ap);
    fputc('\n', stderr);
}

void ptx_debug_bytes(const char *category, const char *direction,
                     const void *data, size_t size) {
    if (!ptx_debug_enabled(category)) return;
    const unsigned char *p = data;
    /* Each byte renders as "xx " (3 chars) plus one printable placeholder and
     * one separating space, so a 32-byte row is at most 32 * 5 = 160 chars,
     * plus a terminator. */
    char line[32 * 5 + 1];
    size_t off = 0;
    fprintf(stderr, "ptx-debug: %s %s %zu bytes\n", category, direction, size);
    while (off < size) {
        size_t n = size - off > 32 ? 32 : size - off;
        size_t w = 0;
        for (size_t i = 0; i < n; i++) {
            w += (size_t)sprintf(line + w, "%02x ", p[off + i]);
            line[w++] = (p[off + i] >= 0x20 && p[off + i] < 0x7f)
                            ? (char)p[off + i] : '.';
            line[w++] = ' ';
        }
        line[w] = '\0';
        fprintf(stderr, "             %s\n", line);
        off += n;
    }
}
