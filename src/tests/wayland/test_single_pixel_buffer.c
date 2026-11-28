/* wp_single_pixel_buffer_v1: a 1x1 buffer of one colour, stretched over a
 * window by a viewport, is drawn in that colour, and released once another
 * buffer replaces it. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "viewporter-client-protocol.h"
#include "single-pixel-buffer-v1-client-protocol.h"

#define PROG "test-single-pixel-buffer"
#define APP_ID "e.test.single-pixel-buffer"

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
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
_release(void *data, struct wl_buffer *buffer __attribute__((unused)))
{
   int *released = data;

   *released = 1;
}

static const struct wl_buffer_listener _buffer_listener =
{
   _release
};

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

int
main(void)
{
   static const struct
   {
      uint32_t r, g, b;
      unsigned int argb;
      const char *name;
   } colors[] =
   {
      { UINT32_MAX, 0, 0, 0xffff0000, "red" },
      { 0, UINT32_MAX, 0, 0xff00ff00, "green" },
      { 0, 0, UINT32_MAX, 0xff0000ff, "blue" },
   };
   struct wp_single_pixel_buffer_manager_v1 *manager;
   struct wp_viewporter *viewporter;
   struct wp_viewport *viewport;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct wl_surface *surface;
   struct wl_buffer *buffer, *previous = NULL;
   Ctx ctx = { 0 };
   int released[3] = { 0 };
   int i, x, y, w, h;

   ctx.tk = tk_connect(PROG);
   ctx.tester = tk_bind(ctx.tk, &wl_test_interface, 9);
   viewporter = tk_bind(ctx.tk, &wp_viewporter_interface, 1);
   manager = tk_bind(ctx.tk, &wp_single_pixel_buffer_manager_v1_interface, 1);
   if (!ctx.tester) tk_fail(ctx.tk, "no wl_test version 9");
   if (!manager) tk_fail(ctx.tk, "no wp_single_pixel_buffer_manager_v1");
   wl_test_add_listener(ctx.tester, &_tester_listener, &ctx);

   surface = tk_surface_new(ctx.tk);
   viewport = wp_viewporter_get_viewport(viewporter, surface);
   wp_viewport_set_destination(viewport, 200, 100);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ctx.tk), surface);
   xdg_surface_add_listener(xdg_surface, &_xdg_surface_listener, &ctx);
   toplevel = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_set_app_id(toplevel, APP_ID);
   wl_surface_commit(surface);
   while (!ctx.configured)
     wl_display_dispatch(tk_display(ctx.tk));

   /* The cursor is drawn on the same canvas. */
   tk_pointer_warp(ctx.tk, 1023, 767);

   /* One colour per channel, so that channels swapped show. */
   for (i = 0; i < 3; i++)
     {
        buffer = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer
          (manager, colors[i].r, colors[i].g, colors[i].b, UINT32_MAX);
        wl_buffer_add_listener(buffer, &_buffer_listener, &released[i]);
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage_buffer(surface, 0, 0, 1, 1);
        wl_surface_commit(surface);
        tk_settle(ctx.tk);
        tk_expect(ctx.tk, APP_ID);
        tk_surface_geometry(ctx.tk, surface, &x, &y, &w, &h);
        if ((w != 200) || (h != 100))
          tk_fail(ctx.tk, "%s: the window is %dx%d, wanted 200x100",
                  colors[i].name, w, h);
        _pixel_wait(&ctx, x + 1, y + 1, colors[i].argb, colors[i].name);
        _pixel_wait(&ctx, x + w - 2, y + h - 2, colors[i].argb, colors[i].name);
        if ((i > 0) && (!released[i - 1]))
          tk_fail(ctx.tk, "%s: the %s buffer it replaced was not released",
                  colors[i].name, colors[i - 1].name);
        if (previous) wl_buffer_destroy(previous);
        previous = buffer;
     }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
