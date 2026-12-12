#ifndef PTX_PTX_INPUT_H
#define PTX_PTX_INPUT_H

/*
 * ptx toolkit: input constants.
 *
 * The application switches directly on keys and modifiers, so it needs one
 * stable name per key. They are called GDK_KEY_* after GDK's names
 * (`GDK_KEY_PAGE_Up` -> `PTX_KEY_PAGE_UP`). Only the keys ptx itself
 * interprets are enumerated; everything else arrives as typed text through
 * PtxEvent.
 *
 *   GdkModifierType -> PtxModifierType (ptx_types.h)
 *   GDK_KEY_* / GDK_KEY_a..z -> PTX_KEY_* (ptx_input.h)
 *   GDK_BUTTON_PRIMARY -> PTX_BUTTON_PRIMARY (ptx_types.h)
 */

#include "ptx_types.h"

/** The modifier bits a key or motion event reported (`GdkModifierType`). */
typedef uint32_t PtxModifierTypeBits;

/* Control / navigation keys. */
enum {
    PTX_KEY_ESCAPE      = 1,
    PTX_KEY_RETURN,
    PTX_KEY_KP_ENTER,
    PTX_KEY_BACKSPACE,
    PTX_KEY_TAB,
    PTX_KEY_SPACE,
    PTX_KEY_UP,
    PTX_KEY_DOWN,
    PTX_KEY_LEFT,
    PTX_KEY_RIGHT,
    PTX_KEY_HOME,
    PTX_KEY_END,
    PTX_KEY_INSERT,
    PTX_KEY_DELETE,
    PTX_KEY_PAGE_UP,
    PTX_KEY_PAGE_DOWN,
    PTX_KEY_F1,
    PTX_KEY_F2,
    PTX_KEY_F3,
    PTX_KEY_F4,
    PTX_KEY_F5,
    PTX_KEY_F6,
    PTX_KEY_F7,
    PTX_KEY_F8,
    PTX_KEY_F9,
    PTX_KEY_F10,
    PTX_KEY_F11,
    PTX_KEY_F12,
    /* Punctuation handled as Ctrl+<key> control characters. */
    PTX_KEY_AT,
    PTX_KEY_LEFT_BRACKET,
    PTX_KEY_BACKSLASH,
    PTX_KEY_RIGHT_BRACKET,
    PTX_KEY_CARET,
    PTX_KEY_UNDERSCORE
};

/**
 * PTX_KEY_a: ... @PTX_KEY_z:
 *
 * The 26 letter keys, in alphabetical order, so `PTX_KEY_a + (c - 'a')`
 * addresses a Ctrl+letter chord.
 */
enum { PTX_KEY_a = 100, PTX_KEY_b, PTX_KEY_c, PTX_KEY_d, PTX_KEY_e,
       PTX_KEY_f, PTX_KEY_g, PTX_KEY_h, PTX_KEY_i, PTX_KEY_j,
       PTX_KEY_k, PTX_KEY_l, PTX_KEY_m, PTX_KEY_n, PTX_KEY_o,
       PTX_KEY_p, PTX_KEY_q, PTX_KEY_r, PTX_KEY_s, PTX_KEY_t,
       PTX_KEY_u, PTX_KEY_v, PTX_KEY_w, PTX_KEY_x, PTX_KEY_y,
       PTX_KEY_z };

#endif /* PTX_PTX_INPUT_H */
