/* wp_fractional_scale_v1: a surface is told the scale of its output as
 * soon as it asks, and again when it moves to an output of another scale
 * or the scale of its output changes.
 * A client that follows it draws its buffer at that scale and shows it
 * through a viewport destination, one buffer pixel per screen pixel. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"

#define PROG "test-fractional-scale"
#define APP_ID "e.test.fractional-scale"

typedef struct
{
   Tk *tk;
   struct wl_shm *shm;
   int configured;
   uint32_t preferred;
} Ctx;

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
_preferred_scale(void *data, struct wp_fractional_scale_v1 *fs __attribute__((unused)),
                 uint32_t scale)
{
   Ctx *ctx = data;

   ctx->preferred = scale;
}

static const struct wp_fractional_scale_v1_listener _fractional_scale_listener =
{
   _preferred_scale
};

static struct wl_buffer *
_buffer(Ctx *ctx, int w, int h)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   int fd;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, w * h * 4) < 0))
     tk_fail(ctx->tk, "cannot make a %dx%d buffer", w, h);
   pool = wl_shm_create_pool(ctx->shm, fd, w * h * 4);
   buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                      WL_SHM_FORMAT_XRGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   return buffer;
}

/* E moves a window to another zone through an event of its own main
 * loop, so the scale may take more than one round trip to come. The caller
 * clears ctx->preferred before what should send it. */
static void
_preferred_wait(Ctx *ctx, uint32_t want, const char *what)
{
   struct timespec step = { 0, 50000000 };
   int i;

   for (i = 0; (i < TK_WAIT_SECONDS * 20) && (!ctx->preferred); i++)
     {
        tk_sync(ctx->tk);
        if (!ctx->preferred) nanosleep(&step, NULL);
     }
   if (ctx->preferred != want)
     tk_fail(ctx->tk, "%s: preferred scale %u, wanted %u", what,
             ctx->preferred, want);
}

int
main(void)
{
   struct wp_fractional_scale_manager_v1 *manager;
   struct wp_fractional_scale_v1 *fractional_scale;
   struct wp_viewporter *viewporter;
   struct wp_viewport *viewport;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct wl_surface *surface;
   struct wl_test *tester;
   Ctx ctx = { 0 };
   int w, h;

   ctx.tk = tk_connect(PROG);
   tester = tk_bind(ctx.tk, &wl_test_interface, 10);
   ctx.shm = tk_bind(ctx.tk, &wl_shm_interface, 1);
   viewporter = tk_bind(ctx.tk, &wp_viewporter_interface, 1);
   manager = tk_bind(ctx.tk, &wp_fractional_scale_manager_v1_interface, 1);
   if (!tester) tk_fail(ctx.tk, "no wl_test version 10");
   if (!manager) tk_fail(ctx.tk, "no wp_fractional_scale_manager_v1");

   wl_test_output_scale_set(tester, 0, 2);
   tk_sync(ctx.tk);

   surface = tk_surface_new(ctx.tk);
   viewport = wp_viewporter_get_viewport(viewporter, surface);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), surface);
   xdg_surface_add_listener(xdg_surface, &_xdg_surface_listener, &ctx);
   toplevel = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_set_app_id(toplevel, APP_ID);
   wl_surface_commit(surface);
   while (!ctx.configured)
     wl_display_dispatch(tk_display(ctx.tk));

   /* 100x50 in surface-local units, drawn at 240/120. */
   wp_viewport_set_destination(viewport, 100, 50);
   wl_surface_attach(surface, _buffer(&ctx, 200, 100), 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, 200, 100);
   wl_surface_commit(surface);
   tk_settle(ctx.tk);
   tk_expect(ctx.tk, APP_ID);
   tk_surface_geometry(ctx.tk, surface, NULL, NULL, &w, &h);
   if ((w != 200) || (h != 100))
     tk_fail(ctx.tk, "a 200x100 buffer at 240/120 is shown at %dx%d", w, h);

   /* Asked once the window is placed, it is answered at once. */
   fractional_scale = wp_fractional_scale_manager_v1_get_fractional_scale(manager, surface);
   wp_fractional_scale_v1_add_listener(fractional_scale, &_fractional_scale_listener, &ctx);
   _preferred_wait(&ctx, 240, "a window on an output of scale 2");

   wl_test_zone_add(tester, 1024, 0, 800, 600);
   tk_sync(ctx.tk);
   ctx.preferred = 0;
   wl_test_move_surface(tester, surface, 1200, 100);
   _preferred_wait(&ctx, 120, "moved to an output of scale 1");

   ctx.preferred = 0;
   wl_test_output_scale_set(tester, 1, 3);
   _preferred_wait(&ctx, 360, "its output now of scale 3");

   wp_fractional_scale_manager_v1_get_fractional_scale(manager, surface);
   if (tk_protocol_error(ctx.tk, NULL) !=
       WP_FRACTIONAL_SCALE_MANAGER_V1_ERROR_FRACTIONAL_SCALE_EXISTS)
     {
        fprintf(stderr, PROG ": a second fractional scale was accepted\n");
        return 1;
     }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
