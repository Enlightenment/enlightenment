/* ext_output_image_capture_source_manager_v1: a wl_output as a source of
 * ext_image_copy_capture_v1, on the backends whose canvas E renders itself
 * and tells of with the frame listener of e_comp_canvas.h, and gives the
 * pixels of: the headless backend, drawing in memory or with GL.
 *
 * The source listens to the frames of the zone of the output for as long as
 * it lives, wanted or not: the damage of a frame is relative to the one the
 * listener was told of before, so a listener that came and went with the
 * frames wanted would always see the whole zone damaged. While no session
 * waits for a frame the listener only notes where the output changed, and
 * the first frame a session waits for after that is for that box.
 *
 * The content of a frame of the GL canvas is only valid inside the
 * listener, so a frame is written from inside it, and a frame asked for
 * outside of it makes the canvas draw what it needs written, and waits for
 * the frame that follows. Where E renders into memory, the memory is read
 * when the frame is written, and reading it renders the canvas first
 * (ecore_evas_buffer_pixels_get()), so it is the canvas as drawn then. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "ext-image-capture-source-v1-server-protocol.h"

typedef struct
{
   E_Comp_Wl_Capture_Source *source;
   /* NULL once the output is gone. */
   E_Comp_Wl_Output *output;
   E_Zone *zone;
   /* The size last told to the sessions. */
   int w, h;
   E_Comp_Canvas_Frame_Listener *listener;
   /* The frame being told of, valid only while the listener runs. */
   const E_Comp_Canvas_Frame *frame;
   /* A frame is wanted by a session. */
   Eina_Bool wanted;
   /* Where the output changed while no frame was wanted, if it did. */
   Eina_Rectangle changed_box;
   Eina_Bool changed;
} Output_Source;

static struct wl_global *_global = NULL;
static Eina_List *_output_sources = NULL;
static Eina_List *_handlers = NULL;

static void
_e_comp_wl_capture_output_source_listener_del(Output_Source *os)
{
   if (!os->listener) return;
   e_comp_canvas_frame_listener_del(os->listener);
   os->listener = NULL;
}

/* The output or its zone went: its sessions are stopped for good. */
static void
_e_comp_wl_capture_output_source_stop(Output_Source *os)
{
   _e_comp_wl_capture_output_source_listener_del(os);
   os->output = NULL;
   if (os->zone)
     {
        E_Zone *zone = os->zone;

        os->zone = NULL;
        e_object_unref(E_OBJECT(zone));
     }
   if (os->source) e_comp_wl_capture_source_stopped(os->source);
}

static void
_e_comp_wl_capture_output_source_size_get(void *impl, int *w, int *h)
{
   Output_Source *os = impl;

   *w = os->w;
   *h = os->h;
}

/* The frame of a GL canvas, a linear dmabuf. */
static Eina_Bool
_e_comp_wl_capture_output_dmabuf_copy(Output_Source *os, const E_Comp_Canvas_Frame *frame,
                                      void *pixels, int stride, const Eina_Rectangle *damage,
                                      unsigned int count)
{
   E_Comp_Canvas_Frame_Dmabuf dmabuf;
   E_Comp_Wl_Capture_Plane plane;
   Eina_Bool ok = EINA_FALSE;
   unsigned int i;

   if (!e_comp_canvas_frame_dmabuf_get(frame, &dmabuf)) return EINA_FALSE;
   if ((dmabuf.format == E_COMP_WL_CAPTURE_DRM_XRGB8888) &&
       (dmabuf.modifier == E_COMP_WL_CAPTURE_DRM_MOD_LINEAR) &&
       (dmabuf.plane_count == 1) && (dmabuf.zone.w == os->w) && (dmabuf.zone.h == os->h) &&
       (dmabuf.zone.x >= 0) && (dmabuf.zone.y >= 0) &&
       ((dmabuf.zone.x + dmabuf.zone.w) <= dmabuf.w) &&
       ((dmabuf.zone.y + dmabuf.zone.h) <= dmabuf.h))
     {
        plane.fd = dmabuf.fd[0];
        plane.offset = dmabuf.offset[0];
        plane.stride = dmabuf.stride[0];
        plane.h = dmabuf.h;
        ok = e_comp_wl_capture_dmabuf_rows_copy(&plane, dmabuf.zone.x, dmabuf.zone.y, pixels,
                                                stride, 0xff000000, os->w, os->h, damage, count);
     }
   for (i = 0; i < dmabuf.plane_count; i++) close(dmabuf.fd[i]);
   return ok;
}

/* The memory of the buffer canvas of the headless backend, which holds all of
 * what was last rendered, whatever frame that was. EINA_FALSE if the canvas
 * is another engine or the zone is not inside it. */
static Eina_Bool
_e_comp_wl_capture_output_canvas_copy(Output_Source *os, void *pixels, int stride,
                                      const Eina_Rectangle *damage, unsigned int count)
{
   const unsigned char *base;
   int cw, ch;

   if (strcmp(ecore_evas_engine_name_get(e_comp->ee), "buffer")) return EINA_FALSE;
   base = (const unsigned char *)ecore_evas_buffer_pixels_get(e_comp->ee);
   ecore_evas_geometry_get(e_comp->ee, NULL, NULL, &cw, &ch);
   if ((!base) || (os->zone->x < 0) || (os->zone->y < 0) || ((os->zone->x + os->w) > cw) ||
       ((os->zone->y + os->h) > ch))
     return EINA_FALSE;
   e_comp_wl_capture_rows_copy(pixels, stride,
                               base + ((size_t)os->zone->y * cw * 4) + ((size_t)os->zone->x * 4),
                               cw * 4, 0xff000000, os->w, os->h, damage, count);
   return EINA_TRUE;
}

/* Writes the damage of the zone out of a frame, from the memory of the
 * buffer canvas or from the dmabuf of the GL one. EINA_FALSE if the canvas
 * gives neither, or the zone is not the size the sessions were told. */
static Eina_Bool
_e_comp_wl_capture_output_frame_copy(Output_Source *os, const E_Comp_Canvas_Frame *frame,
                                     void *pixels, int stride, const Eina_Rectangle *damage,
                                     unsigned int count)
{
   const void *src;
   int w, h, src_stride;

   if (e_comp_canvas_frame_zone_get(frame) != os->zone) return EINA_FALSE;
   if (e_comp_canvas_frame_pixels_get(frame, &src, &w, &h, &src_stride))
     {
        if ((w != os->w) || (h != os->h)) return EINA_FALSE;
        e_comp_wl_capture_rows_copy(pixels, stride, src, src_stride, 0xff000000, w, h, damage,
                                    count);
        return EINA_TRUE;
     }
   return _e_comp_wl_capture_output_dmabuf_copy(os, frame, pixels, stride, damage, count);
}

/* Notes that rect, or all of the output when it is NULL, changed while no
 * frame was wanted. */
static void
_e_comp_wl_capture_output_changed_add(Output_Source *os, const Eina_Rectangle *rect)
{
   Eina_Rectangle all = { 0, 0, os->w, os->h };

   if (!rect) rect = &all;
   if (!os->changed)
     {
        os->changed_box = *rect;
        os->changed = EINA_TRUE;
        return;
     }
   eina_rectangle_union(&os->changed_box, rect);
}

/* The bounding box of the damage of a frame, EINA_FALSE if it has none. */
static Eina_Bool
_e_comp_wl_capture_output_frame_box(const E_Comp_Canvas_Frame *frame, Eina_Rectangle *box)
{
   const Eina_Rectangle *damage;
   unsigned int count, i;

   damage = e_comp_canvas_frame_damage_get(frame, &count);
   if (!count) return EINA_FALSE;
   *box = damage[0];
   for (i = 1; i < count; i++) eina_rectangle_union(box, &damage[i]);
   return EINA_TRUE;
}

static E_Comp_Wl_Capture_Render
_e_comp_wl_capture_output_source_render(void *impl, void *pixels, int stride,
                                        const Eina_Rectangle *damage, unsigned int count)
{
   Output_Source *os = impl;
   unsigned int i;

   if (!os->zone) return E_COMP_WL_CAPTURE_RENDER_FAILED;
   if (os->frame)
     return _e_comp_wl_capture_output_frame_copy(os, os->frame, pixels, stride, damage, count) ?
       E_COMP_WL_CAPTURE_RENDER_DONE : E_COMP_WL_CAPTURE_RENDER_FAILED;
   if (_e_comp_wl_capture_output_canvas_copy(os, pixels, stride, damage, count))
     return E_COMP_WL_CAPTURE_RENDER_DONE;

   for (i = 0; i < count; i++)
     evas_damage_rectangle_add(e_comp->evas, os->zone->x + damage[i].x,
                               os->zone->y + damage[i].y, damage[i].w, damage[i].h);
   return E_COMP_WL_CAPTURE_RENDER_LATER;
}

static void
_e_comp_wl_capture_output_source_frame_cb(void *data, const E_Comp_Canvas_Frame *frame)
{
   Output_Source *os = (Output_Source *)data;
   Eina_Rectangle box;

   if (e_comp_canvas_frame_zone_get(frame) != os->zone) return;
   if (!os->wanted)
     {
        _e_comp_wl_capture_output_changed_add(os, _e_comp_wl_capture_output_frame_box(frame, &box) ?
                                              &box : NULL);
        return;
     }
   if (!_e_comp_wl_capture_output_frame_box(frame, &box))
     EINA_RECTANGLE_SET(&box, 0, 0, os->w, os->h);
   os->frame = frame;
   e_comp_wl_capture_source_damage(os->source, &box, ecore_time_get());
   os->frame = NULL;
}

static void
_e_comp_wl_capture_output_source_wanted_set(void *impl, Eina_Bool wanted)
{
   Output_Source *os = impl;

   os->wanted = wanted;
   if (!wanted) return;
   if (!os->changed) return;
   os->changed = EINA_FALSE;
   e_comp_wl_capture_source_damage(os->source, &os->changed_box, ecore_time_get());
}

static void
_e_comp_wl_capture_output_source_free(void *impl)
{
   Output_Source *os = impl;

   os->source = NULL;
   _e_comp_wl_capture_output_source_stop(os);
   _output_sources = eina_list_remove(_output_sources, os);
   free(os);
}

static const E_Comp_Wl_Capture_Source_Funcs _output_source_funcs =
{
   _e_comp_wl_capture_output_source_size_get,
   _e_comp_wl_capture_output_source_render,
   _e_comp_wl_capture_output_source_wanted_set,
   _e_comp_wl_capture_output_source_free
};

static void
_e_comp_wl_capture_output_cb_create_source(struct wl_client *client,
                                           struct wl_resource *resource EINA_UNUSED, uint32_t id,
                                           struct wl_resource *output_resource)
{
   static const uint32_t formats[] = { WL_SHM_FORMAT_XRGB8888 };
   E_Comp_Wl_Output *output = NULL, *o;
   E_Comp_Wl_Capture_Source *source;
   Output_Source *os;
   E_Zone *zone = NULL, *z;
   Eina_List *l;

   EINA_LIST_FOREACH(e_comp_wl->outputs, l, o)
     if (eina_list_data_find(o->resources, output_resource)) output = o;
   if (output)
     EINA_LIST_FOREACH(e_comp->zones, l, z)
       if (z->output == output) zone = z;

   os = E_NEW(Output_Source, 1);
   if (!os)
     {
        wl_client_post_no_memory(client);
        return;
     }
   _output_sources = eina_list_append(_output_sources, os);
   if (zone)
     {
        os->output = output;
        os->zone = zone;
        e_object_ref(E_OBJECT(zone));
        os->w = zone->w;
        os->h = zone->h;
     }
   /* os is freed by the call when it fails. */
   source = e_comp_wl_capture_source_add(client, id, &_output_source_funcs, os, formats,
                                         EINA_C_ARRAY_LENGTH(formats));
   if (!source) return;
   os->source = source;
   if (!zone)
     e_comp_wl_capture_source_stopped(source);
   else
     os->listener = e_comp_canvas_frame_listener_add(_e_comp_wl_capture_output_source_frame_cb, os);
}

static void
_e_comp_wl_capture_output_cb_destroy(struct wl_client *client EINA_UNUSED,
                                     struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct ext_output_image_capture_source_manager_v1_interface _output_interface =
{
   _e_comp_wl_capture_output_cb_create_source,
   _e_comp_wl_capture_output_cb_destroy
};

static void
_e_comp_wl_capture_output_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version,
                               uint32_t id)
{
   struct wl_resource *resource;

   resource = wl_resource_create(client, &ext_output_image_capture_source_manager_v1_interface,
                                 version, id);
   if (!resource)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(resource, &_output_interface, NULL, NULL);
}

static Eina_Bool
_e_comp_wl_capture_output_zone_resized_cb(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   E_Event_Zone_Move_Resize *ev = event;
   Output_Source *os;
   Eina_List *l;

   EINA_LIST_FOREACH(_output_sources, l, os)
     {
        if (os->zone != ev->zone) continue;
        if ((os->w == ev->zone->w) && (os->h == ev->zone->h))
          {
             if (!os->wanted) _e_comp_wl_capture_output_changed_add(os, NULL);
             continue;
          }
        os->w = ev->zone->w;
        os->h = ev->zone->h;
        if (os->source) e_comp_wl_capture_source_resized(os->source);
     }
   return ECORE_CALLBACK_PASS_ON;
}

static Eina_Bool
_e_comp_wl_capture_output_zone_del_cb(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   E_Event_Zone_Del *ev = event;
   Output_Source *os;
   Eina_List *l;

   EINA_LIST_FOREACH(_output_sources, l, os)
     if (os->zone == ev->zone) _e_comp_wl_capture_output_source_stop(os);
   return ECORE_CALLBACK_PASS_ON;
}

EINTERN void
e_comp_wl_capture_output_removed(E_Comp_Wl_Output *output)
{
   Output_Source *os;
   Eina_List *l;

   EINA_LIST_FOREACH(_output_sources, l, os)
     if (os->output == output) _e_comp_wl_capture_output_source_stop(os);
}

EINTERN Eina_Bool
e_comp_wl_capture_output_init(void)
{
   _global = wl_global_create(e_comp_wl->wl.disp,
                              &ext_output_image_capture_source_manager_v1_interface, 1, NULL,
                              _e_comp_wl_capture_output_bind);
   if (!_global)
     {
        ERR("Could not add ext_output_image_capture_source_manager_v1 to wayland globals");
        return EINA_FALSE;
     }
   E_LIST_HANDLER_APPEND(_handlers, E_EVENT_ZONE_MOVE_RESIZE,
                         _e_comp_wl_capture_output_zone_resized_cb, NULL);
   E_LIST_HANDLER_APPEND(_handlers, E_EVENT_ZONE_DEL, _e_comp_wl_capture_output_zone_del_cb, NULL);
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_capture_output_shutdown(void)
{
   Output_Source *os;
   Eina_List *l, *ll;

   if (!_global) return;
   EINA_LIST_FOREACH_SAFE(_output_sources, l, ll, os)
     _e_comp_wl_capture_output_source_stop(os);
   E_FREE_LIST(_handlers, ecore_event_handler_del);
   wl_global_destroy(_global);
   _global = NULL;
}
