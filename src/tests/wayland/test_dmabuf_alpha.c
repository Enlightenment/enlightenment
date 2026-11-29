/* Is a dmabuf with alpha blended over what is behind it? Taken as opaque, the
 * transparent pixels of a menu come out black.
 *
 * Each format is shown as a subsurface over a white window, side by side so
 * that none can be seen in place of another. The left half of a buffer is all
 * zeroes, transparent where the format has alpha and black where it does not;
 * the right half is opaque black, so that a buffer which was not drawn at all
 * cannot pass. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <gbm.h>

#include "e_wl_testkit.h"
#include "linux-dmabuf-unstable-v1-client-protocol.h"

#define PROG "test-dmabuf-alpha"
#define APP_ID "e.test.dmabuf-alpha"
#define BUFFER_W 64
#define BUFFER_H 64

#define WHITE 0xffffffff
#define BLACK 0xff000000

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   unsigned int argb;
   int answered;
   struct wl_buffer *buffer;
   int failed;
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
_created(void *data, struct zwp_linux_buffer_params_v1 *params __attribute__((unused)),
         struct wl_buffer *buffer)
{
   Ctx *ctx = data;

   ctx->buffer = buffer;
}

static void
_failed(void *data, struct zwp_linux_buffer_params_v1 *params __attribute__((unused)))
{
   Ctx *ctx = data;

   ctx->failed = 1;
}

static const struct zwp_linux_buffer_params_v1_listener _params_listener =
{
   _created, _failed
};

/* E sets dmabuf up only once it is running, which can be after we connect. */
static int
_dmabuf_wait(Ctx *ctx)
{
   struct timespec step = { 0, 50000000 };
   int i;

   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        if (tk_global_version(ctx->tk, "zwp_linux_dmabuf_v1") >= 3) return 1;
        nanosleep(&step, NULL);
        tk_sync(ctx->tk);
     }
   return 0;
}

static struct gbm_device *
_gbm_open(void)
{
   char path[32];
   int i, fd;

   for (i = 128; i < 136; i++)
     {
        snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
        fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd >= 0) return gbm_create_device(fd);
     }
   return NULL;
}

/* NULL, with ctx->failed set, when E cannot import the buffer. */
static struct wl_buffer *
_buffer_new(Ctx *ctx, struct zwp_linux_dmabuf_v1 *dmabuf,
            struct gbm_device *gbm, uint32_t format)
{
   static const unsigned char opaque_black[4] = { 0, 0, 0, 0xff };
   struct zwp_linux_buffer_params_v1 *params;
   struct gbm_bo *bo;
   uint32_t stride = 0;
   uint64_t modifier;
   void *map, *map_data = NULL;
   int x, y, fd;

   bo = gbm_bo_create(gbm, BUFFER_W, BUFFER_H, format,
                      GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!bo) tk_fail(ctx->tk, "cannot allocate a %.4s buffer", (char *)&format);
   map = gbm_bo_map(bo, 0, 0, BUFFER_W, BUFFER_H, GBM_BO_TRANSFER_WRITE,
                    &stride, &map_data);
   if (!map) tk_fail(ctx->tk, "cannot map a %.4s buffer", (char *)&format);
   for (y = 0; y < BUFFER_H; y++)
     {
        unsigned char *row = (unsigned char *)map + (y * stride);

        memset(row, 0, BUFFER_W * 4);
        for (x = BUFFER_W / 2; x < BUFFER_W; x++)
          memcpy(row + (x * 4), opaque_black, sizeof(opaque_black));
     }
   gbm_bo_unmap(bo, map_data);

   fd = gbm_bo_get_fd(bo);
   modifier = gbm_bo_get_modifier(bo);
   params = zwp_linux_dmabuf_v1_create_params(dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, gbm_bo_get_stride(bo),
                                  modifier >> 32, modifier & 0xffffffff);
   ctx->buffer = NULL;
   ctx->failed = 0;
   zwp_linux_buffer_params_v1_create(params, BUFFER_W, BUFFER_H, format, 0);
   tk_sync(ctx->tk);
   zwp_linux_buffer_params_v1_destroy(params);
   close(fd);
   gbm_bo_destroy(bo);
   if ((!ctx->buffer) && (!ctx->failed))
     tk_fail(ctx->tk, "no answer to creating a %.4s buffer", (char *)&format);

   return ctx->buffer;
}

/* The theme animates a window being shown. */
static void
_pixel_wait(Ctx *ctx, int x, int y, unsigned int want, const char *what)
{
   struct timespec step = { 0, 50000000 };
   int i;

   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        ctx->answered = 0;
        wl_test_get_pixel(ctx->tester, x, y);
        tk_sync(ctx->tk);
        if (!ctx->answered) tk_fail(ctx->tk, "no answer to get_pixel");
        if (ctx->argb == want) return;
        nanosleep(&step, NULL);
     }
   tk_fail(ctx->tk, "%s: pixel %d,%d is %#x, wanted %#x", what, x, y,
           ctx->argb, want);
}

int
main(void)
{
   static const struct
   {
      uint32_t format;
      unsigned int behind_zeroes;
      const char *name;
   } formats[] =
   {
      { GBM_FORMAT_ARGB8888, WHITE, "ARGB8888" },
      { GBM_FORMAT_ABGR8888, WHITE, "ABGR8888" },
      { GBM_FORMAT_XRGB8888, BLACK, "XRGB8888" },
      { GBM_FORMAT_XBGR8888, BLACK, "XBGR8888" },
   };
   struct wl_compositor *compositor;
   struct wl_subcompositor *subcompositor;
   struct zwp_linux_dmabuf_v1 *dmabuf;
   struct wl_subsurface *subsurface;
   struct wl_surface *surface, *parent;
   struct wl_buffer *buffer;
   struct gbm_device *gbm;
   Tk_Toplevel *top;
   Ctx ctx = { 0 };
   unsigned int i;
   int x, y, w, h;

   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 9);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 9");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   if (!_dmabuf_wait(&ctx))
     {
        printf(PROG ": skipped, E does not offer zwp_linux_dmabuf_v1\n");
        return 77;
     }
   gbm = _gbm_open();
   if (!gbm)
     {
        printf(PROG ": skipped, no gbm device\n");
        return 77;
     }
   compositor = tk_bind(ctx.tk, &wl_compositor_interface, 4);
   subcompositor = tk_bind(ctx.tk, &wl_subcompositor_interface, 1);
   dmabuf = tk_bind(ctx.tk, &zwp_linux_dmabuf_v1_interface, 3);

   /* The cursor is drawn on the same canvas. */
   tk_pointer_warp(ctx.tk, 0, 0);

   top = tk_toplevel_new(ctx.tk, APP_ID, "dmabuf alpha", 320, 150);
   parent = tk_toplevel_surface(top);

   for (i = 0; i < sizeof(formats) / sizeof(formats[0]); i++)
     {
        buffer = _buffer_new(&ctx, dmabuf, gbm, formats[i].format);
        if (!buffer)
          {
             printf(PROG ": skipped, E cannot import %s: does EFL support "
                    "dmabuf on this engine?\n", formats[i].name);
             return 77;
          }
        surface = wl_compositor_create_surface(compositor);
        subsurface = wl_subcompositor_get_subsurface(subcompositor, surface,
                                                     parent);
        wl_subsurface_set_position(subsurface, 20 + (i * (BUFFER_W + 8)), 20);
        wl_subsurface_set_desync(subsurface);
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, BUFFER_W, BUFFER_H);
        wl_surface_commit(surface);
        wl_surface_commit(parent);
        tk_settle(ctx.tk);
        tk_surface_geometry(ctx.tk, surface, &x, &y, &w, &h);

        _pixel_wait(&ctx, x + (BUFFER_W * 3 / 4), y + (BUFFER_H / 2), BLACK,
                    formats[i].name);
        _pixel_wait(&ctx, x + (BUFFER_W / 4), y + (BUFFER_H / 2),
                    formats[i].behind_zeroes, formats[i].name);
     }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
