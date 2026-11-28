/* A toplevel unmapped by a null buffer may attach a null buffer again: it
 * maps nothing, so it is not a buffer attached before the configure. */
#include <stdio.h>

#include "e_wl_testkit.h"

#define PROG "test-remap"
#define APP_ID "e.test.remap"

int
main(void)
{
   Tk_Toplevel *top;
   struct wl_surface *surface;
   Tk *tk;

   tk = tk_connect(PROG);
   top = tk_toplevel_new(tk, APP_ID, PROG, 200, 100);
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

   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
