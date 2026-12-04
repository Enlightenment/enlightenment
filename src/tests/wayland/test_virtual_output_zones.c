/* With a second zone, resizing the headless output is refused: the canvas
 * would no longer be the size of one zone, and the resize would stretch
 * zone 0 over all of it. */
#include <stdio.h>
#include "e_wl_testkit.h"

#define PROG "test-virtual-output-zones"
#define OUTPUT_ID "VIRTUAL-1"

typedef struct
{
   int mode_w, mode_h;
   unsigned int result;
   int answered;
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
_virtual_output_result(void *data __attribute__((unused)),
                       struct wl_test *t __attribute__((unused)), uint32_t ok)
{
   ctx.result = ok;
   ctx.answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .virtual_output_result = _virtual_output_result
};

int
main(void)
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_output *output;
   int start_w, start_h;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 14);
   if (!tester) tk_fail(tk, "no wl_test version 14");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   output = tk_bind(tk, &wl_output_interface, 4);
   if (!output) tk_fail(tk, "no wl_output");
   wl_output_add_listener(output, &_output_listener, NULL);
   tk_sync(tk);
   start_w = ctx.mode_w;
   start_h = ctx.mode_h;

   wl_test_zone_add(tester, start_w, 0, 640, 480);
   tk_settle(tk);

   wl_test_virtual_output_set(tester, OUTPUT_ID, start_w + 100, start_h + 100, 1);
   tk_settle(tk);
   if (!ctx.answered) tk_fail(tk, "no answer to virtual_output_set");
   if (ctx.result) tk_fail(tk, "E resized the output with two zones");
   if ((ctx.mode_w != start_w) || (ctx.mode_h != start_h))
     tk_fail(tk, "refused, but the mode is now %dx%d, was %dx%d", ctx.mode_w,
             ctx.mode_h, start_w, start_h);

   wl_output_release(output);
   tk_sync(tk);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
