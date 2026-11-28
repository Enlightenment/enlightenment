/* A monitor turned off takes its wl_output global away: clients see it
 * removed, what they bound of it keeps working and names no output, and
 * turning the monitor back on advertises it once. */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "e_wl_testkit.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#define MAX_GLOBALS 8
#define APP_ID "e.test.output-remove"

typedef struct
{
   struct wl_registry *registry;
   uint32_t names[MAX_GLOBALS];
   int count;
} Outputs;

static void
_global(void *data, struct wl_registry *registry __attribute__((unused)),
        uint32_t name, const char *iface, uint32_t version __attribute__((unused)))
{
   Outputs *outputs = data;

   if (strcmp(iface, wl_output_interface.name)) return;
   if (outputs->count < MAX_GLOBALS) outputs->names[outputs->count++] = name;
}

static void
_global_remove(void *data, struct wl_registry *registry __attribute__((unused)),
               uint32_t name)
{
   Outputs *outputs = data;
   int i;

   for (i = 0; i < outputs->count; i++)
     {
        if (outputs->names[i] != name) continue;
        outputs->names[i] = outputs->names[--outputs->count];
        return;
     }
}

static const struct wl_registry_listener _registry_listener =
{
   _global, _global_remove
};

static void
_outputs_watch(Tk *tk, Outputs *outputs)
{
   outputs->registry = wl_display_get_registry(tk_display(tk));
   wl_registry_add_listener(outputs->registry, &_registry_listener, outputs);
   tk_sync(tk);
}

static int
_has(const Outputs *outputs, uint32_t name)
{
   int i;

   for (i = 0; i < outputs->count; i++)
     if (outputs->names[i] == name) return 1;
   return 0;
}

int
main(void)
{
   struct zxdg_output_manager_v1 *xdg_manager;
   struct zxdg_output_v1 *xdg_output;
   struct wl_output *output, *late;
   struct timespec destroyed = { 6, 0 };
   struct wl_test *tester;
   Tk_Toplevel *top;
   Tk_Client *client;
   Outputs outputs = { 0 }, fresh = { 0 };
   uint32_t name;
   Tk *tk, *tk2;

   tk = tk_connect("test-output-remove");
   tester = tk_bind(tk, &wl_test_interface, 11);
   xdg_manager = tk_bind(tk, &zxdg_output_manager_v1_interface, 3);
   if (!tester) tk_fail(tk, "no wl_test version 11");
   _outputs_watch(tk, &outputs);
   if (outputs.count != 1) tk_fail(tk, "%d outputs to start with", outputs.count);
   top = tk_toplevel_new(tk, APP_ID, "output remove", 200, 100);

   wl_test_zone_add(tester, 1024, 0, 800, 600);
   tk_sync(tk);
   if (outputs.count != 2) tk_fail(tk, "%d outputs after adding one", outputs.count);
   name = outputs.names[1];
   output = wl_registry_bind(outputs.registry, name, &wl_output_interface, 4);
   xdg_output = zxdg_output_manager_v1_get_xdg_output(xdg_manager, output);
   tk_sync(tk);

   /* Bound in the same flush, before this client can see the removal. */
   wl_test_output_remove(tester, 1);
   late = wl_registry_bind(outputs.registry, name, &wl_output_interface, 4);
   zxdg_output_manager_v1_get_xdg_output(xdg_manager, late);
   tk_sync(tk);
   if (_has(&outputs, name)) tk_fail(tk, "the removed output is still advertised");

   /* Once E has freed the output, what was bound of it still works. */
   nanosleep(&destroyed, NULL);
   zxdg_output_v1_destroy(xdg_output);
   wl_output_release(output);
   tk_sync(tk);

   /* Fullscreen on an output that is gone is fullscreen where it is. */
   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(top), late);
   client = tk_wait_states(tk, APP_ID, WL_TEST_CLIENT_STATE_FULLSCREEN,
                           WL_TEST_CLIENT_STATE_FULLSCREEN, "fullscreen");
   if (client->x >= 1024)
     tk_fail(tk, "fullscreen on a removed output went to its zone, at %d",
             client->x);
   wl_output_release(late);
   tk_sync(tk);

   wl_test_output_configure(tester, 1, 1024, 0, 800, 600);
   tk_sync(tk);
   if (outputs.count != 2)
     tk_fail(tk, "%d outputs once the removed one is back", outputs.count);
   if (_has(&outputs, name)) tk_fail(tk, "the output came back under its old global");

   tk2 = tk_connect("test-output-remove-2");
   _outputs_watch(tk2, &fresh);
   if (fresh.count != 2)
     tk_fail(tk2, "a new client sees %d outputs, wanted 2", fresh.count);
   tk_disconnect(tk2);

   tk_disconnect(tk);
   printf("test-output-remove: ok\n");
   return 0;
}
