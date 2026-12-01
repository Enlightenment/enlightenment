/* wp_content_type_v1: a client saying what kind of thing it is showing.
 *
 * E stores the hint and acts on none of it, so what a client can see go wrong
 * is the protocol around it:
 *
 *   * every value of the enum is accepted, and the object can be destroyed
 *     and made again - destroying it means "back to none", so the surface
 *     must be free to get another;
 *   * the object outliving its surface is harmless;
 *   * a second object on one surface is already_constructed;
 *   * a value outside the enum is refused.
 *
 * A protocol error ends the connection, so each error case has its own.
 */
#include <stdio.h>
#include <stdlib.h>

#include "e_wl_testkit.h"
#include "content-type-v1-client-protocol.h"

#define PROG "test-content-type"
#define APP_ID "content-type"

static struct wp_content_type_manager_v1 *
_manager_get(Tk *tk)
{
   if (tk_global_version(tk, "wp_content_type_manager_v1") < 1)
     tk_fail(tk, "no wp_content_type_manager_v1");
   return tk_bind(tk, &wp_content_type_manager_v1_interface, 1);
}

static void
_error_expect(Tk *tk, const struct wl_interface *iface, int code,
              const char *what)
{
   const struct wl_interface *got = NULL;
   int err;

   err = tk_protocol_error(tk, &got);
   if (err < 0) tk_fail(tk, "%s was accepted", what);
   if ((err != code) || (got != iface))
     tk_fail(tk, "%s: error %d on %s, wanted %d on %s", what, err,
             got ? got->name : "nothing", code, iface->name);
   printf(PROG ": %s is refused\n", what);
}

int
main(void)
{
   static const uint32_t types[] =
     {
        WP_CONTENT_TYPE_V1_TYPE_NONE,
        WP_CONTENT_TYPE_V1_TYPE_PHOTO,
        WP_CONTENT_TYPE_V1_TYPE_VIDEO,
        WP_CONTENT_TYPE_V1_TYPE_GAME,
     };
   struct wp_content_type_manager_v1 *mgr;
   struct wp_content_type_v1 *ct;
   struct wl_surface *surface;
   Tk_Toplevel *top;
   unsigned int i;
   Tk *tk;

   tk = tk_connect(PROG);
   mgr = _manager_get(tk);
   top = tk_toplevel_new(tk, APP_ID, "content type", 200, 150);
   tk_settle(tk);
   tk_expect(tk, APP_ID);
   surface = tk_toplevel_surface(top);
   for (i = 0; i < sizeof(types) / sizeof(types[0]); i++)
     {
        ct = wp_content_type_manager_v1_get_surface_content_type(mgr, surface);
        wp_content_type_v1_set_content_type(ct, types[i]);
        wl_surface_commit(surface);
        if (tk_protocol_error(tk, NULL) >= 0)
          tk_fail(tk, "content type %u was refused", types[i]);
        wp_content_type_v1_destroy(ct);
        wl_surface_commit(surface);
        if (tk_protocol_error(tk, NULL) >= 0)
          tk_fail(tk, "destroying the object for type %u failed", types[i]);
     }
   printf(PROG ": every type is accepted, and the object can be made again\n");

   ct = wp_content_type_manager_v1_get_surface_content_type(mgr, surface);
   wp_content_type_v1_set_content_type(ct, WP_CONTENT_TYPE_V1_TYPE_VIDEO);
   wl_surface_commit(surface);
   tk_toplevel_del(top);
   tk_sync(tk);
   wp_content_type_v1_set_content_type(ct, WP_CONTENT_TYPE_V1_TYPE_GAME);
   wp_content_type_v1_destroy(ct);
   if (tk_protocol_error(tk, NULL) >= 0)
     tk_fail(tk, "an object that outlived its surface was refused");
   tk_sync(tk);
   printf(PROG ": an object outliving its surface is inert\n");
   tk_disconnect(tk);

   tk = tk_connect(PROG);
   mgr = _manager_get(tk);
   top = tk_toplevel_new(tk, APP_ID, "content type", 200, 150);
   tk_settle(tk);
   surface = tk_toplevel_surface(top);
   wp_content_type_manager_v1_get_surface_content_type(mgr, surface);
   wp_content_type_manager_v1_get_surface_content_type(mgr, surface);
   _error_expect(tk, &wp_content_type_manager_v1_interface,
                 WP_CONTENT_TYPE_MANAGER_V1_ERROR_ALREADY_CONSTRUCTED,
                 "a second object on one surface");
   tk_disconnect(tk);

   tk = tk_connect(PROG);
   mgr = _manager_get(tk);
   top = tk_toplevel_new(tk, APP_ID, "content type", 200, 150);
   tk_settle(tk);
   ct = wp_content_type_manager_v1_get_surface_content_type
     (mgr, tk_toplevel_surface(top));
   wp_content_type_v1_set_content_type(ct, WP_CONTENT_TYPE_V1_TYPE_GAME + 1);
   _error_expect(tk, &wp_content_type_v1_interface,
                 WL_DISPLAY_ERROR_INVALID_METHOD, "a type outside the enum");
   tk_disconnect(tk);

   printf(PROG ": ok\n");
   return 0;
}
