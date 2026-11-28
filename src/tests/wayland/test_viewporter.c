/* wp_viewporter: a source rectangle crops the buffer and a destination
 * sizes the surface, each on the commit after it was set. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "viewporter-client-protocol.h"

#define PROG "test-viewporter"
#define APP_ID "e.test.viewporter"

#define TL 0xffff0000
#define TR 0xff00ff00
#define BL 0xff0000ff
#define BR 0xffffff00

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_shm *shm;
   struct wp_viewporter *viewporter;
   int configured;
   unsigned int argb;
   int answered;
} Ctx;

static void
_pixel(void *data, struct wl_test *t __attribute__((unused)),
       int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
       uint32_t argb)
{
   Ctx *ctx = data;

   ctx->argb = argb;
   ctx->answered = 1;
}

/* Only the requests this test sends are answered on its own wl_test. */
static const struct wl_test_listener _tester_listener =
{
   .pixel = _pixel
};

static void
_configure(void *data, struct xdg_surface *xdg_surface, uint32_t serial)
{
   Ctx *ctx = data;

   xdg_surface_ack_configure(xdg_surface, serial);
   ctx->configured = 1;
}

static const struct xdg_surface_listener _xdg_surface_listener =
{
   _configure
};

static void
_connect(Ctx *ctx)
{
   ctx->tk = tk_connect(PROG);
   ctx->shm = tk_bind(ctx->tk, &wl_shm_interface, 1);
   ctx->viewporter = tk_bind(ctx->tk, &wp_viewporter_interface, 1);
   if (!ctx->viewporter) tk_fail(ctx->tk, "no wp_viewporter");
}

/* A buffer of four solid quadrants. */
static struct wl_buffer *
_buffer(Ctx *ctx, int w, int h)
{
   uint32_t colors[4] = { TL, TR, BL, BR };
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int fd, x, y;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, w * h * 4) < 0))
     tk_fail(ctx->tk, "cannot make a %dx%d buffer", w, h);
   pixels = mmap(NULL, w * h * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (pixels == MAP_FAILED) tk_fail(ctx->tk, "cannot map a buffer");
   for (y = 0; y < h; y++)
     for (x = 0; x < w; x++)
       pixels[(y * w) + x] = colors[((y >= h / 2) * 2) + (x >= w / 2)];
   munmap(pixels, w * h * 4);
   pool = wl_shm_create_pool(ctx->shm, fd, w * h * 4);
   buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                      WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   return buffer;
}

static unsigned int
_pixel_get(Ctx *ctx, int x, int y)
{
   ctx->answered = 0;
   wl_test_get_pixel(ctx->tester, x, y);
   tk_sync(ctx->tk);
   if (!ctx->answered) tk_fail(ctx->tk, "no answer to get_pixel");
   return ctx->argb;
}

/* The theme animates a window being shown. */
static void
_pixel_wait(Ctx *ctx, int x, int y, unsigned int want, const char *what)
{
   struct timespec step = { 0, 50000000 };
   unsigned int argb = 0;
   int i;

   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        argb = _pixel_get(ctx, x, y);
        if (argb == want) return;
        nanosleep(&step, NULL);
     }
   tk_fail(ctx->tk, "%s: pixel %d,%d is %#x, wanted %#x", what, x, y,
           argb, want);
}

/* Checks the window's size, and the colour near each of its corners. */
static void
_check(Ctx *ctx, struct wl_surface *surface, int w, int h,
       const unsigned int corners[4], const char *what)
{
   int x, y, sw, sh;

   tk_settle(ctx->tk);
   tk_surface_geometry(ctx->tk, surface, &x, &y, &sw, &sh);
   if ((sw != w) || (sh != h))
     tk_fail(ctx->tk, "%s: the window is %dx%d, wanted %dx%d", what, sw, sh,
             w, h);
   _pixel_wait(ctx, x + 10, y + 10, corners[0], what);
   _pixel_wait(ctx, x + w - 10, y + 10, corners[1], what);
   _pixel_wait(ctx, x + 10, y + h - 10, corners[2], what);
   _pixel_wait(ctx, x + w - 10, y + h - 10, corners[3], what);
}

static void
_window_test(void)
{
   static const unsigned int all_tr[4] = { TR, TR, TR, TR };
   static const unsigned int all_br[4] = { BR, BR, BR, BR };
   static const unsigned int all_bl[4] = { BL, BL, BL, BL };
   static const unsigned int quadrants[4] = { TL, TR, BL, BR };
   static const unsigned int turned[4] = { BL, TL, BR, TR };
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct wp_viewport *viewport;
   struct wl_surface *surface;
   Ctx ctx = { 0 };

   _connect(&ctx);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 9);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 9");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   surface = tk_surface_new(ctx.tk);
   viewport = wp_viewporter_get_viewport(ctx.viewporter, surface);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), surface);
   xdg_surface_add_listener(xdg_surface, &_xdg_surface_listener, &ctx);
   toplevel = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_set_app_id(toplevel, APP_ID);
   wl_surface_commit(surface);
   while (!ctx.configured)
     wl_display_dispatch(tk_display(ctx.tk));

   /* The cursor is drawn on the same canvas. */
   tk_pointer_warp(ctx.tk, 1023, 767);

   wp_viewport_set_source(viewport, wl_fixed_from_int(100), 0,
                          wl_fixed_from_int(100), wl_fixed_from_int(100));
   wl_surface_attach(surface, _buffer(&ctx, 200, 200), 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, 200, 200);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);
   tk_expect(ctx.tk, APP_ID);
   _check(&ctx, surface, 100, 100, all_tr,
          "the top right quadrant of a 200x200 buffer as source");

   /* A viewport needs no new buffer, and a destination allows a fractional
    * source. */
   wp_viewport_set_source(viewport, wl_fixed_from_double(100.5), 0,
                          wl_fixed_from_double(99.5), wl_fixed_from_int(100));
   wp_viewport_set_destination(viewport, 300, 150);
   wl_surface_commit(surface);
   _check(&ctx, surface, 300, 150, all_tr,
          "a fractional source scaled to a 300x150 destination");

   wp_viewport_set_source(viewport, wl_fixed_from_int(-1), wl_fixed_from_int(-1),
                          wl_fixed_from_int(-1), wl_fixed_from_int(-1));
   wl_surface_commit(surface);
   _check(&ctx, surface, 300, 150, quadrants,
          "the whole buffer scaled to the destination");

   wp_viewport_set_destination(viewport, -1, -1);
   wl_surface_commit(surface);
   _check(&ctx, surface, 200, 200, quadrants, "the viewport unset");

   /* The source is in surface-local units, after the buffer scale. */
   wl_surface_set_buffer_scale(surface, 2);
   wp_viewport_set_source(viewport, wl_fixed_from_int(50), wl_fixed_from_int(50),
                          wl_fixed_from_int(50), wl_fixed_from_int(50));
   wl_surface_commit(surface);
   _check(&ctx, surface, 50, 50, all_br,
          "the bottom right quarter of a buffer of scale 2 as source");

   /* ... and after the buffer transform: the top left of the surface is the
    * bottom left of a buffer turned by 90 degrees. */
   wl_surface_set_buffer_scale(surface, 1);
   wl_surface_set_buffer_transform(surface, WL_OUTPUT_TRANSFORM_90);
   wp_viewport_set_source(viewport, 0, 0,
                          wl_fixed_from_int(100), wl_fixed_from_int(100));
   wl_surface_commit(surface);
   _check(&ctx, surface, 100, 100, all_bl,
          "the top left of a turned buffer as source");

   /* Destroying the viewport unsets it on the next commit. */
   wp_viewport_destroy(viewport);
   wl_surface_commit(surface);
   _check(&ctx, surface, 200, 200, turned, "the viewport destroyed");

   tk_disconnect(ctx.tk);
}

typedef enum
{
   ERROR_OUT_OF_BUFFER,
   ERROR_OUT_OF_TURNED_BUFFER,
   ERROR_BAD_SIZE,
   ERROR_BAD_VALUE,
   ERROR_VIEWPORT_EXISTS,
   ERROR_NO_SURFACE,
} Error_Case;

/* Each error ends the connection, so each one gets its own. */
static void
_error_test(Error_Case which, int code, const char *what)
{
   struct wp_viewport *viewport;
   struct wl_surface *surface;
   Ctx ctx = { 0 };
   int error;

   _connect(&ctx);
   surface = tk_surface_new(ctx.tk);
   viewport = wp_viewporter_get_viewport(ctx.viewporter, surface);
   wl_surface_attach(surface, _buffer(&ctx, 200, 100), 0, 0);
   switch (which)
     {
      case ERROR_OUT_OF_BUFFER:
        wp_viewport_set_source(viewport, wl_fixed_from_int(150), 0,
                               wl_fixed_from_int(100), wl_fixed_from_int(100));
        wl_surface_commit(surface);
        break;
      case ERROR_OUT_OF_TURNED_BUFFER:
        /* A quarter turn makes the surface 100x200. */
        wl_surface_set_buffer_transform(surface, WL_OUTPUT_TRANSFORM_90);
        wp_viewport_set_source(viewport, 0, 0,
                               wl_fixed_from_int(150), wl_fixed_from_int(100));
        wl_surface_commit(surface);
        break;
      case ERROR_BAD_SIZE:
        wp_viewport_set_source(viewport, 0, 0, wl_fixed_from_double(50.5),
                               wl_fixed_from_int(50));
        wl_surface_commit(surface);
        break;
      case ERROR_BAD_VALUE:
        wp_viewport_set_destination(viewport, 0, 10);
        break;
      case ERROR_VIEWPORT_EXISTS:
        wp_viewporter_get_viewport(ctx.viewporter, surface);
        break;
      case ERROR_NO_SURFACE:
        wl_surface_destroy(surface);
        wp_viewport_set_destination(viewport, 10, 10);
        break;
     }
   error = tk_protocol_error(ctx.tk, NULL);
   if (error != code)
     tk_fail(ctx.tk, "%s: error %d, wanted %d", what, error, code);
   tk_disconnect(ctx.tk);
}

int
main(void)
{
   _window_test();
   _error_test(ERROR_OUT_OF_BUFFER, WP_VIEWPORT_ERROR_OUT_OF_BUFFER,
               "a source outside of the buffer");
   _error_test(ERROR_OUT_OF_TURNED_BUFFER, WP_VIEWPORT_ERROR_OUT_OF_BUFFER,
               "a source outside of a turned buffer");
   _error_test(ERROR_BAD_SIZE, WP_VIEWPORT_ERROR_BAD_SIZE,
               "a fractional source without a destination");
   _error_test(ERROR_BAD_VALUE, WP_VIEWPORT_ERROR_BAD_VALUE,
               "an empty destination");
   _error_test(ERROR_VIEWPORT_EXISTS, WP_VIEWPORTER_ERROR_VIEWPORT_EXISTS,
               "a second viewport for a surface");
   _error_test(ERROR_NO_SURFACE, WP_VIEWPORT_ERROR_NO_SURFACE,
               "a viewport outliving its surface");
   printf(PROG ": ok\n");
   return 0;
}
