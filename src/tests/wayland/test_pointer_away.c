/* A pointer that is not over a window does not enter it.
 *
 * A window shown at 0,0 with nothing injected gets no wl_pointer.enter: the
 * pointer is in the middle of the screen of the headless backend, and on the
 * wl_wl backend the canvas has one when the host says it does, which it does
 * not while the pointer of the host is somewhere else. A key injected does
 * not give it a pointer either: the test module brings a pointer into the
 * canvas for the requests that inject pointer events, not for those.
 *
 * "host" is for the wl_wl backend only, with the host of run-wl-nested.sh:
 * the pointer of the host moved over the window comes to it as an enter at
 * the position, and as motion by as much as the host pointer moved. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"

#define APP_ID "e.test.pointer_away"
#define W 1000
#define H 700

typedef struct
{
   Tk *tk;
   int in;
   int enters, leaves, motions;
   int x, y;
} Watch;

static void
_enter(void *data, struct wl_pointer *p __attribute__((unused)),
       uint32_t serial __attribute__((unused)),
       struct wl_surface *s __attribute__((unused)), wl_fixed_t x, wl_fixed_t y)
{
   Watch *w = data;

   w->in = 1;
   w->enters++;
   w->x = wl_fixed_to_int(x);
   w->y = wl_fixed_to_int(y);
}

static void
_leave(void *data, struct wl_pointer *p __attribute__((unused)),
       uint32_t serial __attribute__((unused)),
       struct wl_surface *s __attribute__((unused)))
{
   Watch *w = data;

   w->in = 0;
   w->leaves++;
}

static void
_motion(void *data, struct wl_pointer *p __attribute__((unused)),
        uint32_t t __attribute__((unused)), wl_fixed_t x, wl_fixed_t y)
{
   Watch *w = data;

   w->motions++;
   w->x = wl_fixed_to_int(x);
   w->y = wl_fixed_to_int(y);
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
_wait_enter(Watch *w, int enters, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   struct timespec step = { 0, 50000000 };

   while (w->enters < enters)
     {
        if (tk_now() > end) tk_fail(w->tk, "%s: no wl_pointer.enter", what);
        nanosleep(&step, NULL);
        tk_sync(w->tk);
     }
}

/* The pointer of the host to x,y of its screen. */
static void
_host_warp(Watch *w, int x, int y)
{
   char cmd[1024];

   snprintf(cmd, sizeof(cmd), "WAYLAND_DISPLAY='%s' '%s' %d %d",
            getenv("E_TEST_HOST_DISPLAY"), getenv("E_TEST_HOST_WARP"), x, y);
   if (system(cmd)) tk_fail(w->tk, "cannot move the pointer of the host");
}

int
main(int argc, char **argv)
{
   const int host = (argc > 1) && (!strcmp(argv[1], "host"));
   const char *prog = host ? "test-host-pointer" : "test-pointer-away";
   struct wl_seat *seat;
   struct wl_pointer *pointer;
   struct wl_test *tester;
   Tk_Toplevel *top;
   Watch w;
   int ox, oy;
   int i;

   if (host && ((!getenv("E_TEST_HOST_WARP")) || (!getenv("E_TEST_HOST_DISPLAY"))))
     {
        printf("%s: skipped, there is no host to move the pointer of\n", prog);
        return 77;
     }
   memset(&w, 0, sizeof(w));
   w.tk = tk_connect(prog);
   seat = tk_bind(w.tk, &wl_seat_interface, 5);
   if (!seat) tk_fail(w.tk, "no wl_seat");
   pointer = wl_seat_get_pointer(seat);
   wl_pointer_add_listener(pointer, &_pointer_listener, &w);

   top = tk_toplevel_new(w.tk, APP_ID, "pointer away", host ? W : 100,
                         host ? H : 80);
   tester = tk_bind(w.tk, &wl_test_interface, 18);
   if (!tester) tk_fail(w.tk, "no wl_test");
   wl_test_move_surface(tester, tk_toplevel_surface(top), 0, 0);
   tk_settle(w.tk);
   /* Shown again at 0,0: a window that appears under a pointer is entered. */
   tk_toplevel_remap(top);
   tk_settle(w.tk);
   wl_test_move_surface(tester, tk_toplevel_surface(top), 0, 0);
   tk_settle(w.tk);
   for (i = 0; i < 10; i++) tk_sync(w.tk);
   if (w.enters)
     tk_fail(w.tk, "a window mapped at 0,0 with no pointer over it got an "
             "enter at %d,%d", w.x, w.y);

   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_KEY, KEY_LEFTSHIFT, 1, 0, 1, 0, 0);
   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_KEY, KEY_LEFTSHIFT, 0, 0, 2, 0, 0);
   for (i = 0; i < 10; i++) tk_sync(w.tk);
   if (w.enters)
     tk_fail(w.tk, "a window at 0,0 got an enter at %d,%d from a key that was "
             "injected", w.x, w.y);

   if (host)
     {
        _host_warp(&w, 600, 500);
        _wait_enter(&w, 1, "the pointer of the host over the window");
        ox = 600 - w.x;
        oy = 500 - w.y;
        printf("%s: the window is at %d,%d of the host screen\n", prog, ox, oy);
        _host_warp(&w, 700, 540);
        for (i = 0; (i < 200) && (w.x != 700 - ox); i++)
          {
             tk_sync(w.tk);
             if (w.x != 700 - ox) tk_settle(w.tk);
          }
        if ((w.x != 700 - ox) || (w.y != 540 - oy))
          tk_fail(w.tk, "the host pointer moved by 100,40 and the window "
                  "says %d,%d, not %d,%d", w.x, w.y, 700 - ox, 540 - oy);
     }

   tk_toplevel_del(top);
   tk_disconnect(w.tk);
   printf("%s: ok\n", prog);
   return 0;
}
