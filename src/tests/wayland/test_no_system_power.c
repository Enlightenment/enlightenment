/* With E_NO_SYSTEM_POWER set, E takes no action on the power state of the
 * machine as possible: not halting, rebooting, suspending or hibernating
 * it. Leaving and restarting E itself stay possible.
 *
 * The test only asks. It does not run one of these actions to see it
 * refused: in a tree where that is broken, the machine running the tests
 * would be turned off. */
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>

#include "e_wl_testkit.h"
#include "wl-test-client-protocol.h"
#include "../sys_actions.h"

#define PROG "test-no-system-power"

typedef struct
{
   int answered;
   unsigned int possible;
} Answer;

static void
_sys_actions(void *data, struct wl_test *tester __attribute__((unused)),
             uint32_t possible)
{
   Answer *answer = data;

   answer->possible = possible;
   answer->answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .sys_actions = _sys_actions
};

/* The answer comes when logind has given its own, not in a round trip. */
static void
_answer_wait(Tk *tk, Answer *answer)
{
   struct wl_display *display = tk_display(tk);
   struct pollfd pfd = { wl_display_get_fd(display), POLLIN, 0 };
   struct timespec start, now;
   int left;

   clock_gettime(CLOCK_MONOTONIC, &start);
   wl_display_flush(display);
   while (!answer->answered)
     {
        clock_gettime(CLOCK_MONOTONIC, &now);
        left = (tk_wait_seconds() * 1000) -
          (int)(((now.tv_sec - start.tv_sec) * 1000) +
                ((now.tv_nsec - start.tv_nsec) / 1000000));
        if (left <= 0) tk_fail(tk, "no answer to get_sys_actions");
        if ((poll(&pfd, 1, left) < 0) && (errno != EINTR))
          tk_fail(tk, "poll: %s", strerror(errno));
        if ((pfd.revents & POLLIN) && (wl_display_dispatch(display) < 0))
          tk_fail(tk, "the connection to E broke");
     }
}

int
main(void)
{
   Answer answer = { 0, 0 };
   struct wl_test *tester;
   Tk *tk;

   tk = tk_connect(PROG);
   if (tk_global_version(tk, "wl_test") < 23) tk_fail(tk, "no wl_test version 23");
   tester = tk_bind(tk, &wl_test_interface, 23);
   wl_test_add_listener(tester, &_tester_listener, &answer);

   wl_test_get_sys_actions(tester);
   _answer_wait(tk, &answer);

   if (answer.possible & SYS_POWER_ACTIONS)
     tk_fail(tk, "E_NO_SYSTEM_POWER is set and E takes power actions as "
             "possible: mask 0x%x", answer.possible & SYS_POWER_ACTIONS);
   if ((answer.possible & SYS_OWN_ACTIONS) != SYS_OWN_ACTIONS)
     tk_fail(tk, "E can no longer exit, restart or log out: mask 0x%x",
             answer.possible);

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
