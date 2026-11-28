/* A toplevel unmapped by a null buffer maps again the way xdg-shell
 * requires of a new one: an initial commit, answered by a configure, then a
 * buffer. The configure must come even when nothing about the window
 * changed, here for a window that does not have the focus, and attaching a
 * null buffer again while unmapped is no error. */
#include <stdio.h>
#include <time.h>

#include "e_wl_testkit.h"

#define PROG "test-remap"
#define APP_ID "e.test.remap"

static void
_configure_wait(Tk *tk, Tk_Toplevel *top, int configures, const char *what)
{
   struct timespec step = { 0, 50000000 };
   int i, count;

   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        tk_sync(tk);
        tk_toplevel_configured(top, NULL, NULL, &count);
        if (count > configures) return;
        nanosleep(&step, NULL);
     }
   tk_fail(tk, "%s: no configure", what);
}

int
main(void)
{
   Tk_Toplevel *top;
   struct wl_surface *surface;
   Tk_Client *client;
   Tk *tk;
   int configures;

   tk = tk_connect(PROG);
   top = tk_toplevel_new(tk, APP_ID, PROG, 200, 100);
   /* Made last, so it has the focus and the first does not. */
   tk_toplevel_new(tk, APP_ID ".focused", PROG, 200, 100);
   surface = tk_toplevel_surface(top);

   wl_surface_attach(surface, NULL, 0, 0);
   wl_surface_commit(surface);
   tk_settle(tk);
   wl_surface_attach(surface, NULL, 0, 0);
   wl_surface_commit(surface);
   if (tk_protocol_error(tk, NULL) >= 0)
     {
        fprintf(stderr, PROG ": a null buffer attached while unmapped is an error\n");
        return 1;
     }

   tk_toplevel_configured(top, NULL, NULL, &configures);
   wl_surface_commit(surface);
   _configure_wait(tk, top, configures, "the initial commit of a remap");
   tk_settle(tk);
   client = tk_expect(tk, APP_ID);
   if (!(client->states & WL_TEST_CLIENT_STATE_VISIBLE))
     tk_fail(tk, "the window is not shown again");

   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
