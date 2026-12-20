/* The frame of E's own windows on Wayland. E draws it, as it does on X11,
 * so the user can take it away and give it back as on X11, through the
 * window menu or a key binding. */
#include <stdio.h>

#include "e_wl_testkit.h"

#define PROG "test-internal-border"
#define TOGGLED "e.test.internal_border.toggled"
#define SHOWN_AGAIN "e.test.internal_border.shown_again"

#define MASK (WL_TEST_CLIENT_STATE_VISIBLE | WL_TEST_CLIENT_STATE_DECORATED)
#define FRAMED MASK
#define BORDERLESS WL_TEST_CLIENT_STATE_VISIBLE

static struct wl_test *_tester;

static unsigned int
_internal_window_show(Tk *tk, const char *name)
{
   wl_test_internal_window_show(_tester, name);
   tk_sync(tk);
   return tk_wait_states(tk, name, MASK, FRAMED, "E's own window shown with its frame")->id;
}

static void
_borderless_toggle(Tk *tk, const char *name, unsigned int id, unsigned int want,
                   const char *what)
{
   tk_action(tk, id, "window_borderless_toggle", NULL);
   tk_wait_states(tk, name, MASK, want, what);
}

int
main(void)
{
   Tk *tk;
   unsigned int id;

   tk = tk_connect(PROG);
   _tester = tk_bind(tk, &wl_test_interface, 29);

   id = _internal_window_show(tk, TOGGLED);
   _borderless_toggle(tk, TOGGLED, id, BORDERLESS,
                      "E's own window made borderless by the user");
   _borderless_toggle(tk, TOGGLED, id, FRAMED,
                      "E's own window given its frame back by the user");

   /* E's own window takes no frame from its toolkit, and showing it again
    * must not leave it believed borderless: the toggle that follows would
    * then put back a frame that is still there. */
   id = _internal_window_show(tk, SHOWN_AGAIN);
   wl_test_internal_window_hide(_tester, SHOWN_AGAIN);
   tk_wait_states(tk, SHOWN_AGAIN, WL_TEST_CLIENT_STATE_VISIBLE, 0,
                  "E's own window hidden");
   _internal_window_show(tk, SHOWN_AGAIN);
   _borderless_toggle(tk, SHOWN_AGAIN, id, BORDERLESS,
                      "E's own window shown again, then made borderless");

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
