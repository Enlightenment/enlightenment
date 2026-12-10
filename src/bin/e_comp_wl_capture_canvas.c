/* A second canvas, which nobody sees, for what a capture draws that the main
 * canvas does not show as it is: one window, whatever is above it or
 * whether it is on the screen at all. Objects made on it are drawn by
 * e_comp_wl_capture_canvas_render() and by nothing else.
 *
 * With a GL main canvas it is a GL offscreen one, whose frame is read from
 * its dmabuf; the last frame is kept held, so that a render with nothing to
 * draw has something to read. Otherwise it is the buffer engine, in memory
 * the canvas owns. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "e_comp_wl_capture_canvas.h"

struct _E_Comp_Wl_Capture_Canvas
{
   Ecore_Evas *ee;
   int w, h;
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   Ecore_Evas_Gl_Drm_Frame *frame;
   Ecore_Evas_Gl_Drm_Dmabuf dmabuf;
#endif
};

static void *
_e_comp_wl_capture_canvas_alloc(void *data EINA_UNUSED, int size)
{
   return calloc(1, size);
}

static void
_e_comp_wl_capture_canvas_free_memory(void *data EINA_UNUSED, void *pixels)
{
   free(pixels);
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
static void
_e_comp_wl_capture_canvas_frame_drop(E_Comp_Wl_Capture_Canvas *canvas)
{
   unsigned int i;

   if (!canvas->frame) return;
   for (i = 0; i < canvas->dmabuf.plane_count; i++) close(canvas->dmabuf.fd[i]);
   ecore_evas_gl_drm_frame_release(canvas->frame);
   canvas->frame = NULL;
}

static void
_e_comp_wl_capture_canvas_cb_frame(void *data, Ecore_Evas *ee EINA_UNUSED,
                                   Ecore_Evas_Gl_Drm_Frame *frame,
                                   const Eina_Rectangle *damage EINA_UNUSED,
                                   unsigned int damage_count EINA_UNUSED)
{
   E_Comp_Wl_Capture_Canvas *canvas = data;

   _e_comp_wl_capture_canvas_frame_drop(canvas);
   if (!ecore_evas_gl_drm_frame_dmabuf_get(frame, &canvas->dmabuf))
     {
        ecore_evas_gl_drm_frame_release(frame);
        return;
     }
   canvas->frame = frame;
}

/* The last frame, a linear dmabuf, read as the GPU is done with it. */
static Eina_Bool
_e_comp_wl_capture_canvas_frame_copy(const E_Comp_Wl_Capture_Canvas *canvas, void *pixels,
                                     int stride, const Eina_Rectangle *damage,
                                     unsigned int count)
{
   const Ecore_Evas_Gl_Drm_Dmabuf *db = &canvas->dmabuf;
   E_Comp_Wl_Capture_Plane plane;
   uint32_t alpha;

   if ((db->format != E_COMP_WL_CAPTURE_DRM_XRGB8888) &&
       (db->format != E_COMP_WL_CAPTURE_DRM_ARGB8888))
     {
        ERR("the frame of the capture canvas is %#x, not XRGB8888 or ARGB8888", db->format);
        return EINA_FALSE;
     }
   if ((db->plane_count != 1) || (db->w != canvas->w) || (db->h != canvas->h))
     {
        ERR("the frame of the capture canvas is %dx%d in %u planes, not %dx%d in one",
            db->w, db->h, db->plane_count, canvas->w, canvas->h);
        return EINA_FALSE;
     }
   plane.fd = db->fd[0];
   plane.offset = db->offset[0];
   plane.stride = db->stride[0];
   plane.h = db->h;
   alpha = (db->format == E_COMP_WL_CAPTURE_DRM_XRGB8888) ? 0xff000000 : 0;
   return e_comp_wl_capture_dmabuf_rows_copy(&plane, 0, 0, pixels, stride, alpha, canvas->w,
                                             canvas->h, damage, count);
}
#endif

EINTERN E_Comp_Wl_Capture_Canvas *
e_comp_wl_capture_canvas_new(int w, int h)
{
   E_Comp_Wl_Capture_Canvas *canvas;

   EINA_SAFETY_ON_TRUE_RETURN_VAL((w < 1) || (h < 1), NULL);
   /* The first offscreen GL canvas beside the one of the wl_wl backend is
    * made, and draws nothing: every pixel read from it is black. The next
    * one cannot be made at all. */
   if (e_comp->gl && eina_str_has_prefix(ecore_evas_engine_name_get(e_comp->ee), "wayland"))
     return NULL;
   canvas = E_NEW(E_Comp_Wl_Capture_Canvas, 1);
   if (!canvas) return NULL;
   canvas->w = w;
   canvas->h = h;
   if (e_comp->gl)
     {
        canvas->ee = e_comp_canvas_gl_offscreen_new(w, h);
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
        if (canvas->ee)
          ecore_evas_gl_drm_frame_callbacks_set(canvas->ee, _e_comp_wl_capture_canvas_cb_frame,
                                                NULL, canvas);
#endif
     }
   else
     {
        canvas->ee = ecore_evas_buffer_allocfunc_new(w, h, _e_comp_wl_capture_canvas_alloc,
                                                     _e_comp_wl_capture_canvas_free_memory, NULL);
        if (canvas->ee) ecore_evas_alpha_set(canvas->ee, EINA_TRUE);
     }
   if (!canvas->ee)
     {
        free(canvas);
        return NULL;
     }
   ecore_evas_manual_render_set(canvas->ee, EINA_TRUE);
   ecore_evas_show(canvas->ee);
   return canvas;
}

EINTERN void
e_comp_wl_capture_canvas_free(E_Comp_Wl_Capture_Canvas *canvas)
{
   if (!canvas) return;
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   _e_comp_wl_capture_canvas_frame_drop(canvas);
#endif
   ecore_evas_free(canvas->ee);
   free(canvas);
}

EINTERN Evas *
e_comp_wl_capture_canvas_evas_get(const E_Comp_Wl_Capture_Canvas *canvas)
{
   return ecore_evas_get(canvas->ee);
}

EINTERN void
e_comp_wl_capture_canvas_resize(E_Comp_Wl_Capture_Canvas *canvas, int w, int h)
{
   EINA_SAFETY_ON_TRUE_RETURN((w < 1) || (h < 1));
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   _e_comp_wl_capture_canvas_frame_drop(canvas);
#endif
   canvas->w = w;
   canvas->h = h;
   ecore_evas_resize(canvas->ee, w, h);
}

EINTERN E_Comp_Wl_Capture_Render
e_comp_wl_capture_canvas_render(E_Comp_Wl_Capture_Canvas *canvas, void *pixels, int stride,
                                const Eina_Rectangle *damage, unsigned int count)
{
   ecore_evas_manual_render(canvas->ee);
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   if (e_comp->gl)
     {
        /* A canvas draws nothing when nothing changed, and has no frame at
         * all before its first one and after a resize. */
        if (!canvas->frame)
          {
             evas_damage_rectangle_add(ecore_evas_get(canvas->ee), 0, 0, canvas->w, canvas->h);
             ecore_evas_manual_render(canvas->ee);
          }
        if (!canvas->frame)
          {
             ERR("the capture canvas drew no frame");
             return E_COMP_WL_CAPTURE_RENDER_FAILED;
          }
        if (!_e_comp_wl_capture_canvas_frame_copy(canvas, pixels, stride, damage, count))
          return E_COMP_WL_CAPTURE_RENDER_FAILED;
        return E_COMP_WL_CAPTURE_RENDER_DONE;
     }
#endif
   e_comp_wl_capture_rows_copy(pixels, stride,
                               (const unsigned char *)ecore_evas_buffer_pixels_get(canvas->ee),
                               canvas->w * 4, 0, canvas->w, canvas->h, damage, count);
   return E_COMP_WL_CAPTURE_RENDER_DONE;
}
