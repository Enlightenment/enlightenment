/* Each application E starts runs in a systemd scope of its own, as on
 * Wayland: see ../wayland/test_app_scope.c. The keys of the bindings come
 * from the X server, through E's key grab. */
#include <signal.h>

#include "x11_testkit.h"
#include "../e_app_scope_check.h"

static const char *rundir;

static void
_iterate(void *data EINA_UNUSED)
{
   ecore_main_loop_iterate();
}

static void
_super(const char *key)
{
   if ((!ecore_x_test_fake_key_down("Super_L")) ||
       (!ecore_x_test_fake_key_press(key)) ||
       (!ecore_x_test_fake_key_up("Super_L")))
     xtk_fail("cannot send keys");
   ecore_x_sync();
}

static void
_super_x(void *data EINA_UNUSED)
{
   _super("x");
}

static void
_super_d(void *data EINA_UNUSED)
{
   _super("d");
}

static void
_expect(const char *name, const char *app_id, E_App_Scope_Cb start)
{
   char error[8192];
   int pid;

   pid = e_app_scope_expect(rundir, name, app_id, 10.0,
                            start, _iterate, NULL, error, sizeof(error));
   if (!pid) xtk_fail("%s", error);
   kill(pid, SIGKILL);
}

int
main(int argc, char **argv)
{
   const char *expect = getenv("E_TEST_SCOPE_EXPECT");
   Eina_Bool none = (expect) && (!strcmp(expect, "none"));

   if ((!none) && (!e_app_scope_manager_present()))
     {
        printf("test-x11-app-scope: no systemd user manager, skipped\n");
        return 77;
     }
   xtk_init(argc, argv, "test-x11-app-scope");
   rundir = getenv("XDG_RUNTIME_DIR");
   if (!rundir) xtk_fail("no XDG_RUNTIME_DIR");

   _expect("exec", none ? NULL : "e_test_scope_child", _super_x);
   _expect("desktop", none ? NULL : "e\\x2dtest\\x2dscope", _super_d);

   printf("test-x11-app-scope: ok\n");
   xtk_shutdown(NULL);
   return 0;
}
