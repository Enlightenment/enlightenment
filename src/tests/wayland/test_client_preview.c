/* A minimized window keeps updating only while its live preview is shown.
 * A frame mirror also updates when another preview keeps the client active. */
#include <stdint.h>
#include <stdlib.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "single-pixel-buffer-v1-client-protocol.h"
#include "viewporter-client-protocol.h"

#define APP_ID "e.test.client-preview"
#define SUSPENDED (1u << XDG_TOPLEVEL_STATE_SUSPENDED)
#define RED 0xffff0000u
#define GREEN 0xff00ff00u
#define X 20
#define Y 20
#define W 200
#define H 100

static uint32_t pixel;
static unsigned int states;
static int configured, frame_done;

static void
_pixel(void *data __attribute__((unused)), struct wl_test *tester __attribute__((unused)),
       int32_t x __attribute__((unused)), int32_t y __attribute__((unused)), uint32_t argb)
{
   pixel = argb;
}

static void
_frame_done(void *data __attribute__((unused)), struct wl_callback *callback,
            uint32_t time __attribute__((unused)))
{
   frame_done = 1;
   wl_callback_destroy(callback);
}

static void
_surface_configure(void *data __attribute__((unused)), struct xdg_surface *surface,
                   uint32_t serial)
{
   xdg_surface_ack_configure(surface, serial);
   configured = 1;
}

static void
_toplevel_configure(void *data __attribute__((unused)),
                    struct xdg_toplevel *top __attribute__((unused)),
                    int32_t w __attribute__((unused)), int32_t h __attribute__((unused)),
                    struct wl_array *array)
{
   uint32_t *state;

   states = 0;
   wl_array_for_each(state, array)
     if (*state < 32) states |= 1u << *state;
}

static void
_configure_bounds(void *data __attribute__((unused)),
                  struct xdg_toplevel *top __attribute__((unused)),
                  int32_t w __attribute__((unused)), int32_t h __attribute__((unused)))
{
}

static void
_wm_capabilities(void *data __attribute__((unused)),
                 struct xdg_toplevel *top __attribute__((unused)),
                 struct wl_array *capabilities __attribute__((unused)))
{
}

static void
_ping(void *data __attribute__((unused)), struct xdg_wm_base *shell, uint32_t serial)
{
   xdg_wm_base_pong(shell, serial);
}

static const struct xdg_wm_base_listener _shell_listener = { _ping };
static const struct xdg_surface_listener _surface_listener = { _surface_configure };
static const struct xdg_toplevel_listener _toplevel_listener = {
   .configure = _toplevel_configure,
   .configure_bounds = _configure_bounds,
   .wm_capabilities = _wm_capabilities,
};

static const struct wl_test_listener _tester_listener = { .pixel = _pixel };
static const struct wl_callback_listener _frame_listener = { _frame_done };

static void
_expect_pixel(Tk *tk, struct wl_test *tester, int x, uint32_t expected)
{
   time_t deadline = time(NULL) + TK_WAIT_SECONDS;

   do
     {
        wl_test_get_pixel(tester, x + W / 2, Y + H / 2);
        tk_sync(tk);
        if (pixel == expected) return;
     }
   while (time(NULL) < deadline);
   tk_fail(tk, "preview at x=%d drew %#x, expected %#x", x, pixel, expected);
}

static void
_paint(struct wl_surface *surface, struct wl_buffer *buffer)
{
   wl_surface_attach(surface, buffer, 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, 1, 1);
   wl_surface_commit(surface);
}

int
main(void)
{
   struct wp_single_pixel_buffer_manager_v1 *manager;
   struct wp_viewporter *viewporter;
   struct wp_viewport *viewport;
   struct wl_test *mirror, *live;
   struct wl_surface *surface;
   struct wl_buffer *red, *green;
   struct wl_callback *callback;
   struct xdg_wm_base *shell;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *top;
   Tk *tk;
   unsigned int id;
   int legacy = getenv("E_TEST_PREVIEW_XDG_V5") != NULL;

   tk = tk_connect("test-client-preview");
   mirror = tk_bind(tk, &wl_test_interface, 13);
   live = tk_bind(tk, &wl_test_interface, 13);
   manager = tk_bind(tk, &wp_single_pixel_buffer_manager_v1_interface, 1);
   viewporter = tk_bind(tk, &wp_viewporter_interface, 1);
   if ((!mirror) || (!live) || (!manager) || (!viewporter))
     tk_fail(tk, "missing preview or buffer protocols");
   wl_test_add_listener(mirror, &_tester_listener, NULL);
   wl_test_add_listener(live, &_tester_listener, NULL);
   shell = tk_wm_base(tk);
   if (legacy)
     {
        shell = tk_bind(tk, &xdg_wm_base_interface, 5);
        if (!shell) tk_fail(tk, "cannot bind xdg_wm_base version 5");
        xdg_wm_base_add_listener(shell, &_shell_listener, NULL);
     }
   surface = tk_surface_new(tk);
   xdg_surface = xdg_wm_base_get_xdg_surface(shell, surface);
   xdg_surface_add_listener(xdg_surface, &_surface_listener, NULL);
   top = xdg_surface_get_toplevel(xdg_surface);
   xdg_toplevel_add_listener(top, &_toplevel_listener, NULL);
   xdg_toplevel_set_app_id(top, APP_ID);
   wl_surface_commit(surface);
   while (!configured)
     if (wl_display_dispatch(tk_display(tk)) < 0)
       tk_fail(tk, "disconnected waiting for the initial configure");
   viewport = wp_viewporter_get_viewport(viewporter, surface);
   wp_viewport_set_destination(viewport, W, H);
   red = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer
     (manager, UINT32_MAX, 0, 0, UINT32_MAX);
   green = wp_single_pixel_buffer_manager_v1_create_u32_rgba_buffer
     (manager, 0, UINT32_MAX, 0, UINT32_MAX);
   _paint(surface, red);
   tk_settle(tk);
   id = tk_expect(tk, APP_ID)->id;
   tk_pointer_warp(tk, 800, 600);

   tk_action(tk, id, "window_iconic_toggle", NULL);
   tk_settle(tk);
   if (!!(states & SUSPENDED) == legacy)
     tk_fail(tk, "unexpected suspension state after minimizing");

   wl_test_client_preview(mirror, id, 0, X, Y);
   _expect_pixel(tk, mirror, X, RED);
   wl_test_client_preview(live, id, 1, X + W, Y);
   tk_settle(tk);
   if (states & SUSPENDED)
     tk_fail(tk, "live preview did not resume the minimized window");
   _expect_pixel(tk, live, X + W, RED);

   callback = wl_surface_frame(surface);
   wl_callback_add_listener(callback, &_frame_listener, NULL);
   _paint(surface, green);
   _expect_pixel(tk, live, X + W, GREEN);
   _expect_pixel(tk, mirror, X, GREEN);
   if (!frame_done)
     tk_fail(tk, "no frame callback while the live preview was drawn");

   wl_test_client_preview(mirror, id, 1, X, Y);
   wl_test_client_preview(live, 0, 0, 0, 0);
   tk_settle(tk);
   if (states & SUSPENDED)
     tk_fail(tk, "window suspended while a live preview remained");

   wl_test_client_preview(mirror, 0, 0, 0, 0);
   tk_settle(tk);
   if (!!(states & SUSPENDED) == legacy)
     tk_fail(tk, "unexpected suspension state after closing the live preview");
   tk_action(tk, id, "window_iconic_toggle", NULL);
   tk_settle(tk);
   if (states & SUSPENDED)
     tk_fail(tk, "restored window stayed suspended");

   tk_disconnect(tk);
   return 0;
}
