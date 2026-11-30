/* What the tests that draw a client's dmabuf share. They need run-gl.sh. */
#ifndef E_WL_DMABUFKIT_H
#define E_WL_DMABUFKIT_H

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

#define BUFFER_W 64
#define BUFFER_H 64

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   unsigned int argb;
   int answered;
   struct wl_buffer *buffer;
   int failed;
   /* Run once the request for the next buffer is under way. */
   void (*before_create)(void);
} Ctx;

static inline void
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

static inline void
_created(void *data, struct zwp_linux_buffer_params_v1 *params __attribute__((unused)),
         struct wl_buffer *buffer)
{
   Ctx *ctx = data;

   ctx->buffer = buffer;
}

static inline void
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
static inline int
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

static void
_host_global(void *data, struct wl_registry *registry __attribute__((unused)),
             uint32_t name __attribute__((unused)), const char *iface,
             uint32_t version __attribute__((unused)))
{
   int *offered = data;

   if (!strcmp(iface, "zwp_linux_dmabuf_v1")) *offered = 1;
}

static void
_host_global_remove(void *data __attribute__((unused)),
                    struct wl_registry *registry __attribute__((unused)),
                    uint32_t name __attribute__((unused)))
{
}

static const struct wl_registry_listener _host_registry_listener =
{
   _host_global, _host_global_remove
};

/* Does the Weston that run-gl.sh nests E in offer dmabuf? It draws with GL on
 * the same GPU and Mesa as E, so if it can import a dmabuf, E can too, and E
 * not offering one is a failure rather than a reason to skip. */
static inline int
_host_offers_dmabuf(void)
{
   const char *host = getenv("E_TEST_GL_HOST");
   struct wl_registry *registry;
   struct wl_display *display;
   int offered = 0;

   if (!host) return 0;
   display = wl_display_connect(host);
   if (!display) return 0;
   registry = wl_display_get_registry(display);
   wl_registry_add_listener(registry, &_host_registry_listener, &offered);
   wl_display_roundtrip(display);
   wl_registry_destroy(registry);
   wl_display_disconnect(display);
   return offered;
}

/* Skips, exiting 77, when nothing on this machine can import a dmabuf. */
static inline void
_dmabuf_require(Ctx *ctx, const char *prog)
{
   if (_dmabuf_wait(ctx)) return;
   if (_host_offers_dmabuf())
     tk_fail(ctx->tk, "E does not offer zwp_linux_dmabuf_v1, its host does");
   printf("%s: skipped, nothing here offers zwp_linux_dmabuf_v1\n", prog);
   exit(77);
}

static inline struct gbm_device *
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

typedef uint32_t (*Fill)(int x, void *data);

/* A linear buffer with each pixel given by fill(). NULL, with ctx->failed
 * set, when E cannot import it. */
static inline struct wl_buffer *
_buffer_new(Ctx *ctx, struct zwp_linux_dmabuf_v1 *dmabuf,
            struct gbm_device *gbm, uint32_t format, Fill fill, void *data)
{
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
        uint32_t *row = (uint32_t *)((unsigned char *)map + (y * stride));

        for (x = 0; x < BUFFER_W; x++) row[x] = fill(x, data);
     }
   gbm_bo_unmap(bo, map_data);

   fd = gbm_bo_get_fd(bo);
   modifier = gbm_bo_get_modifier(bo);
   params = zwp_linux_dmabuf_v1_create_params(dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, gbm_bo_get_stride(bo),
                                  modifier >> 32, modifier & 0xffffffff);
   if (ctx->before_create) ctx->before_create();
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
static inline void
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

#endif
