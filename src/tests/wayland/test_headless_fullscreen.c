/* A fullscreen client that covers the output does not stop E rendering: a
 * frame listener, such as a remote desktop server, keeps getting frames
 * that show the client's latest colour, in fullscreen and after it. On X11
 * E hides its canvas then (nocomp), which a headless session cannot do.
 *
 * Two things keep nocomp from starting on Wayland, and the client here
 * clears neither on its own account but the second:
 * - e_comp_util_client_is_fullscreen(), called by _e_comp_fullscreen_check(),
 *   wants !ec->argb, and e_comp_wl.c marks every client argb;
 * - _e_comp_fullscreen_check() wants nothing visible above the client, and
 *   E's own cursor is: the buffer backend draws it on the canvas, at a layer
 *   above the clients. A client that hides its cursor, as a video player
 *   does, takes it away.
 * So the client hides its cursor, and the test pins the outcome, not the
 * mechanism. */
#define _GNU_SOURCE 1
#include "e_wl_framekit.h"

#define PROG "test-headless-fullscreen"
#define APP_ID "e.test.headless-fullscreen"
#define WIN_W 400
#define WIN_H 300
#define WIN_X 200
#define WIN_Y 150
/* E starts nocomp one second after a client is found to cover the output,
 * on a timer: only painting for longer shows it did not. */
#define NOCOMP_SECONDS 2.5
#define PAINT_PERIOD_MSEC 20

static Fk fk;
static int entered;

/* A video player hides the cursor over its window. */
static void
_pointer_enter(void *data __attribute__((unused)),
               struct wl_pointer *pointer, uint32_t serial,
               struct wl_surface *surface __attribute__((unused)),
               wl_fixed_t sx __attribute__((unused)),
               wl_fixed_t sy __attribute__((unused)))
{
   wl_pointer_set_cursor(pointer, serial, NULL, 0, 0);
   entered++;
}

static void
_pointer_leave(void *data __attribute__((unused)),
               struct wl_pointer *pointer __attribute__((unused)),
               uint32_t serial __attribute__((unused)),
               struct wl_surface *surface __attribute__((unused)))
{
}

static void
_pointer_motion(void *data __attribute__((unused)),
                struct wl_pointer *pointer __attribute__((unused)),
                uint32_t time __attribute__((unused)),
                wl_fixed_t sx __attribute__((unused)),
                wl_fixed_t sy __attribute__((unused)))
{
}

static void
_pointer_button(void *data __attribute__((unused)),
                struct wl_pointer *pointer __attribute__((unused)),
                uint32_t serial __attribute__((unused)),
                uint32_t time __attribute__((unused)),
                uint32_t button __attribute__((unused)),
                uint32_t state __attribute__((unused)))
{
}

static void
_pointer_axis(void *data __attribute__((unused)),
              struct wl_pointer *pointer __attribute__((unused)),
              uint32_t time __attribute__((unused)),
              uint32_t axis __attribute__((unused)),
              wl_fixed_t value __attribute__((unused)))
{
}

static const struct wl_pointer_listener _pointer_listener =
{
   .enter = _pointer_enter,
   .leave = _pointer_leave,
   .motion = _pointer_motion,
   .button = _pointer_button,
   .axis = _pointer_axis
};

/* A pointer that hides the cursor on each enter. */
static void
_cursor_watch(void)
{
   struct wl_seat *seat = tk_bind(fk.tk, &wl_seat_interface, 1);

   if (!seat) tk_fail(fk.tk, "no wl_seat");
   wl_pointer_add_listener(wl_seat_get_pointer(seat), &_pointer_listener,
                           NULL);
}

/* Put the pointer over the window and wait for its enter, which is where
 * the cursor gets hidden. */
static void
_cursor_hide(int x, int y)
{
   double end = tk_now() + tk_wait_seconds();

   tk_pointer_warp(fk.tk, x, y);
   while (!entered)
     {
        tk_sync(fk.tk);
        if (tk_now() > end)
          tk_fail(fk.tk, "the pointer never entered the window at %d,%d",
                  x, y);
     }
}

/* Paint new colours for NOCOMP_SECONDS, each of which has to reach the
 * listener through a frame. */
static void
_follow(struct wl_surface *surface, Fk_Buffer *buf, unsigned int id,
        unsigned int *seed, const char *what)
{
   double end = tk_now() + NOCOMP_SECONDS;
   unsigned int colour;

   while (tk_now() < end)
     {
        colour = fk_colour_next(seed);
        fk_paint(surface, buf, colour);
        fk_argb_wait(&fk, id, colour, what);
        fk_pause(PAINT_PERIOD_MSEC);
     }
}

static void
_size_wait(Tk_Toplevel *top, int w, int h, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int cw = 0, ch = 0;

   for (;;)
     {
        tk_sync(fk.tk);
        tk_toplevel_configured(top, &cw, &ch, NULL);
        if ((cw == w) && (ch == h)) return;
        if (tk_now() > end)
          tk_fail(fk.tk, "%s: configured %dx%d, wanted %dx%d", what, cw, ch,
                  w, h);
     }
}

int
main(void)
{
   Fk_Buffer window, screen;
   Tk_Toplevel *top;
   struct wl_surface *surface;
   unsigned int seed = 0, colour;
   int x, y;

   fk.tk = tk_connect(PROG);
   fk_init(&fk, fk.tk);
   _cursor_watch();
   top = tk_toplevel_new(fk.tk, APP_ID, "fullscreen", WIN_W, WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(fk.tester, surface, WIN_X, WIN_Y);
   tk_settle(fk.tk);
   tk_surface_geometry(fk.tk, surface, &x, &y, NULL, NULL);

   _cursor_hide(x + (WIN_W / 2), y + (WIN_H / 2));

   /* Opaque, as a video player's window is: a client that draws alpha is
    * never taken for a fullscreen one. */
   fk_buffer_new(&fk, &window, WIN_W, WIN_H, WL_SHM_FORMAT_XRGB8888);
   fk_listen(&fk, 1, x + (WIN_W / 2), y + (WIN_H / 2));
   colour = fk_colour_next(&seed);
   fk_paint(surface, &window, colour);
   fk_argb_wait(&fk, 1, colour, "the window before fullscreen");
   if ((fk.pixels_w < WIN_X + WIN_W) || (fk.pixels_h < WIN_Y + WIN_H))
     tk_fail(fk.tk, "the output is %dx%d", fk.pixels_w, fk.pixels_h);

   fk_buffer_new(&fk, &screen, fk.pixels_w, fk.pixels_h,
                 WL_SHM_FORMAT_XRGB8888);
   fk_listen(&fk, 2, fk.pixels_w / 2, fk.pixels_h / 2);
   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(top), NULL);
   _size_wait(top, screen.w, screen.h, "going fullscreen");
   _follow(surface, &screen, 2, &seed, "fullscreen");

   xdg_toplevel_unset_fullscreen(tk_toplevel_xdg(top));
   _size_wait(top, WIN_W, WIN_H, "leaving fullscreen");
   _follow(surface, &window, 1, &seed, "after fullscreen");

   tk_toplevel_del(top);
   tk_disconnect(fk.tk);
   printf(PROG ": ok\n");
   return 0;
}
