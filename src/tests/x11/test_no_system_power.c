/* With E_NO_SYSTEM_POWER set, E takes no action on the power state of the
 * machine as possible: not halting, rebooting, suspending or hibernating
 * it. Leaving and restarting E itself stay possible. The sys_test module,
 * loaded in E, publishes what E takes as possible as a property of a window
 * of its own; see its source for the layout.
 *
 * The test only asks. It does not run one of these actions to see it
 * refused: in a tree where that is broken, the machine running the tests
 * would be turned off. */
#include "x11_testkit.h"
#include "../sys_actions.h"

#define WAIT_SECONDS 10.0

static Ecore_X_Window
_probe_find(void)
{
   unsigned int window = 0;
   double end = ecore_time_get() + WAIT_SECONDS;

   while (ecore_time_get() < end)
     {
        if ((ecore_x_window_prop_card32_get(ecore_x_window_root_first_get(),
                                            ecore_x_atom_get("_E_TEST_SYS_WINDOW"),
                                            &window, 1) == 1) && window)
          return window;
        xtk_settle(0.05);
     }
   xtk_fail("E has no sys_test window: is the module loaded?");
   return 0;
}

int
main(int argc, char **argv)
{
   Ecore_X_Window probe;
   unsigned int answer[2] = { 0, 0 }, one = 1;
   double end;

   xtk_init(argc, argv, "test-x11-no-system-power");
   probe = _probe_find();

   ecore_x_window_prop_card32_set(probe, ecore_x_atom_get("_E_TEST_SYS_QUERY"),
                                  &one, 1);
   end = ecore_time_get() + WAIT_SECONDS;
   while ((ecore_x_window_prop_card32_get(probe,
                                          ecore_x_atom_get("_E_TEST_SYS_ACTIONS"),
                                          answer, 2) != 2) || (!answer[0]))
     {
        if (ecore_time_get() > end)
          xtk_fail("E never said which system actions are possible");
        xtk_settle(0.05);
     }

   if (answer[1] & SYS_POWER_ACTIONS)
     xtk_fail("E_NO_SYSTEM_POWER is set and E takes power actions as "
              "possible: mask 0x%x", answer[1] & SYS_POWER_ACTIONS);
   if ((answer[1] & SYS_OWN_ACTIONS) != SYS_OWN_ACTIONS)
     xtk_fail("E can no longer exit, restart or log out: mask 0x%x", answer[1]);

   printf("test-x11-no-system-power: ok\n");
   ecore_x_shutdown();
   elm_shutdown();
   return 0;
}
