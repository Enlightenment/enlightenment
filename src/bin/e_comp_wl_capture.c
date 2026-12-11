/* ext_image_copy_capture_v1: sessions and frames, for clients granted
 * screen_capture (see e_comp_wl_privileges.c), over sources that say what a
 * frame is (e_comp_wl_capture.h).
 *
 * A source outlives its resource for as long as a session made from it
 * exists, since the protocol lets a client destroy the source right after
 * making the session. A frame outlives its session the same way, and then
 * only ever fails. A frame is pending from its capture request until a
 * change of the source gives it something new to show; while one is, the
 * source is wanted. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "ext-image-capture-source-v1-server-protocol.h"
#include "ext-image-copy-capture-v1-server-protocol.h"

/* The rectangles kept for a session or a frame before they are merged into
 * their bounding box. */
#define DAMAGE_MAX 16

typedef struct _Session Session;
typedef struct _Frame Frame;

struct _E_Comp_Wl_Capture_Source
{
   const E_Comp_Wl_Capture_Source_Funcs *funcs;
   void *impl;
   uint32_t *formats;
   unsigned int format_count;
   Eina_List *sessions;
   unsigned int refs;
   Eina_Bool stopped;
   Eina_Bool wanted;
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   /* What the source takes as dmabuf (e_comp_wl_capture_source_dmabuf_set()):
    * no modifier when it takes none. The canvas it draws with, when it has
    * one, and the targets of the dmabufs the clients gave, which belong to
    * that canvas and have its size. */
   dev_t device;
   uint64_t *modifiers;
   unsigned int modifier_count;
   Ecore_Evas *canvas;
   Eina_List *targets;
#endif
};

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
struct _E_Comp_Wl_Capture_Target
{
   E_Comp_Wl_Capture_Source *source;
   struct wl_resource *buffer;
   struct wl_listener buffer_destroy;
   Ecore_Evas_Gl_Drm_Target *target;
   /* Drawn into since it was made: until then it holds nothing, and what is
    * stale in it is all of it. */
   Eina_Bool drawn;
};
#endif

struct _Session
{
   struct wl_resource *resource;
   E_Comp_Wl_Capture_Source *source;
   Frame *frame;
   /* The size of the buffers it asks for, 0x0 until the source has one. */
   int w, h;
   /* What the source changed since the last frame this session sent, and
    * when; or, with undelivered, all of it. */
   Eina_List *damage;
   double time;
   Eina_Bool undelivered;
};

struct _Frame
{
   struct wl_resource *resource;
   /* NULL once the session was destroyed. */
   Session *session;
   struct wl_resource *buffer;
   struct wl_listener buffer_destroy;
   /* The damage the client says its buffer has accumulated. */
   Eina_List *damage;
   Eina_Bool captured;
   /* Captured, and waiting for the source to change. */
   Eina_Bool pending;
   /* The source was asked to draw what this frame shows, and the frame is
    * sent from the report of the change that follows. */
   Eina_Bool requested;
};

static struct wl_global *_global = NULL;
static Eina_List *_sources = NULL;
/* Frames are sent one at a time: what a source does to write one can make
 * it, or another source, report a change, and the frames that change
 * is for wait until this one is sent. */
static unsigned int _delivering = 0;
static Eina_List *_deferred = NULL;

static void _e_comp_wl_capture_source_wanted_update(E_Comp_Wl_Capture_Source *source);
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
static void _e_comp_wl_capture_source_targets_free(E_Comp_Wl_Capture_Source *source);
#endif

static void
_e_comp_wl_capture_damage_free(Eina_List **list)
{
   Eina_Rectangle *r;

   EINA_LIST_FREE(*list, r)
     free(r);
}

/* Appends a rectangle to a list; the list stays short by becoming its own
 * bounding box when it grows. */
static void
_e_comp_wl_capture_damage_add(Eina_List **list, int x, int y, int w, int h)
{
   Eina_Rectangle *r;

   r = E_NEW(Eina_Rectangle, 1);
   if (!r) return;
   EINA_RECTANGLE_SET(r, x, y, w, h);
   *list = eina_list_append(*list, r);
   if (eina_list_count(*list) > DAMAGE_MAX)
     {
        Eina_Rectangle box = *r;
        Eina_List *l;

        EINA_LIST_FOREACH(*list, l, r)
          {
             int x2 = box.x + box.w, y2 = box.y + box.h;

             if (r->x < box.x) box.x = r->x;
             if (r->y < box.y) box.y = r->y;
             if ((r->x + r->w) > x2) x2 = r->x + r->w;
             if ((r->y + r->h) > y2) y2 = r->y + r->h;
             box.w = x2 - box.x;
             box.h = y2 - box.y;
          }
        _e_comp_wl_capture_damage_free(list);
        _e_comp_wl_capture_damage_add(list, box.x, box.y, box.w, box.h);
     }
}

EINTERN void
e_comp_wl_capture_rows_copy(void *pixels, int stride, const unsigned char *src, int src_stride,
                            uint32_t alpha, int w, int h, const Eina_Rectangle *damage,
                            unsigned int count)
{
   unsigned int i;

   for (i = 0; i < count; i++)
     {
        int x = damage[i].x, y = damage[i].y;
        int x2 = damage[i].x + damage[i].w, y2 = damage[i].y + damage[i].h;

        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 > w) x2 = w;
        if (y2 > h) y2 = h;
        for (; y < y2; y++)
          {
             const uint32_t *from = (const uint32_t *)(src + ((size_t)y * src_stride)) + x;
             uint32_t *to = (uint32_t *)((unsigned char *)pixels + ((size_t)y * stride)) + x;
             int n = x2 - x, k;

             for (k = 0; k < n; k++) to[k] = from[k] | alpha;
          }
     }
}

EINTERN Eina_Bool
e_comp_wl_capture_damage_read(void *pixels, int stride, int w, int h,
                              const Eina_Rectangle *damage, unsigned int count,
                              E_Comp_Wl_Capture_Read_Cb read_cb, void *data)
{
   unsigned int i;

   for (i = 0; i < count; i++)
     {
        int x = damage[i].x, y = damage[i].y;
        int x2 = damage[i].x + damage[i].w, y2 = damage[i].y + damage[i].h;

        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x2 > w) x2 = w;
        if (y2 > h) y2 = h;
        if ((x2 <= x) || (y2 <= y)) continue;
        if (!read_cb(data, x, y, x2 - x, y2 - y,
                     (unsigned char *)pixels + ((size_t)y * stride) + ((size_t)x * 4), stride))
          return EINA_FALSE;
     }
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_capture_source_ref(E_Comp_Wl_Capture_Source *source)
{
   source->refs++;
}

EINTERN void
e_comp_wl_capture_source_unref(E_Comp_Wl_Capture_Source *source)
{
   if (--source->refs) return;
   _sources = eina_list_remove(_sources, source);
   _deferred = eina_list_remove(_deferred, source);
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   _e_comp_wl_capture_source_targets_free(source);
   free(source->modifiers);
#endif
   source->funcs->free(source->impl);
   free(source->formats);
   free(source);
}

static void
_e_comp_wl_capture_session_constraints_send(Session *session)
{
   E_Comp_Wl_Capture_Source *source = session->source;
   unsigned int i;

   ext_image_copy_capture_session_v1_send_buffer_size(session->resource, session->w, session->h);
   for (i = 0; i < source->format_count; i++)
     ext_image_copy_capture_session_v1_send_shm_format(session->resource, source->formats[i]);
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (source->modifier_count)
     {
        struct wl_array array;
        void *data;

        wl_array_init(&array);
        data = wl_array_add(&array, sizeof(dev_t));
        if (data)
          {
             memcpy(data, &source->device, sizeof(dev_t));
             ext_image_copy_capture_session_v1_send_dmabuf_device(session->resource, &array);
          }
        wl_array_release(&array);
        wl_array_init(&array);
        data = wl_array_add(&array, source->modifier_count * sizeof(uint64_t));
        if (data)
          {
             memcpy(data, source->modifiers, source->modifier_count * sizeof(uint64_t));
             ext_image_copy_capture_session_v1_send_dmabuf_format(session->resource,
                                                                  DMABUF_FORMAT_XRGB8888, &array);
          }
        wl_array_release(&array);
     }
#endif
   ext_image_copy_capture_session_v1_send_done(session->resource);
}

static void
_e_comp_wl_capture_frame_fail(Frame *frame, uint32_t reason)
{
   frame->pending = EINA_FALSE;
   ext_image_copy_capture_frame_v1_send_failed(frame->resource, reason);
   if (frame->session) _e_comp_wl_capture_source_wanted_update(frame->session->source);
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
/* Whether a dmabuf is what the source offered: of its size, XRGB8888, drawn
 * top to bottom, and of one of its modifiers on every plane. */
static Eina_Bool
_e_comp_wl_capture_dmabuf_fits(const Session *session, const struct linux_dmabuf_buffer *dmabuf)
{
   const E_Comp_Wl_Capture_Source *source = session->source;
   const struct dmabuf_attributes *attr = &dmabuf->attributes;
   unsigned int i;
   int plane;

   if ((!session->w) || (!session->h)) return EINA_FALSE;
   if ((attr->width != session->w) || (attr->height != session->h) ||
       (attr->format != DMABUF_FORMAT_XRGB8888) || attr->flags ||
       (attr->n_planes < 1) || (attr->n_planes > MAX_DMABUF_PLANES))
     return EINA_FALSE;
   for (plane = 1; plane < attr->n_planes; plane++)
     if (attr->modifier[plane] != attr->modifier[0]) return EINA_FALSE;
   for (i = 0; i < source->modifier_count; i++)
     if (source->modifiers[i] == attr->modifier[0]) return EINA_TRUE;
   return EINA_FALSE;
}
#endif

/* Whether a buffer is of a kind the source takes: shared memory, and a dmabuf
 * when the source offers them. */
static Eina_Bool
_e_comp_wl_capture_buffer_known(const E_Comp_Wl_Capture_Source *source, struct wl_resource *buffer)
{
   if (wl_shm_buffer_get(buffer)) return EINA_TRUE;
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   return source->modifier_count && linux_dmabuf_buffer_get(buffer);
#else
   (void)source;
   return EINA_FALSE;
#endif
}

static Eina_Bool
_e_comp_wl_capture_shm_fits(const Session *session, struct wl_shm_buffer *shm)
{
   unsigned int i;

   if ((!session->w) || (!session->h)) return EINA_FALSE;
   if ((wl_shm_buffer_get_width(shm) != session->w) ||
       (wl_shm_buffer_get_height(shm) != session->h) ||
       (wl_shm_buffer_get_stride(shm) < (session->w * 4)))
     return EINA_FALSE;
   for (i = 0; i < session->source->format_count; i++)
     if (wl_shm_buffer_get_format(shm) == session->source->formats[i]) return EINA_TRUE;
   return EINA_FALSE;
}

/* Whether a buffer is one the session accepts: of its size, and, for shared
 * memory, of a format and stride a source can write. */
static Eina_Bool
_e_comp_wl_capture_buffer_fits(const Session *session, struct wl_resource *buffer)
{
   struct wl_shm_buffer *shm = wl_shm_buffer_get(buffer);

   if (shm) return _e_comp_wl_capture_shm_fits(session, shm);
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (session->source->modifier_count)
     {
        const struct linux_dmabuf_buffer *dmabuf = linux_dmabuf_buffer_get(buffer);

        return dmabuf && _e_comp_wl_capture_dmabuf_fits(session, dmabuf);
     }
#endif
   return EINA_FALSE;
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
EINTERN Ecore_Evas_Gl_Drm_Target *
e_comp_wl_capture_target_get(E_Comp_Wl_Capture_Target *target)
{
   return target->target;
}

static void
_e_comp_wl_capture_target_free(E_Comp_Wl_Capture_Target *target)
{
   target->source->targets = eina_list_remove(target->source->targets, target);
   wl_list_remove(&target->buffer_destroy.link);
   ecore_evas_gl_drm_target_free(target->target);
   free(target);
}

static void
_e_comp_wl_capture_source_targets_free(E_Comp_Wl_Capture_Source *source)
{
   E_Comp_Wl_Capture_Target *target;

   EINA_LIST_FREE(source->targets, target)
     {
        wl_list_remove(&target->buffer_destroy.link);
        ecore_evas_gl_drm_target_free(target->target);
        free(target);
     }
}

static void
_e_comp_wl_capture_target_buffer_destroy_cb(struct wl_listener *listener, void *data EINA_UNUSED)
{
   E_Comp_Wl_Capture_Target *target = wl_container_of(listener, target, buffer_destroy);

   _e_comp_wl_capture_target_free(target);
}

/* The target of the dmabuf buffer of a client for the canvas of source: made
 * the first time, and kept until the buffer goes or the canvas does. NULL when
 * the source has no canvas or the canvas cannot draw into it. The buffer fits
 * the session: see _e_comp_wl_capture_buffer_fits(). */
static E_Comp_Wl_Capture_Target *
_e_comp_wl_capture_target_find(E_Comp_Wl_Capture_Source *source, struct wl_resource *buffer)
{
   const struct linux_dmabuf_buffer *dmabuf = linux_dmabuf_buffer_get(buffer);
   E_Comp_Wl_Capture_Target *target;
   Ecore_Evas_Gl_Drm_Dmabuf import;
   Eina_List *l;
   int i;

   EINA_LIST_FOREACH(source->targets, l, target)
     if (target->buffer == buffer) return target;
   if (!dmabuf) return NULL;
   if ((!source->canvas) && source->funcs->canvas_need) source->funcs->canvas_need(source->impl);
   if (!source->canvas) return NULL;
   memset(&import, 0, sizeof(import));
   import.modifier = dmabuf->attributes.modifier[0];
   import.format = dmabuf->attributes.format;
   import.w = dmabuf->attributes.width;
   import.h = dmabuf->attributes.height;
   import.plane_count = dmabuf->attributes.n_planes;
   for (i = 0; i < 4; i++)
     {
        import.fd[i] = (i < dmabuf->attributes.n_planes) ? dmabuf->attributes.fd[i] : -1;
        import.stride[i] = dmabuf->attributes.stride[i];
        import.offset[i] = dmabuf->attributes.offset[i];
     }
   target = E_NEW(E_Comp_Wl_Capture_Target, 1);
   if (!target) return NULL;
   target->target = ecore_evas_gl_drm_target_new(source->canvas, &import);
   if (!target->target)
     {
        DBG("cannot draw into a %dx%d dmabuf of modifier %#llx for a capture", import.w, import.h,
            (unsigned long long)import.modifier);
        free(target);
        return NULL;
     }
   target->source = source;
   target->buffer = buffer;
   target->buffer_destroy.notify = _e_comp_wl_capture_target_buffer_destroy_cb;
   wl_resource_add_destroy_listener(buffer, &target->buffer_destroy);
   source->targets = eina_list_append(source->targets, target);
   return target;
}

EINTERN void
e_comp_wl_capture_source_dmabuf_set(E_Comp_Wl_Capture_Source *source, dev_t device,
                                    const uint64_t *modifiers, unsigned int count)
{
   EINA_SAFETY_ON_NULL_RETURN(modifiers);
   EINA_SAFETY_ON_TRUE_RETURN(!count);
   EINA_SAFETY_ON_NULL_RETURN(source->funcs->render_dmabuf);
   EINA_SAFETY_ON_TRUE_RETURN(!!source->modifier_count);
   source->modifiers = malloc(count * sizeof(uint64_t));
   if (!source->modifiers) return;
   memcpy(source->modifiers, modifiers, count * sizeof(uint64_t));
   source->modifier_count = count;
   source->device = device;
}

EINTERN void
e_comp_wl_capture_source_canvas_set(E_Comp_Wl_Capture_Source *source, Ecore_Evas *canvas)
{
   _e_comp_wl_capture_source_targets_free(source);
   source->canvas = canvas;
}
#endif

/* What a session gave to the frame being written: the damage is detached
 * from the session first, so that a change reported while the source writes
 * is kept for the next frame, and a frame says what it wrote and no more. */
typedef struct
{
   Eina_List *damage;
   Eina_Bool undelivered;
   double time;
} Frame_Damage;

static void
_e_comp_wl_capture_frame_damage_give_back(Session *session, Frame_Damage *given)
{
   session->damage = eina_list_merge(given->damage, session->damage);
   given->damage = NULL;
   if (given->undelivered) session->undelivered = EINA_TRUE;
   if (given->time > session->time) session->time = given->time;
   if (eina_list_count(session->damage) > DAMAGE_MAX)
     {
        _e_comp_wl_capture_damage_free(&session->damage);
        _e_comp_wl_capture_damage_add(&session->damage, 0, 0, session->w, session->h);
     }
}

/* Writes what the source shows into the buffer of the frame and sends what
 * a frame carries. The buffer fits the session: it was checked when the
 * frame was captured, and when the session was told of a new size
 * (e_comp_wl_capture_source_resized()), which fails the frames it does not
 * fit. The pool of the client is read under the guard of
 * e_comp_wl_shm.c, so that one that was truncated ends the client with an
 * error instead of ending E with a SIGBUS. */
static void
_e_comp_wl_capture_frame_deliver(Frame *frame)
{
   Session *session = frame->session;
   E_Comp_Wl_Capture_Source *source = session->source;
   Eina_Rectangle rects[2 * DAMAGE_MAX + 2], *r;
   E_Comp_Wl_Capture_Render result;
   Frame_Damage given;
   E_Comp_Wl_Buffer *buffer;
   struct wl_shm_buffer *shm;
   struct wl_shm_pool *pool;
   E_Comp_Wl_Capture_Target *target = NULL;
   unsigned int count = 0;
   Eina_List *l;
   double time;
   uint64_t sec;

   shm = frame->buffer ? wl_shm_buffer_get(frame->buffer) : NULL;
   buffer = shm ? e_comp_wl_buffer_get(frame->buffer) : NULL;
   pool = buffer ? wl_shm_buffer_ref_pool(shm) : NULL;
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (frame->buffer && (!shm) && source->funcs->render_dmabuf)
     target = _e_comp_wl_capture_target_find(source, frame->buffer);
#endif
   if ((!pool) && (!target))
     {
        _e_comp_wl_capture_frame_fail(frame,
                                      EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN);
        return;
     }

   given.damage = session->damage;
   given.undelivered = session->undelivered;
   given.time = session->time;
   session->damage = NULL;
   session->undelivered = EINA_FALSE;
   session->time = 0.0;

   if (given.undelivered)
     {
        EINA_RECTANGLE_SET(&rects[count], 0, 0, session->w, session->h);
        count++;
     }
   else
     {
        EINA_LIST_FOREACH(given.damage, l, r)
          rects[count++] = *r;
        EINA_LIST_FOREACH(frame->damage, l, r)
          rects[count++] = *r;
     }
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (target)
     {
        if (!target->drawn)
          {
             EINA_RECTANGLE_SET(&rects[0], 0, 0, session->w, session->h);
             count = 1;
          }
        result = source->funcs->render_dmabuf(source->impl, target, rects, count);
        if (result == E_COMP_WL_CAPTURE_RENDER_DONE) target->drawn = EINA_TRUE;
        /* After a failed render the target holds part of a frame, and every
         * target of the canvas may be dead: the EFL says so of a canvas whose
         * output was replaced. They are made again by the next frames. */
        else if (result == E_COMP_WL_CAPTURE_RENDER_FAILED)
          _e_comp_wl_capture_source_targets_free(source);
     }
   else
#endif
     {
        e_comp_wl_shm_guard_add(pool, buffer);
        result = source->funcs->render(source->impl, wl_shm_buffer_get_data(shm),
                                       wl_shm_buffer_get_stride(shm), rects, count);
        e_comp_wl_shm_guard_release(pool, buffer);
        wl_shm_pool_unref(pool);
     }

   if (result == E_COMP_WL_CAPTURE_RENDER_LATER)
     {
        _e_comp_wl_capture_frame_damage_give_back(session, &given);
        frame->pending = EINA_TRUE;
        frame->requested = EINA_TRUE;
        _e_comp_wl_capture_source_wanted_update(source);
        return;
     }
   if (result == E_COMP_WL_CAPTURE_RENDER_FAILED)
     {
        _e_comp_wl_capture_damage_free(&given.damage);
        session->undelivered = EINA_TRUE;
        _e_comp_wl_capture_frame_fail(frame,
                                      EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN);
        return;
     }

   frame->pending = EINA_FALSE;
   ext_image_copy_capture_frame_v1_send_transform(frame->resource, WL_OUTPUT_TRANSFORM_NORMAL);
   if (given.undelivered)
     ext_image_copy_capture_frame_v1_send_damage(frame->resource, 0, 0, session->w, session->h);
   else
     EINA_LIST_FOREACH(given.damage, l, r)
       ext_image_copy_capture_frame_v1_send_damage(frame->resource, r->x, r->y, r->w, r->h);
   time = (given.time > 0.0) ? given.time : ecore_time_get();
   sec = (uint64_t)time;
   ext_image_copy_capture_frame_v1_send_presentation_time(frame->resource, sec >> 32,
                                                          sec & 0xffffffff,
                                                          (time - (double)sec) * 1000000000.0);
   ext_image_copy_capture_frame_v1_send_ready(frame->resource);
   _e_comp_wl_capture_damage_free(&given.damage);
   _e_comp_wl_capture_source_wanted_update(source);
}

/* Sends the frames of source that wait and have something to show. */
static void
_e_comp_wl_capture_source_deliver_now(E_Comp_Wl_Capture_Source *source)
{
   Session *session;
   Eina_List *l;

   if (source->stopped) return;
   EINA_LIST_FOREACH(source->sessions, l, session)
     {
        Frame *frame = session->frame;

        if ((!frame) || (!frame->pending) || (!session->w)) continue;
        if ((!session->undelivered) && (!session->damage)) continue;
        _e_comp_wl_capture_frame_deliver(frame);
     }
}

static void
_e_comp_wl_capture_delivery_begin(void)
{
   _delivering++;
}

static void
_e_comp_wl_capture_delivery_end(void)
{
   if (--_delivering) return;
   while (_deferred)
     {
        E_Comp_Wl_Capture_Source *source = eina_list_data_get(_deferred);

        _deferred = eina_list_remove_list(_deferred, _deferred);
        _delivering++;
        _e_comp_wl_capture_source_deliver_now(source);
        _delivering--;
     }
}

/* The frames of source that wait are sent now, or when the one being sent
 * is. */
static void
_e_comp_wl_capture_source_deliver(E_Comp_Wl_Capture_Source *source)
{
   if (_delivering)
     {
        if (!eina_list_data_find(_deferred, source))
          _deferred = eina_list_append(_deferred, source);
        return;
     }
   _e_comp_wl_capture_delivery_begin();
   _e_comp_wl_capture_source_deliver_now(source);
   _e_comp_wl_capture_delivery_end();
}

static void
_e_comp_wl_capture_source_wanted_update(E_Comp_Wl_Capture_Source *source)
{
   Session *session;
   Eina_Bool wanted = EINA_FALSE;
   Eina_List *l;

   if (!source->stopped)
     EINA_LIST_FOREACH(source->sessions, l, session)
       if (session->frame && session->frame->pending) wanted = EINA_TRUE;
   if (wanted == source->wanted) return;
   source->wanted = wanted;
   source->funcs->wanted_set(source->impl, wanted);
}

static void
_e_comp_wl_capture_frame_cb_destroy(struct wl_client *client EINA_UNUSED,
                                    struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_comp_wl_capture_frame_buffer_detach(Frame *frame)
{
   if (!frame->buffer) return;
   wl_list_remove(&frame->buffer_destroy.link);
   frame->buffer = NULL;
}

static void
_e_comp_wl_capture_frame_buffer_destroy_cb(struct wl_listener *listener, void *data EINA_UNUSED)
{
   Frame *frame = wl_container_of(listener, frame, buffer_destroy);

   frame->buffer = NULL;
   wl_list_remove(&frame->buffer_destroy.link);
}

static void
_e_comp_wl_capture_frame_cb_attach_buffer(struct wl_client *client EINA_UNUSED,
                                          struct wl_resource *resource, struct wl_resource *buffer)
{
   Frame *frame = wl_resource_get_user_data(resource);

   if (frame->captured)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_ALREADY_CAPTURED,
                               "the frame was captured");
        return;
     }
   _e_comp_wl_capture_frame_buffer_detach(frame);
   frame->buffer = buffer;
   frame->buffer_destroy.notify = _e_comp_wl_capture_frame_buffer_destroy_cb;
   wl_resource_add_destroy_listener(buffer, &frame->buffer_destroy);
}

static void
_e_comp_wl_capture_frame_cb_damage_buffer(struct wl_client *client EINA_UNUSED,
                                          struct wl_resource *resource, int32_t x, int32_t y,
                                          int32_t w, int32_t h)
{
   Frame *frame = wl_resource_get_user_data(resource);

   if (frame->captured)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_ALREADY_CAPTURED,
                               "the frame was captured");
        return;
     }
   if ((x < 0) || (y < 0) || (w <= 0) || (h <= 0))
     {
        wl_resource_post_error(resource,
                               EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_INVALID_BUFFER_DAMAGE,
                               "damage %d,%d %dx%d", x, y, w, h);
        return;
     }
   /* A buffer is not wider than INT32_MAX, so what goes past it is of no
    * use, and the sums of _e_comp_wl_capture_damage_add() stay in 32 bits. The buffer may not
    * be attached yet, and its size is only known at capture. */
   if (w > (INT32_MAX - x)) w = INT32_MAX - x;
   if (h > (INT32_MAX - y)) h = INT32_MAX - y;
   if ((w <= 0) || (h <= 0)) return;
   _e_comp_wl_capture_damage_add(&frame->damage, x, y, w, h);
}

/* The size of a buffer of a client, shared memory or dmabuf. */
static Eina_Bool
_e_comp_wl_capture_buffer_size_get(struct wl_resource *buffer, int *w, int *h)
{
   struct wl_shm_buffer *shm = wl_shm_buffer_get(buffer);
   const struct linux_dmabuf_buffer *dmabuf;

   if (shm)
     {
        *w = wl_shm_buffer_get_width(shm);
        *h = wl_shm_buffer_get_height(shm);
        return EINA_TRUE;
     }
   dmabuf = linux_dmabuf_buffer_get(buffer);
   if (!dmabuf) return EINA_FALSE;
   *w = dmabuf->attributes.width;
   *h = dmabuf->attributes.height;
   return EINA_TRUE;
}

/* The damage a client gives is whatever it holds of the buffer it attaches:
 * what is outside the buffer is of no use, and is not an error. The sums
 * are of 64 bits, for sizes that go up to INT32_MAX. */
static void
_e_comp_wl_capture_frame_damage_clip(Frame *frame, int w, int h)
{
   Eina_Rectangle *r;
   Eina_List *l, *ll;

   EINA_LIST_FOREACH_SAFE(frame->damage, l, ll, r)
     {
        int64_t x2 = (int64_t)r->x + r->w, y2 = (int64_t)r->y + r->h;

        if (x2 > w) x2 = w;
        if (y2 > h) y2 = h;
        if ((r->x >= x2) || (r->y >= y2))
          {
             frame->damage = eina_list_remove_list(frame->damage, l);
             free(r);
             continue;
          }
        r->w = x2 - r->x;
        r->h = y2 - r->y;
     }
}

static void
_e_comp_wl_capture_frame_cb_capture(struct wl_client *client EINA_UNUSED,
                                    struct wl_resource *resource)
{
   Frame *frame = wl_resource_get_user_data(resource);
   Session *session = frame->session;
   int w, h;

   if (frame->captured)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_ALREADY_CAPTURED,
                               "the frame was captured");
        return;
     }
   if (!frame->buffer)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_NO_BUFFER,
                               "capture without a buffer");
        return;
     }
   if (_e_comp_wl_capture_buffer_size_get(frame->buffer, &w, &h))
     _e_comp_wl_capture_frame_damage_clip(frame, w, h);
   frame->captured = EINA_TRUE;

   if (!session)
     {
        _e_comp_wl_capture_frame_fail(frame,
                                      EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED);
        return;
     }
   if (session->source->stopped)
     {
        _e_comp_wl_capture_frame_fail(frame,
                                      EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED);
        return;
     }
   /* A source of no size yet has no constraints to hold a buffer to: the
    * frame waits for them. */
   if ((!_e_comp_wl_capture_buffer_known(session->source, frame->buffer)) ||
       (session->w && (!_e_comp_wl_capture_buffer_fits(session, frame->buffer))))
     {
        _e_comp_wl_capture_frame_fail(frame,
                                      EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS);
        return;
     }

   /* Wanting a frame is what makes a source that changed while none was
    * wanted tell every one of its sessions where, and it sends this frame
    * when it does: a session that holds damage from before must not be
    * sent that alone. */
   frame->pending = EINA_TRUE;
   _e_comp_wl_capture_source_wanted_update(session->source);
   if ((!frame->pending) || frame->requested) return;
   if (session->w && (session->undelivered || session->damage))
     {
        _e_comp_wl_capture_delivery_begin();
        _e_comp_wl_capture_frame_deliver(frame);
        _e_comp_wl_capture_delivery_end();
     }
}

static const struct ext_image_copy_capture_frame_v1_interface _frame_interface =
{
   _e_comp_wl_capture_frame_cb_destroy,
   _e_comp_wl_capture_frame_cb_attach_buffer,
   _e_comp_wl_capture_frame_cb_damage_buffer,
   _e_comp_wl_capture_frame_cb_capture
};

static void
_e_comp_wl_capture_frame_destroy_cb(struct wl_resource *resource)
{
   Frame *frame = wl_resource_get_user_data(resource);
   Session *session = frame->session;

   _e_comp_wl_capture_frame_buffer_detach(frame);
   _e_comp_wl_capture_damage_free(&frame->damage);
   if (session)
     {
        session->frame = NULL;
        if (frame->pending) _e_comp_wl_capture_source_wanted_update(session->source);
     }
   free(frame);
}

static void
_e_comp_wl_capture_session_cb_create_frame(struct wl_client *client, struct wl_resource *resource,
                                           uint32_t id)
{
   Session *session = wl_resource_get_user_data(resource);
   Frame *frame;

   if (session->frame)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_SESSION_V1_ERROR_DUPLICATE_FRAME,
                               "create_frame before the last frame was destroyed");
        return;
     }
   frame = E_NEW(Frame, 1);
   if (!frame)
     {
        wl_client_post_no_memory(client);
        return;
     }
   frame->resource = wl_resource_create(client, &ext_image_copy_capture_frame_v1_interface,
                                        wl_resource_get_version(resource), id);
   if (!frame->resource)
     {
        free(frame);
        wl_client_post_no_memory(client);
        return;
     }
   frame->session = session;
   session->frame = frame;
   wl_resource_set_implementation(frame->resource, &_frame_interface, frame,
                                  _e_comp_wl_capture_frame_destroy_cb);
}

static void
_e_comp_wl_capture_session_cb_destroy(struct wl_client *client EINA_UNUSED,
                                      struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct ext_image_copy_capture_session_v1_interface _session_interface =
{
   _e_comp_wl_capture_session_cb_create_frame,
   _e_comp_wl_capture_session_cb_destroy
};

static void
_e_comp_wl_capture_session_destroy_cb(struct wl_resource *resource)
{
   Session *session = wl_resource_get_user_data(resource);
   E_Comp_Wl_Capture_Source *source = session->source;

   if (session->frame)
     {
        Frame *frame = session->frame;

        session->frame = NULL;
        frame->session = NULL;
        if (frame->pending)
          _e_comp_wl_capture_frame_fail(frame,
                                        EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED);
     }
   source->sessions = eina_list_remove(source->sessions, session);
   _e_comp_wl_capture_source_wanted_update(source);
   e_comp_wl_capture_source_unref(source);
   _e_comp_wl_capture_damage_free(&session->damage);
   free(session);
}

EINTERN void
e_comp_wl_capture_session_add(struct wl_client *client, uint32_t version, uint32_t id,
                              E_Comp_Wl_Capture_Source *source)
{
   Session *session = E_NEW(Session, 1);

   if (!session)
     {
        wl_client_post_no_memory(client);
        return;
     }
   session->resource = wl_resource_create(client, &ext_image_copy_capture_session_v1_interface,
                                          version, id);
   if (!session->resource)
     {
        free(session);
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(session->resource, &_session_interface, session,
                                  _e_comp_wl_capture_session_destroy_cb);
   session->source = source;
   source->refs++;
   source->sessions = eina_list_append(source->sessions, session);
   session->undelivered = EINA_TRUE;
   if (source->stopped)
     {
        ext_image_copy_capture_session_v1_send_stopped(session->resource);
        return;
     }
   source->funcs->size_get(source->impl, &session->w, &session->h);
   if (session->w && session->h) _e_comp_wl_capture_session_constraints_send(session);
}

static void
_e_comp_wl_capture_manager_cb_create_session(struct wl_client *client, struct wl_resource *resource,
                                             uint32_t id, struct wl_resource *source_resource,
                                             uint32_t options)
{
   if (options & ~EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS)
     {
        wl_resource_post_error(resource, EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_ERROR_INVALID_OPTION,
                               "options %#x", options);
        return;
     }
   e_comp_wl_capture_session_add(client, wl_resource_get_version(resource), id,
                                 wl_resource_get_user_data(source_resource));
}

static void
_e_comp_wl_capture_manager_cb_create_pointer_cursor_session(struct wl_client *client,
                                                            struct wl_resource *resource,
                                                            uint32_t id, struct wl_resource *source,
                                                            struct wl_resource *pointer EINA_UNUSED)
{
   e_comp_wl_capture_cursor_session_add(client, wl_resource_get_version(resource), id,
                                        wl_resource_get_user_data(source));
}

static void
_e_comp_wl_capture_manager_cb_destroy(struct wl_client *client EINA_UNUSED,
                                      struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct ext_image_copy_capture_manager_v1_interface _manager_interface =
{
   _e_comp_wl_capture_manager_cb_create_session,
   _e_comp_wl_capture_manager_cb_create_pointer_cursor_session,
   _e_comp_wl_capture_manager_cb_destroy
};

static void
_e_comp_wl_capture_manager_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version,
                                uint32_t id)
{
   struct wl_resource *resource;

   resource = wl_resource_create(client, &ext_image_copy_capture_manager_v1_interface, version, id);
   if (!resource)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(resource, &_manager_interface, NULL, NULL);
}

static void
_e_comp_wl_capture_source_cb_destroy(struct wl_client *client EINA_UNUSED,
                                     struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct ext_image_capture_source_v1_interface _source_interface =
{
   _e_comp_wl_capture_source_cb_destroy
};

static void
_e_comp_wl_capture_source_destroy_cb(struct wl_resource *resource)
{
   e_comp_wl_capture_source_unref(wl_resource_get_user_data(resource));
}

EINTERN E_Comp_Wl_Capture_Source *
e_comp_wl_capture_source_new(const E_Comp_Wl_Capture_Source_Funcs *funcs, void *impl,
                             const uint32_t *formats, unsigned int format_count)
{
   E_Comp_Wl_Capture_Source *source = E_NEW(E_Comp_Wl_Capture_Source, 1);

   if (source) source->formats = malloc(format_count * sizeof(uint32_t));
   if ((!source) || (!source->formats))
     {
        free(source);
        funcs->free(impl);
        return NULL;
     }
   source->funcs = funcs;
   source->impl = impl;
   memcpy(source->formats, formats, format_count * sizeof(uint32_t));
   source->format_count = format_count;
   source->refs = 1;
   _sources = eina_list_append(_sources, source);
   return source;
}

EINTERN E_Comp_Wl_Capture_Source *
e_comp_wl_capture_source_add(struct wl_client *client, uint32_t id,
                             const E_Comp_Wl_Capture_Source_Funcs *funcs, void *impl,
                             const uint32_t *formats, unsigned int format_count)
{
   E_Comp_Wl_Capture_Source *source = e_comp_wl_capture_source_new(funcs, impl, formats,
                                                                   format_count);
   struct wl_resource *resource;

   if (!source)
     {
        wl_client_post_no_memory(client);
        return NULL;
     }
   resource = wl_resource_create(client, &ext_image_capture_source_v1_interface, 1, id);
   if (!resource)
     {
        e_comp_wl_capture_source_unref(source);
        wl_client_post_no_memory(client);
        return NULL;
     }
   wl_resource_set_implementation(resource, &_source_interface, source,
                                  _e_comp_wl_capture_source_destroy_cb);
   return source;
}

EINTERN Eina_Bool
e_comp_wl_capture_source_area_get(E_Comp_Wl_Capture_Source *source, Eina_Rectangle *area,
                                  int *w, int *h)
{
   if (source->stopped) return EINA_FALSE;
   if (!source->funcs->area_get(source->impl, area)) return EINA_FALSE;
   source->funcs->size_get(source->impl, w, h);
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_capture_source_area_changed(E_Comp_Wl_Capture_Source *source)
{
   if (source->stopped) return;
   e_comp_wl_capture_cursor_source_moved(source);
}

EINTERN void
e_comp_wl_capture_source_damage(E_Comp_Wl_Capture_Source *source, const Eina_Rectangle *rect,
                                double time)
{
   Session *session;
   Eina_List *l;

   if (source->stopped) return;
   EINA_LIST_FOREACH(source->sessions, l, session)
     {
        Eina_Rectangle clipped = { 0, 0, session->w, session->h };

        if ((!session->w) || (!session->h)) continue;
        if (rect)
          {
             if (!eina_rectangle_intersection(&clipped, rect)) continue;
          }
        _e_comp_wl_capture_damage_add(&session->damage, clipped.x, clipped.y, clipped.w, clipped.h);
        session->time = time;
     }
   _e_comp_wl_capture_source_deliver(source);
}

EINTERN void
e_comp_wl_capture_source_resized(E_Comp_Wl_Capture_Source *source)
{
   Session *session;
   Eina_List *l;

   if (source->stopped) return;
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   /* The targets are of the canvas as it was. */
   _e_comp_wl_capture_source_targets_free(source);
#endif
   EINA_LIST_FOREACH(source->sessions, l, session)
     {
        Frame *frame = session->frame;

        source->funcs->size_get(source->impl, &session->w, &session->h);
        _e_comp_wl_capture_damage_free(&session->damage);
        session->undelivered = EINA_TRUE;
        if ((!session->w) || (!session->h)) continue;
        _e_comp_wl_capture_session_constraints_send(session);
        if ((!frame) || (!frame->pending)) continue;
        if ((!frame->buffer) || (!_e_comp_wl_capture_buffer_fits(session, frame->buffer)))
          _e_comp_wl_capture_frame_fail(frame,
                                        EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS);
     }
   _e_comp_wl_capture_source_wanted_update(source);
   _e_comp_wl_capture_source_deliver(source);
}

EINTERN void
e_comp_wl_capture_source_stopped(E_Comp_Wl_Capture_Source *source)
{
   Session *session;
   Eina_List *l;

   if (source->stopped) return;
   source->stopped = EINA_TRUE;
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   _e_comp_wl_capture_source_targets_free(source);
   source->canvas = NULL;
#endif
   e_comp_wl_capture_cursor_source_stopped(source);
   EINA_LIST_FOREACH(source->sessions, l, session)
     {
        if (session->frame && session->frame->pending)
          _e_comp_wl_capture_frame_fail(session->frame,
                                        EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED);
        ext_image_copy_capture_session_v1_send_stopped(session->resource);
     }
   _e_comp_wl_capture_source_wanted_update(source);
}

EINTERN Eina_Bool
e_comp_wl_capture_init(void)
{
   _global = wl_global_create(e_comp_wl->wl.disp, &ext_image_copy_capture_manager_v1_interface, 1,
                              NULL, _e_comp_wl_capture_manager_bind);
   if (!_global)
     {
        ERR("Could not add ext_image_copy_capture_manager_v1 to wayland globals");
        return EINA_FALSE;
     }
   if (!e_comp_wl_capture_output_init())
     {
        wl_global_destroy(_global);
        _global = NULL;
        return EINA_FALSE;
     }
   if (!e_comp_wl_capture_window_init())
     {
        e_comp_wl_capture_output_shutdown();
        wl_global_destroy(_global);
        _global = NULL;
        return EINA_FALSE;
     }
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_capture_shutdown(void)
{
   E_Comp_Wl_Capture_Source *source;
   Eina_List *l, *ll;

   if (!_global) return;
   e_comp_wl_capture_window_shutdown();
   e_comp_wl_capture_output_shutdown();
   EINA_LIST_FOREACH_SAFE(_sources, l, ll, source)
     e_comp_wl_capture_source_stopped(source);
   wl_global_destroy(_global);
   _global = NULL;
}
