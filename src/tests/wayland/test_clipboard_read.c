/* A module is told when the clipboard changes owner, and reads it, with
 * e_comp_wl_data_selection_watch_add() and e_comp_wl_data_selection_read(),
 * through wl_test.selection_watch and selection_read. */
#include <signal.h>

#include "e_wl_clipboardkit.h"

#define PROG "test-clipboard-read"
#define APP "e.test.clipboard.read"
#define TEXT "text/plain;charset=utf-8"
#define HTML "text/html"
#define BIG (200 * 1024)

static void
_expect_answer(Cb_Peer *driver, const char *mime, unsigned int ok,
               const char *data, size_t length, const char *what)
{
   Cb_Module *m = &driver->module;

   if (strcmp(m->mime_type, mime))
     tk_fail(driver->tk, "%s: the answer is for '%s'", what, m->mime_type);
   if (m->ok != ok)
     tk_fail(driver->tk, "%s: ok is %u, wanted %u", what, m->ok, ok);
   if (!ok) return;
   if ((m->length != length) || (m->checksum != cb_fnv1a(data, length)))
     tk_fail(driver->tk, "%s: got %u bytes, checksum %08x, wanted %zu, %08x", what,
             m->length, m->checksum, length, cb_fnv1a(data, length));
   if ((length <= 1024) && strcmp(m->data, data))
     tk_fail(driver->tk, "%s: got '%s'", what, m->data);
}

/* The module asks, the client that owns the clipboard is let to answer. */
static void
_read_from_client(Cb_Peer *driver, Cb_Peer *owner, Cb_Source *src, const char *mime)
{
   int answers = driver->module.answers, sends = src->sends;

   wl_test_selection_read(driver->tester, mime);
   wl_display_flush(tk_display(driver->tk));
   cb_wait_int(owner, &src->sends, sends + 1, "the request for the data");
   cb_wait_int(driver, &driver->module.answers, answers + 1, "the data");
}

static void
_changed_wait(Cb_Peer *driver, int count, const char *what)
{
   int i;

   cb_wait_int(driver, &driver->module.changes, count, what);
   for (i = 0; i < 3; i++) tk_settle(driver->tk);
   if (driver->module.changes != count)
     tk_fail(driver->tk, "%s: told %d times, not %d", what, driver->module.changes, count);
}

/* Nothing is the clipboard, or what is is not the type asked for. */
static void
_no_data(Cb_Peer *driver, const char *what)
{
   cb_module_read(driver, TEXT);
   _expect_answer(driver, TEXT, 0, NULL, 0, what);
   tk_sync(driver->tk);
}

int
main(void)
{
   static const char *const types[] = { TEXT, HTML };
   Cb_Peer a, driver;
   Cb_Source src, held;
   char *big;
   int changes, cancelled, source_cancels, i;

   signal(SIGPIPE, SIG_IGN);
   cb_peer_new(&a, PROG, APP);
   cb_driver_new(&driver, PROG);
   wl_test_selection_watch(driver.tester, 0);
   tk_sync(driver.tk);

   /* There is no clipboard yet. */
   _no_data(&driver, "no selection");

   /* A client copies. The module is told, with the types, once. */
   cb_copy(&a, &src, types, 2, "client says hi", 14, 0);
   _changed_wait(&driver, 1, "the first copy");
   if (strcmp(driver.module.changed_types, TEXT " " HTML) || driver.module.changed_owner)
     tk_fail(driver.tk, "told '%s', from module %u", driver.module.changed_types,
             driver.module.changed_owner);
   _read_from_client(&driver, &a, &src, TEXT);
   _expect_answer(&driver, TEXT, 1, "client says hi", 14, "the first copy");
   _read_from_client(&driver, &a, &src, HTML);
   _expect_answer(&driver, HTML, 1, "client says hi", 14, "the second type");

   /* A type that is not offered. */
   cb_module_read(&driver, "image/png");
   _expect_answer(&driver, "image/png", 0, NULL, 0, "a type that is not offered");

   /* More than a pipe holds, from a client that blocks writing it. */
   big = cb_pattern(BIG);
   cb_copy(&a, &src, types, 2, big, BIG, 0);
   _changed_wait(&driver, 2, "the large copy");
   _read_from_client(&driver, &a, &src, TEXT);
   _expect_answer(&driver, TEXT, 1, big, BIG, "the large copy");

   /* The module's offer is replaced by a client copying. */
   changes = driver.module.changes;
   cancelled = driver.module.cancelled;
   source_cancels = src.cancels;
   wl_test_selection_offer(driver.tester, "text/x-module", "from the module", 1, 0);
   _changed_wait(&driver, changes + 1, "the offer");
   if (strcmp(driver.module.changed_types, "text/x-module") || (!driver.module.changed_owner))
     tk_fail(driver.tk, "the offer was told as '%s', from module %u",
             driver.module.changed_types, driver.module.changed_owner);
   tk_sync(a.tk);
   if (src.cancels != source_cancels + 1)
     tk_fail(a.tk, "the client's source was not cancelled by the offer");
   cb_module_read(&driver, "text/x-module");
   _expect_answer(&driver, "text/x-module", 1, "from the module", 15, "the module reading itself");

   cb_copy(&a, &src, types, 2, "client again", 12, 0);
   _changed_wait(&driver, changes + 2, "the copy over the offer");
   cb_wait_int(&driver, &driver.module.cancelled, cancelled + 1, "the cancel of the offer");
   if (strcmp(driver.module.changed_types, TEXT " " HTML) || driver.module.changed_owner)
     tk_fail(driver.tk, "told '%s', from module %u", driver.module.changed_types,
             driver.module.changed_owner);
   _read_from_client(&driver, &a, &src, TEXT);
   _expect_answer(&driver, TEXT, 1, "client again", 12, "the copy over the offer");
   tk_settle(driver.tk);
   if (driver.module.cancelled != cancelled + 1)
     tk_fail(driver.tk, "the offer was cancelled %d times", driver.module.cancelled - cancelled);

   /* The module withdraws what it has offered: nothing is left to read, not
    * even what a client copied before. */
   wl_test_selection_offer(driver.tester, "text/x-module", "gone soon", 1, 0);
   tk_sync(driver.tk);
   wl_test_selection_withdraw(driver.tester);
   tk_sync(driver.tk);
   _no_data(&driver, "a withdrawn offer");

   /* E's own copy of what a client copied, kept when the client goes, is read
    * whole, though it does not fit in a pipe. */
   changes = driver.module.changes;
   cb_copy(&a, &src, types, 2, big, BIG, 0);
   _changed_wait(&driver, changes + 1, "the copy to be saved");
   for (i = 0; i < 20; i++) tk_settle(a.tk);
   wl_data_source_destroy(src.source);
   tk_sync(a.tk);
   _changed_wait(&driver, changes + 2, "the saved copy");
   if (strcmp(driver.module.changed_types, TEXT) || driver.module.changed_owner)
     tk_fail(driver.tk, "told '%s', owner %u", driver.module.changed_types,
             driver.module.changed_owner);
   cb_module_read(&driver, TEXT);
   _expect_answer(&driver, TEXT, 1, big, BIG, "the saved copy");

   /* The owner leaves while the module is reading: the source took the
    * request for the data and never wrote. The read ends, and E goes on. */
   changes = driver.module.changes;
   cb_copy(&a, &held, types, 2, NULL, 0, 1);
   _changed_wait(&driver, changes + 1, "the copy that will never write");
   wl_test_selection_read(driver.tester, TEXT);
   wl_display_flush(tk_display(driver.tk));
   /* E's own copy of the clipboard took the first request. */
   cb_wait_int(&a, &held.sends, 2, "the requests for the data");
   {
      int answers = driver.module.answers;
      int count = held.held_count;

      tk_disconnect(a.tk);
      for (i = 0; i < count; i++) close(held.held_fds[i]);
      cb_wait_int(&driver, &driver.module.answers, answers + 1, "the end of the read");
   }
   if (driver.module.length)
     tk_fail(driver.tk, "got %u bytes from a client that wrote none", driver.module.length);

   /* The module hears once that E keeps what the owner had, which is the
    * first type: E's copy of it. */
   _changed_wait(&driver, changes + 2, "the owner leaving");
   if (strcmp(driver.module.changed_types, TEXT) || driver.module.changed_owner)
     tk_fail(driver.tk, "told '%s', from module %u", driver.module.changed_types,
             driver.module.changed_owner);

   /* E still answers, and still reads. */
   tk_settle(driver.tk);
   cb_module_read(&driver, TEXT);
   if (!driver.module.ok) tk_fail(driver.tk, "E could not read the clipboard it kept");

   free(big);
   tk_disconnect(driver.tk);
   printf(PROG ": ok\n");
   return 0;
}
