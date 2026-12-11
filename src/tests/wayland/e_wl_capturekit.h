/* What the tests of the screen capture protocols share: the screen_capture
 * privilege a .desktop file grants, a client of ext_foreign_toplevel_list_v1
 * that keeps what the compositor announced, and a client of
 * ext_image_copy_capture_v1 that keeps the sessions and frames it made. A
 * wait is a round trip through the compositor's main loop, repeated until
 * the state wanted is reached, and fails after tk_wait_seconds(). Needs
 * _GNU_SOURCE for memfd_create. */
#ifndef E_WL_CAPTUREKIT_H
#define E_WL_CAPTUREKIT_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

#include "e_wl_testkit.h"
#ifdef CK_WITH_DMABUF
#include <fcntl.h>
#include <gbm.h>
#include <time.h>

#include "linux-dmabuf-unstable-v1-client-protocol.h"
#endif
#include "ext-foreign-toplevel-list-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"

#define CK_PRIVILEGE "screen_capture;"

#define CK_UNUSED __attribute__((unused))

/* Grants screen_capture to this program. The files are read for every
 * connection, so it must run before tk_connect(). */
static void
ck_privilege_grant(const char *name)
{
   tk_privileges_file(name, NULL, CK_PRIVILEGE);
}

typedef struct
{
   struct ext_foreign_toplevel_handle_v1 *handle;
   char title[128], app_id[128], identifier[64];
   int closed, done;
} Ck_Toplevel;

typedef struct
{
   Tk *tk;
   struct ext_foreign_toplevel_list_v1 *list;
   Ck_Toplevel tops[TK_MAX_CLIENTS];
   int count;
   int finished;
} Ck_List;

static void
_ck_handle_closed(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)))
{
   Ck_Toplevel *t = data;

   t->closed = 1;
}

static void
_ck_handle_done(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)))
{
   Ck_Toplevel *t = data;

   t->done++;
}

static void
_ck_handle_title(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                 const char *title)
{
   Ck_Toplevel *t = data;

   snprintf(t->title, sizeof(t->title), "%s", title);
}

static void
_ck_handle_app_id(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                  const char *app_id)
{
   Ck_Toplevel *t = data;

   snprintf(t->app_id, sizeof(t->app_id), "%s", app_id);
}

static void
_ck_handle_identifier(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                      const char *identifier)
{
   Ck_Toplevel *t = data;

   snprintf(t->identifier, sizeof(t->identifier), "%s", identifier);
}

static const struct ext_foreign_toplevel_handle_v1_listener _ck_handle_listener =
{
   .closed = _ck_handle_closed,
   .done = _ck_handle_done,
   .title = _ck_handle_title,
   .app_id = _ck_handle_app_id,
   .identifier = _ck_handle_identifier
};

static void
_ck_list_toplevel(void *data, struct ext_foreign_toplevel_list_v1 *list __attribute__((unused)),
                  struct ext_foreign_toplevel_handle_v1 *handle)
{
   Ck_List *l = data;
   Ck_Toplevel *t;

   if (l->count >= TK_MAX_CLIENTS) tk_fail(l->tk, "too many toplevels announced");
   t = &l->tops[l->count++];
   t->handle = handle;
   ext_foreign_toplevel_handle_v1_add_listener(handle, &_ck_handle_listener, t);
}

static void
_ck_list_finished(void *data, struct ext_foreign_toplevel_list_v1 *list __attribute__((unused)))
{
   Ck_List *l = data;

   l->finished = 1;
}

static const struct ext_foreign_toplevel_list_v1_listener _ck_list_listener =
{
   .toplevel = _ck_list_toplevel,
   .finished = _ck_list_finished
};

/* Binds the list, which fails the test if the compositor does not
 * advertise it to this client. */
static inline void
ck_list_init(Ck_List *l, Tk *tk)
{
   memset(l, 0, sizeof(*l));
   l->tk = tk;
   l->list = tk_bind(tk, &ext_foreign_toplevel_list_v1_interface, 1);
   if (!l->list) tk_fail(tk, "no ext_foreign_toplevel_list_v1");
   ext_foreign_toplevel_list_v1_add_listener(l->list, &_ck_list_listener, l);
}

/* Until a toplevel with this app_id has had done. */
static inline Ck_Toplevel *
ck_list_wait(Ck_List *l, const char *app_id)
{
   double end = tk_now() + tk_wait_seconds();
   int i;

   for (;;)
     {
        tk_sync(l->tk);
        for (i = 0; i < l->count; i++)
          if (l->tops[i].done && (!strcmp(l->tops[i].app_id, app_id)))
            return &l->tops[i];
        if (tk_now() > end)
          tk_fail(l->tk, "no toplevel of app_id %s announced after %d seconds",
                  app_id, tk_wait_seconds());
     }
}

typedef struct
{
   Tk *tk;
   struct ext_image_copy_capture_manager_v1 *manager;
   struct ext_output_image_capture_source_manager_v1 *outputs;
   struct ext_foreign_toplevel_image_capture_source_manager_v1 *toplevels;
   struct wl_shm *shm;
#ifdef CK_WITH_DMABUF
   /* The buffers of the frames made by ck_frame_begin() and ck_frame_buffer()
    * are dmabufs of the capturer's own, when dmabuf_frames is set. */
   struct wl_buffer *dmabuf_created;
   int dmabuf_failed;
   struct zwp_linux_dmabuf_v1 *dmabuf;
   struct gbm_device *gbm;
   int dmabuf_frames;
#endif
} Ck;

#ifdef CK_WITH_DMABUF
static inline void ck_dmabuf_frames_enable(Ck *ck);
#endif

/* Binds what the compositor advertises. The output source and the capture
 * manager are required; the toplevel source is NULL where there is none. */
static inline void
ck_init(Ck *ck, Tk *tk)
{
   memset(ck, 0, sizeof(*ck));
   ck->tk = tk;
   ck->manager = tk_bind(tk, &ext_image_copy_capture_manager_v1_interface, 1);
   if (!ck->manager) tk_fail(tk, "no ext_image_copy_capture_manager_v1");
   ck->outputs = tk_bind(tk, &ext_output_image_capture_source_manager_v1_interface, 1);
   if (!ck->outputs) tk_fail(tk, "no ext_output_image_capture_source_manager_v1");
   ck->toplevels = tk_bind(tk, &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1);
   ck->shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!ck->shm) tk_fail(tk, "no wl_shm");
#ifdef CK_WITH_DMABUF
   if (getenv("E_TEST_CAPTURE_DMABUF")) ck_dmabuf_frames_enable(ck);
#endif
}

/* The constraints of a session as the last done of the compositor left them,
 * and how many times it sent done. */
typedef struct
{
   struct ext_image_copy_capture_session_v1 *session;
   int w, h;
   uint32_t formats[8];
   int format_count;
   /* The dmabuf constraints of the last done: the device, once sent, and
    * every pair of format and modifier. */
   dev_t dmabuf_device;
   int has_dmabuf_device;
   struct
   {
      uint32_t format;
      uint64_t modifier;
   } dmabuf[64];
   int dmabuf_count;
   int done;
   int stopped;
} Ck_Session;

static void
_ck_session_buffer_size(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED,
                        uint32_t w, uint32_t h)
{
   Ck_Session *s = data;

   s->w = w;
   s->h = h;
   s->format_count = 0;
   s->has_dmabuf_device = 0;
   s->dmabuf_count = 0;
}

static void
_ck_session_dmabuf_device(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED,
                          struct wl_array *device)
{
   Ck_Session *s = data;

   if (device->size != sizeof(dev_t)) return;
   memcpy(&s->dmabuf_device, device->data, sizeof(dev_t));
   s->has_dmabuf_device = 1;
}

static void
_ck_session_dmabuf_format(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED,
                          uint32_t format, struct wl_array *modifiers)
{
   Ck_Session *s = data;
   const uint64_t *m;

   wl_array_for_each(m, modifiers)
     {
        if (s->dmabuf_count >= 64) return;
        s->dmabuf[s->dmabuf_count].format = format;
        s->dmabuf[s->dmabuf_count++].modifier = *m;
     }
}

static void
_ck_session_shm_format(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED,
                       uint32_t format)
{
   Ck_Session *s = data;

   if (s->format_count < 8) s->formats[s->format_count++] = format;
}

static void
_ck_session_done(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED)
{
   Ck_Session *s = data;

   s->done++;
}

static void
_ck_session_stopped(void *data, struct ext_image_copy_capture_session_v1 *session CK_UNUSED)
{
   Ck_Session *s = data;

   s->stopped = 1;
}

static const struct ext_image_copy_capture_session_v1_listener _ck_session_listener =
{
   .buffer_size = _ck_session_buffer_size,
   .shm_format = _ck_session_shm_format,
   .dmabuf_device = _ck_session_dmabuf_device,
   .dmabuf_format = _ck_session_dmabuf_format,
   .done = _ck_session_done,
   .stopped = _ck_session_stopped
};

/* Until the session has had done this many times, or has stopped. */
static inline void
ck_session_wait(Ck *ck, Ck_Session *s, int done)
{
   double end = tk_now() + tk_wait_seconds();

   while ((s->done < done) && (!s->stopped))
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "session: done %d not seen after %d seconds, it has had %d, "
                  "is %dx%d", done, tk_wait_seconds(), s->done, s->w, s->h);
     }
}

/* Makes the source and the session of an output, and waits for the first
 * done. The source is destroyed at once: the session outlives it. */
static inline void
ck_session_output(Ck *ck, Ck_Session *s, struct wl_output *output, uint32_t options)
{
   struct ext_image_capture_source_v1 *source;

   memset(s, 0, sizeof(*s));
   source = ext_output_image_capture_source_manager_v1_create_source(ck->outputs, output);
   s->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, options);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_session_v1_add_listener(s->session, &_ck_session_listener, s);
   ck_session_wait(ck, s, 1);
}

/* Makes the source and the session of a toplevel the list announced, and
 * waits for the first done, or for the session to be stopped. The source is
 * destroyed at once. */
static inline void
ck_session_toplevel(Ck *ck, Ck_Session *s, struct ext_foreign_toplevel_handle_v1 *handle,
                    uint32_t options)
{
   struct ext_image_capture_source_v1 *source;

   if (!ck->toplevels) tk_fail(ck->tk, "no ext_foreign_toplevel_image_capture_source_manager_v1");
   memset(s, 0, sizeof(*s));
   source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(ck->toplevels,
                                                                              handle);
   s->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, options);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_session_v1_add_listener(s->session, &_ck_session_listener, s);
   ck_session_wait(ck, s, 1);
}

/* Two sessions on the one source of a toplevel the list announced, as a client
 * that asks twice for the same window does with one source. */
static inline void
ck_session_toplevel_pair(Ck *ck, Ck_Session *s, Ck_Session *other,
                         struct ext_foreign_toplevel_handle_v1 *handle)
{
   struct ext_image_capture_source_v1 *source;

   if (!ck->toplevels) tk_fail(ck->tk, "no ext_foreign_toplevel_image_capture_source_manager_v1");
   memset(s, 0, sizeof(*s));
   memset(other, 0, sizeof(*other));
   source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(ck->toplevels,
                                                                              handle);
   s->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, 0);
   other->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, 0);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_session_v1_add_listener(s->session, &_ck_session_listener, s);
   ext_image_copy_capture_session_v1_add_listener(other->session, &_ck_session_listener, other);
   ck_session_wait(ck, s, 1);
   ck_session_wait(ck, other, 1);
}

/* A second session on the source of the first, as a client that asks twice
 * for the same output does with one source. */
static inline void
ck_session_output_pair(Ck *ck, Ck_Session *s, Ck_Session *other, struct wl_output *output)
{
   struct ext_image_capture_source_v1 *source;

   memset(s, 0, sizeof(*s));
   memset(other, 0, sizeof(*other));
   source = ext_output_image_capture_source_manager_v1_create_source(ck->outputs, output);
   s->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, 0);
   other->session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, 0);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_session_v1_add_listener(s->session, &_ck_session_listener, s);
   ext_image_copy_capture_session_v1_add_listener(other->session, &_ck_session_listener, other);
   ck_session_wait(ck, s, 1);
   ck_session_wait(ck, other, 1);
}

typedef struct
{
   struct ext_image_copy_capture_frame_v1 *frame;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int w, h, stride;
   int ready, failed;
   uint32_t reason;
   /* The session the frame was made for, and the dones it had when the frame
    * failed. */
   const Ck_Session *session;
   int done_at_fail;
   int damage_count;
#ifdef CK_WITH_DMABUF
   /* The dmabuf of the frame when it has one: pixels is then a copy of it, made
    * when the frame is ready, with the X byte set. */
   struct gbm_bo *bo;
#endif
   /* The bounding box of the damage events. */
   int dx, dy, dw, dh;
   uint64_t time_ns;
   uint32_t transform;
} Ck_Frame;

static void
_ck_frame_transform(void *data, struct ext_image_copy_capture_frame_v1 *frame CK_UNUSED,
                    uint32_t transform)
{
   Ck_Frame *f = data;

   f->transform = transform;
}

static void
_ck_frame_damage(void *data, struct ext_image_copy_capture_frame_v1 *frame CK_UNUSED,
                 int32_t x, int32_t y, int32_t w, int32_t h)
{
   Ck_Frame *f = data;
   int x2 = x + w, y2 = y + h;

   if (!f->damage_count)
     {
        f->dx = x;
        f->dy = y;
        f->dw = w;
        f->dh = h;
     }
   else
     {
        int fx2 = f->dx + f->dw, fy2 = f->dy + f->dh;

        if (x < f->dx) f->dx = x;
        if (y < f->dy) f->dy = y;
        if (x2 > fx2) fx2 = x2;
        if (y2 > fy2) fy2 = y2;
        f->dw = fx2 - f->dx;
        f->dh = fy2 - f->dy;
     }
   f->damage_count++;
}

static void
_ck_frame_presentation_time(void *data, struct ext_image_copy_capture_frame_v1 *frame CK_UNUSED,
                            uint32_t sec_hi, uint32_t sec_lo, uint32_t nsec)
{
   Ck_Frame *f = data;

   f->time_ns = ((((uint64_t)sec_hi << 32) | sec_lo) * 1000000000ULL) + nsec;
}

static void
_ck_frame_ready(void *data, struct ext_image_copy_capture_frame_v1 *frame CK_UNUSED)
{
   Ck_Frame *f = data;

   f->ready = 1;
}

static void
_ck_frame_failed(void *data, struct ext_image_copy_capture_frame_v1 *frame CK_UNUSED,
                 uint32_t reason)
{
   Ck_Frame *f = data;

   f->failed = 1;
   f->reason = reason;
   if (f->session) f->done_at_fail = f->session->done;
}

static const struct ext_image_copy_capture_frame_v1_listener _ck_frame_listener =
{
   .transform = _ck_frame_transform,
   .damage = _ck_frame_damage,
   .presentation_time = _ck_frame_presentation_time,
   .ready = _ck_frame_ready,
   .failed = _ck_frame_failed
};

/* A wl_shm buffer of this size in a pool of its own, mapped at *pixels. The
 * descriptor of the pool is returned in *fd when the caller wants it, and
 * closed otherwise. */
static inline struct wl_buffer *
ck_shm_buffer(Ck *ck, int w, int h, int stride, uint32_t format, uint32_t **pixels, int *fd_out)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   size_t size = (size_t)stride * h;
   int fd;

   fd = memfd_create("capturekit", MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(ck->tk, "cannot make a %dx%d buffer", w, h);
   *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (*pixels == MAP_FAILED) tk_fail(ck->tk, "cannot map a buffer");
   pool = wl_shm_create_pool(ck->shm, fd, size);
   buffer = wl_shm_pool_create_buffer(pool, 0, w, h, stride, format);
   wl_shm_pool_destroy(pool);
   if (fd_out) *fd_out = fd;
   else close(fd);
   return buffer;
}

#ifdef CK_WITH_DMABUF
#define CK_DMABUF_SENTINEL 0xff123456

static void
_ck_dmabuf_created(void *data, struct zwp_linux_buffer_params_v1 *params CK_UNUSED,
                   struct wl_buffer *buffer)
{
   Ck *ck = data;

   ck->dmabuf_created = buffer;
}

static void
_ck_dmabuf_failed(void *data, struct zwp_linux_buffer_params_v1 *params CK_UNUSED)
{
   Ck *ck = data;

   ck->dmabuf_failed = 1;
}

static const struct zwp_linux_buffer_params_v1_listener _ck_dmabuf_params_listener =
{
   _ck_dmabuf_created, _ck_dmabuf_failed
};

/* The one gbm device of the process, shared by every capturer in it, on the
 * first render node there is. */
static struct gbm_device *_ck_gbm_device;

static inline struct gbm_device *
_ck_gbm_open(void)
{
   char path[32];
   int i, fd;

   if (_ck_gbm_device) return _ck_gbm_device;
   for (i = 128; i < 136; i++)
     {
        snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
        fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        _ck_gbm_device = gbm_create_device(fd);
        if (_ck_gbm_device) return _ck_gbm_device;
        close(fd);
     }
   return NULL;
}

/* Closes the device ck_dmabuf_frames_enable() opened and its render node, when
 * the capturers are done with it. */
static inline void
ck_dmabuf_fini(void)
{
   int fd;

   if (!_ck_gbm_device) return;
   fd = gbm_device_get_fd(_ck_gbm_device);
   gbm_device_destroy(_ck_gbm_device);
   close(fd);
   _ck_gbm_device = NULL;
}

/* E sets dmabuf up only once it is running, which can be after we connect:
 * round trips until it is there. */
static inline int
_ck_dmabuf_wait(Ck *ck)
{
   double end = tk_now() + tk_wait_seconds();

   while (tk_global_version(ck->tk, "zwp_linux_dmabuf_v1") < 3)
     {
        if (tk_now() > end) return 0;
        tk_sync(ck->tk);
     }
   return 1;
}

/* Makes the frames dmabufs: from now on ck_frame_begin() and ck_frame_buffer()
 * give them a linear XRGB8888 dmabuf, allocated with gbm on a render node, in
 * place of a shm buffer; the session has to offer that pair. Skips the test
 * (exit 77) when there is no render node. Needs zwp_linux_dmabuf_v1 in the
 * compositor. The device stays until ck_dmabuf_fini(). */
static inline void
ck_dmabuf_frames_enable(Ck *ck)
{
   if (!ck->gbm)
     {
        if (!_ck_dmabuf_wait(ck)) tk_fail(ck->tk, "no zwp_linux_dmabuf_v1");
        ck->gbm = _ck_gbm_open();
        if (!ck->gbm)
          {
             printf("capturekit: skipped, no gbm device\n");
             exit(77);
          }
        ck->dmabuf = tk_bind(ck->tk, &zwp_linux_dmabuf_v1_interface, 3);
     }
   ck->dmabuf_frames = 1;
}

/* Fails the test unless the session offers XRGB8888 with the linear modifier,
 * which is what ck_dmabuf_buffer() allocates. A session that has not had its
 * first done has offered nothing yet: a test that makes a frame then does it
 * on purpose, and is not checked. */
static inline void
_ck_dmabuf_offered_check(const Ck *ck, const Ck_Session *s)
{
   int i;

   if (!s->done) return;
   if (!s->has_dmabuf_device)
     tk_fail(ck->tk, "dmabuf frames: the session (%dx%d, %d dones, stopped %d) sent no "
             "dmabuf_device", s->w, s->h, s->done, s->stopped);
   for (i = 0; i < s->dmabuf_count; i++)
     if ((s->dmabuf[i].format == GBM_FORMAT_XRGB8888) && (!s->dmabuf[i].modifier)) return;
   tk_fail(ck->tk, "dmabuf frames: the session offers no linear XRGB8888 dmabuf_format (%d pairs)",
           s->dmabuf_count);
}

/* A dmabuf of the size of f, every pixel the sentinel, and its wl_buffer, with
 * what pixels will hold of it: the sentinel until the frame is ready. */
static inline struct wl_buffer *
ck_dmabuf_buffer(Ck *ck, Ck_Frame *f)
{
   struct zwp_linux_buffer_params_v1 *params;
   uint32_t stride = 0;
   uint64_t modifier;
   void *map, *map_data = NULL;
   int x, y, fd;

   if (!ck->gbm) tk_fail(ck->tk, "dmabuf frames not enabled");
   f->bo = gbm_bo_create(ck->gbm, f->w, f->h, GBM_FORMAT_XRGB8888,
                         GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!f->bo) tk_fail(ck->tk, "cannot allocate a %dx%d dmabuf", f->w, f->h);
   map = gbm_bo_map(f->bo, 0, 0, f->w, f->h, GBM_BO_TRANSFER_WRITE, &stride, &map_data);
   if (!map) tk_fail(ck->tk, "cannot map a dmabuf");
   for (y = 0; y < f->h; y++)
     for (x = 0; x < f->w; x++)
       ((uint32_t *)((unsigned char *)map + (y * stride)))[x] = CK_DMABUF_SENTINEL;
   gbm_bo_unmap(f->bo, map_data);
   f->pixels = malloc((size_t)f->stride * f->h);
   if (!f->pixels) tk_fail(ck->tk, "out of memory");
   for (x = 0; x < (f->w * f->h); x++) f->pixels[x] = CK_DMABUF_SENTINEL;

   fd = gbm_bo_get_fd(f->bo);
   /* gbm does not know the layout of a bo it was told to make linear: E offers
    * the linear modifier, which is what the bo is. */
   modifier = 0;
   params = zwp_linux_dmabuf_v1_create_params(ck->dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_ck_dmabuf_params_listener, ck);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, gbm_bo_get_stride(f->bo),
                                  modifier >> 32, modifier & 0xffffffff);
   ck->dmabuf_created = NULL;
   ck->dmabuf_failed = 0;
   zwp_linux_buffer_params_v1_create(params, f->w, f->h, GBM_FORMAT_XRGB8888, 0);
   tk_sync(ck->tk);
   zwp_linux_buffer_params_v1_destroy(params);
   close(fd);
   if (!ck->dmabuf_created) tk_fail(ck->tk, "E refused a %dx%d dmabuf", f->w, f->h);
   return ck->dmabuf_created;
}

/* Writes value in the w x h pixels at x, y of the dmabuf of f, as a client
 * that scribbles on a buffer it reuses: what E is told is not damaged, and
 * does not write, keeps it. The pixels of f are not changed. */
static inline void
ck_dmabuf_fill_rect(Ck *ck, Ck_Frame *f, int x, int y, int w, int h, uint32_t value)
{
   uint32_t stride = 0;
   void *map, *map_data = NULL;
   int i, j;

   map = gbm_bo_map(f->bo, 0, 0, f->w, f->h, GBM_BO_TRANSFER_READ_WRITE, &stride, &map_data);
   if (!map) tk_fail(ck->tk, "cannot map a dmabuf");
   for (j = y; j < y + h; j++)
     for (i = x; i < x + w; i++)
       ((uint32_t *)((unsigned char *)map + (j * stride)))[i] = value;
   gbm_bo_unmap(f->bo, map_data);
}

/* Copies the dmabuf of a frame to its pixels. A window frame is opaque and the
 * X byte of the dmabuf is no value, so it is set here: what is compared is
 * the colour. */
static inline void
_ck_dmabuf_read(Ck *ck, Ck_Frame *f)
{
   uint32_t stride = 0;
   void *map, *map_data = NULL;
   int x, y;

   map = gbm_bo_map(f->bo, 0, 0, f->w, f->h, GBM_BO_TRANSFER_READ, &stride, &map_data);
   if (!map) tk_fail(ck->tk, "cannot map the captured dmabuf");
   for (y = 0; y < f->h; y++)
     for (x = 0; x < f->w; x++)
       f->pixels[(y * f->w) + x] =
         ((uint32_t *)((unsigned char *)map + (y * stride)))[x] | 0xff000000;
   gbm_bo_unmap(f->bo, map_data);
}
#endif

/* The buffer of a frame of s, of f->w by f->h, which gets f->stride and
 * f->pixels: shared memory of this format, or, when the frames are made
 * dmabufs, a dmabuf, which is always XRGB8888 and linear: format is ignored. */
static inline struct wl_buffer *
ck_frame_buffer(Ck *ck, const Ck_Session *s, Ck_Frame *f, uint32_t format)
{
   f->stride = f->w * 4;
#ifdef CK_WITH_DMABUF
   if (ck->dmabuf_frames)
     {
        _ck_dmabuf_offered_check(ck, s);
        return ck_dmabuf_buffer(ck, f);
     }
#else
   (void)s;
#endif
   return ck_shm_buffer(ck, f->w, f->h, f->stride, format, &f->pixels, NULL);
}

/* Makes a frame of the session with this buffer, of the size, stride and
 * pixels already in f, attaches the buffer, damages count rectangles of it,
 * each as x, y, w, h, and captures. Does not wait. */
static inline void
ck_frame_begin_damaged(Ck_Session *s, Ck_Frame *f, struct wl_buffer *buffer,
                       const int32_t (*damage)[4], int count)
{
   int i;

   f->buffer = buffer;
   f->session = s;
   f->frame = ext_image_copy_capture_session_v1_create_frame(s->session);
   ext_image_copy_capture_frame_v1_add_listener(f->frame, &_ck_frame_listener, f);
   ext_image_copy_capture_frame_v1_attach_buffer(f->frame, f->buffer);
   for (i = 0; i < count; i++)
     ext_image_copy_capture_frame_v1_damage_buffer(f->frame, damage[i][0], damage[i][1],
                                                   damage[i][2], damage[i][3]);
   ext_image_copy_capture_frame_v1_capture(f->frame);
}

/* The same, damaging all of the buffer. */
static inline void
ck_frame_begin_buffer(Ck_Session *s, Ck_Frame *f, struct wl_buffer *buffer)
{
   int32_t all[1][4] = { { 0, 0, f->w, f->h } };

   ck_frame_begin_damaged(s, f, buffer, all, 1);
}

/* Makes a buffer of the size of the session and a frame for it, as above. */
static inline void
ck_frame_begin(Ck *ck, Ck_Session *s, Ck_Frame *f, uint32_t format)
{
   memset(f, 0, sizeof(*f));
   f->w = s->w;
   f->h = s->h;
   ck_frame_begin_buffer(s, f, ck_frame_buffer(ck, s, f, format));
}

/* Until the frame is ready or has failed; a dmabuf is not read. */
static inline void
ck_frame_wait_done(Ck *ck, Ck_Frame *f)
{
   double end = tk_now() + tk_wait_seconds();

   while ((!f->ready) && (!f->failed))
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "frame: neither ready nor failed after %d seconds",
                  tk_wait_seconds());
     }
}

/* Until the frame is ready or has failed, and its pixels are those of the
 * buffer. */
static inline void
ck_frame_wait(Ck *ck, Ck_Frame *f)
{
   ck_frame_wait_done(ck, f);
#ifdef CK_WITH_DMABUF
   if ((f->ready) && (f->bo)) _ck_dmabuf_read(ck, f);
#endif
}

static inline void
ck_frame_end(Ck_Frame *f)
{
   ext_image_copy_capture_frame_v1_destroy(f->frame);
   wl_buffer_destroy(f->buffer);
#ifdef CK_WITH_DMABUF
   if (f->bo)
     {
        gbm_bo_destroy(f->bo);
        free(f->pixels);
        f->bo = NULL;
     }
   else
#endif
   munmap(f->pixels, (size_t)f->stride * f->h);
   f->frame = NULL;
   f->buffer = NULL;
   f->pixels = NULL;
}

static inline uint32_t
ck_pixel(const Ck_Frame *f, int x, int y)
{
   return f->pixels[(y * (f->stride / 4)) + x];
}

/* A frame drawn by the GPU is not bit exact: the Evas GL shaders dither what
 * they draw (SHADER_FLAG_DITHER, on by default), and the threshold of one pixel
 * in four is 0, so that pixel gets one more than the colour it was given
 * wherever the GPU's own float of the texel comes out a little over it. Measured
 * on a 1:1 copy: only +1, only in that pixel of each 2x2 block, about nine in
 * ten of its pixels, in the frame of a shared memory session and in that of a
 * dmabuf one alike; with the dither removed from the shaders both are exact,
 * and the software canvas is exact. */
#define CK_CHANNEL_SLACK 1

/* Whether the colours differ by more than the slack in a channel; the X byte
 * is no value and is not compared. */
static inline int
ck_pixel_differs(uint32_t got, uint32_t want)
{
   int shift;

   for (shift = 0; shift < 24; shift += 8)
     {
        int a = (got >> shift) & 0xff, b = (want >> shift) & 0xff;

        if (((a > b) ? (a - b) : (b - a)) > CK_CHANNEL_SLACK) return 1;
     }
   return 0;
}

/* Whether got is the colour wanted of a frame of this capturer: the same value
 * for shared memory frames, within the slack for the ones the GPU draws into a
 * dmabuf. */
static inline int
ck_pixel_is(const Ck *ck CK_UNUSED, uint32_t got, uint32_t want)
{
#ifdef CK_WITH_DMABUF
   if (ck->dmabuf_frames) return !ck_pixel_differs(got, want);
#endif
   return got == want;
}

/* A cursor session as the compositor told of it. */
typedef struct
{
   Tk *tk;
   struct ext_image_copy_capture_cursor_session_v1 *session;
   int inside;
   /* How many of each came, and the last position and hotspot. */
   int enters, leaves, positions, hotspots;
   int x, y, hot_x, hot_y;
} Ck_Cursor;

static void
_ck_cursor_enter(void *data, struct ext_image_copy_capture_cursor_session_v1 *session CK_UNUSED)
{
   Ck_Cursor *c = data;

   if (c->inside) tk_fail(c->tk, "cursor: enter, and the cursor is in already");
   c->inside = 1;
   c->enters++;
}

static void
_ck_cursor_leave(void *data, struct ext_image_copy_capture_cursor_session_v1 *session CK_UNUSED)
{
   Ck_Cursor *c = data;

   if (!c->inside) tk_fail(c->tk, "cursor: leave, and the cursor is out already");
   c->inside = 0;
   c->leaves++;
}

static void
_ck_cursor_position(void *data, struct ext_image_copy_capture_cursor_session_v1 *session CK_UNUSED,
                    int32_t x, int32_t y)
{
   Ck_Cursor *c = data;

   if (!c->inside) tk_fail(c->tk, "cursor: position %d,%d while out", x, y);
   c->x = x;
   c->y = y;
   c->positions++;
}

static void
_ck_cursor_hotspot(void *data, struct ext_image_copy_capture_cursor_session_v1 *session CK_UNUSED,
                   int32_t x, int32_t y)
{
   Ck_Cursor *c = data;

   if (!c->inside) tk_fail(c->tk, "cursor: hotspot %d,%d while out", x, y);
   c->hot_x = x;
   c->hot_y = y;
   c->hotspots++;
}

static const struct ext_image_copy_capture_cursor_session_v1_listener _ck_cursor_listener =
{
   .enter = _ck_cursor_enter,
   .leave = _ck_cursor_leave,
   .position = _ck_cursor_position,
   .hotspot = _ck_cursor_hotspot
};

/* The cursor session of the pointer over an output. */
static inline void
ck_cursor_output(Ck *ck, Ck_Cursor *c, struct wl_output *output, struct wl_pointer *pointer)
{
   struct ext_image_capture_source_v1 *source;

   memset(c, 0, sizeof(*c));
   c->tk = ck->tk;
   source = ext_output_image_capture_source_manager_v1_create_source(ck->outputs, output);
   c->session = ext_image_copy_capture_manager_v1_create_pointer_cursor_session(ck->manager,
                                                                              source, pointer);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_cursor_session_v1_add_listener(c->session, &_ck_cursor_listener, c);
}

/* The same over a toplevel the list announced. */
static inline void
ck_cursor_toplevel(Ck *ck, Ck_Cursor *c, struct ext_foreign_toplevel_handle_v1 *handle,
                   struct wl_pointer *pointer)
{
   struct ext_image_capture_source_v1 *source;

   if (!ck->toplevels) tk_fail(ck->tk, "no ext_foreign_toplevel_image_capture_source_manager_v1");
   memset(c, 0, sizeof(*c));
   c->tk = ck->tk;
   source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(ck->toplevels,
                                                                              handle);
   c->session = ext_image_copy_capture_manager_v1_create_pointer_cursor_session(ck->manager,
                                                                              source, pointer);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_cursor_session_v1_add_listener(c->session, &_ck_cursor_listener, c);
}

/* The session of the images of the cursor. Does not wait for its first
 * done: a cursor that has no image never has one. */
static inline void
ck_cursor_session(Ck_Cursor *c, Ck_Session *s)
{
   memset(s, 0, sizeof(*s));
   s->session = ext_image_copy_capture_cursor_session_v1_get_capture_session(c->session);
   ext_image_copy_capture_session_v1_add_listener(s->session, &_ck_session_listener, s);
}

/* Until *counter is at least atleast. */
static inline void
ck_cursor_wait(Ck *ck, const int *counter, int atleast, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (*counter < atleast)
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "cursor: %s not seen after %d seconds, it is at %d of %d", what,
                  tk_wait_seconds(), *counter, atleast);
     }
}

/* Until the hotspot is x,y. */
static inline void
ck_cursor_hotspot_wait(Ck *ck, const Ck_Cursor *c, int x, int y)
{
   double end = tk_now() + tk_wait_seconds();

   while ((c->hot_x != x) || (c->hot_y != y))
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "cursor: hotspot %d,%d after %d seconds, wanted %d,%d", c->hot_x,
                  c->hot_y, tk_wait_seconds(), x, y);
     }
}

#endif
