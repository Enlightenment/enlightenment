#ifndef E_COMP_WL_CAPTURE_CANVAS_H
#define E_COMP_WL_CAPTURE_CANVAS_H

#include "e_comp_wl_capture.h"

typedef struct _E_Comp_Wl_Capture_Canvas E_Comp_Wl_Capture_Canvas;

/* A canvas of w x h pixels that nobody sees: the GL offscreen one when
 * e_comp->gl, the buffer one otherwise. It never draws by itself:
 * e_comp_wl_capture_canvas_render() does.
 *
 * The GL one is only known to work beside the main canvas of the headless
 * wl_buffer backend, where both are on the same render node. NULL when a GL
 * canvas cannot be made beside the main one: no render node that can draw,
 * EFL without ecore_evas_gl_drm_offscreen_new(), or the wl_wl backend,
 * beside which one that is made draws nothing. On wl_drm, where the main
 * canvas is on a card node, nothing here looks for that node: it is
 * untried. w and h are at least 1. */
EINTERN E_Comp_Wl_Capture_Canvas *e_comp_wl_capture_canvas_new(int w, int h);
/* Objects made on the canvas are deleted before it is freed. */
EINTERN void e_comp_wl_capture_canvas_free(E_Comp_Wl_Capture_Canvas *canvas);
EINTERN Evas *e_comp_wl_capture_canvas_evas_get(const E_Comp_Wl_Capture_Canvas *canvas);
EINTERN void e_comp_wl_capture_canvas_resize(E_Comp_Wl_Capture_Canvas *canvas, int w, int h);
/* Draws what changed and writes the rows of damage, as
 * E_Comp_Wl_Capture_Source_Funcs.render does, with rows of w * 4 bytes at
 * stride, ARGB8888 premultiplied. The pixels of a GL frame in an XRGB format
 * are written opaque; those of an ARGB one keep their alpha. A render with
 * nothing to draw writes the last frame, and
 * the first one after a resize draws the whole canvas. FAILED when the GL
 * frame cannot be read; it is never LATER. */
EINTERN E_Comp_Wl_Capture_Render e_comp_wl_capture_canvas_render(E_Comp_Wl_Capture_Canvas *canvas,
                                                                 void *pixels, int stride,
                                                                 const Eina_Rectangle *damage,
                                                                 unsigned int count);

#endif
