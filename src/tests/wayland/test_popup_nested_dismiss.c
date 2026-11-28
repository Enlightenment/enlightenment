/* A click outside a menu with a grabbing submenu dismisses both, the
 * submenu first, as xdg-shell requires of popup_done. */
#include <stdio.h>
#include <string.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"

#define PROG "test-popup-nested-dismiss"
#define APP_ID "e.test.popup_nested_dismiss"

typedef struct
{
   Tk *tk;
   struct wl_surface *surface;
   struct xdg_surface *xdg_surface;
   struct xdg_popup *popup;
   int configured, done;
} Popup;

static int dones;

static void
_popup_surface_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   Popup *p = data;

   xdg_surface_ack_configure(s, serial);
   if (!p->configured) tk_surface_paint(p->tk, p->surface, 60, 40);
   p->configured++;
}

static const struct xdg_surface_listener _popup_surface_listener =
{
   _popup_surface_configure
};

static void
_popup_configure(void *d, struct xdg_popup *x, int32_t px, int32_t py,
                 int32_t w, int32_t h)
{
   (void)d; (void)x; (void)px; (void)py; (void)w; (void)h;
}

/* Records the order: 1 for the first popup_done, 2 for the second. */
static void
_popup_done(void *data, struct xdg_popup *x)
{
   Popup *p = data;

   (void)x;
   p->done = ++dones;
}

static void
_popup_repositioned(void *d, struct xdg_popup *x, uint32_t token)
{
   (void)d; (void)x; (void)token;
}

static const struct xdg_popup_listener _popup_listener =
{
   _popup_configure, _popup_done, _popup_repositioned
};

static void
_popup_map(Tk *tk, Popup *p, struct xdg_surface *parent, struct wl_seat *seat)
{
   struct xdg_positioner *pos;

   pos = xdg_wm_base_create_positioner(tk_wm_base(tk));
   xdg_positioner_set_size(pos, 60, 40);
   xdg_positioner_set_anchor_rect(pos, 10, 10, 1, 1);
   xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
   xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
   p->tk = tk;
   p->surface = tk_surface_new(tk);
   p->xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(tk), p->surface);
   xdg_surface_add_listener(p->xdg_surface, &_popup_surface_listener, p);
   p->popup = xdg_surface_get_popup(p->xdg_surface, parent, pos);
   xdg_popup_add_listener(p->popup, &_popup_listener, p);
   xdg_popup_grab(p->popup, seat, 0);
   wl_surface_commit(p->surface);
   tk_settle(tk);
   xdg_positioner_destroy(pos);
   if (!p->configured) tk_fail(tk, "a popup was never configured");
}

int
main(void)
{
   struct wl_test *tester;
   struct wl_seat *seat;
   Tk_Toplevel *background, *top;
   Popup menu, submenu;
   Tk *tk;
   int x, y;

   memset(&menu, 0, sizeof(menu));
   memset(&submenu, 0, sizeof(submenu));
   tk = tk_connect(PROG);
   seat = tk_bind(tk, &wl_seat_interface, 1);
   tester = tk_bind(tk, &wl_test_interface, 1);
   if ((!seat) || (!tester)) tk_fail(tk, "missing global");

   background = tk_toplevel_new(tk, APP_ID ".background", PROG, 200, 150);
   wl_test_move_surface(tester, tk_toplevel_surface(background), 600, 400);
   top = tk_toplevel_new(tk, APP_ID, PROG, 300, 200);
   wl_test_move_surface(tester, tk_toplevel_surface(top), 50, 50);
   tk_settle(tk);

   /* The grab needs a press in the window. */
   tk_surface_geometry(tk, tk_toplevel_surface(top), &x, &y, NULL, NULL);
   tk_pointer_warp(tk, x + 150, y + 150);
   tk_pointer_button(tk, BTN_LEFT, 1);
   tk_pointer_button(tk, BTN_LEFT, 0);
   tk_sync(tk);

   _popup_map(tk, &menu, tk_toplevel_xdg_surface(top), seat);
   _popup_map(tk, &submenu, menu.xdg_surface, seat);
   if (menu.done || submenu.done)
     tk_fail(tk, "a popup was dismissed before anything happened");

   tk_surface_geometry(tk, tk_toplevel_surface(background), &x, &y, NULL, NULL);
   tk_pointer_warp(tk, x + 100, y + 75);
   tk_pointer_button(tk, BTN_LEFT, 1);
   tk_pointer_button(tk, BTN_LEFT, 0);
   tk_settle(tk);
   if ((!menu.done) || (!submenu.done))
     tk_fail(tk, "a click outside dismissed %s",
             menu.done ? "the menu only" : submenu.done ? "the submenu only" : "nothing");
   if (submenu.done != 1)
     tk_fail(tk, "the menu was dismissed before its submenu");

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
