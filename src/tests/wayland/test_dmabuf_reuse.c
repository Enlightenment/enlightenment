/* Is a new dmabuf drawn when the wl_buffer before it is gone? The new
 * wl_buffer resource is often allocated where the old one was, and an image
 * imported from the old one must not be taken for it.
 *
 * Each round asks for a buffer of another colour and drops the previous one
 * while the request is under way, which is what hands its memory over. First
 * one surface has its buffer replaced, then each round also replaces the
 * surface, as closing a menu and opening the next does. */
#include "e_wl_dmabufkit.h"

#define PROG "test-dmabuf-reuse"
#define APP_ID "e.test.dmabuf-reuse"
#define ROUNDS 20

static struct
{
   struct wl_buffer *buffer;
   struct wl_surface *surface;
   struct wl_subsurface *subsurface;
} _old;

static void
_old_drop(void)
{
   if (_old.subsurface) wl_subsurface_destroy(_old.subsurface);
   if (_old.surface) wl_surface_destroy(_old.surface);
   if (_old.buffer) wl_buffer_destroy(_old.buffer);
   _old.subsurface = NULL;
   _old.surface = NULL;
   _old.buffer = NULL;
}

static uint32_t
_fill(int x __attribute__((unused)), void *data)
{
   return *(const uint32_t *)data;
}

int
main(void)
{
   static uint32_t colors[] =
     { 0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00, 0xff00ffff };
   static const char *what[] = { "same surface", "new surface" };
   struct wl_compositor *compositor;
   struct wl_subcompositor *subcompositor;
   struct zwp_linux_dmabuf_v1 *dmabuf;
   struct wl_subsurface *subsurface = NULL;
   struct wl_surface *surface = NULL, *parent;
   struct wl_buffer *buffer;
   struct gbm_device *gbm;
   Tk_Toplevel *top;
   Ctx ctx = { 0 };
   uint32_t *color;
   char label[64];
   int phase, i, x, y, w, h;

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
   ctx.before_create = _old_drop;

   /* The cursor is drawn on the same canvas. */
   tk_pointer_warp(ctx.tk, 0, 0);

   top = tk_toplevel_new(ctx.tk, APP_ID, "dmabuf reuse", 320, 150);
   parent = tk_toplevel_surface(top);

   for (phase = 0; phase < 2; phase++)
     for (i = 0; i < ROUNDS; i++)
       {
          color = &colors[i % (sizeof(colors) / sizeof(colors[0]))];
          buffer = _buffer_new(&ctx, dmabuf, gbm, GBM_FORMAT_XRGB8888,
                               _fill, color);
          if (!buffer)
            {
               printf(PROG ": skipped, E cannot import XRGB8888: does EFL "
                      "support dmabuf on this engine?\n");
               return 77;
            }
          if (!surface)
            {
               surface = wl_compositor_create_surface(compositor);
               subsurface = wl_subcompositor_get_subsurface(subcompositor,
                                                            surface, parent);
               wl_subsurface_set_position(subsurface, 20, 20);
               wl_subsurface_set_desync(subsurface);
            }
          wl_surface_attach(surface, buffer, 0, 0);
          wl_surface_damage(surface, 0, 0, BUFFER_W, BUFFER_H);
          wl_surface_commit(surface);
          wl_surface_commit(parent);
          tk_settle(ctx.tk);
          tk_surface_geometry(ctx.tk, surface, &x, &y, &w, &h);

          snprintf(label, sizeof(label), "%s, round %d", what[phase], i);
          _pixel_wait(&ctx, x + (BUFFER_W / 2), y + (BUFFER_H / 2), *color,
                      label);

          _old.buffer = buffer;
          if (phase == 1)
            {
               _old.surface = surface;
               _old.subsurface = subsurface;
               surface = NULL;
            }
       }

   tk_disconnect(ctx.tk);
   printf(PROG ": ok\n");
   return 0;
}
