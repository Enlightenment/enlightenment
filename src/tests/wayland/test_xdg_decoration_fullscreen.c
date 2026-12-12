/* A toplevel that takes an xdg decoration and asks to be fullscreen before
 * its initial commit, as a remote desktop viewer or a video player does, is
 * drawn where E says it is. Its server-side frame and then its fullscreen
 * state both put it at the origin of the zone, and a frame change that leaves
 * a window where it already is must still draw it there. Each case starts
 * a toplevel of its own, with or without either request, and reads back the
 * pixel at the centre of its window. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>

#include "e_wl_testkit.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#define PROG "test-xdg-decoration-fullscreen"
#define APP_ID "e.test.xdg-decoration-fullscreen"
#define COLOR 0xff00ff00
#define WINDOWED_W 400
#define WINDOWED_H 300

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_shm *shm;
   struct zxdg_decoration_manager_v1 *decoration_manager;
   unsigned int argb;
   int answered;
} Ctx;

typedef struct
{
   struct wl_surface *surface;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct zxdg_toplevel_decoration_v1 *decoration;
   uint32_t serial;
   int configures;
   int w, h;
} Win;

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
_xdg_surface_configure(void *data, struct xdg_surface *xdg_surface __attribute__((unused)),
                       uint32_t serial)
{
   Win *win = data;

   win->serial = serial;
   win->configures++;
}

static const struct xdg_surface_listener _xdg_surface_listener =
{
   _xdg_surface_configure
};

static void
_toplevel_configure(void *data, struct xdg_toplevel *toplevel __attribute__((unused)),
                    int32_t w, int32_t h, struct wl_array *states __attribute__((unused)))
{
   Win *win = data;

   if (w) win->w = w;
   if (h) win->h = h;
}

static void
_toplevel_close(void *data __attribute__((unused)),
                struct xdg_toplevel *toplevel __attribute__((unused)))
{
}

static void
_toplevel_configure_bounds(void *data __attribute__((unused)),
                           struct xdg_toplevel *toplevel __attribute__((unused)),
                           int32_t w __attribute__((unused)),
                           int32_t h __attribute__((unused)))
{
}

static void
_toplevel_wm_capabilities(void *data __attribute__((unused)),
                          struct xdg_toplevel *toplevel __attribute__((unused)),
                          struct wl_array *capabilities __attribute__((unused)))
{
}

static const struct xdg_toplevel_listener _toplevel_listener =
{
   _toplevel_configure,
   _toplevel_close,
   _toplevel_configure_bounds,
   _toplevel_wm_capabilities
};

static struct wl_buffer *
_buffer(Ctx *ctx, int w, int h)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int fd, i;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, w * h * 4) < 0))
     tk_fail(ctx->tk, "cannot make a %dx%d buffer", w, h);
   pixels = mmap(NULL, w * h * 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (pixels == MAP_FAILED) tk_fail(ctx->tk, "cannot map a buffer");
   for (i = 0; i < w * h; i++) pixels[i] = COLOR;
   munmap(pixels, w * h * 4);
   pool = wl_shm_create_pool(ctx->shm, fd, w * h * 4);
   buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, WL_SHM_FORMAT_XRGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   return buffer;
}

/* Everything before the initial commit, then a buffer in answer to the
 * configure. */
static void
_map(Ctx *ctx, Win *win, int decorated, int fullscreen)
{
   memset(win, 0, sizeof(*win));
   win->w = WINDOWED_W;
   win->h = WINDOWED_H;
   win->surface = tk_surface_new(ctx->tk);
   win->xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx->tk), win->surface);
   xdg_surface_add_listener(win->xdg_surface, &_xdg_surface_listener, win);
   win->toplevel = xdg_surface_get_toplevel(win->xdg_surface);
   xdg_toplevel_add_listener(win->toplevel, &_toplevel_listener, win);
   if (decorated)
     win->decoration =
       zxdg_decoration_manager_v1_get_toplevel_decoration(ctx->decoration_manager,
                                                          win->toplevel);
   xdg_toplevel_set_app_id(win->toplevel, APP_ID);
   if (fullscreen) xdg_toplevel_set_fullscreen(win->toplevel, NULL);
   wl_surface_commit(win->surface);
   while (!win->configures)
     if (wl_display_dispatch(tk_display(ctx->tk)) < 0)
       tk_fail(ctx->tk, "disconnected waiting for the initial configure");
   tk_sync(ctx->tk);

   xdg_surface_ack_configure(win->xdg_surface, win->serial);
   wl_surface_attach(win->surface, _buffer(ctx, win->w, win->h), 0, 0);
   wl_surface_damage_buffer(win->surface, 0, 0, win->w, win->h);
   wl_surface_commit(win->surface);
   tk_settle(ctx->tk);
}

static void
_unmap(Ctx *ctx, Win *win)
{
   if (win->decoration) zxdg_toplevel_decoration_v1_destroy(win->decoration);
   xdg_toplevel_destroy(win->toplevel);
   xdg_surface_destroy(win->xdg_surface);
   wl_surface_destroy(win->surface);
   tk_settle(ctx->tk);
}

static int
_fullscreen_done(const Tk_Client *c, void *data __attribute__((unused)))
{
   return !!(c->states & WL_TEST_CLIENT_STATE_FULLSCREEN);
}

/* The theme animates a window being shown. */
static void
_drawn_wait(Ctx *ctx, const char *what)
{
   struct timespec step = { 0, 50000000 };
   Tk_Client *c;
   int i, x = 0, y = 0;

   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        c = tk_expect(ctx->tk, APP_ID);
        x = c->x + (c->w / 2);
        y = c->y + (c->h / 2);
        ctx->answered = 0;
        wl_test_get_pixel(ctx->tester, x, y);
        tk_sync(ctx->tk);
        if (!ctx->answered) tk_fail(ctx->tk, "no answer to get_pixel");
        if (ctx->argb == COLOR) return;
        nanosleep(&step, NULL);
     }
   tk_fail(ctx->tk, "%s: the window is not drawn: pixel %d,%d is %#x, wanted %#x",
           what, x, y, ctx->argb, COLOR);
}

static void
_case(Ctx *ctx, int decorated, int fullscreen, const char *what)
{
   Win win;

   _map(ctx, &win, decorated, fullscreen);
   if (fullscreen)
     tk_wait(ctx->tk, APP_ID, _fullscreen_done, NULL, "the window to be fullscreen");
   _drawn_wait(ctx, what);
   _unmap(ctx, &win);
}

int
main(void)
{
   Ctx ctx = { 0 };

   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 9);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 9");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);
   ctx.shm = tk_bind(ctx.tk, &wl_shm_interface, 1);
   ctx.decoration_manager = tk_bind(ctx.tk, &zxdg_decoration_manager_v1_interface, 1);
   if (!ctx.decoration_manager) tk_fail(ctx.tk, "no zxdg_decoration_manager_v1");

   _case(&ctx, 0, 0, "windowed");
   _case(&ctx, 1, 0, "decorated");
   _case(&ctx, 0, 1, "fullscreen");
   _case(&ctx, 1, 1, "decorated and fullscreen");

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
