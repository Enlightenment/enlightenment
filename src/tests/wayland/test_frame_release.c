/* A listener sees every frame, however many there are. A GL canvas draws in a
 * few buffers in turn and stops when none is free, so frames that E did not
 * give back would stop it after a handful: each colour painted here must
 * still reach the listener long after that, with no listener at all in
 * between, and again to a listener that comes after the first went. */
#define _GNU_SOURCE 1
#include "e_wl_framekit.h"

#define PROG "test-frame-release"
#define APP_ID "e.test.frame-release"
#define WIN_W 200
#define WIN_H 100
#define WIN_X 120
#define WIN_Y 80
#define PAINTS 60

static Fk fk;
static unsigned int seed;

static void
_paints_seen(struct wl_surface *surface, Fk_Buffer *buffer, unsigned int id,
             const char *what)
{
   unsigned int argb;
   int i;

   for (i = 0; i < PAINTS; i++)
     {
        argb = fk_colour_next(&seed);
        fk_paint(surface, buffer, argb);
        fk_argb_wait(&fk, id, argb, what);
     }
}

int
main(void)
{
   struct wl_surface *surface;
   Fk_Buffer buffer;
   Tk_Toplevel *top;
   int x, y, i;

   fk.tk = tk_connect(PROG);
   fk_init(&fk, fk.tk);
   top = tk_toplevel_new(fk.tk, APP_ID, "frame release", WIN_W, WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(fk.tester, surface, WIN_X, WIN_Y);
   tk_settle(fk.tk);
   tk_surface_geometry(fk.tk, surface, &x, &y, NULL, NULL);
   fk_buffer_new(&fk, &buffer, WIN_W, WIN_H, WL_SHM_FORMAT_XRGB8888);

   fk_listen(&fk, 1, x + (WIN_W / 2), y + (WIN_H / 2));
   _paints_seen(surface, &buffer, 1, "the first listener");

   wl_test_frame_unlisten(fk.tester, 1);
   tk_sync(fk.tk);
   /* Nobody listens: the canvas must go on drawing all the same. */
   for (i = 0; i < PAINTS; i++)
     {
        fk_paint(surface, &buffer, fk_colour_next(&seed));
        tk_sync(fk.tk);
     }

   fk_listen(&fk, 2, x + (WIN_W / 2), y + (WIN_H / 2));
   _paints_seen(surface, &buffer, 2, "a listener after the first");

   tk_toplevel_del(top);
   tk_disconnect(fk.tk);
   printf(PROG ": ok\n");
   return 0;
}
