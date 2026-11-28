/* wl_surface.set_buffer_transform names the transform the client applied
 * to its content, and E shows the buffer with the inverse applied. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <time.h>

#include "e_wl_testkit.h"

#define PROG "test-buffer-transform"
#define APP_ID "e.test.buffer-transform"

#define TL 0xffff0000
#define TR 0xff00ff00
#define BL 0xff0000ff
#define BR 0xffffff00

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_shm *shm;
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

/* The buffer pixel shown at surface-local sx,sy of a w x h surface, as
 * weston_transformed_coord() maps it. */
static void
_buffer_coord(int transform, int w, int h, int sx, int sy, int *bx, int *by)
{
   switch (transform)
     {
      case WL_OUTPUT_TRANSFORM_90:
        *bx = sy, *by = w - sx;
        break;
      case WL_OUTPUT_TRANSFORM_180:
        *bx = w - sx, *by = h - sy;
        break;
      case WL_OUTPUT_TRANSFORM_270:
        *bx = h - sy, *by = sx;
        break;
      case WL_OUTPUT_TRANSFORM_FLIPPED:
        *bx = w - sx, *by = sy;
        break;
      case WL_OUTPUT_TRANSFORM_FLIPPED_90:
        *bx = sy, *by = sx;
        break;
      case WL_OUTPUT_TRANSFORM_FLIPPED_180:
        *bx = sx, *by = h - sy;
        break;
      case WL_OUTPUT_TRANSFORM_FLIPPED_270:
        *bx = h - sy, *by = w - sx;
        break;
      default:
        *bx = sx, *by = sy;
        break;
     }
}

static void
_size_check(Ctx *ctx, struct wl_surface *surface, int w, int h,
            const char *what)
{
   int sw, sh;

   tk_surface_geometry(ctx->tk, surface, NULL, NULL, &sw, &sh);
   if ((sw != w) || (sh != h))
     tk_fail(ctx->tk, "%s: the window is %dx%d, wanted %dx%d", what, sw, sh,
             w, h);
}

/* Checks the size and the pixels of the 200x100 buffer shown under a
 * transform. */
static void
_shown_check(Ctx *ctx, struct wl_surface *surface, int transform,
             const char *step)
{
   uint32_t colors[4] = { TL, TR, BL, BR };
   int i, x, y, w, h, bx, by;
   char what[96];

   w = (transform & 1) ? 100 : 200;
   h = (transform & 1) ? 200 : 100;
   snprintf(what, sizeof(what), "transform %d, %s", transform, step);
   _size_check(ctx, surface, w, h, what);
   tk_surface_geometry(ctx->tk, surface, &x, &y, NULL, NULL);
   for (i = 0; i < 4; i++)
     {
        int sx = (i & 1) ? (3 * w / 4) : (w / 4);
        int sy = (i & 2) ? (3 * h / 4) : (h / 4);

        _buffer_coord(transform, w, h, sx, sy, &bx, &by);
        snprintf(what, sizeof(what), "transform %d, %s, at %d,%d",
                 transform, step, sx, sy);
        _pixel_wait(ctx, x + sx, y + sy,
                    colors[((by >= 50) * 2) + (bx >= 100)], what);
     }
}

int
main(void)
{
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct wl_surface *surface;
   Ctx ctx = { 0 };
   int transform, frame;

   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 9);
   ctx.shm = tk_bind(ctx.tk, &wl_shm_interface, 1);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 9");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   surface = tk_surface_new(ctx.tk);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), surface);
   xdg_surface_add_listener(xdg_surface, &_xdg_surface_listener, &ctx);
   toplevel = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_set_app_id(toplevel, APP_ID);
   wl_surface_commit(surface);
   while (!ctx.configured)
     wl_display_dispatch(tk_display(ctx.tk));

   /* The cursor is drawn on the same canvas. */
   tk_pointer_warp(ctx.tk, 1023, 767);

   /* Not square, so that a quarter turn shows in the size too. Two
    * buffers each, as a transform stays for the frames after the one that
    * set it. */
   for (transform = WL_OUTPUT_TRANSFORM_NORMAL;
        transform <= WL_OUTPUT_TRANSFORM_FLIPPED_270; transform++)
     for (frame = 0; frame < 2; frame++)
     {
        wl_surface_set_buffer_transform(surface, transform);
        wl_surface_attach(surface, _buffer(&ctx, 200, 100), 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, 200, 100);
        wl_surface_commit(surface);
        tk_settle(ctx.tk);
        tk_expect(ctx.tk, APP_ID);
        _shown_check(&ctx, surface, transform, frame ? "frame 1" : "frame 0");
     }

   /* A transform applies to the buffer already attached too. */
   wl_surface_set_buffer_transform(surface, WL_OUTPUT_TRANSFORM_NORMAL);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);
   _shown_check(&ctx, surface, WL_OUTPUT_TRANSFORM_NORMAL,
                "without a new buffer");

   wl_surface_set_buffer_transform(surface, WL_OUTPUT_TRANSFORM_FLIPPED_270 + 1);
   if (tk_protocol_error(ctx.tk, NULL) != WL_SURFACE_ERROR_INVALID_TRANSFORM)
     {
        fprintf(stderr, PROG ": a buffer transform of 8 was accepted\n");
        return 1;
     }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
