/* What a module may do from inside the callback that tells it the clipboard
 * changed: offer, withdraw, and delete its own watch. */
#include <signal.h>

#include "e_wl_clipboardkit.h"

#define PROG "test-clipboard-watch"
#define APP "e.test.clipboard.watch"
#define TEXT "text/plain"
#define FROM_WATCH "text/x-from-watch"

enum { WATCH_REPORT, WATCH_OFFER, WATCH_WITHDRAW, WATCH_DELETE };

static void
_settle(Cb_Peer *p)
{
   int i;

   for (i = 0; i < 3; i++) tk_settle(p->tk);
}

/* A change that the module answers with another. */
static void
_offer_from_watch(Cb_Peer *a, Cb_Peer *driver)
{
   static const char *const types[] = { TEXT };
   Cb_Source src;
   int changes = driver->module.changes;

   wl_test_selection_watch(driver->tester, WATCH_OFFER);
   tk_sync(driver->tk);
   cb_copy(a, &src, types, 1, "client", 6, 0);
   cb_wait_int(driver, &driver->module.changes, changes + 2, "the offer from the callback");
   _settle(driver);
   if (driver->module.changes != changes + 2)
     tk_fail(driver->tk, "told %d times", driver->module.changes - changes);
   if (strcmp(driver->module.changed_types, FROM_WATCH) || (driver->module.changed_owner != 1))
     tk_fail(driver->tk, "told '%s', owner %u", driver->module.changed_types,
             driver->module.changed_owner);
   tk_sync(a->tk);
   if (src.cancels != 1) tk_fail(a->tk, "the client's source was not cancelled");
   wl_data_source_destroy(src.source);
   tk_sync(a->tk);
}

/* The offer that is the clipboard is withdrawn from its own announcement. */
static void
_withdraw_from_watch(Cb_Peer *driver)
{
   int changes = driver->module.changes;

   wl_test_selection_watch(driver->tester, WATCH_WITHDRAW);
   wl_test_selection_offer(driver->tester, TEXT, "short lived", 1, 0);
   cb_wait_int(driver, &driver->module.changes, changes + 2, "the withdrawal from the callback");
   _settle(driver);
   if (driver->module.changes != changes + 2)
     tk_fail(driver->tk, "told %d times", driver->module.changes - changes);
   if (driver->module.changed_types[0] || driver->module.changed_owner)
     tk_fail(driver->tk, "told '%s', owner %u, of a clipboard left empty",
             driver->module.changed_types, driver->module.changed_owner);
   /* Nothing was cancelled: it was the module that took the offer back. */
   cb_module_read(driver, TEXT);
   if (driver->module.ok) tk_fail(driver->tk, "there is a clipboard still");
}

/* The watch is deleted from inside its callback, with a client's copy
 * about to be saved in place of the owner that goes. */
static void
_delete_from_watch(Cb_Peer *a, Cb_Peer *driver)
{
   static const char *const types[] = { TEXT };
   Cb_Source src;
   int changes = driver->module.changes;

   wl_test_selection_watch(driver->tester, WATCH_DELETE);
   tk_sync(driver->tk);
   cb_copy(a, &src, types, 1, "client", 6, 0);
   cb_wait_int(driver, &driver->module.changes, changes + 1, "the copy");
   _settle(driver);
   wl_data_source_destroy(src.source);
   _settle(a);
   _settle(driver);
   if (driver->module.changes != changes + 1)
     tk_fail(driver->tk, "a deleted watch was told again");

   /* E is as it was, and a new watch hears. */
   wl_test_selection_watch(driver->tester, WATCH_REPORT);
   tk_sync(driver->tk);
   cb_copy(a, &src, types, 1, "again", 5, 0);
   cb_wait_int(driver, &driver->module.changes, changes + 2, "the copy after");
}

int
main(void)
{
   Cb_Peer a, driver;

   signal(SIGPIPE, SIG_IGN);
   cb_peer_new(&a, PROG, APP);
   cb_driver_new(&driver, PROG);
   wl_test_selection_watch(driver.tester, WATCH_REPORT);
   tk_sync(driver.tk);

   _offer_from_watch(&a, &driver);
   _withdraw_from_watch(&driver);
   _delete_from_watch(&a, &driver);

   tk_disconnect(driver.tk);
   tk_disconnect(a.tk);
   printf(PROG ": ok\n");
   return 0;
}
