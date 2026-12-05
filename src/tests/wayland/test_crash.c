/* A fault in E ends E. E reports the fault from its signal handlers and
 * leaves the dying to the fault happening again with no handler left, which
 * SA_RESETHAND sees to only for the handler the kernel called. With
 * E_TEST_CRASH_CHAINED another handler sits in front of E's and forwards to
 * it, as the Go runtime of a module does: E must die all the same, where it
 * used to report the same fault for ever. */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "wl-test-client-protocol.h"

#define PROG "test-crash"

/* 1 once the connection is gone and it was not E that closed it on a
 * protocol error, which leaves E ending as the only reason. */
static int
_closed_wait(struct wl_display *display, int seconds)
{
   struct pollfd pfd = { wl_display_get_fd(display), POLLIN, 0 };
   struct timespec start, now;
   int left;

   clock_gettime(CLOCK_MONOTONIC, &start);
   for (;;)
     {
        clock_gettime(CLOCK_MONOTONIC, &now);
        left = (seconds * 1000) - (int)(((now.tv_sec - start.tv_sec) * 1000) +
                                        ((now.tv_nsec - start.tv_nsec) / 1000000));
        if (left <= 0) return 0;
        if ((poll(&pfd, 1, left) < 0) && (errno != EINTR)) return 0;
        if ((pfd.revents & POLLIN) && (wl_display_dispatch(display) < 0))
          return !wl_display_get_protocol_error(display, NULL, NULL);
        if (pfd.revents & (POLLHUP | POLLERR)) return 1;
     }
}

int
main(void)
{
   const int chained = !!getenv("E_TEST_CRASH_CHAINED");
   struct wl_test *tester;
   Tk *tk;

   tk = tk_connect(PROG);
   if (tk_global_version(tk, "wl_test") < 22) tk_fail(tk, "no wl_test version 22");
   tester = tk_bind(tk, &wl_test_interface, 22);

   wl_test_crash(tester, chained);
   wl_display_flush(tk_display(tk));
   if (!_closed_wait(tk_display(tk), tk_wait_seconds()))
     {
        fprintf(stderr, PROG ": E is still running %d seconds after a fault%s\n",
                tk_wait_seconds(), chained ? " behind a forwarding handler" : "");
        return 1;
     }
   printf(PROG ": ok, E ended on the fault%s\n", chained ? " behind a forwarding handler" : "");
   return 0;
}
