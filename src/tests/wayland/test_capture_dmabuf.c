/* ext_image_copy_capture_v1 with dmabuf buffers: a session on a source that
 * the GPU draws offers dmabuf_device and dmabuf_format, and a frame whose
 * buffer is a dmabuf of what was offered is drawn into it by the GPU. A
 * buffer that is not what was offered fails the frame with buffer_constraints,
 * and a buffer or a client that goes with a frame pending leaves E and the
 * other clients as they were.
 *
 * Run on the gl suite with no argument. "software" runs on the default suite,
 * where nothing draws with the GPU, and checks that no dmabuf is offered. */
#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include "e_wl_capturekit.h"
#include "e_wl_dmabufkit.h"

#define PROG "test-capture-dmabuf"
#define APP_ID "ck.dmabuf"
#define CLOSED_ID "ck.dmabuf.closed"
#define W 96
#define H 64
#define SENTINEL 0xff123456
#define MODIFIER_LINEAR 0ULL
#define FOURCC_XRGB8888 0x34325258
#ifndef DRM_FORMAT_MOD_INVALID
#define DRM_FORMAT_MOD_INVALID ((1ULL << 56) - 1)
#endif

typedef struct
{
   Tk *tk;
   Ck ck;
   Ck_List list;
   Ctx ctx;
   struct zwp_linux_dmabuf_v1 *dmabuf;
} Client;

/* The window under capture, painted by its own client, and the image it holds:
 * what every frame of it has to be, pixel for pixel. */
typedef struct
{
   Client *owner;
   Tk_Toplevel *top;
   int w, h;
   uint32_t *img;
} Win;

typedef struct
{
   int x, y, w, h;
} Rect;

/* A dmabuf of the capturer, and the frame it is captured by. */
typedef struct
{
   struct gbm_bo *bo;
   Ck_Frame f;
} Dframe;

static struct gbm_device *_gbm;

static void
_client_open(Client *c, int with_tester)
{
   memset(c, 0, sizeof(*c));
   c->tk = tk_connect(PROG);
   c->ctx.tk = c->tk;
   if (with_tester)
     {
        c->ctx.tester = tk_bind(c->tk, &wl_test_interface, 28);
        if (!c->ctx.tester) tk_fail(c->tk, "no wl_test version 28");
        wl_test_add_listener(c->ctx.tester, &_tester_listener, &c->ctx);
        wl_test_pointer_hide(c->ctx.tester);
     }
   ck_init(&c->ck, c->tk);
   ck_list_init(&c->list, c->tk);
}

static void
_client_dmabuf_open(Client *c)
{
   c->dmabuf = tk_bind(c->tk, &zwp_linux_dmabuf_v1_interface, 3);
   if (!c->dmabuf) tk_fail(c->tk, "no zwp_linux_dmabuf_v1 version 3");
   tk_sync(c->tk);
}

/* A pixel that differs from its neighbours, top to bottom and left to right,
 * and from the same pixel of another seed. */
static uint32_t
_pattern(int x, int y, int seed)
{
   return 0xff000000 | (((x * 5) + (seed * 37)) & 0xff) << 16 |
          (((y * 3) + (seed * 91)) & 0xff) << 8 | (((x ^ y) + (seed * 11)) & 0xff);
}

/* Commits a new buffer on the window with the image of win->img, and damages
 * the rectangle of it that changed. */
static void
_win_commit(Win *win, const Rect *damage)
{
   struct wl_surface *surface = tk_toplevel_surface(win->top);
   struct wl_buffer *buffer;
   uint32_t *pixels;

   buffer = ck_shm_buffer(&win->owner->ck, win->w, win->h, win->w * 4, WL_SHM_FORMAT_ARGB8888,
                          &pixels, NULL);
   memcpy(pixels, win->img, (size_t)win->w * win->h * 4);
   wl_surface_attach(surface, buffer, 0, 0);
   wl_surface_damage(surface, damage->x, damage->y, damage->w, damage->h);
   wl_surface_commit(surface);
}

/* The whole window, of a size and a seed. */
static void
_win_paint(Win *win, int w, int h, int seed)
{
   Rect all = { 0, 0, w, h };
   int x, y;

   free(win->img);
   win->img = malloc((size_t)w * h * 4);
   win->w = w;
   win->h = h;
   for (y = 0; y < h; y++)
     for (x = 0; x < w; x++) win->img[(y * w) + x] = _pattern(x, y, seed);
   _win_commit(win, &all);
}

/* Only a rectangle of the window, which gets the pattern of a seed. */
static void
_win_change(Win *win, Rect r, int seed)
{
   int x, y;

   for (y = r.y; y < (r.y + r.h); y++)
     for (x = r.x; x < (r.x + r.w); x++) win->img[(y * win->w) + x] = _pattern(x, y, seed);
   _win_commit(win, &r);
}

static void
_win_new(Win *win, Client *c, const char *app_id)
{
   memset(win, 0, sizeof(*win));
   win->owner = c;
   win->top = tk_toplevel_new(c->tk, app_id, "capture dmabuf", W, H);
   _win_paint(win, W, H, 1);
   tk_settle(c->tk);
}

static void
_session_open(Client *c, Ck_Session *s, const char *app_id)
{
   ck_session_toplevel(&c->ck, s, ck_list_wait(&c->list, app_id)->handle, 0);
}

/* A linear dmabuf of the capturer, with every pixel the sentinel, declared to
 * E as format and modifier. */
static struct wl_buffer *
_dbuf_new(Client *c, struct gbm_bo **bo_out, int w, int h, uint32_t gbm_format,
          uint64_t declared_modifier)
{
   struct zwp_linux_buffer_params_v1 *params;
   struct gbm_bo *bo;
   uint32_t stride = 0;
   void *map, *map_data = NULL;
   int x, y, fd;

   bo = gbm_bo_create(_gbm, w, h, gbm_format, GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!bo) tk_fail(c->tk, "cannot allocate a %dx%d %.4s buffer", w, h, (char *)&gbm_format);
   map = gbm_bo_map(bo, 0, 0, w, h, GBM_BO_TRANSFER_WRITE, &stride, &map_data);
   if (!map) tk_fail(c->tk, "cannot map a buffer");
   for (y = 0; y < h; y++)
     for (x = 0; x < w; x++) ((uint32_t *)((unsigned char *)map + (y * stride)))[x] = SENTINEL;
   gbm_bo_unmap(bo, map_data);

   fd = gbm_bo_get_fd(bo);
   params = zwp_linux_dmabuf_v1_create_params(c->dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, &c->ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, gbm_bo_get_stride(bo),
                                  declared_modifier >> 32, declared_modifier & 0xffffffff);
   c->ctx.buffer = NULL;
   c->ctx.failed = 0;
   zwp_linux_buffer_params_v1_create(params, w, h, gbm_format, 0);
   tk_sync(c->tk);
   zwp_linux_buffer_params_v1_destroy(params);
   close(fd);
   if (!c->ctx.buffer) tk_fail(c->tk, "E refused a %dx%d %.4s dmabuf", w, h, (char *)&gbm_format);
   *bo_out = bo;
   return c->ctx.buffer;
}

/* The pixel at x, y of a linear buffer. */
static uint32_t
_dbuf_pixel(Client *c, struct gbm_bo *bo, int x, int y)
{
   uint32_t stride = 0, value;
   void *map, *map_data = NULL;

   map = gbm_bo_map(bo, 0, 0, gbm_bo_get_width(bo), gbm_bo_get_height(bo),
                    GBM_BO_TRANSFER_READ, &stride, &map_data);
   if (!map) tk_fail(c->tk, "cannot map the captured buffer");
   value = ((uint32_t *)((unsigned char *)map + (y * stride)))[x];
   gbm_bo_unmap(bo, map_data);
   return value;
}

static void
_dframe_begin_damaged(Client *c, Ck_Session *s, Dframe *d, struct wl_buffer *buffer,
                      struct gbm_bo *bo, const Rect *damage, int count)
{
   int32_t rects[8][4];
   int i;

   memset(&d->f, 0, sizeof(d->f));
   d->bo = bo;
   d->f.w = gbm_bo_get_width(bo);
   d->f.h = gbm_bo_get_height(bo);
   for (i = 0; i < count; i++)
     {
        rects[i][0] = damage[i].x;
        rects[i][1] = damage[i].y;
        rects[i][2] = damage[i].w;
        rects[i][3] = damage[i].h;
     }
   ck_frame_begin_damaged(s, &d->f, buffer, (const int32_t (*)[4])rects, count);
   tk_sync(c->tk);
}

/* A frame of a buffer a client says is stale all over. */
static void
_dframe_begin(Client *c, Ck_Session *s, Dframe *d, struct wl_buffer *buffer, struct gbm_bo *bo)
{
   Rect all = { 0, 0, gbm_bo_get_width(bo), gbm_bo_get_height(bo) };

   _dframe_begin_damaged(c, s, d, buffer, bo, &all, 1);
}

/* Destroys the frame; the buffer too when it is not kept. */
static void
_dframe_end(Dframe *d, int keep_buffer)
{
   ext_image_copy_capture_frame_v1_destroy(d->f.frame);
   if (!keep_buffer)
     {
        wl_buffer_destroy(d->f.buffer);
        gbm_bo_destroy(d->bo);
     }
   d->f.frame = NULL;
}

static void
_dframe_ready(Client *c, Dframe *d, const char *what)
{
   ck_frame_wait(&c->ck, &d->f);
   if (!d->f.ready)
     tk_fail(c->tk, "%s: the frame failed with reason %u", what, d->f.reason);
}

/* Every pixel of got, of stride pixels a row, is that of the window, but for
 * the X byte, which is not a value. */
static void
_image_expect(Tk *tk, const uint32_t *got, int stride, const Win *win, const char *what)
{
   int x, y, wrong = 0, first_x = 0, first_y = 0;

   for (y = 0; y < win->h; y++)
     for (x = 0; x < win->w; x++)
       if (ck_pixel_differs(got[(y * stride) + x], win->img[(y * win->w) + x]) && (!wrong++))
         {
            first_x = x;
            first_y = y;
         }
   if (wrong)
     tk_fail(tk, "%s: %d pixels of %dx%d differ, the first at %d,%d is %#x, wanted %#x", what,
             wrong, win->w, win->h, first_x, first_y, got[(first_y * stride) + first_x] & 0xffffff,
             win->img[(first_y * win->w) + first_x] & 0xffffff);
}

static void
_dframe_expect(Client *c, Dframe *d, const Win *win, const char *what)
{
   uint32_t stride = 0;
   void *map, *map_data = NULL;
   int w = gbm_bo_get_width(d->bo), h = gbm_bo_get_height(d->bo);

   if ((w != win->w) || (h != win->h))
     tk_fail(c->tk, "%s: the buffer is %dx%d, the window %dx%d", what, w, h, win->w, win->h);
   map = gbm_bo_map(d->bo, 0, 0, w, h, GBM_BO_TRANSFER_READ, &stride, &map_data);
   if (!map) tk_fail(c->tk, "cannot map the captured buffer");
   _image_expect(c->tk, map, stride / 4, win, what);
   gbm_bo_unmap(d->bo, map_data);
}

static void
_dframe_failed_expect(Client *c, Dframe *d, uint32_t reason, const char *what)
{
   ck_frame_wait(&c->ck, &d->f);
   if (d->f.ready) tk_fail(c->tk, "%s: the frame is ready, it had to fail", what);
   if (d->f.reason != reason)
     tk_fail(c->tk, "%s: the frame failed with reason %u, wanted %u", what, d->f.reason, reason);
}

/* A frame on a new buffer of the size of the session, waited for. */
static void
_capture_expect(Client *c, Ck_Session *s, const Win *win, const char *what)
{
   struct gbm_bo *bo;
   struct wl_buffer *buffer = _dbuf_new(c, &bo, s->w, s->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   Dframe d;

   _dframe_begin(c, s, &d, buffer, bo);
   _dframe_ready(c, &d, what);
   _dframe_expect(c, &d, win, what);
   _dframe_end(&d, 0);
}

/* The device and the modifiers a session offers are those of a capture canvas,
 * which E asks for itself, and not of the main canvas: on a device (wl_drm) the
 * main canvas cannot be asked. On the headless backend both are on the same
 * node and draw the same, so this cannot tell which of the two E asked: it
 * holds the offer to what a canvas made beside the main one reports. */
static void
_offer_is_capture_canvas(Client *c, const Ck_Session *s)
{
   Ctx *ctx = &c->ctx;
   int i, j;

   ctx->probe_answered = 0;
   wl_test_get_capture_dmabuf_probe(ctx->tester);
   tk_sync(c->tk);
   if (!ctx->probe_answered) tk_fail(c->tk, "no answer to get_capture_dmabuf_probe");
   if (!ctx->probe_count) tk_fail(c->tk, "the capture canvas offers no modifier");
   if (makedev(ctx->probe_major, ctx->probe_minor) != s->dmabuf_device)
     tk_fail(c->tk, "offer: device %u:%u, a capture canvas draws on %u:%u",
             major(s->dmabuf_device), minor(s->dmabuf_device), ctx->probe_major,
             ctx->probe_minor);
   for (i = 0; i < s->dmabuf_count; i++)
     {
        for (j = 0; j < (int)ctx->probe_count; j++)
          if (ctx->probe_modifiers[j] == s->dmabuf[i].modifier) break;
        if (j == (int)ctx->probe_count)
          tk_fail(c->tk, "offer: modifier %#llx is not one of the capture canvas",
                  (unsigned long long)s->dmabuf[i].modifier);
     }
   for (j = 0; j < (int)ctx->probe_count; j++)
     {
        for (i = 0; i < s->dmabuf_count; i++)
          if (s->dmabuf[i].modifier == ctx->probe_modifiers[j]) break;
        if (i == s->dmabuf_count)
          tk_fail(c->tk, "offer: modifier %#llx of the capture canvas is not offered",
                  (unsigned long long)ctx->probe_modifiers[j]);
     }
}

static void
_constraints(Client *c, Ck_Session *s)
{
   struct stat st;
   char path[32];
   int i, linear = 0, xrgb = 0, node = 0;

   if ((s->w != W) || (s->h != H))
     tk_fail(c->tk, "constraints: the session is %dx%d, the window %dx%d", s->w, s->h, W, H);
   if (!s->format_count) tk_fail(c->tk, "constraints: no shm_format");
   if (!s->has_dmabuf_device) tk_fail(c->tk, "constraints: no dmabuf_device");
   for (i = 128; i < 136; i++)
     {
        snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
        if ((!stat(path, &st)) && S_ISCHR(st.st_mode) && (st.st_rdev == s->dmabuf_device))
          node = 1;
     }
   if (!node)
     tk_fail(c->tk, "constraints: dmabuf_device %u:%u is no render node", major(s->dmabuf_device),
             minor(s->dmabuf_device));
   for (i = 0; i < s->dmabuf_count; i++)
     {
        if (s->dmabuf[i].format != FOURCC_XRGB8888)
          tk_fail(c->tk, "constraints: dmabuf_format %#x, XRGB8888 only", s->dmabuf[i].format);
        xrgb = 1;
        if (s->dmabuf[i].modifier == MODIFIER_LINEAR) linear = 1;
        if (s->dmabuf[i].modifier == DRM_FORMAT_MOD_INVALID)
          tk_fail(c->tk, "constraints: the invalid modifier is offered");
     }
   if ((!xrgb) || (!linear)) tk_fail(c->tk, "constraints: XRGB8888 linear is not offered");
   if (s->done != 1) tk_fail(c->tk, "constraints: %d dones, wanted 1", s->done);
   _offer_is_capture_canvas(c, s);
}

/* The parts of the window that change, one after the other: corners, a strip
 * along an edge, a single row, and a block in the middle. */
static const Rect _changes[] =
{
   { 0, 0, 17, 9 }, { W - 13, H - 7, 13, 7 }, { 0, 20, W, 3 }, { 30, 0, 5, H },
   { 40, 25, 20, 12 }, { W - 1, 0, 1, 1 }, { 3, 40, 50, 20 }, { 0, 0, W, H }
};
#define CHANGES ((int)(sizeof(_changes) / sizeof(_changes[0])))

/* One buffer reused for every frame, with no damage of its own but what the
 * session says changed: the frame draws that rectangle and the rest is what
 * the buffer held. Then three buffers cycled: a buffer of a first use is
 * stale all over, whatever its client says, and the others are brought up to
 * date by what their client says they missed. In every case every pixel is
 * the window's. */
static void
_content(Client *c, Ck_Session *s, Win *win)
{
   struct gbm_bo *bo, *bos[3];
   struct wl_buffer *buffer, *buffers[3];
   Rect tiny = { 0, 0, 1, 1 };
   Dframe d;
   int i;

   buffer = _dbuf_new(c, &bo, s->w, s->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   _dframe_begin(c, s, &d, buffer, bo);
   _dframe_ready(c, &d, "first");
   _dframe_expect(c, &d, win, "first");
   if (d.f.damage_count < 1) tk_fail(c->tk, "first: no damage");
   _dframe_end(&d, 1);
   for (i = 0; i < CHANGES; i++)
     {
        _win_change(win, _changes[i], 10 + i);
        tk_settle(c->tk);
        _dframe_begin_damaged(c, s, &d, buffer, bo, NULL, 0);
        _dframe_ready(c, &d, "reuse");
        _dframe_expect(c, &d, win, "reuse");
        _dframe_end(&d, 1);
     }
   wl_buffer_destroy(buffer);
   gbm_bo_destroy(bo);

   for (i = 0; i < 3; i++)
     buffers[i] = _dbuf_new(c, &bos[i], s->w, s->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   for (i = 0; i < (2 * CHANGES); i++)
     {
        Rect missed[2] = { _changes[(i + CHANGES - 2) % CHANGES],
                           _changes[(i + CHANGES - 1) % CHANGES] };

        _win_change(win, _changes[i % CHANGES], 30 + i);
        tk_settle(c->tk);
        if (i < 3) _dframe_begin_damaged(c, s, &d, buffers[i % 3], bos[i % 3], &tiny, 1);
        else _dframe_begin_damaged(c, s, &d, buffers[i % 3], bos[i % 3], missed, 2);
        _dframe_ready(c, &d, "cycle");
        _dframe_expect(c, &d, win, "cycle");
        _dframe_end(&d, 1);
     }
   for (i = 0; i < 3; i++)
     {
        wl_buffer_destroy(buffers[i]);
        gbm_bo_destroy(bos[i]);
     }
}

#ifdef CK_GBM_MODIFIERS
/* A dmabuf of a modifier other than linear, with the planes, offsets and
 * strides gbm gave it, declared as gbm says it is. NULL when gbm cannot make
 * one of that modifier here. */
static struct wl_buffer *
_dbuf_modifier_new(Client *c, struct gbm_bo **bo_out, int w, int h, uint64_t modifier)
{
   struct zwp_linux_buffer_params_v1 *params;
   struct gbm_bo *bo;
   uint64_t real;
   int i, planes;

   bo = gbm_bo_create_with_modifiers2(_gbm, w, h, GBM_FORMAT_XRGB8888, &modifier, 1,
                                      GBM_BO_USE_RENDERING);
   if (!bo) return NULL;
   real = gbm_bo_get_modifier(bo);
   planes = gbm_bo_get_plane_count(bo);
   params = zwp_linux_dmabuf_v1_create_params(c->dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, &c->ctx);
   for (i = 0; i < planes; i++)
     {
        int fd = gbm_bo_get_fd_for_plane(bo, i);

        zwp_linux_buffer_params_v1_add(params, fd, i, gbm_bo_get_offset(bo, i),
                                       gbm_bo_get_stride_for_plane(bo, i), real >> 32,
                                       real & 0xffffffff);
        close(fd);
     }
   c->ctx.buffer = NULL;
   c->ctx.failed = 0;
   zwp_linux_buffer_params_v1_create(params, w, h, GBM_FORMAT_XRGB8888, 0);
   tk_sync(c->tk);
   zwp_linux_buffer_params_v1_destroy(params);
   if (!c->ctx.buffer)
     tk_fail(c->tk, "E refused a %dx%d XRGB8888 dmabuf of modifier %#llx (%d planes)", w, h,
             (unsigned long long)real, planes);
   *bo_out = bo;
   return c->ctx.buffer;
}

/* Every modifier of XRGB8888 the session offers besides linear, which is
 * what gbm can make here: a frame into a buffer of it, a change of the window
 * and a second frame into the same buffer, each compared whole as it is read
 * back by gbm, which detiles. A modifier gbm cannot make is left out, and the
 * output says which were tested. */
static void
_modifiers(Client *c, Ck_Session *s, Win *win)
{
   int i, j, offered = 0, tested = 0;
   Rect part = { 20, 10, 40, 30 }, all = { 0, 0, win->w, win->h };

   for (i = 0; i < s->dmabuf_count; i++)
     printf(PROG ": XRGB8888 modifier %#llx advertised\n",
            (unsigned long long)s->dmabuf[i].modifier);

   for (i = 0; i < s->dmabuf_count; i++)
     {
        uint64_t modifier = s->dmabuf[i].modifier;
        struct wl_buffer *buffer;
        struct gbm_bo *bo;
        char what[96];
        Dframe d;
        int again = 0;

        for (j = 0; j < i; j++)
          if (s->dmabuf[j].modifier == modifier) again = 1;
        if ((again) || (modifier == MODIFIER_LINEAR)) continue;
        offered++;
        buffer = _dbuf_modifier_new(c, &bo, s->w, s->h, modifier);
        if (!buffer)
          {
             printf(PROG ": modifier %#llx offered, not tested: gbm cannot allocate it\n",
                    (unsigned long long)modifier);
             continue;
          }
        snprintf(what, sizeof(what), "modifier %#llx", (unsigned long long)modifier);
        /* A frame waits for a change of the window. */
        _win_change(win, all, 50 + i);
        tk_settle(c->tk);
        _dframe_begin(c, s, &d, buffer, bo);
        _dframe_ready(c, &d, what);
        _dframe_expect(c, &d, win, what);
        _dframe_end(&d, 1);
        _win_change(win, part, 70 + i);
        tk_settle(c->tk);
        snprintf(what, sizeof(what), "modifier %#llx, partial change",
                 (unsigned long long)modifier);
        _dframe_begin_damaged(c, s, &d, buffer, bo, NULL, 0);
        _dframe_ready(c, &d, what);
        _dframe_expect(c, &d, win, what);
        _dframe_end(&d, 0);
        printf(PROG ": modifier %#llx tested: whole frame and a partial change right\n",
               (unsigned long long)modifier);
        tested++;
     }
   printf(PROG ": %d modifiers besides linear offered, %d tested\n", offered, tested);
   if ((offered) && (!tested))
     {
        char list[512] = "";
        size_t len = 0;

        for (i = 0; i < s->dmabuf_count; i++)
          if ((s->dmabuf[i].modifier != MODIFIER_LINEAR) && (len < (sizeof(list) - 24)))
            len += snprintf(list + len, sizeof(list) - len, " %#llx",
                            (unsigned long long)s->dmabuf[i].modifier);
        tk_fail(c->tk, "E offers %d modifiers of XRGB8888 besides linear and gbm can make a "
                "buffer of none of them, so nobody can use them:%s", offered, list);
     }
}

#else
static void
_modifiers(Client *c CK_UNUSED, Ck_Session *s CK_UNUSED, Win *win CK_UNUSED)
{
   printf(PROG ": the modifier case was not built: gbm has no gbm_bo_create_with_modifiers2 or "
          "gbm_bo_get_fd_for_plane\n");
}
#endif

/* What was not offered fails the frame with buffer_constraints, and the
 * connection and the next frame are fine. */
static void
_wrong(Client *c, Ck_Session *s, Win *win)
{
   static const struct
   {
      const char *what;
      int w, h;
      uint32_t format;
      uint64_t modifier;
   } wrong[] =
   {
      { "wrong-modifier", W, H, GBM_FORMAT_XRGB8888, DRM_FORMAT_MOD_INVALID },
      { "wrong-format", W, H, GBM_FORMAT_ARGB8888, MODIFIER_LINEAR },
      { "wrong-size", W / 2, H / 2, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR },
      { "wrong-size-bigger", W + 8, H, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR }
   };
   unsigned int i;

   for (i = 0; i < (sizeof(wrong) / sizeof(wrong[0])); i++)
     {
        struct gbm_bo *bo;
        struct wl_buffer *buffer = _dbuf_new(c, &bo, wrong[i].w, wrong[i].h, wrong[i].format,
                                             wrong[i].modifier);
        Dframe d;

        _dframe_begin(c, s, &d, buffer, bo);
        _dframe_failed_expect(c, &d,
                              EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS,
                              wrong[i].what);
        if ((_dbuf_pixel(c, bo, 0, 0) & 0xffffff) != (SENTINEL & 0xffffff))
          tk_fail(c->tk, "%s: E wrote in the buffer", wrong[i].what);
        _dframe_end(&d, 0);
        if (tk_protocol_error(c->tk, NULL) != -1)
          tk_fail(c->tk, "%s: protocol error", wrong[i].what);
     }
   _win_change(win, _changes[2], 5);
   tk_settle(c->tk);
   _capture_expect(c, s, win, "after wrong");
}

/* The buffer goes while its frame waits for a change: the frame fails when the
 * change comes, and the next frame is on a new buffer. No wait but for the
 * events asked for. */
static void
_buffer_destroyed(Client *c, Ck_Session *s, Win *win)
{
   struct gbm_bo *bo;
   struct wl_buffer *buffer = _dbuf_new(c, &bo, s->w, s->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   Dframe d;

   _win_change(win, _changes[3], 6);
   tk_settle(c->tk);
   _dframe_begin(c, s, &d, buffer, bo);
   _dframe_ready(c, &d, "destroyed: first");
   _dframe_end(&d, 1);
   _dframe_begin(c, s, &d, buffer, bo);
   tk_sync(c->tk);
   if (d.f.ready || d.f.failed) tk_fail(c->tk, "destroyed: the frame did not wait for a change");
   wl_buffer_destroy(buffer);
   tk_sync(c->tk);
   _win_change(win, _changes[4], 7);
   tk_settle(c->tk);
   _dframe_failed_expect(c, &d, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN,
                         "destroyed");
   _dframe_end(&d, 1);
   gbm_bo_destroy(bo);
   _capture_expect(c, s, win, "after destroyed");
}

/* Another client captures the window and goes while its frame waits. */
static void
_client_gone(Client *c, Ck_Session *s, Win *win)
{
   Client other;
   Ck_Session os;
   struct gbm_bo *bo;
   struct wl_buffer *buffer;
   Dframe d;
   int i;

   for (i = 0; i < 2; i++)
     {
        _client_open(&other, 0);
        _client_dmabuf_open(&other);
        _session_open(&other, &os, APP_ID);
        buffer = _dbuf_new(&other, &bo, os.w, os.h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
        _dframe_begin(&other, &os, &d, buffer, bo);
        _dframe_ready(&other, &d, "gone: first");
        _dframe_end(&d, 1);
        _dframe_begin(&other, &os, &d, buffer, bo);
        tk_sync(other.tk);
        tk_disconnect(other.tk);
        gbm_bo_destroy(bo);
        tk_sync(c->tk);
        _win_change(win, _changes[i], 40 + i);
        tk_settle(c->tk);
        _capture_expect(c, s, win, "after gone");
     }
}

/* The window changes size under a frame that waits: it fails once, with the
 * constraints of the new size sent, and a buffer of that size is drawn. */
static void
_resize(Client *c, Ck_Session *s, Win *win)
{
   struct gbm_bo *bo;
   struct wl_buffer *buffer = _dbuf_new(c, &bo, s->w, s->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   Dframe d;
   int done = s->done;

   _win_change(win, _changes[0], 8);
   tk_settle(c->tk);
   _dframe_begin(c, s, &d, buffer, bo);
   _dframe_ready(c, &d, "resize: first");
   _dframe_end(&d, 1);
   _dframe_begin(c, s, &d, buffer, bo);
   _win_paint(win, W + 16, H + 8, 9);
   tk_settle(c->tk);
   _dframe_failed_expect(c, &d, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS,
                         "resize");
   ck_session_wait(&c->ck, s, done + 1);
   if ((s->w != (W + 16)) || (s->h != (H + 8)))
     tk_fail(c->tk, "resize: the session is %dx%d, wanted %dx%d", s->w, s->h, W + 16, H + 8);
   if ((!s->has_dmabuf_device) || (!s->dmabuf_count))
     tk_fail(c->tk, "resize: the new constraints have no dmabuf");
   _dframe_end(&d, 1);
   wl_buffer_destroy(buffer);
   gbm_bo_destroy(bo);
   _capture_expect(c, s, win, "after resize");
   _win_change(win, _changes[1], 11);
   tk_settle(c->tk);
   _capture_expect(c, s, win, "after resize, changed");
}

/* Two sessions on one window, one of shared memory and one of dmabuf, each
 * with its own buffer and its own history of what it has seen: the render
 * into the dmabuf takes the changes of the capture canvas, and the shared
 * memory frame, drawn by the canvas in its own frame, must still show them.
 * Each change is captured by one session first and the other second, in turn,
 * and both frames are right every time. */
static void
_two_sessions(Client *c, Win *win)
{
   struct gbm_bo *bo;
   Ck_Session shm_session, dmabuf_session;
   struct wl_buffer *dbuffer, *sbuffer;
   uint32_t *spixels;
   Ck_Frame sf;
   Dframe d;
   int i;

   ck_session_toplevel_pair(&c->ck, &shm_session, &dmabuf_session,
                            ck_list_wait(&c->list, APP_ID)->handle);
   dbuffer = _dbuf_new(c, &bo, dmabuf_session.w, dmabuf_session.h, GBM_FORMAT_XRGB8888,
                       MODIFIER_LINEAR);
   sbuffer = ck_shm_buffer(&c->ck, shm_session.w, shm_session.h, shm_session.w * 4,
                           WL_SHM_FORMAT_ARGB8888, &spixels, NULL);
   for (i = -1; i < (2 * CHANGES); i++)
     {
        /* No change before the first frames, which are over all of the window. */
        Rect all = { 0, 0, win->w, win->h };
        const Rect *damage = (i < 0) ? &all : NULL;
        int count = (i < 0) ? 1 : 0;
        int turn;

        if (i >= 0)
          {
             _win_change(win, _changes[i % CHANGES], 50 + i);
             tk_settle(c->tk);
          }
        for (turn = 0; turn < 2; turn++)
          {
             if ((turn == 0) == ((i % 2) == 0))
               {
                  _dframe_begin_damaged(c, &dmabuf_session, &d, dbuffer, bo, damage, count);
                  _dframe_ready(c, &d, "two: dmabuf");
                  _dframe_expect(c, &d, win, "two: dmabuf");
                  _dframe_end(&d, 1);
               }
             else
               {
                  int32_t rect[1][4] = { { 0, 0, win->w, win->h } };

                  memset(&sf, 0, sizeof(sf));
                  sf.w = shm_session.w;
                  sf.h = shm_session.h;
                  sf.stride = shm_session.w * 4;
                  sf.pixels = spixels;
                  ck_frame_begin_damaged(&shm_session, &sf, sbuffer, rect, count);
                  tk_sync(c->tk);
                  ck_frame_wait(&c->ck, &sf);
                  if (!sf.ready) tk_fail(c->tk, "two: the shm frame failed with %u", sf.reason);
                  _image_expect(c->tk, spixels, shm_session.w, win, "two: shm");
                  ext_image_copy_capture_frame_v1_destroy(sf.frame);
               }
          }
     }
   wl_buffer_destroy(dbuffer);
   gbm_bo_destroy(bo);
   wl_buffer_destroy(sbuffer);
   ext_image_copy_capture_session_v1_destroy(shm_session.session);
   ext_image_copy_capture_session_v1_destroy(dmabuf_session.session);
}

/* A session of a source that draws no dmabuf, here the images of the cursor,
 * which offers none: a dmabuf given to it is answered with buffer_constraints
 * at once, as E has nothing to draw into it. */
static void
_none_offered(Client *c, Win *win)
{
   Ck_Cursor cursor;
   Ck_Session s;
   struct wl_seat *seat = tk_bind(c->tk, &wl_seat_interface, 1);
   struct wl_buffer *buffer;
   struct gbm_bo *bo;
   Dframe d;

   if (!seat) tk_fail(c->tk, "no wl_seat");
   ck_cursor_toplevel(&c->ck, &cursor, ck_list_wait(&c->list, APP_ID)->handle,
                      wl_seat_get_pointer(seat));
   ck_cursor_session(&cursor, &s);
   tk_sync(c->tk);
   if (s.has_dmabuf_device || s.dmabuf_count)
     tk_fail(c->tk, "none offered: the cursor session offers a dmabuf");
   buffer = _dbuf_new(c, &bo, win->w, win->h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   _dframe_begin(c, &s, &d, buffer, bo);
   _dframe_failed_expect(c, &d, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS,
                         "none offered");
   _dframe_end(&d, 0);
   ext_image_copy_capture_session_v1_destroy(s.session);
   ext_image_copy_capture_cursor_session_v1_destroy(cursor.session);
}

/* A buffer whose descriptor is no dmabuf: the answer is not what is tested, but
 * that E survives it and still draws the next good frame. */
static void
_not_a_dmabuf(Client *c, Ck_Session *s, Win *win)
{
   struct zwp_linux_buffer_params_v1 *params;
   const int32_t all[1][4] = { { 0, 0, win->w, win->h } };
   uint32_t stride = win->w * 4;
   Ck_Frame f;
   int fd;

   fd = memfd_create("ck-not-a-dmabuf", MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, (off_t)stride * win->h) < 0))
     tk_fail(c->tk, "cannot make a memfd");
   params = zwp_linux_dmabuf_v1_create_params(c->dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, &c->ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, stride, MODIFIER_LINEAR >> 32,
                                  MODIFIER_LINEAR & 0xffffffff);
   c->ctx.buffer = NULL;
   c->ctx.failed = 0;
   zwp_linux_buffer_params_v1_create(params, win->w, win->h, GBM_FORMAT_XRGB8888, 0);
   tk_sync(c->tk);
   zwp_linux_buffer_params_v1_destroy(params);
   close(fd);
   if (c->ctx.buffer)
     {
        memset(&f, 0, sizeof(f));
        f.w = win->w;
        f.h = win->h;
        ck_frame_begin_damaged(s, &f, c->ctx.buffer, all, 1);
        tk_sync(c->tk);
        ck_frame_wait(&c->ck, &f);
        if (f.ready) tk_fail(c->tk, "not a dmabuf: the frame is ready");
        printf(PROG ": not a dmabuf: the frame failed with reason %u\n", f.reason);
        ext_image_copy_capture_frame_v1_destroy(f.frame);
        wl_buffer_destroy(c->ctx.buffer);
     }
   else printf(PROG ": not a dmabuf: linux-dmabuf refused it\n");
   _win_change(win, _changes[4], 90);
   tk_settle(c->tk);
   _capture_expect(c, s, win, "after a buffer that is no dmabuf");
}

/* The window goes with an imported target cached and a frame waiting: the
 * canvas goes before the buffers of the capturer do. The session stops, a
 * frame after fails as stopped, and the other window is still captured. */
static void
_closed(Client *c, Ck_Session *other, Win *other_win)
{
   struct gbm_bo *bo;
   struct wl_buffer *buffer;
   Ck_Session s;
   Win win;
   Dframe d;

   _win_new(&win, c, CLOSED_ID);
   _session_open(c, &s, CLOSED_ID);
   buffer = _dbuf_new(c, &bo, s.w, s.h, GBM_FORMAT_XRGB8888, MODIFIER_LINEAR);
   _dframe_begin(c, &s, &d, buffer, bo);
   _dframe_ready(c, &d, "closed: first");
   _dframe_expect(c, &d, &win, "closed: first");
   _dframe_end(&d, 1);
   _dframe_begin(c, &s, &d, buffer, bo);
   tk_sync(c->tk);
   tk_toplevel_del(win.top);
   ck_session_wait(&c->ck, &s, 1000);
   if (!s.stopped) tk_fail(c->tk, "closed: the session is not stopped");
   _dframe_failed_expect(c, &d, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED,
                         "closed");
   _dframe_end(&d, 1);
   _dframe_begin(c, &s, &d, buffer, bo);
   _dframe_failed_expect(c, &d, EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED,
                         "closed: after");
   _dframe_end(&d, 0);
   free(win.img);
   _win_change(other_win, _changes[5], 60);
   tk_settle(c->tk);
   _capture_expect(c, other, other_win, "after closed");
}

static void
_software(void)
{
   Client c;
   Win win;
   Ck_Session s;

   _client_open(&c, 0);
   _win_new(&win, &c, APP_ID);
   _session_open(&c, &s, APP_ID);
   if ((s.w != W) || (s.h != H)) tk_fail(c.tk, "software: the session is %dx%d", s.w, s.h);
   if (!s.format_count) tk_fail(c.tk, "software: no shm_format");
   if (s.has_dmabuf_device || s.dmabuf_count)
     tk_fail(c.tk, "software: a dmabuf device or format is offered");
   tk_disconnect(c.tk);
}

int
main(int argc, char **argv)
{
   Client c;
   Win win;
   Ck_Session s;

   ck_privilege_grant(PROG);
   if ((argc > 1) && (!strcmp(argv[1], "software")))
     {
        _software();
        printf(PROG ": ok\n");
        return 0;
     }
   _client_open(&c, 1);
   _dmabuf_require(&c.ctx, PROG);
   _gbm = _gbm_open();
   if (!_gbm)
     {
        printf(PROG ": skipped, no gbm device\n");
        return 77;
     }
   _client_dmabuf_open(&c);
   _win_new(&win, &c, APP_ID);
   _session_open(&c, &s, APP_ID);
   _constraints(&c, &s);
   _content(&c, &s, &win);
   _modifiers(&c, &s, &win);
   _wrong(&c, &s, &win);
   _not_a_dmabuf(&c, &s, &win);
   _none_offered(&c, &win);
   _buffer_destroyed(&c, &s, &win);
   _client_gone(&c, &s, &win);
   _resize(&c, &s, &win);
   _two_sessions(&c, &win);
   _closed(&c, &s, &win);
   printf(PROG ": ok\n");
   tk_disconnect(c.tk);
   return 0;
}
