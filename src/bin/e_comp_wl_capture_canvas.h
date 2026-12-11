#ifndef E_COMP_WL_CAPTURE_CANVAS_H
#define E_COMP_WL_CAPTURE_CANVAS_H

#include "e_comp_wl_capture.h"

typedef struct _E_Comp_Wl_Capture_Canvas E_Comp_Wl_Capture_Canvas;

/* A canvas of w x h pixels that nobody sees: the GL offscreen one when
 * e_comp->gl, the buffer one otherwise. It never draws by itself:
 * e_comp_wl_capture_canvas_render() does.
 *
 * The GL one is only known to work beside the main canvas of the headless
 * wl_buffer backend, where both are on the same render node. Beside the DRM
 * device of wl_drm it is made on the render node of the GPU of the card
 * (e_comp_canvas_gl_offscreen_new()), which is untried. NULL when a GL canvas
 * cannot be made beside the main one: no render node that can draw, EFL without
 * ecore_evas_gl_drm_offscreen_new(), or the wl_wl backend, beside which one
 * that is made draws nothing. w and h are at least 1. */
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

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
/* Has the sessions of source offer dmabuf buffers, when the main canvas gives
 * its frames (the headless backends, and the DRM device of wl_drm while it is
 * not rotated): its device and modifiers are those of a capture canvas, which
 * is another GL offscreen canvas of the same process on the same GPU, and
 * which does not exist until a frame is wanted, after the sessions have their
 * constraints. A probe canvas is made, once, to ask it: the main canvas of a
 * DRM device cannot be asked. Any other main canvas (wl_wl, wl_x11, software)
 * cannot be asked either, EFL logs an error if it is, and offers none.
 * Returns whether it offered them. */
EINTERN Eina_Bool e_comp_wl_capture_canvas_dmabuf_offer(E_Comp_Wl_Capture_Source *source);
/* The canvas of the GL one, for the source to tell the core of it with
 * e_comp_wl_capture_source_canvas_set(). */
EINTERN Ecore_Evas *e_comp_wl_capture_canvas_ee_get(const E_Comp_Wl_Capture_Canvas *canvas);
/* Draws what changed, and the rectangles of damage, which the target of the
 * canvas does not hold, into target. DONE when the canvas was rendered or had
 * nothing to render; FAILED when it could not be, and then target is to be
 * freed and made again; never LATER. */
EINTERN E_Comp_Wl_Capture_Render
e_comp_wl_capture_canvas_render_dmabuf(E_Comp_Wl_Capture_Canvas *canvas,
                                       Ecore_Evas_Gl_Drm_Target *target,
                                       const Eina_Rectangle *damage, unsigned int count);
#endif

#endif
