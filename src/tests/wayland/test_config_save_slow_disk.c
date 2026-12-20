/* E writes its configuration to disk in a thread, so that a disk slow to
 * sync stalls that thread and not E. A save that comes while the thread is
 * still syncing the same file must not wait for it in E's main loop: E
 * would freeze, input, frames and all, for as long as the disk takes.
 *
 * e_test_slow_sync, preloaded in E, makes the first sync of a configuration
 * file take E_TEST_SLOW_SYNC seconds. A desk count change saves the
 * configuration; a second one while that sync goes on saves it again, and E
 * must answer all along. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "e_wl_testkit.h"
#include "wl-test-client-protocol.h"

#define PROG "test-config-save-slow-disk"
// longer than E defers a save after a change, 5s at most, and shorter than
// E_TEST_SLOW_SYNC
#define WATCH_SECONDS 7.0
// a main loop iteration of E, on a loaded machine
#define ANSWER_SECONDS_MAX 1.0

static double
_now(void)
{
   struct timespec t;

   clock_gettime(CLOCK_MONOTONIC, &t);
   return t.tv_sec + (t.tv_nsec / 1000000000.0);
}

static void
_sync_started_wait(Tk *tk)
{
   const struct timespec step = { 0, 50 * 1000 * 1000 };
   char path[4096];
   double end = _now() + tk_wait_seconds();

   snprintf(path, sizeof(path), "%s/slow-sync-started", getenv("XDG_RUNTIME_DIR"));
   while (access(path, F_OK))
     {
        if (_now() > end) tk_fail(tk, "E never synced its configuration to disk");
        tk_sync(tk);
        nanosleep(&step, NULL);
     }
}

int
main(void)
{
   struct wl_test *tester;
   double end, t, longest = 0.0;
   Tk *tk;

   if (!getenv("E_TEST_SLOW_SYNC") || !getenv("XDG_RUNTIME_DIR"))
     {
        fprintf(stderr, PROG ": needs E_TEST_SLOW_SYNC and XDG_RUNTIME_DIR\n");
        return 1;
     }
   tk = tk_connect(PROG);
   if (tk_global_version(tk, "wl_test") < 26) tk_fail(tk, "no wl_test version 26");
   tester = tk_bind(tk, &wl_test_interface, 26);

   wl_test_desk_count_set(tester, 2, 1);
   _sync_started_wait(tk);

   wl_test_desk_count_set(tester, 1, 1);
   end = _now() + WATCH_SECONDS;
   while (_now() < end)
     {
        t = _now();
        tk_sync(tk);
        t = _now() - t;
        if (t > longest) longest = t;
     }
   if (longest > ANSWER_SECONDS_MAX)
     tk_fail(tk, "E did not answer for %.1fs while its configuration synced to disk",
             longest);
   printf(PROG ": ok, E answered within %.3fs while its configuration synced\n",
          longest);
   return 0;
}
