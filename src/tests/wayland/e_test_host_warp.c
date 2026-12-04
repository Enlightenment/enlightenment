/* Put the pointer of a compositor that has the wl_test module somewhere, and
 * wait until it is there.
 *
 *   e_test_host_warp <x> <y>
 *
 * run-wl-nested.sh runs it against the E that hosts the E under test: the
 * pointer of that E starts in the middle of its screen, which is over the
 * window of the E under test, and a pointer that is over it sends the E under
 * test the motion and the focus changes of a pointer of its own, next to the
 * ones the tests inject. The tests that move the pointer of the host over
 * that window run it as well.
 *
 * The motion is posted and dispatched by the compositor's main loop after
 * the request, and the compositor posts one of its own, to the middle of its
 * screen, when it starts, so this waits. get_pointer says where the pointer
 * is by what was posted while motions are still queued: the first answer
 * that says it is there is true before the motion is dispatched, and shows
 * nothing. What guarantees the dispatch is the round trip through the
 * compositor's main loop that comes after it, and that ecore runs its event
 * queue, which has the motion of the start-up in front of this one, after
 * the handlers of the file descriptors that read the request: the second
 * answer is asked after it. It exits 1 if the pointer is not there then. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

#include "wl-test-client-protocol.h"

static struct wl_test *tester;
static struct wl_display *display;
static int pointer_x, pointer_y, answered;

static void
_global(void *data __attribute__((unused)), struct wl_registry *registry,
        uint32_t name, const char *iface, uint32_t version)
{
   if ((!strcmp(iface, "wl_test")) && (version >= 21))
     tester = wl_registry_bind(registry, name, &wl_test_interface, 21);
}

static void
_global_remove(void *data __attribute__((unused)),
               struct wl_registry *registry __attribute__((unused)),
               uint32_t name __attribute__((unused)))
{
}

static const struct wl_registry_listener _registry_listener =
{
   _global, _global_remove
};

static void
_pointer(void *data __attribute__((unused)),
         struct wl_test *t __attribute__((unused)), int32_t x, int32_t y)
{
   pointer_x = x;
   pointer_y = y;
   answered = 1;
}

static void
_sync_done(void *data __attribute__((unused)),
           struct wl_test *t __attribute__((unused)))
{
}

static const struct wl_test_listener _tester_listener =
{
   .sync_done = _sync_done,
   .pointer = _pointer
};

static int
_is_at(int x, int y)
{
   answered = 0;
   wl_test_get_pointer(tester);
   if (wl_display_roundtrip(display) < 0) exit(1);
   return answered && (pointer_x == x) && (pointer_y == y);
}

int
main(int argc, char **argv)
{
   struct wl_registry *registry;
   struct timespec step = { 0, 50000000 };
   int x, y, i;

   if (argc != 3)
     {
        fprintf(stderr, "usage: %s <x> <y>\n", argv[0]);
        return 2;
     }
   x = atoi(argv[1]);
   y = atoi(argv[2]);
   display = wl_display_connect(NULL);
   if (!display)
     {
        fprintf(stderr, "e_test_host_warp: cannot connect to the compositor\n");
        return 1;
     }
   registry = wl_display_get_registry(display);
   wl_registry_add_listener(registry, &_registry_listener, NULL);
   wl_display_roundtrip(display);
   if (!tester)
     {
        fprintf(stderr, "e_test_host_warp: the compositor has no wl_test "
                "of version 21\n");
        return 1;
     }
   wl_test_add_listener(tester, &_tester_listener, NULL);

   wl_test_pointer_warp(tester, x, y);
   for (i = 0; i < 200; i++)
     {
        if (_is_at(x, y))
          {
             /* Whatever was queued before it has been dispatched by now:
              * the main loop has run again since. */
             wl_test_sync(tester);
             wl_display_roundtrip(display);
             if (_is_at(x, y))
               {
                  wl_display_disconnect(display);
                  return 0;
               }
          }
        nanosleep(&step, NULL);
     }
   fprintf(stderr, "e_test_host_warp: the pointer is at %d,%d, not %d,%d\n",
           pointer_x, pointer_y, x, y);
   return 1;
}
