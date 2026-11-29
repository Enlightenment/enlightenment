/* Is a dmabuf with alpha blended over what is behind it? Taken as opaque, the
 * transparent pixels of a menu come out black.
 *
 * Each format is shown as a subsurface over a white window, side by side so
 * that none can be seen in place of another. The left half of a buffer is all
 * zeroes, transparent where the format has alpha and black where it does not;
 * the right half is opaque black, so that a buffer which was not drawn at all
 * cannot pass. */
#include <string.h>

#include "e_wl_dmabufkit.h"

#define PROG "test-dmabuf-alpha"
#define APP_ID "e.test.dmabuf-alpha"

#define WHITE 0xffffffff
#define BLACK 0xff000000

/* Alpha is the top byte of all four formats, and the colour is black. */
static uint32_t
_fill(int x, void *data __attribute__((unused)))
{
   return (x < (BUFFER_W / 2)) ? 0 : BLACK;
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
        buffer = _buffer_new(&ctx, dmabuf, gbm, formats[i].format,
                             _fill, NULL);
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
