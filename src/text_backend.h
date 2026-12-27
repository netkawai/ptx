#ifndef PTX_TEXT_BACKEND_H
#define PTX_TEXT_BACKEND_H

/*
 * Internal interface between the toolkit scene/application layer and the
 * selected text backend.
 *
 * Implementations:
 *   - src/text_stbtt.c          (Linux/POSIX default; vendored stb_truetype)
 *   - macos/src/text_coretext.c (macOS default; CoreText/CoreGraphics)
 *   - ms-windows/src/text_dwrite.c (Windows default; native DirectWrite)
 *   - src/text_sdlttf.c         (optional SDL3_ttf fallback on any platform)
 *
 * The public ptx_text.h API is implemented by the selected backend. Only the
 * scene/application code in shim.c needs the extra hooks below.
 */

#include "ptx.h"

#include <SDL3/SDL.h>

bool ptx_text_backend_attach_renderer(SDL_Renderer *renderer, PtxError **error);
void ptx_text_backend_detach_renderer(SDL_Renderer *renderer);

void ptx_text_backend_layout_ref(PtxLayout *layout);

bool ptx_text_backend_draw_layout(PtxLayout *layout, const PtxColor *color,
                                  float x, float y, SDL_Renderer *renderer);

#endif /* PTX_TEXT_BACKEND_H */
