/* A relative pointer reports the motion of the pointer while its client has
 * the pointer focus, and nothing else.
 *
 * The client binds a wl_pointer into the seat, has it enter a toplevel, and
 * moves the pointer:
 *  - within the window, moving by a delta reports that delta;
 *  - moving off the window reports nothing (no leave or enter motion leaks
 *    a delta from a coordinate space the pointer was not focused in);
 *  - entering the window reports nothing until the pointer moves again;
 *  - moving inside the window after the round trip reports the delta only;
 *  - a button press or release at the same place reports no motion.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"
#include "relative-pointer-unstable-v1-client-protocol.h"

#define PROG "test-relative-pointer"
#define APP_ID "e.test.relative_pointer"
#define SX 100
#define SY 123

typedef struct
{
   int count;
   wl_fixed_t dx, dy, dxu, dyu;
   wl_fixed_t last_dx, last_dy;
} Rel_Watch;

static void
_relative_motion(void *data, struct zwp_relative_pointer_v1 *rp,
                 uint32_t utime_hi, uint32_t utime_lo,
                 wl_fixed_t dx, wl_fixed_t dy,
                 wl_fixed_t dx_unaccel, wl_fixed_t dy_unaccel)
{
   Rel_Watch *w = data;

   (void)rp; (void)utime_hi; (void)utime_lo;
   w->count++;
   w->dx = dx;
   w->dy = dy;
   w->dxu = dx_unaccel;
   w->dyu = dy_unaccel;
   w->last_dx = dx;
   w->last_dy = dy;
}

static const struct zwp_relative_pointer_v1_listener _relative_listener =
{
   _relative_motion,
};

static void
_expect_none(Rel_Watch *w, Tk *tk, const char *what)
{
   if (w->count)
     tk_fail(tk, "%s: got %d relative_motion events, last %g,%g",
             what, w->count, wl_fixed_to_double(w->last_dx),
             wl_fixed_to_double(w->last_dy));
}

static void
_expect_move(Rel_Watch *w, Tk *tk, int dx, int dy, const char *what)
{
   if (w->count != 1)
     tk_fail(tk, "%s: got %d relative_motion events, expected 1",
             what, w->count);
   if ((wl_fixed_to_int(w->dx) != dx) || (wl_fixed_to_int(w->dy) != dy))
     tk_fail(tk, "%s: relative motion %g,%g, expected %d,%d",
             what, wl_fixed_to_double(w->dx), wl_fixed_to_double(w->dy),
             dx, dy);
   if ((wl_fixed_to_int(w->dxu) != dx) || (wl_fixed_to_int(w->dyu) != dy))
     tk_fail(tk, "%s: unaccelerated motion %g,%g, expected %d,%d",
             what, wl_fixed_to_double(w->dxu),
             wl_fixed_to_double(w->dyu), dx, dy);
}

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *top;
   Tk_Client *c;
   struct wl_seat *seat;
   struct wl_pointer *pointer;
   struct zwp_relative_pointer_manager_v1 *manager;
   struct zwp_relative_pointer_v1 *relative;
   struct wl_test *tester;
   Rel_Watch w;
   int px, py;
   int wx, wy, ww, wh;

   memset(&w, 0, sizeof(w));
   tk = tk_connect(PROG);
   seat = tk_bind(tk, &wl_seat_interface, 5);
   if (!seat) tk_fail(tk, "no wl_seat");
   pointer = wl_seat_get_pointer(seat);
   manager = tk_bind(tk, &zwp_relative_pointer_manager_v1_interface, 1);
   if (!manager) tk_fail(tk, "no zwp_relative_pointer_manager_v1");
   relative = zwp_relative_pointer_manager_v1_get_relative_pointer(manager,
                                                                   pointer);
   zwp_relative_pointer_v1_add_listener(relative, &_relative_listener, &w);
   tester = tk_bind(tk, &wl_test_interface, 4);
   if (!tester) tk_fail(tk, "no wl_test");

   top = tk_toplevel_new(tk, APP_ID, "relative pointer", 400, 300);
   wl_test_move_surface(tester, tk_toplevel_surface(top), SX, SY);
   tk_settle(tk);
   tk_surface_geometry(tk, tk_toplevel_surface(top), &wx, &wy, &ww, &wh);
   if ((wx != SX) || (wy != SY) || (ww != 400) || (wh != 300))
     tk_fail(tk, "window is at %d,%d %dx%d, expected %d,%d 400x300",
             wx, wy, ww, wh, SX, SY);
   c = tk_expect(tk, APP_ID);
   px = c->x + 200;
   py = c->y + 150;

   /* Starting over the window: entering is not relative motion. */
   tk_pointer_warp(tk, px, py);
   _expect_none(&w, tk, "entering the window");

   /* Motion inside the window, as a delta. Clear the count first since the
    * pointer warp itself is absolute. */
   w.count = 0;
   tk_pointer_move(tk, 10, 20);
   _expect_move(&w, tk, 10, 20, "moving inside the window");

   /* Moving off the window is not motion of a focused client. */
   w.count = 0;
   tk_pointer_warp(tk, 5, 5);
   _expect_none(&w, tk, "moving out of the window");

   /* Moving elsewhere on the desktop is not motion of a focused client. */
   w.count = 0;
   tk_pointer_warp(tk, 50, 60);
   _expect_none(&w, tk, "moving over the desktop");

   /* Re-entering the window at another place is not relative motion, and
    * does not leak the window origin as a delta. */
   w.count = 0;
   tk_pointer_warp(tk, px + 20, py + 30);
   _expect_none(&w, tk, "re-entering the window");

   /* A button click does not add motion either. */
   w.count = 0;
   tk_pointer_button(tk, BTN_LEFT, 1);
   tk_pointer_button(tk, BTN_LEFT, 0);
   _expect_none(&w, tk, "clicking without moving");

   /* And motion after the round trip is still the real delta. */
   w.count = 0;
   tk_pointer_move(tk, -10, -20);
   _expect_move(&w, tk, -10, -20, "moving after re-entering");

   wl_test_destroy(tester);
   zwp_relative_pointer_v1_destroy(relative);
   zwp_relative_pointer_manager_v1_destroy(manager);
   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
