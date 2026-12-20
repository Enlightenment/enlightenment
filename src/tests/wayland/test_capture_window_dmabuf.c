/* A window whose client draws with a dmabuf, captured as a window: the frame
 * is what the GL canvas of the capture imports of the buffer, in the pixels
 * the client drew.
 *
 * When E advertises NV12, a client of that YUV format is captured the same
 * way, in the RGB its colours convert to; otherwise the test says so.
 *
 * With CK_CAPTURE_DMABUF, set by meson when E is built with an EFL that renders
 * a canvas into a dmabuf, the window is captured in a dmabuf as well, and the
 * two frames are compared. Without it E offers no dmabuf buffer, and only the
 * frame in shared memory is checked. */
#define _GNU_SOURCE
#ifdef CK_CAPTURE_DMABUF
#define CK_WITH_DMABUF
#endif
#include "e_wl_capturekit.h"
#include "e_wl_dmabufkit.h"

#define PROG "test-capture-window-dmabuf"
#define APP_ID "ck.window.dmabuf"
#define LEFT 0xffff0000
#define RIGHT 0xff0000ff
#define FOURCC_NV12 0x3231564e

static Ctx ctx;
static int nv12_advertised;

static void
_dmabuf_format(void *data CK_UNUSED, struct zwp_linux_dmabuf_v1 *dmabuf CK_UNUSED,
               uint32_t format)
{
   if (format == FOURCC_NV12) nv12_advertised = 1;
}

static void
_dmabuf_modifier(void *data CK_UNUSED, struct zwp_linux_dmabuf_v1 *dmabuf CK_UNUSED,
                 uint32_t format, uint32_t hi CK_UNUSED, uint32_t lo CK_UNUSED)
{
   if (format == FOURCC_NV12) nv12_advertised = 1;
}

static const struct zwp_linux_dmabuf_v1_listener _dmabuf_listener =
{
   _dmabuf_format, _dmabuf_modifier
};

static uint32_t
_fill(int x, int y CK_UNUSED, void *data CK_UNUSED)
{
   return (x < (BUFFER_W / 2)) ? LEFT : RIGHT;
}

/* NV12 halves of about the red and the blue of _fill(), as Y, U, V. */
static const unsigned char nv12_left[3] = { 81, 90, 240 };
static const unsigned char nv12_right[3] = { 41, 240, 110 };

/* The RGB of an NV12 colour, by the EGL default for a dmabuf import:
 * ITU-R BT.601 in narrow range (EGL_EXT_image_dma_buf_import). */
static uint32_t
_nv12_rgb(const unsigned char *yuv)
{
   double y = 1.164 * (yuv[0] - 16), u = yuv[1] - 128, v = yuv[2] - 128;
   double rgb[3] = { y + (1.596 * v), y - (0.813 * v) - (0.391 * u), y + (2.018 * u) };
   uint32_t pixel = 0xff000000;
   int i;

   for (i = 0; i < 3; i++)
     {
        int c = (int)(rgb[i] + 0.5);

        if (c < 0) c = 0;
        if (c > 255) c = 255;
        pixel |= (uint32_t)c << (16 - (8 * i));
     }
   return pixel;
}

static int
_nv12_differs(uint32_t got, uint32_t want)
{
   int shift;

   for (shift = 0; shift < 24; shift += 8)
     {
        int a = (got >> shift) & 0xff, b = (want >> shift) & 0xff;

        if (abs(a - b) > 2) return 1;
     }
   return 0;
}

/* An NV12 buffer, left half nv12_left and right half nv12_right, in one
 * linear allocation: the Y plane, then the interleaved UV plane at half the
 * height. NULL, with ctx->failed set, when E refuses it. */
static struct wl_buffer *
_nv12_buffer_new(struct zwp_linux_dmabuf_v1 *dmabuf, struct gbm_device *gbm)
{
   struct zwp_linux_buffer_params_v1 *params;
   struct gbm_bo *bo;
   uint32_t stride = 0;
   unsigned char *map;
   void *map_data = NULL;
   int x, y, fd;

   bo = gbm_bo_create(gbm, BUFFER_W, BUFFER_H * 3 / 2, GBM_FORMAT_R8,
                      GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!bo) tk_fail(ctx.tk, "cannot allocate an NV12 buffer");
   map = gbm_bo_map(bo, 0, 0, BUFFER_W, BUFFER_H * 3 / 2, GBM_BO_TRANSFER_WRITE,
                    &stride, &map_data);
   if (!map) tk_fail(ctx.tk, "cannot map an NV12 buffer");
   for (y = 0; y < BUFFER_H; y++)
     for (x = 0; x < BUFFER_W; x++)
       map[(y * stride) + x] = ((x < (BUFFER_W / 2)) ? nv12_left : nv12_right)[0];
   for (y = 0; y < (BUFFER_H / 2); y++)
     for (x = 0; x < BUFFER_W; x += 2)
       {
          const unsigned char *yuv = (x < (BUFFER_W / 2)) ? nv12_left : nv12_right;
          unsigned char *uv = map + ((BUFFER_H + y) * stride) + x;

          uv[0] = yuv[1];
          uv[1] = yuv[2];
       }
   gbm_bo_unmap(bo, map_data);

   fd = gbm_bo_get_fd(bo);
   params = zwp_linux_dmabuf_v1_create_params(dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, &ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, stride, 0, 0);
   zwp_linux_buffer_params_v1_add(params, fd, 1, stride * BUFFER_H, stride, 0, 0);
   ctx.buffer = NULL;
   ctx.failed = 0;
   zwp_linux_buffer_params_v1_create(params, BUFFER_W, BUFFER_H, FOURCC_NV12, 0);
   tk_sync(ctx.tk);
   zwp_linux_buffer_params_v1_destroy(params);
   close(fd);
   gbm_bo_destroy(bo);
   if ((!ctx.buffer) && (!ctx.failed))
     tk_fail(ctx.tk, "no answer to creating an NV12 buffer");

   return ctx.buffer;
}

/* The window, now showing an NV12 buffer, is captured in the RGB of its two
 * halves. The columns next to the middle are left out: the chroma there may be
 * filtered across both halves. */
static void
_nv12_expect(Ck *ck, Ck_Session *s)
{
   uint32_t left = _nv12_rgb(nv12_left), right = _nv12_rgb(nv12_right);
   Ck_Frame f;
   int x, y;

   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ctx.tk, "NV12: the frame failed with reason %u", f.reason);
   for (y = 0; y < BUFFER_H; y++)
     for (x = 0; x < BUFFER_W; x++)
       {
          uint32_t want = (x < (BUFFER_W / 2)) ? left : right;

          if (abs(x - (BUFFER_W / 2)) < 2) continue;
          if (_nv12_differs(ck_pixel(&f, x, y), want))
            tk_fail(ctx.tk, "NV12: %#x at %d,%d, wanted %#x", ck_pixel(&f, x, y) & 0xffffff,
                    x, y, want & 0xffffff);
       }
   ck_frame_end(&f);
}

#ifdef CK_CAPTURE_DMABUF
/* A colour that differs on every row and every column by far more than the
 * slack: red follows the column, green the row, blue both. A capture that
 * comes out flipped, upside down or mirrored does not go unseen. */
static uint32_t
_fill_gradient(int x, int y, void *data CK_UNUSED)
{
   return 0xff000000 | (((x * 4) & 0xff) << 16) | (((y * 4) & 0xff) << 8) |
          (((x * 3) ^ (y * 5)) & 0xff);
}

/* What the two sessions give of the window now, each frame in the shape of its
 * own buffer, is what the client drew, at each column and each row. */
static void
_both_expect(Ck *ck, Ck_Session *shm, Ck_Session *dmabuf, Fill fill, const char *what)
{
   Ck_Frame a, b;
   int x, y;

   ck->dmabuf_frames = 0;
   ck_frame_begin(ck, shm, &a, WL_SHM_FORMAT_ARGB8888);
   ck->dmabuf_frames = 1;
   ck_frame_begin(ck, dmabuf, &b, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(ck, &a);
   ck_frame_wait(ck, &b);
   if ((!a.ready) || (!b.ready))
     tk_fail(ck->tk, "%s: shm ready %d (reason %u), dmabuf ready %d (reason %u)", what, a.ready,
             a.reason, b.ready, b.reason);
   for (y = 0; y < BUFFER_H; y++)
     for (x = 0; x < BUFFER_W; x++)
       {
          uint32_t want = fill(x, y, NULL);

          if (ck_pixel_differs(ck_pixel(&a, x, y), want))
            tk_fail(ck->tk, "%s: shm frame %#x at %d,%d, wanted %#x", what,
                    ck_pixel(&a, x, y) & 0xffffff, x, y, want & 0xffffff);
          if (ck_pixel_differs(ck_pixel(&b, x, y), want))
            tk_fail(ck->tk, "%s: dmabuf frame %#x at %d,%d, wanted %#x", what,
                    ck_pixel(&b, x, y) & 0xffffff, x, y, want & 0xffffff);
          if (ck_pixel_differs(ck_pixel(&a, x, y), ck_pixel(&b, x, y)))
            tk_fail(ck->tk, "%s: the dmabuf frame has %#x at %d,%d, the shm one %#x", what,
                    ck_pixel(&b, x, y) & 0xffffff, x, y, ck_pixel(&a, x, y) & 0xffffff);
       }
   ck_frame_end(&a);
   ck_frame_end(&b);
   ck->dmabuf_frames = 0;
}
#endif

int
main(void)
{
   struct zwp_linux_dmabuf_v1 *dmabuf;
   struct wl_surface *surface;
   struct wl_buffer *buffer;
   struct gbm_device *gbm;
   Tk_Toplevel *top;
   Ck_List list;
   Ck_Session s;
#ifdef CK_CAPTURE_DMABUF
   Ck_Session shm, gpu;
#endif
   Ck_Frame f;
   Ck ck;

   ck_privilege_grant(PROG);
   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 25);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 25");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   _dmabuf_require(&ctx, PROG);
   ck_init(&ck, ctx.tk);
#ifdef CK_CAPTURE_DMABUF
   ck_dmabuf_frames_enable(&ck);
   ck.dmabuf_frames = 0;
   gbm = ck.gbm;
#else
   gbm = _gbm_open();
   if (!gbm)
     {
        printf(PROG ": skipped, no gbm device\n");
        return 77;
     }
#endif
   ck_list_init(&list, ctx.tk);
   wl_test_pointer_hide(ctx.tester);
   dmabuf = tk_bind(ctx.tk, &zwp_linux_dmabuf_v1_interface, 3);
   zwp_linux_dmabuf_v1_add_listener(dmabuf, &_dmabuf_listener, NULL);
   tk_sync(ctx.tk);

   top = tk_toplevel_new(ctx.tk, APP_ID, "capture window dmabuf", BUFFER_W, BUFFER_H);
   buffer = _buffer_new(&ctx, dmabuf, gbm, GBM_FORMAT_XRGB8888, _fill, NULL);
   if (!buffer) _dmabuf_import_refused(&ctx, PROG, "XRGB8888");
   surface = tk_toplevel_surface(top);
   wl_surface_attach(surface, buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, BUFFER_W, BUFFER_H);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);

   ck_session_toplevel(&ck, &s, ck_list_wait(&list, APP_ID)->handle, 0);
   if ((s.w != BUFFER_W) || (s.h != BUFFER_H))
     tk_fail(ctx.tk, "the session is %dx%d, the buffer %dx%d", s.w, s.h, BUFFER_W, BUFFER_H);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(&ck, &f);
   if (!f.ready) tk_fail(ctx.tk, "the frame failed with reason %u", f.reason);
   if (ck_pixel(&f, 10, BUFFER_H / 2) != LEFT)
     tk_fail(ctx.tk, "dmabuf: %#x at the left, wanted %#x", ck_pixel(&f, 10, BUFFER_H / 2), LEFT);
   if (ck_pixel(&f, BUFFER_W - 10, BUFFER_H / 2) != RIGHT)
     tk_fail(ctx.tk, "dmabuf: %#x at the right, wanted %#x",
             ck_pixel(&f, BUFFER_W - 10, BUFFER_H / 2), RIGHT);
   ck_frame_end(&f);

#ifdef CK_CAPTURE_DMABUF
   ck_session_toplevel_pair(&ck, &shm, &gpu, ck_list_wait(&list, APP_ID)->handle);
   _both_expect(&ck, &shm, &gpu, _fill, "dmabuf client");
   wl_buffer_destroy(buffer);
   buffer = _buffer_new(&ctx, dmabuf, gbm, GBM_FORMAT_XRGB8888, _fill_gradient, NULL);
   wl_surface_attach(surface, buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, BUFFER_W, BUFFER_H);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);
   _both_expect(&ck, &shm, &gpu, _fill_gradient, "dmabuf client, changed");
#endif

   if (nv12_advertised)
     {
        wl_buffer_destroy(buffer);
        buffer = _nv12_buffer_new(dmabuf, gbm);
        if (!buffer) tk_fail(ctx.tk, "E advertises NV12 and refuses an NV12 buffer");
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, BUFFER_W, BUFFER_H);
        wl_surface_commit(surface);
        tk_settle(ctx.tk);
        _nv12_expect(&ck, &s);
     }
   else
     printf(PROG ": NV12 not captured, E does not advertise it\n");
   printf(PROG ": ok\n");
   tk_disconnect(ctx.tk);
#ifdef CK_CAPTURE_DMABUF
   ck_dmabuf_fini();
#endif
   return 0;
}
