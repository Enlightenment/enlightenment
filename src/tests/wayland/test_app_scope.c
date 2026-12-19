/* Each application E starts runs in a systemd scope of its own, in the
 * user manager's app.slice, and not in E's cgroup. The test profile binds
 * Super+x to exec "e_test_scope_child exec", a command, and Super+d to
 * app "file:e-test-scope.desktop", a desktop file in src/tests/data, which
 * is on E's XDG_DATA_DIRS.
 *
 * With E_TEST_SCOPE_EXPECT=none, E is given a bus that is not there: the
 * applications start all the same, in E's cgroup. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "e_wl_testkit.h"
#include "../e_app_scope_check.h"

#define PROG "test-app-scope"

static Tk *tk;
static struct wl_test *tester;
static const char *rundir;

static void
_iterate(void *data __attribute__((unused)))
{
   tk_sync(tk);
}

static void
_super(const char *key)
{
   wl_test_key_modified(tester, key, WL_TEST_MODIFIER_WIN, 1);
   wl_test_key_modified(tester, key, WL_TEST_MODIFIER_WIN, 0);
   tk_sync(tk);
}

static void
_super_x(void *data __attribute__((unused)))
{
   _super("x");
}

static void
_super_d(void *data __attribute__((unused)))
{
   _super("d");
}

static void
_expect(const char *name, const char *app_id, E_App_Scope_Cb start)
{
   char error[8192];
   int pid;

   pid = e_app_scope_expect(rundir, name, app_id, tk_wait_seconds(),
                            start, _iterate, NULL, error, sizeof(error));
   if (!pid) tk_fail(tk, "%s", error);
   kill(pid, SIGKILL);
}

int
main(void)
{
   const char *expect = getenv("E_TEST_SCOPE_EXPECT");
   int none = (expect) && (!strcmp(expect, "none"));

   if ((!none) && (!e_app_scope_manager_present()))
     {
        printf(PROG ": no systemd user manager, skipped\n");
        return 77;
     }
   rundir = getenv("XDG_RUNTIME_DIR");
   tk = tk_connect(PROG);
   if (!rundir) tk_fail(tk, "no XDG_RUNTIME_DIR");
   tester = tk_bind(tk, &wl_test_interface, 8);
   if (!tester) tk_fail(tk, "no wl_test version 8");

   _expect("exec", none ? NULL : "e_test_scope_child", _super_x);
   _expect("desktop", none ? NULL : "e\\x2dtest\\x2dscope", _super_d);

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
