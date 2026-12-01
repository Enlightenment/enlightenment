/* Fullscreen and back through window_fullscreen_toggle, as a user does for
 * a video. The client must be told the size the frame really takes, and the
 * window must come back exactly where and as big as it was. */
#include <stdio.h>

#include "e_wl_testkit.h"

#define APP_ID "e.test.client_fullscreen"
#define W 320
#define H 240

int
main(void)
{
   Tk_Toplevel *top;
   Tk_Client *c;
   unsigned int id;
   int x0, y0, w0, h0, cw, ch;
   Tk *tk;

   tk = tk_connect("test-client-fullscreen");
   top = tk_toplevel_new(tk, APP_ID, "fullscreen", W, H);
   c = tk_expect(tk, APP_ID);
   id = c->id;
   x0 = c->x;
   y0 = c->y;
   w0 = c->w;
   h0 = c->h;
   if (c->states & WL_TEST_CLIENT_STATE_FULLSCREEN)
     tk_fail(tk, "a new window is already fullscreen");

   tk_action(tk, id, "window_fullscreen_toggle", NULL);
   c = tk_expect(tk, APP_ID);
   if (!(c->states & WL_TEST_CLIENT_STATE_FULLSCREEN))
     tk_fail(tk, "not fullscreen after the toggle (states=0x%x)", c->states);
   tk_toplevel_configured(top, &cw, &ch, NULL);
   if ((cw <= w0) || (ch <= h0))
     tk_fail(tk, "fullscreen, but configured to %dx%d, no bigger than %dx%d",
             cw, ch, w0, h0);
   if ((c->w != cw) || (c->h != ch))
     tk_fail(tk, "fullscreen: configured to %dx%d, the frame is %dx%d",
             cw, ch, c->w, c->h);
   if ((c->x != 0) || (c->y != 0))
     tk_fail(tk, "fullscreen at %d,%d, not at the screen's origin", c->x, c->y);

   tk_action(tk, id, "window_fullscreen_toggle", NULL);
   c = tk_expect(tk, APP_ID);
   if (c->states & WL_TEST_CLIENT_STATE_FULLSCREEN)
     tk_fail(tk, "still fullscreen after the second toggle");
   if ((c->x != x0) || (c->y != y0) || (c->w != w0) || (c->h != h0))
     tk_fail(tk, "back at %dx%d+%d+%d, was %dx%d+%d+%d", c->w, c->h, c->x,
             c->y, w0, h0, x0, y0);

   printf("test-client-fullscreen: ok\n");
   tk_disconnect(tk);
   return 0;
}
