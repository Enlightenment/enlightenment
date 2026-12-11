/* A second canvas, which nobody sees, for what a capture draws that the main
 * canvas does not show as it is: one window, whatever is above it or
 * whether it is on the screen at all. Objects made on it are drawn by
 * e_comp_wl_capture_canvas_render() and by nothing else.
 *
 * With a GL main canvas it is a GL offscreen one. It is known to work beside
 * the headless backend, and is written for wl_drm, which EFL allows when the
 * canvas is on the render node of the GPU of the card
 * (e_comp_canvas_gl_offscreen_new() finds it) but which has not been run.
 * Beside wl_wl none is made (e_comp_wl_capture_canvas_new() returns NULL).
 * Beside wl_x11 the call is made and has not been tested. NULL means no
 * capture canvas: the frames of a window fail. A frame in shared memory is
 * read from it with the GPU, and the last
 * frame is kept held, so that a render with nothing to draw has something to
 * read. A frame in a dmabuf is drawn into the dmabuf of the capturer, with no
 * read back.
 *
 * Otherwise it is the buffer engine, and the frames are in shared memory
 * only. With an EFL that has ecore_evas_buffer_render_into(), the canvas
 * draws in the memory of the capturer when its rows and start are aligned to
 * 4 bytes and the buffer is no more than INT_MAX bytes; else, and without
 * that call, it draws in memory of its own and the rows are copied. */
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
#endif
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   /* A render into a dmabuf took changes since the last render into the
    * canvas's own frame: that frame has not seen them. */
   Eina_Bool consumed;
#endif
#ifdef HAVE_ECORE_EVAS_BUFFER_RENDER_INTO
   /* A render into the memory of a capturer took changes since the last
    * render into the canvas's own buffer: that buffer has not seen them, and
    * is drawn whole before rows are copied from it. */
   Eina_Bool own_stale;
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
   if (!canvas->frame) return;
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
   canvas->frame = frame;
}

static Eina_Bool
_e_comp_wl_capture_canvas_cb_read(void *data, int x, int y, int w, int h, void *pixels,
                                  int stride)
{
   return ecore_evas_gl_drm_frame_pixels_read(data, x, y, w, h, pixels, stride);
}

/* The last frame, read with the GPU. */
static Eina_Bool
_e_comp_wl_capture_canvas_frame_copy(const E_Comp_Wl_Capture_Canvas *canvas, void *pixels,
                                     int stride, const Eina_Rectangle *damage,
                                     unsigned int count)
{
   int w, h;

   ecore_evas_gl_drm_frame_size_get(canvas->frame, &w, &h);
   if ((w != canvas->w) || (h != canvas->h))
     {
        ERR("the frame of the capture canvas is %dx%d, not %dx%d", w, h, canvas->w, canvas->h);
        return EINA_FALSE;
     }
   return e_comp_wl_capture_damage_read(pixels, stride, w, h, damage, count,
                                        _e_comp_wl_capture_canvas_cb_read, canvas->frame);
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

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
/* The most modifiers a capture canvas is asked for: as many as a client takes. */
#define DMABUF_MODIFIERS_MAX 64

/* What a capture canvas draws dmabufs on: the render node and the modifiers of
 * XRGB8888, which a canvas of this process cannot change. Asked once, and the
 * answer kept, a failure too, so that a source does not make a GL canvas to be asked. */
static struct
{
   Eina_Bool tried, known;
   dev_t device;
   uint64_t modifiers[DMABUF_MODIFIERS_MAX];
   unsigned int count;
} _dmabuf_probe;

/* Asks a canvas made as a capture makes its own, and not the main canvas: on a
 * DRM device (wl_drm) that one is not an offscreen canvas, and the engine
 * refuses to say what an offscreen canvas does of it. */
static Eina_Bool
_e_comp_wl_capture_canvas_dmabuf_probe(void)
{
   uint64_t *modifiers = NULL;
   unsigned int count = 0;
   Ecore_Evas *ee;
   dev_t device;

   if (_dmabuf_probe.tried) return _dmabuf_probe.known;
   _dmabuf_probe.tried = EINA_TRUE;
   ee = e_comp_canvas_gl_offscreen_new(1, 1);
   if (!ee) return EINA_FALSE;
   if ((!ecore_evas_gl_drm_node_get(ee, &device)) ||
       (!ecore_evas_gl_drm_target_modifiers_get(ee, DMABUF_FORMAT_XRGB8888, &modifiers, &count)))
     {
        ecore_evas_free(ee);
        return EINA_FALSE;
     }
   ecore_evas_free(ee);
   if (count > DMABUF_MODIFIERS_MAX) count = DMABUF_MODIFIERS_MAX;
   _dmabuf_probe.device = device;
   memcpy(_dmabuf_probe.modifiers, modifiers, count * sizeof(uint64_t));
   _dmabuf_probe.count = count;
   _dmabuf_probe.known = EINA_TRUE;
   free(modifiers);
   return EINA_TRUE;
}

EINTERN Eina_Bool
e_comp_wl_capture_canvas_dmabuf_offer(E_Comp_Wl_Capture_Source *source)
{
   /* A device canvas that is rotated gives no frames to draw from: the shared
    * memory frames of the snapshot are all it has. */
   if ((!e_comp->gl) || (!ecore_evas_data_get(e_comp->ee, E_COMP_CANVAS_GL_OFFSCREEN)) ||
       ecore_evas_rotation_get(e_comp->ee) || (!_e_comp_wl_capture_canvas_dmabuf_probe()))
     return EINA_FALSE;
   e_comp_wl_capture_source_dmabuf_set(source, _dmabuf_probe.device, _dmabuf_probe.modifiers,
                                       _dmabuf_probe.count);
   return EINA_TRUE;
}

EINTERN Ecore_Evas *
e_comp_wl_capture_canvas_ee_get(const E_Comp_Wl_Capture_Canvas *canvas)
{
   return canvas->ee;
}

EINTERN E_Comp_Wl_Capture_Render
e_comp_wl_capture_canvas_render_dmabuf(E_Comp_Wl_Capture_Canvas *canvas,
                                       Ecore_Evas_Gl_Drm_Target *target,
                                       const Eina_Rectangle *damage, unsigned int count)
{
   canvas->consumed = EINA_TRUE;
   if (!ecore_evas_gl_drm_render_into(canvas->ee, target, damage, count))
     {
        DBG("the capture canvas cannot render into a dmabuf");
        return E_COMP_WL_CAPTURE_RENDER_FAILED;
     }
   return E_COMP_WL_CAPTURE_RENDER_DONE;
}

/* A render into a dmabuf takes the changes of the canvas, and the frames the
 * canvas draws itself never see them. The damage of a session covers every
 * change since its last frame, those included, so drawing it again brings the
 * frame up to date: needed only for the first render of those frames after one
 * into a dmabuf, since from then on the frame has seen every change of the
 * canvas again. A canvas that was never rendered into a dmabuf has nothing to
 * make up for, and a shared memory client that damages all of its buffer would
 * otherwise get a full redraw of the canvas each frame. */
static void
_e_comp_wl_capture_canvas_damage_add(E_Comp_Wl_Capture_Canvas *canvas,
                                     const Eina_Rectangle *damage, unsigned int count)
{
   Evas *evas = ecore_evas_get(canvas->ee);
   unsigned int i;

   if (!canvas->consumed) return;
   canvas->consumed = EINA_FALSE;
   for (i = 0; i < count; i++)
     evas_damage_rectangle_add(evas, damage[i].x, damage[i].y, damage[i].w, damage[i].h);
}
#endif

#ifdef HAVE_ECORE_EVAS_BUFFER_RENDER_INTO
/* Evas refuses memory whose rows or start are not aligned to 4 bytes, and
 * one of more than INT_MAX bytes. Every client buffer E accepts has rows of at
 * least w * 4 bytes. */
static Eina_Bool
_e_comp_wl_capture_canvas_in_place_possible(const E_Comp_Wl_Capture_Canvas *canvas,
                                            const void *pixels, int stride)
{
   return (!((uintptr_t)pixels & 3)) && (!(stride & 3)) &&
          (((int64_t)stride * canvas->h) <= INT_MAX);
}
#endif

EINTERN E_Comp_Wl_Capture_Render
e_comp_wl_capture_canvas_render(E_Comp_Wl_Capture_Canvas *canvas, void *pixels, int stride,
                                const Eina_Rectangle *damage, unsigned int count)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (e_comp->gl) _e_comp_wl_capture_canvas_damage_add(canvas, damage, count);
#endif
#ifdef HAVE_ECORE_EVAS_BUFFER_RENDER_INTO
   if (!e_comp->gl)
     {
        if (_e_comp_wl_capture_canvas_in_place_possible(canvas, pixels, stride))
          {
             /* The canvas draws what changed and the rectangles of the frame,
              * the only ones the memory lacks. A refusal now is a canvas whose
              * output was replaced: the memory is stale whole, and the canvas
              * has all of its area to draw next. */
             canvas->own_stale = EINA_TRUE;
             if (ecore_evas_buffer_render_into(canvas->ee, pixels, stride, damage, count))
               return E_COMP_WL_CAPTURE_RENDER_DONE;
             ERR("the capture canvas cannot render in the memory of a capturer");
             return E_COMP_WL_CAPTURE_RENDER_FAILED;
          }
        if (canvas->own_stale)
          {
             evas_damage_rectangle_add(ecore_evas_get(canvas->ee), 0, 0, canvas->w, canvas->h);
             canvas->own_stale = EINA_FALSE;
          }
     }
#endif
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
