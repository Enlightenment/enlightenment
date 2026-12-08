/* A frame a listener holds stays that frame. A GL canvas draws in a few
 * buffers in turn, so the dmabuf of a frame shows a later one a few frames
 * on: a listener that hands it to something that reads it later holds the
 * frame with e_comp_canvas_frame_hold(), and the canvas leaves that buffer
 * alone, and goes on drawing in the others, until the hold ends.
 *
 * A canvas that has no buffer to hold, the one the CPU draws, gives no hold
 * and keeps nothing: that is all there is to check on it. */
#define _GNU_SOURCE 1
#include <stdlib.h>
#include "e_wl_framekit.h"

#define PROG "test-frame-hold"
#define APP_ID "e.test.frame-hold"
#define WIN_W 200
#define WIN_H 100
#define WIN_X 120
#define WIN_Y 80
/* More frames than the canvas has buffers, several times over. */
#define PAINTS 16
#define HELD 1
#define LOOSE 2
#define KEPT_DMABUF 1
#define KEPT_HELD 3

static Fk fk;
static unsigned int seed;

static void
_paints_seen(struct wl_surface *surface, Fk_Buffer *buffer, int count)
{
   unsigned int argb;
   int i;

   for (i = 0; i < count; i++)
     {
        argb = fk_colour_next(&seed);
        fk_paint(surface, buffer, argb);
        fk_argb_wait(&fk, HELD, argb, "the listener that holds");
        fk_argb_wait(&fk, LOOSE, argb, "the listener that does not");
     }
}

int
main(void)
{
   const int gl = !!getenv("E_TEST_GL");
   struct wl_surface *surface;
   Fk_Buffer buffer;
   Tk_Toplevel *top;
   unsigned int held, loose;
   int x, y, px, py;

   fk.tk = tk_connect(PROG);
   fk_init(&fk, fk.tk);
   top = tk_toplevel_new(fk.tk, APP_ID, "frame hold", WIN_W, WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(fk.tester, surface, WIN_X, WIN_Y);
   tk_settle(fk.tk);
   tk_surface_geometry(fk.tk, surface, &x, &y, NULL, NULL);
   fk_buffer_new(&fk, &buffer, WIN_W, WIN_H, WL_SHM_FORMAT_XRGB8888);
   px = x + (WIN_W / 2);
   py = y + (WIN_H / 2);

   fk_listen(&fk, HELD, px, py);
   fk_listen(&fk, LOOSE, px, py);
   _paints_seen(surface, &buffer, 1);

   /* Both keep the same frame, the next one: one holds it, the other only
    * keeps the descriptor of its dmabuf. */
   wl_test_frame_keep(fk.tester, HELD, 1);
   wl_test_frame_keep(fk.tester, LOOSE, 0);
   _paints_seen(surface, &buffer, 1);

   fk_kept_get(&fk, HELD, px, py);
   if (!gl)
     {
        if (fk.kept_state)
          tk_fail(fk.tk, "a canvas with no dmabuf kept a frame: state %u", fk.kept_state);
        printf(PROG ": ok, nothing to hold on this canvas\n");
        tk_toplevel_del(top);
        tk_disconnect(fk.tk);
        return 0;
     }
   if (fk.kept_state != KEPT_HELD)
     tk_fail(fk.tk, "the frame was not held: state %u", fk.kept_state);
   held = fk.kept_argb;
   fk_kept_get(&fk, LOOSE, px, py);
   if (fk.kept_state != KEPT_DMABUF)
     tk_fail(fk.tk, "the dmabuf of the frame was not kept: state %u", fk.kept_state);
   loose = fk.kept_argb;
   if (held != loose)
     tk_fail(fk.tk, "the two listeners kept the same frame and read %#x and %#x",
             held, loose);

   /* The canvas goes on drawing, with one buffer less. */
   _paints_seen(surface, &buffer, PAINTS);

   fk_kept_get(&fk, HELD, px, py);
   if (fk.kept_argb != held)
     tk_fail(fk.tk, "the held frame was %#x and is %#x after %d frames",
             held, fk.kept_argb, PAINTS);

   /* Once the hold ends the buffer is the canvas's again, and what the
    * descriptor shows is whichever frame was drawn in it last. */
   wl_test_frame_drop(fk.tester, HELD);
   _paints_seen(surface, &buffer, PAINTS);
   fk_kept_get(&fk, LOOSE, px, py);
   if (fk.kept_argb == loose)
     tk_fail(fk.tk, "the buffer of a frame that was given back still shows "
             "%#x after %d frames: the canvas did not draw in it again",
             loose, PAINTS);
   wl_test_frame_drop(fk.tester, LOOSE);
   _paints_seen(surface, &buffer, 1);

   tk_toplevel_del(top);
   tk_disconnect(fk.tk);
   printf(PROG ": ok\n");
   return 0;
}
