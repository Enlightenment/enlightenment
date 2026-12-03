/* During an interactive resize the window follows the client's buffer, not
 * the pointer: E asks for a size with a configure and the window changes
 * only once the client has committed a buffer, of whatever size it chose.
 * A terminal rounds the size down to its character cells, which xdg-shell
 * allows: the configure of a resize is a maximum. The edge opposite to the
 * one dragged stays where it is. */
#include <stdio.h>

#include "e_wl_testkit.h"

#define PROG "test-resize-buffer-leads"
#define APP_ID "e.test.resize-buffer-leads"
#define CSD_ID "e.test.resize-buffer-leads.csd"
#define SHADOW 16
#define W 320
#define H 240
#define FOCUS WL_TEST_CLIENT_STATE_FOCUSED

static struct xdg_surface *xs;
static struct wl_surface *surface;
static uint32_t last_serial;
static int last_w, last_h;

static void
_xdg_configure(void *data __attribute__((unused)),
               struct xdg_surface *xdg_surface __attribute__((unused)), uint32_t serial)
{
   last_serial = serial;
}

static const struct xdg_surface_listener _xdg_listener = { _xdg_configure };

static void
_toplevel_configure(void *data __attribute__((unused)), struct xdg_toplevel *top __attribute__((unused)),
                    int32_t w, int32_t h, struct wl_array *states __attribute__((unused)))
{
   last_w = w;
   last_h = h;
}

static void
_toplevel_close(void *data __attribute__((unused)), struct xdg_toplevel *top __attribute__((unused)))
{
}

static void
_toplevel_bounds(void *data __attribute__((unused)), struct xdg_toplevel *top __attribute__((unused)),
                 int32_t w __attribute__((unused)), int32_t h __attribute__((unused)))
{
}

static void
_toplevel_caps(void *data __attribute__((unused)), struct xdg_toplevel *top __attribute__((unused)),
               struct wl_array *caps __attribute__((unused)))
{
}

static const struct xdg_toplevel_listener _toplevel_listener =
{
   _toplevel_configure, _toplevel_close, _toplevel_bounds, _toplevel_caps
};

static void
_paint(Tk *tk, int w, int h)
{
   xdg_surface_ack_configure(xs, last_serial);
   tk_surface_paint(tk, surface, w, h);
   tk_sync(tk);
}

static void
_expect_configured(Tk *tk, int w, int h, const char *what)
{
   tk_sync(tk);
   if ((last_w != w) || (last_h != h))
     tk_fail(tk, "%s: configured %dx%d, not %dx%d", what, last_w, last_h, w, h);
}

static void
_expect_geometry_of(Tk *tk, const char *app_id, int x, int y, int w, int h, const char *what)
{
   Tk_Client *c;

   c = tk_expect(tk, app_id);
   if ((c->x != x) || (c->y != y) || (c->w != w) || (c->h != h))
     tk_fail(tk, "%s: the window is %dx%d+%d+%d, not %dx%d+%d+%d", what,
             c->w, c->h, c->x, c->y, w, h, x, y);
}

static void
_expect_geometry(Tk *tk, int x, int y, int w, int h, const char *what)
{
   _expect_geometry_of(tk, APP_ID, x, y, w, h, what);
}

/* A window that draws its own shadow answers every configure itself, with
 * a surface larger than its window: the sizes compared are the window's. */
static void
_shadowed(Tk *tk)
{
   Tk_Toplevel *top;
   Tk_Client *c;
   unsigned int id;
   int x, y, cw, ch;

   top = tk_toplevel_new_shadowed(tk, CSD_ID, PROG, W, H, SHADOW);
   c = tk_expect(tk, CSD_ID);
   id = c->id;
   tk_action(tk, id, "window_move_by", "200 150");
   c = tk_expect(tk, CSD_ID);
   x = c->x;
   y = c->y;

   tk_pointer_warp(tk, x + 4, y + 4);
   tk_action(tk, id, "window_resize", NULL);
   tk_pointer_move(tk, -30, -20);
   tk_sync(tk);
   tk_toplevel_configured(top, &cw, &ch, NULL);
   if ((cw != W + 30) || (ch != H + 20))
     tk_fail(tk, "shadowed, top-left drag: configured %dx%d, not %dx%d",
             cw, ch, W + 30, H + 20);
   _expect_geometry_of(tk, CSD_ID, x - 30, y - 20, W + 30, H + 20,
                       "shadowed, top-left drag");
   tk_action_end(tk, id, "window_resize", NULL);
   _expect_geometry_of(tk, CSD_ID, x - 30, y - 20, W + 30, H + 20,
                       "shadowed, top-left drag, ended");
   tk_toplevel_del(top);
}

int
main(void)
{
   struct xdg_toplevel *top;
   Tk_Client *c;
   unsigned int id;
   int x, y;
   Tk *tk;

   tk = tk_connect(PROG);
   surface = tk_surface_new(tk);
   xs = xdg_wm_base_get_xdg_surface(tk_wm_base(tk), surface);
   xdg_surface_add_listener(xs, &_xdg_listener, NULL);
   top = xdg_surface_get_toplevel(xs);
   xdg_toplevel_add_listener(top, &_toplevel_listener, NULL);
   xdg_toplevel_set_app_id(top, APP_ID);
   wl_surface_commit(surface);
   tk_sync(tk);
   _paint(tk, W, H);
   tk_wait_states(tk, APP_ID, FOCUS, FOCUS, "a new window has the focus");
   id = tk_expect(tk, APP_ID)->id;
   _paint(tk, W, H);

   /* Away from the top-left of the screen, so the window has room to grow
    * that way. */
   tk_action(tk, id, "window_move_by", "200 150");
   c = tk_expect(tk, APP_ID);
   x = c->x;
   y = c->y;

   tk_pointer_warp(tk, x + W - 4, y + H - 4);
   tk_action(tk, id, "window_resize", NULL);
   tk_pointer_move(tk, 70, 50);
   _expect_configured(tk, W + 70, H + 50, "bottom-right drag");
   _expect_geometry(tk, x, y, W, H, "bottom-right drag, before the client drew");

   _paint(tk, W + 70, H + 50);
   _expect_geometry(tk, x, y, W + 70, H + 50, "bottom-right drag, drawn");

   /* Back to a size the window already had while the larger one is still
    * asked for: the client must hear about it. */
   tk_pointer_move(tk, 10, 10);
   _expect_configured(tk, W + 80, H + 60, "bottom-right drag, further");
   tk_pointer_move(tk, -10, -10);
   _expect_configured(tk, W + 70, H + 50, "bottom-right drag, back");

   tk_pointer_move(tk, 10, 10);
   _expect_configured(tk, W + 80, H + 60, "bottom-right drag, further again");
   _paint(tk, W + 76, H + 52);
   _expect_geometry(tk, x, y, W + 76, H + 52, "bottom-right drag, rounded down");
   tk_action_end(tk, id, "window_resize", NULL);
   _paint(tk, W + 76, H + 52);
   _expect_geometry(tk, x, y, W + 76, H + 52, "bottom-right drag, ended");

   tk_pointer_warp(tk, x + 4, y + 4);
   tk_action(tk, id, "window_resize", NULL);
   tk_pointer_move(tk, -30, -20);
   _expect_configured(tk, W + 106, H + 72, "top-left drag");
   _expect_geometry(tk, x, y, W + 76, H + 52, "top-left drag, before the client drew");

   _paint(tk, W + 100, H + 68);
   _expect_geometry(tk, x - 24, y - 16, W + 100, H + 68, "top-left drag, rounded down");
   tk_action_end(tk, id, "window_resize", NULL);
   _paint(tk, W + 100, H + 68);
   _expect_geometry(tk, x - 24, y - 16, W + 100, H + 68, "top-left drag, ended");

   _shadowed(tk);

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
