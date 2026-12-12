#ifndef PTX_ERROR_H
#define PTX_ERROR_H

/*
 * ptx toolkit: errors.
 *
 *   GError    -> PtxError
 *   GQuark    -> PtxErrorDomain (an enum, as in GIOExtension-free GLib code)
 *
 * The usual pattern applies: pass `PtxError **` to a fallible call, and free a
 * returned error with ptx_error_free().
 */

/** PtxErrorDomain: the module that reported the error (GQuark). */
typedef enum {
    PTX_ERROR_DOMAIN_CORE,      /* GApplication / GMainContext */
    PTX_ERROR_DOMAIN_WINDOW,    /* GtkWindow / GdkSurface */
    PTX_ERROR_DOMAIN_RENDERER,  /* GskRenderer / GL context */
    PTX_ERROR_DOMAIN_FONT,      /* PangoFontMap */
    PTX_ERROR_DOMAIN_IO         /* GIOStream / GMutex / GThread */
} PtxErrorDomain;

/** PtxError: a recoverable error. Opaque. */
typedef struct PtxError PtxError;

/**
 * ptx_error_new:
 * @domain: where the error happened
 * @message: a human-readable description
 *
 * Creates an error.
 *
 * Returns: (transfer full) (nullable): the new error, or %NULL when out of
 *   memory
 *
 * Equivalent of: g_error_new_literal()
 */
PtxError *ptx_error_new(PtxErrorDomain domain, const char *message);

/**
 * ptx_error_free:
 * @error: (nullable): an error
 *
 * Releases an error.
 *
 * Equivalent of: g_error_free()
 */
void ptx_error_free(PtxError *error);

/**
 * ptx_error_get_domain:
 * @error: an error
 *
 * Returns: the error's domain
 *
 * Equivalent of: g_error_matches() / `error->domain`
 */
PtxErrorDomain ptx_error_get_domain(const PtxError *error);

/**
 * ptx_error_get_message:
 * @error: an error
 *
 * Returns: (transfer none): the error's message
 *
 * Equivalent of: `error->message`
 */
const char *ptx_error_get_message(const PtxError *error);

#endif /* PTX_ERROR_H */
