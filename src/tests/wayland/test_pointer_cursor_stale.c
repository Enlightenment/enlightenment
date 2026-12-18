/* A cursor set by a client the pointer has left is not shown.
 *
 * wl_pointer.set_cursor is only honoured with the serial of the latest
 * enter, and while the pointer is on one of the client's surfaces:
 * https://wayland.app/protocols/wayland#wl_pointer:request:set_cursor
 *
 * An EFL client sends it from its mouse in handler, which may run after the
 * pointer has already left again, with a cursor surface E has never seen.
 * Such a surface must not be shown: nothing would ever move it, and it
 * would stay on screen where its client is, at 0,0 for a surface that never
 * had a position. The same goes for the answer to an older enter that
 * arrives after a newer one, and for a cursor set while E holds a grab and
 * shows its own pointer. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e_wl_testkit.h"

#define APP_ID "e.test.pointer_cursor_stale"

typedef struct
{
   Tk *tk;
   int enters, leaves;
   uint32_t enter_serial;
} Watch;

static void
_enter(void *data, struct wl_pointer *p __attribute__((unused)),
       uint32_t serial, struct wl_surface *s __attribute__((unused)),
       wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)))
{
   Watch *w = data;

   w->enters++;
   w->enter_serial = serial;
}

static void
_leave(void *data, struct wl_pointer *p __attribute__((unused)),
       uint32_t serial __attribute__((unused)),
       struct wl_surface *s __attribute__((unused)))
{
   Watch *w = data;

   w->leaves++;
}

static void
_motion(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
        uint32_t t __attribute__((unused)), wl_fixed_t x __attribute__((unused)),
        wl_fixed_t y __attribute__((unused)))
{
}

static void
_button(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
        uint32_t s __attribute__((unused)), uint32_t t __attribute__((unused)),
        uint32_t b __attribute__((unused)), uint32_t st __attribute__((unused)))
{
}

static void
_axis(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
      uint32_t t __attribute__((unused)), uint32_t a __attribute__((unused)),
      wl_fixed_t v __attribute__((unused)))
{
}

static void
_frame(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)))
{
}

static void
_axis_source(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
             uint32_t s __attribute__((unused)))
{
}

static void
_axis_stop(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
           uint32_t t __attribute__((unused)), uint32_t a __attribute__((unused)))
{
}

static void
_axis_discrete(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
               uint32_t a __attribute__((unused)), int32_t v __attribute__((unused)))
{
}

static const struct wl_pointer_listener _pointer_listener =
{
   _enter, _leave, _motion, _button, _axis, _frame, _axis_source, _axis_stop,
   _axis_discrete
};

static void
_wait_count(Watch *w, int *count, int want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   struct timespec step = { 0, 20000000 };

   while (*count < want)
     {
        if (tk_now() > end) tk_fail(w->tk, "no %s", what);
        nanosleep(&step, NULL);
        tk_sync(w->tk);
     }
}

int
main(void)
{
   struct wl_seat *seat;
   struct wl_pointer *pointer;
   struct wl_surface *cursor, *late, *grabbed;
   Tk_Toplevel *top;
   Tk_Client *c;
   Watch w;
   uint32_t first_serial;
   int i;

   memset(&w, 0, sizeof(w));
   w.tk = tk_connect("test-pointer-cursor-stale");
   seat = tk_bind(w.tk, &wl_seat_interface, 5);
   if (!seat) tk_fail(w.tk, "no wl_seat");
   pointer = wl_seat_get_pointer(seat);
   wl_pointer_add_listener(pointer, &_pointer_listener, &w);

   top = tk_toplevel_new(w.tk, APP_ID, "cursor stale", 200, 160);
   c = tk_expect(w.tk, APP_ID);
   tk_pointer_warp(w.tk, c->x + 100, c->y + 80);
   _wait_count(&w, &w.enters, 1, "wl_pointer.enter over the window");
   first_serial = w.enter_serial;
   tk_pointer_warp(w.tk, c->x + c->w + 100, c->y + c->h + 100);
   _wait_count(&w, &w.leaves, 1, "wl_pointer.leave out of the window");

   /* As an EFL client does when it handles the enter late. */
   cursor = tk_surface_new(w.tk);
   wl_pointer_set_cursor(pointer, w.enter_serial, cursor, 0, 0);
   tk_surface_paint(w.tk, cursor, 24, 24);
   for (i = 0; i < 5; i++) tk_sync(w.tk);

   if (tk_surface_visible(w.tk, cursor))
     {
        int x, y, cw, ch;

        tk_surface_geometry(w.tk, cursor, &x, &y, &cw, &ch);
        tk_fail(w.tk, "a cursor set after the pointer left the client is "
                "shown at %d,%d %dx%d", x, y, cw, ch);
     }

   /* The pointer coming back gives the client a new enter, and its cursor
    * set with that serial is the one E draws. */
   tk_pointer_warp(w.tk, c->x + 50, c->y + 50);
   _wait_count(&w, &w.enters, 2, "a second wl_pointer.enter");
   wl_pointer_set_cursor(pointer, w.enter_serial, cursor, 0, 0);
   for (i = 0; i < 5; i++) tk_sync(w.tk);
   if (!tk_surface_visible(w.tk, cursor))
     tk_fail(w.tk, "the cursor of the client the pointer is in is not shown");

   /* The answer to the first enter, arriving after the second one. */
   late = tk_surface_new(w.tk);
   tk_surface_paint(w.tk, late, 24, 24);
   wl_pointer_set_cursor(pointer, first_serial, late, 0, 0);
   for (i = 0; i < 5; i++) tk_sync(w.tk);
   if (tk_surface_visible(w.tk, late))
     tk_fail(w.tk, "a cursor set with the serial of an older enter is shown");
   if (!tk_surface_visible(w.tk, cursor))
     tk_fail(w.tk, "a cursor set with the serial of an older enter replaced "
             "the one set with the latest");

   /* During a grab E shows its own pointer, whatever the client asks. */
   grabbed = tk_surface_new(w.tk);
   tk_surface_paint(w.tk, grabbed, 24, 24);
   tk_action(w.tk, c->id, "window_move", NULL);
   wl_pointer_set_cursor(pointer, w.enter_serial, grabbed, 0, 0);
   for (i = 0; i < 5; i++) tk_sync(w.tk);
   if (tk_surface_visible(w.tk, grabbed))
     tk_fail(w.tk, "a cursor set during a move is shown");
   tk_action_end(w.tk, c->id, "window_move", NULL);
   c = tk_expect(w.tk, APP_ID);

   tk_pointer_warp(w.tk, c->x + c->w + 100, c->y + c->h + 100);
   _wait_count(&w, &w.leaves, 2, "a second wl_pointer.leave");
   for (i = 0; i < 5; i++) tk_sync(w.tk);
   if (tk_surface_visible(w.tk, cursor))
     tk_fail(w.tk, "the cursor of a client the pointer left is still shown");

   wl_surface_destroy(grabbed);
   wl_surface_destroy(late);
   wl_surface_destroy(cursor);
   tk_toplevel_del(top);
   tk_disconnect(w.tk);
   printf("test-pointer-cursor-stale: ok\n");
   return 0;
}
