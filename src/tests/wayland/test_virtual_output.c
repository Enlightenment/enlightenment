/* A module can resize the headless output while clients are mapped: the
 * mode and logical size clients read follow, maximized and fullscreen
 * windows are reconfigured, and the canvas E draws on is the new size. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "e_wl_testkit.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#define PROG "test-virtual-output"
#define OUTPUT_ID "VIRTUAL-1"
#define WHITE 0xffffffff

typedef struct
{
   Tk *tk;
   int mode_w, mode_h;
   int scale;
   int logical_w, logical_h;
   /* The mode, scale and logical size as they were when the last done came. */
   int done_mode_w, done_mode_h;
   int done_scale;
   int done_logical_w, done_logical_h;
   int dones;
   unsigned int result;
   int answered;
   unsigned int argb;
   int pixel_answered;
} Ctx;

static Ctx ctx;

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
   ctx.mode_w = w;
   ctx.mode_h = h;
}

static void
_done(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)))
{
   ctx.dones++;
   ctx.done_mode_w = ctx.mode_w;
   ctx.done_mode_h = ctx.mode_h;
   ctx.done_scale = ctx.scale;
   ctx.done_logical_w = ctx.logical_w;
   ctx.done_logical_h = ctx.logical_h;
}

static void
_scale(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
       int32_t factor)
{
   ctx.scale = factor;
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
   ctx.logical_w = w;
   ctx.logical_h = h;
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

static void
_virtual_output_result(void *data __attribute__((unused)),
                       struct wl_test *t __attribute__((unused)), uint32_t ok)
{
   ctx.result = ok;
   ctx.answered = 1;
}

static void
_pixel(void *data __attribute__((unused)), struct wl_test *t __attribute__((unused)),
       int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
       uint32_t argb)
{
   ctx.argb = argb;
   ctx.pixel_answered = 1;
}

/* Only the events this test asks for are answered on its own wl_test. */
static const struct wl_test_listener _tester_listener =
{
   .pixel = _pixel,
   .virtual_output_result = _virtual_output_result
};

static unsigned int
_virtual_output_set(struct wl_test *tester, const char *id, int w, int h,
                    int scale)
{
   ctx.answered = 0;
   wl_test_virtual_output_set(tester, id, w, h, scale);
   tk_sync(ctx.tk);
   if (!ctx.answered)
     tk_fail(ctx.tk, "no answer to virtual_output_set(%s, %d, %d, %d)", id, w,
             h, scale);
   return ctx.result;
}

/* Waits one compositor main loop iteration at a time, as tk_wait does. */
static void
_configured_wait(Tk_Toplevel *top, int w, int h, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int cw, ch;

   for (;;)
     {
        tk_toplevel_configured(top, &cw, &ch, NULL);
        if ((cw == w) && (ch == h)) return;
        if (tk_now() > end)
          tk_fail(ctx.tk, "%s: configured to %dx%d, wanted %dx%d", what, cw,
                  ch, w, h);
        tk_sync(ctx.tk);
     }
}

static void
_maximized_wait(Tk_Toplevel *top, int above_w, int max_w, int max_h,
                const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int cw, ch;

   for (;;)
     {
        tk_toplevel_configured(top, &cw, &ch, NULL);
        if ((cw > above_w) && (cw <= max_w) && (ch > 0) && (ch <= max_h))
          return;
        if (tk_now() > end)
          tk_fail(ctx.tk, "%s: configured to %dx%d, wanted wider than %d "
                  "and within %dx%d", what, cw, ch, above_w, max_w, max_h);
        tk_sync(ctx.tk);
     }
}

static unsigned int
_pixel_get(struct wl_test *tester, int x, int y)
{
   ctx.pixel_answered = 0;
   wl_test_get_pixel(tester, x, y);
   tk_sync(ctx.tk);
   if (!ctx.pixel_answered) tk_fail(ctx.tk, "no answer to get_pixel");
   return ctx.argb;
}

static void
_pixel_wait(struct wl_test *tester, int x, int y, unsigned int want,
            const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   unsigned int argb;

   for (;;)
     {
        argb = _pixel_get(tester, x, y);
        if (argb == want) return;
        if (tk_now() > end)
          tk_fail(ctx.tk, "%s: pixel %d,%d is %#x, wanted %#x", what, x, y,
                  argb, want);
     }
}

static void
_mode_check(int w, int h, int scale, const char *what)
{
   if ((ctx.done_mode_w != w) || (ctx.done_mode_h != h))
     tk_fail(ctx.tk, "%s: the mode at wl_output.done is %dx%d, wanted %dx%d",
             what, ctx.done_mode_w, ctx.done_mode_h, w, h);
   if (ctx.done_scale != scale)
     tk_fail(ctx.tk, "%s: the scale at wl_output.done is %d, wanted %d", what,
             ctx.done_scale, scale);
   if ((ctx.done_logical_w != w / scale) || (ctx.done_logical_h != h / scale))
     tk_fail(ctx.tk, "%s: the logical size at wl_output.done is %dx%d, "
             "wanted %dx%d", what, ctx.done_logical_w, ctx.done_logical_h,
             w / scale, h / scale);
}

static void
_resize(struct wl_test *tester, int w, int h, int scale, const char *what)
{
   int dones = ctx.dones;

   if (!_virtual_output_set(tester, OUTPUT_ID, w, h, scale))
     tk_fail(ctx.tk, "%s: E refused to resize %s to %dx%d at scale %d", what,
             OUTPUT_ID, w, h, scale);
   if (ctx.dones <= dones)
     tk_fail(ctx.tk, "%s: no wl_output.done after the resize", what);
   _mode_check(w, h, scale, what);
}

/* What every client must have been told once the output is w x h at this
 * scale: the fullscreen one exactly the logical size, the maximized one
 * within it and wider than above_w. */
static void
_clients_check(Tk_Toplevel *maximized, Tk_Toplevel *fullscreen, int w, int h,
               int scale, int above_w, const char *what)
{
   _configured_wait(fullscreen, w / scale, h / scale, what);
   _maximized_wait(maximized, above_w, w / scale, h / scale, what);
}

static void
_refused(struct wl_test *tester, const char *id, int w, int h, int scale,
         const char *what)
{
   int dones = ctx.dones;
   int mode_w = ctx.mode_w, mode_h = ctx.mode_h;

   if (_virtual_output_set(tester, id, w, h, scale))
     tk_fail(ctx.tk, "%s: E accepted virtual_output_set(%s, %d, %d, %d)",
             what, id, w, h, scale);
   tk_settle(ctx.tk);
   if ((ctx.dones != dones) || (ctx.mode_w != mode_w) || (ctx.mode_h != mode_h))
     tk_fail(ctx.tk, "%s: refused, but the output changed to %dx%d (%d "
             "dones, was %d)", what, ctx.mode_w, ctx.mode_h, ctx.dones, dones);
}

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *maximized, *fullscreen;
   struct wl_test *tester;
   struct wl_output *output;
   struct zxdg_output_manager_v1 *manager;
   struct zxdg_output_v1 *xdg;
   int start_w, start_h;

   tk = tk_connect(PROG);
   ctx.tk = tk;

   tester = tk_bind(tk, &wl_test_interface, 14);
   if (!tester) tk_fail(tk, "no wl_test version 14");
   wl_test_add_listener(tester, &_tester_listener, NULL);

   output = tk_bind(tk, &wl_output_interface, 4);
   if (!output) tk_fail(tk, "no wl_output");
   wl_output_add_listener(output, &_output_listener, NULL);
   manager = tk_bind(tk, &zxdg_output_manager_v1_interface, 3);
   if (!manager) tk_fail(tk, "no zxdg_output_manager_v1");
   xdg = zxdg_output_manager_v1_get_xdg_output(manager, output);
   zxdg_output_v1_add_listener(xdg, &_xdg_output_listener, NULL);
   tk_sync(tk);
   if (!ctx.dones) tk_fail(tk, "wl_output sent no done");
   start_w = ctx.mode_w;
   start_h = ctx.mode_h;
   if ((start_w <= 0) || (start_h <= 0))
     tk_fail(tk, "the output starts at %dx%d", start_w, start_h);

   maximized = tk_toplevel_new(tk, "e.test.virtual_output.max", "max", 200, 150);
   tk_toplevel_maximize(maximized, 1);
   fullscreen = tk_toplevel_new(tk, "e.test.virtual_output.fs", "fs", 200, 150);
   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(fullscreen), NULL);
   tk_settle(tk);
   _configured_wait(fullscreen, start_w, start_h, "fullscreen at the start");

   _refused(tester, "NO-SUCH-OUTPUT", 1280, 720, 1, "unknown id");
   _refused(tester, OUTPUT_ID, 0, 720, 1, "no width");
   _refused(tester, OUTPUT_ID, 1280, 0, 1, "no height");
   _refused(tester, OUTPUT_ID, -1280, 720, 1, "negative width");
   _refused(tester, OUTPUT_ID, 1280, -720, 1, "negative height");
   _refused(tester, OUTPUT_ID, 1280, 720, 0, "no scale");
   _refused(tester, OUTPUT_ID, 1280, 720, -1, "negative scale");
   _mode_check(start_w, start_h, 1, "after the refusals");

   /* Wider than the start and shorter at once. */
   _resize(tester, 1280, 720, 1, "to 1280x720");
   _clients_check(maximized, fullscreen, 1280, 720, 1, start_w, "1280x720");
   _pixel_wait(tester, 1279, 719, WHITE, "fullscreen at 1280x720");
   _pixel_wait(tester, 640, 360, WHITE, "fullscreen at 1280x720");

   /* Smaller than the start in both. */
   _resize(tester, 800, 600, 1, "to 800x600");
   _clients_check(maximized, fullscreen, 800, 600, 1, 0, "800x600");
   _pixel_wait(tester, 799, 599, WHITE, "fullscreen at 800x600");

   /* The scale alone: the same pixels are fewer surface-local units. */
   _resize(tester, 800, 600, 2, "800x600 to scale 2");
   _clients_check(maximized, fullscreen, 800, 600, 2, 0, "800x600 at scale 2");
   _pixel_wait(tester, 799, 599, WHITE, "fullscreen at 800x600, scale 2");
   _resize(tester, 800, 600, 1, "800x600 back to scale 1");
   _clients_check(maximized, fullscreen, 800, 600, 1, 400, "800x600 at scale 1");

   /* Both at once. */
   _resize(tester, 1280, 720, 2, "to 1280x720 at scale 2");
   _clients_check(maximized, fullscreen, 1280, 720, 2, 0, "1280x720 at scale 2");
   _pixel_wait(tester, 1279, 719, WHITE, "fullscreen at 1280x720, scale 2");

   tk_toplevel_del(fullscreen);
   tk_toplevel_del(maximized);
   zxdg_output_v1_destroy(xdg);
   zxdg_output_manager_v1_destroy(manager);
   wl_output_release(output);
   tk_sync(tk);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
