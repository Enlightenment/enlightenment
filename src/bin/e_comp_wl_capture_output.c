/* ext_output_image_capture_source_manager_v1: a wl_output as a source of
 * ext_image_copy_capture_v1, on the backends whose canvas E renders itself
 * and tells of with the frame listener of e_comp_canvas.h.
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
 * (ecore_evas_buffer_pixels_get()), so it is the canvas as drawn then.
 *
 * A canvas that gives neither (X11, wl_drm and wl_wl) is read through an
 * Evas snapshot object over the zone: the canvas draws it with what is below,
 * and it holds that drawing. It is made when a frame is wanted, and kept
 * while sessions keep asking for frames: making it and deleting it each
 * repaint all of the zone of the live output. It goes once no frame was
 * wanted for SNAPSHOT_KEEP_SECONDS, and with the source. An object cannot
 * be made, moved or deleted from the listener, so a job makes it.
 *
 * The canvas draws all of a snapshot when anything under it changes, so
 * the damage the listener gives for it is always the zone: what a frame
 * changed is found by comparing its image with the one before. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "ext-image-capture-source-v1-server-protocol.h"
/* How long the snapshot is kept when no session wants a frame. */
#define SNAPSHOT_KEEP_SECONDS 1.0

typedef enum
{
   CONTENT_UNDECIDED,
   /* The frames carry the pixels, in memory or as a dmabuf. */
   CONTENT_FRAME,
   /* The frames do not: the snapshot object is the only way to read them. */
   CONTENT_SNAPSHOT
} Output_Content;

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
   /* Decided at the first frame told of while a frame is wanted. */
   Output_Content content;
   /* The snapshot object, while there is one, and whether the canvas has
    * drawn it since it was made or moved: its image is only then valid. */
   Evas_Object *snapshot;
   Eina_Bool snapshot_drawn;
   /* The image of the snapshot as of the last frame told of. */
   uint32_t *snapshot_last;
   /* The image _e_comp_wl_capture_output_snapshot_damage() is telling of, which render() copies. */
   const uint32_t *snapshot_image;
   /* A frame needs the snapshot to exist. */
   Eina_Bool snapshot_needed;
   /* Makes the snapshot, out of the listener. */
   Ecore_Job *job;
   /* Deletes the snapshot when no frame has been wanted for a while. */
   Ecore_Timer *snapshot_timer;
} Output_Source;

static struct wl_global *_global = NULL;
static Eina_List *_output_sources = NULL;
static Eina_List *_handlers = NULL;

static void
_e_comp_wl_capture_output_snapshot_del(Output_Source *os)
{
   if (!os->snapshot) return;
   evas_object_del(os->snapshot);
   os->snapshot = NULL;
   os->snapshot_drawn = EINA_FALSE;
   E_FREE(os->snapshot_last);
   E_FREE_FUNC(os->snapshot_timer, ecore_timer_del);
}

static void
_e_comp_wl_capture_output_snapshot_geometry_set(Output_Source *os)
{
   if (!os->snapshot) return;
   evas_object_geometry_set(os->snapshot, os->zone->x, os->zone->y, os->w, os->h);
   os->snapshot_drawn = EINA_FALSE;
   E_FREE(os->snapshot_last);
}

static void
_e_comp_wl_capture_output_snapshot_job_cb(void *data)
{
   Output_Source *os = data;

   os->job = NULL;
   if ((!os->snapshot_needed) || os->snapshot) return;
   os->snapshot = evas_object_image_filled_add(e_comp->evas);
   evas_object_pass_events_set(os->snapshot, 1);
   evas_object_layer_set(os->snapshot, EVAS_LAYER_MAX);
   evas_object_image_snapshot_set(os->snapshot, 1);
   _e_comp_wl_capture_output_snapshot_geometry_set(os);
   evas_object_show(os->snapshot);
   evas_damage_rectangle_add(e_comp->evas, os->zone->x, os->zone->y, os->w, os->h);
}

static Eina_Bool
_e_comp_wl_capture_output_snapshot_timer_cb(void *data)
{
   Output_Source *os = data;

   os->snapshot_timer = NULL;
   _e_comp_wl_capture_output_snapshot_del(os);
   return ECORE_CALLBACK_CANCEL;
}

static void
_e_comp_wl_capture_output_snapshot_job_schedule(Output_Source *os)
{
   if (!os->job) os->job = ecore_job_add(_e_comp_wl_capture_output_snapshot_job_cb, os);
}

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
   E_FREE_FUNC(os->job, ecore_job_del);
   _e_comp_wl_capture_output_snapshot_del(os);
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

/* The image of the snapshot object, as of the frame told of last. */
static const uint32_t *
_e_comp_wl_capture_output_snapshot_image_get(Output_Source *os)
{
   int w, h;

   evas_object_image_size_get(os->snapshot, &w, &h);
   if ((w != os->w) || (h != os->h)) return NULL;
   return evas_object_image_data_get(os->snapshot, EINA_FALSE);
}

/* Takes image as the one of the frame told of last, and sets box to where it
 * differs from the one before it: all of it when there was none. Only the
 * rows that differ are copied. Returns EINA_FALSE if nothing differs. */
static Eina_Bool
_e_comp_wl_capture_output_snapshot_changed(Output_Source *os, const uint32_t *image,
                                           Eina_Rectangle *box)
{
   int x1 = os->w, y1 = os->h, x2 = 0, y2 = 0, x, y;
   size_t size = (size_t)os->w * os->h * 4;

   if (!os->snapshot_last)
     {
        os->snapshot_last = malloc(size);
        if (!os->snapshot_last) return EINA_FALSE;
        memcpy(os->snapshot_last, image, size);
        EINA_RECTANGLE_SET(box, 0, 0, os->w, os->h);
        return EINA_TRUE;
     }
   for (y = 0; y < os->h; y++)
     {
        const uint32_t *row = image + ((size_t)y * os->w);
        uint32_t *last = os->snapshot_last + ((size_t)y * os->w);

        if (!memcmp(row, last, (size_t)os->w * 4)) continue;
        for (x = 0; x < os->w; x++)
          {
             if (!((row[x] ^ last[x]) & 0x00ffffff)) continue;
             if (x < x1) x1 = x;
             if (x >= x2) x2 = x + 1;
             if (y < y1) y1 = y;
             y2 = y + 1;
          }
        memcpy(last, row, (size_t)os->w * 4);
     }
   if (x2 <= x1) return EINA_FALSE;
   EINA_RECTANGLE_SET(box, x1, y1, x2 - x1, y2 - y1);
   return EINA_TRUE;
}

/* Tells the sessions what differs in image, which is the image of a frame
 * told of or of the output as it is, from what they were told of last. */
static void
_e_comp_wl_capture_output_snapshot_damage(Output_Source *os, const uint32_t *image)
{
   Eina_Rectangle box;

   if (!_e_comp_wl_capture_output_snapshot_changed(os, image, &box)) return;
   os->snapshot_image = image;
   e_comp_wl_capture_source_damage(os->source, &box, ecore_time_get());
   os->snapshot_image = NULL;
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

/* The image of the snapshot object, which the canvas drew with the pointer
 * and everything else of the zone. */
static Eina_Bool
_e_comp_wl_capture_output_snapshot_copy(Output_Source *os, const uint32_t *src, void *pixels,
                                        int stride, const Eina_Rectangle *damage,
                                        unsigned int count)
{
   /* Known deviation: where the pointer is an object of the main canvas (wl_drm)
    * it is in this frame whether or not the capturer set paint_cursors, although
    * ext-image-copy-capture-v1 says it must not be composited without the flag. */
   e_comp_wl_capture_rows_copy(pixels, stride, (const unsigned char *)src, os->w * 4,
                               0xff000000, os->w, os->h, damage, count);
   return EINA_TRUE;
}

/* Whether the canvas gives the pixels of a frame, in memory or as a dmabuf. */
static Eina_Bool
_e_comp_wl_capture_output_frame_has_content(const E_Comp_Canvas_Frame *frame)
{
   E_Comp_Canvas_Frame_Dmabuf dmabuf;
   unsigned int i;

   if (e_comp_canvas_frame_pixels_get(frame, NULL, NULL, NULL, NULL)) return EINA_TRUE;
   if (!e_comp_canvas_frame_dmabuf_get(frame, &dmabuf)) return EINA_FALSE;
   for (i = 0; i < dmabuf.plane_count; i++) close(dmabuf.fd[i]);
   return EINA_TRUE;
}

static E_Comp_Wl_Capture_Render
_e_comp_wl_capture_output_source_render(void *impl, void *pixels, int stride,
                                        const Eina_Rectangle *damage, unsigned int count)
{
   Output_Source *os = impl;
   unsigned int i;

   if (!os->zone) return E_COMP_WL_CAPTURE_RENDER_FAILED;
   if (os->content == CONTENT_SNAPSHOT)
     {
        if ((os->snapshot) && (os->snapshot_drawn))
          {
             const uint32_t *image = os->snapshot_image ? os->snapshot_image :
               _e_comp_wl_capture_output_snapshot_image_get(os);
             Eina_Rectangle box;

             if (!image) return E_COMP_WL_CAPTURE_RENDER_FAILED;
             /* Called from _e_comp_wl_capture_output_snapshot_damage(), the image was taken at
              * once. Otherwise what it shows that the sessions were not told of is told
              * now, and they get it with their next frame. */
             if ((!os->snapshot_image) &&
                 (_e_comp_wl_capture_output_snapshot_changed(os, image, &box)))
               e_comp_wl_capture_source_damage(os->source, &box, ecore_time_get());
             return _e_comp_wl_capture_output_snapshot_copy(os, image, pixels, stride, damage,
                                                            count) ?
               E_COMP_WL_CAPTURE_RENDER_DONE : E_COMP_WL_CAPTURE_RENDER_FAILED;
          }
        os->snapshot_needed = EINA_TRUE;
        _e_comp_wl_capture_output_snapshot_job_schedule(os);
        return E_COMP_WL_CAPTURE_RENDER_LATER;
     }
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
   const uint32_t *image;
   Eina_Rectangle box;

   if (e_comp_canvas_frame_zone_get(frame) != os->zone) return;
   if (os->snapshot) os->snapshot_drawn = EINA_TRUE;
   if (!os->wanted)
     {
        _e_comp_wl_capture_output_changed_add(os, _e_comp_wl_capture_output_frame_box(frame, &box) ?
                                              &box : NULL);
        return;
     }
   if (os->content == CONTENT_UNDECIDED)
     os->content = _e_comp_wl_capture_output_frame_has_content(frame) ?
       CONTENT_FRAME : CONTENT_SNAPSHOT;
   if (os->content == CONTENT_SNAPSHOT)
     {
        if (!os->snapshot)
          {
             /* The zone changed and nothing holds what it looks like: the
              * first frame of the snapshot says it all. */
             os->snapshot_needed = EINA_TRUE;
             _e_comp_wl_capture_output_snapshot_job_schedule(os);
             return;
          }
        image = _e_comp_wl_capture_output_snapshot_image_get(os);
        if (image) _e_comp_wl_capture_output_snapshot_damage(os, image);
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
   if (!wanted)
     {
        os->snapshot_needed = EINA_FALSE;
        if ((os->snapshot) && (!os->snapshot_timer))
          os->snapshot_timer =
            ecore_timer_loop_add(SNAPSHOT_KEEP_SECONDS,
                                 _e_comp_wl_capture_output_snapshot_timer_cb, os);
        return;
     }
   E_FREE_FUNC(os->snapshot_timer, ecore_timer_del);
   if (!os->changed) return;
   os->changed = EINA_FALSE;
   if ((os->content == CONTENT_SNAPSHOT) && (os->snapshot) && (os->snapshot_drawn))
     {
        /* The frames since were of an output that may look as it did: a
         * canvas that renders to read a pixel, say. */
        const uint32_t *image = _e_comp_wl_capture_output_snapshot_image_get(os);

        if (image)
          {
             _e_comp_wl_capture_output_snapshot_damage(os, image);
             return;
          }
     }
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

static Eina_Bool
_e_comp_wl_capture_output_source_area_get(void *impl, Eina_Rectangle *area)
{
   Output_Source *os = impl;

   if (!os->zone) return EINA_FALSE;
   EINA_RECTANGLE_SET(area, os->zone->x, os->zone->y, os->w, os->h);
   return EINA_TRUE;
}

static const E_Comp_Wl_Capture_Source_Funcs _output_source_funcs =
{
   _e_comp_wl_capture_output_source_size_get,
   _e_comp_wl_capture_output_source_render,
   _e_comp_wl_capture_output_source_area_get,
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
             _e_comp_wl_capture_output_snapshot_geometry_set(os);
             if (!os->wanted) _e_comp_wl_capture_output_changed_add(os, NULL);
             if (os->source) e_comp_wl_capture_source_area_changed(os->source);
             continue;
          }
        os->w = ev->zone->w;
        os->h = ev->zone->h;
        _e_comp_wl_capture_output_snapshot_geometry_set(os);
        if (os->source)
          {
             e_comp_wl_capture_source_resized(os->source);
             e_comp_wl_capture_source_area_changed(os->source);
          }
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
