/* The headless backend's output is the size it was started with: the mode
 * a client reads from wl_output, the logical size of zxdg_output_v1 and the
 * room a maximized window gets all follow E_COMP_SIZE (800x600 here, set by
 * meson.build), not the backend's built-in default. */
#include <stdio.h>
#include <string.h>
#include "e_wl_testkit.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#define PROG "test-output-size"
#define APP_ID "e.test.output_size"

#define WANT_W 800
#define WANT_H 600

typedef struct
{
   int mode_w, mode_h;
   int logical_w, logical_h;
   int dones;
} Size;

static Size size;

static void
_geometry(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
          int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
          int32_t pw __attribute__((unused)), int32_t ph __attribute__((unused)),
          int32_t subpixel __attribute__((unused)), const char *make __attribute__((unused)),
          const char *model __attribute__((unused)), int32_t transform __attribute__((unused)))
{
}

static void
_mode(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
      uint32_t flags __attribute__((unused)), int32_t w, int32_t h,
      int32_t refresh __attribute__((unused)))
{
   size.mode_w = w;
   size.mode_h = h;
}

static void
_done(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)))
{
   size.dones++;
}

static void
_scale(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
       int32_t factor __attribute__((unused)))
{
}

static void
_name(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
      const char *name __attribute__((unused)))
{
}

static void
_description(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
             const char *description __attribute__((unused)))
{
}

static const struct wl_output_listener _output_listener =
{
   _geometry, _mode, _done, _scale, _name, _description
};

static void
_xdg_position(void *data __attribute__((unused)),
              struct zxdg_output_v1 *o __attribute__((unused)),
              int32_t x __attribute__((unused)), int32_t y __attribute__((unused)))
{
}

static void
_xdg_size(void *data __attribute__((unused)),
          struct zxdg_output_v1 *o __attribute__((unused)), int32_t w, int32_t h)
{
   size.logical_w = w;
   size.logical_h = h;
}

static void
_xdg_done(void *data __attribute__((unused)),
          struct zxdg_output_v1 *o __attribute__((unused)))
{
}

static void
_xdg_name(void *data __attribute__((unused)),
          struct zxdg_output_v1 *o __attribute__((unused)),
          const char *name __attribute__((unused)))
{
}

static void
_xdg_description(void *data __attribute__((unused)),
                 struct zxdg_output_v1 *o __attribute__((unused)),
                 const char *description __attribute__((unused)))
{
}

static const struct zxdg_output_v1_listener _xdg_output_listener =
{
   _xdg_position, _xdg_size, _xdg_done, _xdg_name, _xdg_description
};

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *top;
   struct wl_output *output;
   struct zxdg_output_manager_v1 *manager;
   struct zxdg_output_v1 *xdg;
   int w, h;

   tk = tk_connect(PROG);

   output = tk_bind(tk, &wl_output_interface, 4);
   if (!output) tk_fail(tk, "no wl_output");
   wl_output_add_listener(output, &_output_listener, NULL);
   tk_sync(tk);
   if (!size.dones) tk_fail(tk, "wl_output sent no done");
   if ((size.mode_w != WANT_W) || (size.mode_h != WANT_H))
     tk_fail(tk, "the output mode is %dx%d, not %dx%d", size.mode_w,
             size.mode_h, WANT_W, WANT_H);

   manager = tk_bind(tk, &zxdg_output_manager_v1_interface, 3);
   if (!manager) tk_fail(tk, "no zxdg_output_manager_v1");
   xdg = zxdg_output_manager_v1_get_xdg_output(manager, output);
   zxdg_output_v1_add_listener(xdg, &_xdg_output_listener, NULL);
   tk_sync(tk);
   /* Since version 3 an xdg_output is completed by wl_output.done. */
   if (size.dones != 2) tk_fail(tk, "%d wl_output done events with the xdg_output", size.dones);
   if ((size.logical_w != WANT_W) || (size.logical_h != WANT_H))
     tk_fail(tk, "the logical size is %dx%d, not %dx%d", size.logical_w,
             size.logical_h, WANT_W, WANT_H);

   top = tk_toplevel_new(tk, APP_ID, PROG, 200, 150);
   tk_toplevel_paint(top, 200, 150);
   tk_toplevel_maximize(top, 1);
   tk_settle(tk);
   tk_toplevel_configured(top, &w, &h, NULL);
   if ((w <= 200) || (w > WANT_W) || (h <= 150) || (h > WANT_H))
     tk_fail(tk, "maximized configure is %dx%d, expected above 200x150 and within %dx%d",
             w, h, WANT_W, WANT_H);

   tk_toplevel_del(top);
   zxdg_output_v1_destroy(xdg);
   zxdg_output_manager_v1_destroy(manager);
   wl_output_release(output);
   tk_sync(tk);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
