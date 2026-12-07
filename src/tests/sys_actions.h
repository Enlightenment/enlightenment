/* E_Sys_Action of e_sys.h, for the tests: they are not built against E's
 * headers, and read these as bits of the mask the test modules give. */
#ifndef SYS_ACTIONS_H
#define SYS_ACTIONS_H

#define SYS_BIT(a) (1u << (a))

enum
{
   SYS_EXIT = 1,
   SYS_RESTART,
   SYS_EXIT_NOW,
   SYS_LOGOUT,
   SYS_HALT,
   SYS_HALT_NOW,
   SYS_REBOOT,
   SYS_SUSPEND,
   SYS_HIBERNATE,
   SYS_HYBRID_SUSPEND,
   SYS_SUSPEND_THEN_HIBERNATE,
   SYS_SUSPEND_MODE
};

#define SYS_OWN_ACTIONS \
  (SYS_BIT(SYS_EXIT) | SYS_BIT(SYS_RESTART) | SYS_BIT(SYS_EXIT_NOW) | \
   SYS_BIT(SYS_LOGOUT))
#define SYS_POWER_ACTIONS \
  (SYS_BIT(SYS_HALT) | SYS_BIT(SYS_HALT_NOW) | SYS_BIT(SYS_REBOOT) | \
   SYS_BIT(SYS_SUSPEND) | SYS_BIT(SYS_HIBERNATE) | \
   SYS_BIT(SYS_HYBRID_SUSPEND) | SYS_BIT(SYS_SUSPEND_THEN_HIBERNATE) | \
   SYS_BIT(SYS_SUSPEND_MODE))

#endif
