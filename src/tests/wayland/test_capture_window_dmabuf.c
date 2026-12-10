/* A window whose client draws with a dmabuf, captured as a window: the frame
 * is what the GL canvas of the capture imports of the buffer, in the pixels
 * the client drew.
 *
 * A client of a YUV format (NV12) is captured the same way once E imports one;
 * until it advertises NV12 a client cannot hand one in, and the test says so. */
#define _GNU_SOURCE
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
_fill(int x, void *data CK_UNUSED)
{
   return (x < (BUFFER_W / 2)) ? LEFT : RIGHT;
}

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
   Ck_Frame f;
   Ck ck;

   ck_privilege_grant(PROG);
   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 25);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 25");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   _dmabuf_require(&ctx, PROG);
   gbm = _gbm_open();
   if (!gbm)
     {
        printf(PROG ": skipped, no gbm device\n");
        return 77;
     }
   ck_init(&ck, ctx.tk);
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

   if (nv12_advertised)
     tk_fail(ctx.tk, "E advertises NV12: capture an NV12 client here, within 2 per channel of "
             "the RGB it converts to");
   printf(PROG ": NV12 not captured, E does not advertise it\n");
   printf(PROG ": ok\n");
   tk_disconnect(ctx.tk);
   return 0;
}
