/* A module offers the clipboard to the session's clients with
 * e_comp_wl_data_selection_offer_add(), through wl_test.selection_offer. */
#include <signal.h>

#include "e_wl_clipboardkit.h"

#define PROG "test-clipboard-offer"
#define APP_A "e.test.clipboard.offer.a"
#define APP_B "e.test.clipboard.offer.b"
#define TEXT "text/plain;charset=utf-8"
#define URIS "text/uri-list"
#define CHUNK 1000

static void
_expect_text(Cb_Peer *p, struct wl_data_offer *offer, const char *mime,
             const char *want, const char *what)
{
   size_t length;
   char *data = cb_receive(p, offer, mime, &length);

   if ((length != strlen(want)) || memcmp(data, want, length))
     tk_fail(p->tk, "%s: got %zu bytes '%.40s', wanted '%s'", what, length, data, want);
   free(data);
}

/* The focused client is offered what the module offers, with exactly its
 * types, and reads it. */
static void
_offered_text(Cb_Peer *a)
{
   int before = a->selections;

   wl_test_selection_offer(a->tester, TEXT " " URIS, "hello clipboard", 1, 0);
   cb_wait_int(a, &a->selections, before + 1, "the offer");
   if (!a->offer) tk_fail(a->tk, "the focused client got no offer");
   if (strcmp(a->offer->types, TEXT " " URIS))
     tk_fail(a->tk, "the offer lists '%s'", a->offer->types);
   _expect_text(a, a->offer->offer, TEXT, "hello clipboard", "first type");
   _expect_text(a, a->offer->offer, URIS, "hello clipboard", "second type");
}

/* More than a pipe holds, written as the client reads it. */
static void
_offered_large(Cb_Peer *a)
{
   char chunk[CHUNK + 1], *data;
   size_t length, i;
   int before = a->selections;

   for (i = 0; i < CHUNK; i++) chunk[i] = 'A' + (i % 26);
   chunk[CHUNK] = 0;
   wl_test_selection_offer(a->tester, TEXT, chunk, 200, 0);
   cb_wait_int(a, &a->selections, before + 1, "the large offer");
   data = cb_receive(a, a->offer->offer, TEXT, &length);
   if (length != 200 * CHUNK)
     tk_fail(a->tk, "got %zu bytes of %d", length, 200 * CHUNK);
   for (i = 0; i < 200; i++)
     {
        if (memcmp(data + (i * CHUNK), chunk, CHUNK))
          tk_fail(a->tk, "the data is wrong in chunk %zu", i);
     }
   free(data);
}

/* A request for what is not offered gets nothing, and the offer is not
 * asked. */
static void
_type_filter(Cb_Peer *a)
{
   size_t length;
   char *data;
   int before = a->selections, served;

   wl_test_selection_offer(a->tester, TEXT, "filtered", 1, 0);
   cb_wait_int(a, &a->selections, before + 1, "the offer");
   /* The cancel of the offer before is told by now. */
   tk_sync(a->tk);
   served = a->module.served;
   data = cb_receive(a, a->offer->offer, "image/png", &length);
   if (length) tk_fail(a->tk, "a type that is not offered sent %zu bytes", length);
   free(data);
   tk_settle(a->tk);
   if (a->module.served != served)
     tk_fail(a->tk, "a type that is not offered was asked of the module");
   _expect_text(a, a->offer->offer, TEXT, "filtered", "the type offered");
   tk_sync(a->tk);
   if (a->module.served != served + 1)
     tk_fail(a->tk, "the module was asked %d times for one request", a->module.served - served);
}

/* The module offers again: the old offer is cancelled once, and the client
 * sees only the new one. */
static void
_replaced(Cb_Peer *a)
{
   struct wl_data_offer *stale;
   size_t length;
   char *data;
   int before = a->selections, cancelled, served, i;

   /* The offer of the step before is replaced by this one. */
   cancelled = a->module.cancelled + 1;
   wl_test_selection_offer(a->tester, TEXT, "first", 1, 0);
   cb_wait_int(a, &a->selections, before + 1, "the first offer");
   cb_wait_int(a, &a->module.cancelled, cancelled, "the cancel of the offer before");
   stale = a->offer->offer;
   served = a->module.served;

   /* The request for the data of the first offer follows the second offer
    * in one batch, so that E handles it before it has told the module that
    * the first is gone. */
   wl_test_selection_offer(a->tester, URIS, "second", 1, 0);
   data = cb_receive_finish(a, cb_receive_start(a, stale, TEXT), &length);
   if (length) tk_fail(a->tk, "the replaced offer sent %zu bytes", length);
   free(data);
   cb_wait_int(a, &a->selections, before + 2, "the second offer");
   cb_wait_int(a, &a->module.cancelled, cancelled + 1, "the cancel of the first offer");
   if (a->module.served != served)
     tk_fail(a->tk, "a replaced offer was asked of the module");
   if (strcmp(a->offer->types, URIS))
     tk_fail(a->tk, "the new offer lists '%s'", a->offer->types);
   _expect_text(a, a->offer->offer, URIS, "second", "the new offer");

   /* And once it is gone, there is nothing to ask either. */
   data = cb_receive(a, stale, TEXT, &length);
   if (length) tk_fail(a->tk, "the replaced offer sent %zu bytes", length);
   free(data);

   for (i = 0; i < 5; i++) tk_settle(a->tk);
   if (a->module.cancelled != cancelled + 1)
     tk_fail(a->tk, "%d cancels for one replaced offer", a->module.cancelled - cancelled);
}

/* The module deletes its offer, and nothing is told back to it. */
static void
_withdrawn(Cb_Peer *a)
{
   int before = a->selections, cancelled, i;

   /* The offer of the step before is replaced by this one. */
   cancelled = a->module.cancelled + 1;
   wl_test_selection_offer(a->tester, TEXT, "to withdraw", 1, 0);
   cb_wait_int(a, &a->selections, before + 1, "the offer");
   cb_wait_int(a, &a->module.cancelled, cancelled, "the cancel of the offer before");
   wl_test_selection_withdraw(a->tester);
   cb_wait_int(a, &a->selections, before + 2, "the withdrawal");
   if (a->offer) tk_fail(a->tk, "the client still has an offer after the withdrawal");
   for (i = 0; i < 5; i++) tk_settle(a->tk);
   if (a->module.cancelled != cancelled)
     tk_fail(a->tk, "the module was told of its own withdrawal");
}

/* The module deletes its offer from inside the callback that serves the
 * request: what the client asked for still comes, the clipboard is empty
 * after it, and the module is told nothing. */
static void
_withdrawn_in_send(Cb_Peer *a)
{
   int before = a->selections, cancelled = a->module.cancelled, i;

   wl_test_selection_offer(a->tester, TEXT, "served once", 1, 1);
   cb_wait_int(a, &a->selections, before + 1, "the offer");
   _expect_text(a, a->offer->offer, TEXT, "served once", "the request the offer was deleted in");
   cb_wait_int(a, &a->selections, before + 2, "the withdrawal");
   if (a->offer) tk_fail(a->tk, "the client still has an offer");
   for (i = 0; i < 5; i++) tk_settle(a->tk);
   if (a->module.cancelled != cancelled)
     tk_fail(a->tk, "the module was told of its own withdrawal");
}

/* A client that gets the focus after the offer is offered it too. */
static void
_second_client(Cb_Peer *a, Cb_Peer *b)
{
   int before = b->selections;

   wl_test_selection_offer(a->tester, TEXT " " URIS, "for the next one", 1, 0);
   tk_sync(a->tk);
   cb_focus(a, b);
   cb_wait_int(b, &b->selections, before + 1, "the offer to the second client");
   if ((!b->offer) || strcmp(b->offer->types, TEXT " " URIS))
     tk_fail(b->tk, "the second client got '%s'", b->offer ? b->offer->types : "nothing");
   _expect_text(b, b->offer->offer, TEXT, "for the next one", "the second client");

   cb_focus(b, a);
   if (!a->offer) tk_fail(a->tk, "the first client was not offered it again");
   _expect_text(a, a->offer->offer, TEXT, "for the next one", "the first client again");
}

/* The connection that made the offer goes: the offer goes with it, and so
 * does data still being written. */
static void
_driver_disconnects(Cb_Peer *a)
{
   Cb_Peer driver;
   char chunk[CHUNK + 1], *data;
   size_t length, i;
   int before = a->selections;

   for (i = 0; i < CHUNK; i++) chunk[i] = 'a' + (i % 26);
   chunk[CHUNK] = 0;

   cb_driver_new(&driver, PROG);
   wl_test_selection_offer(driver.tester, TEXT, "short lived", 1, 0);
   tk_sync(driver.tk);
   cb_wait_int(a, &a->selections, before + 1, "the offer of a connection");
   tk_disconnect(driver.tk);
   cb_wait_int(a, &a->selections, before + 2, "the end of the offer");
   if (a->offer) tk_fail(a->tk, "the offer of a connection that left is still there");

   /* More data than the pipe holds, which the client has not started to
    * read when the connection goes. */
   cb_driver_new(&driver, PROG);
   wl_test_selection_offer(driver.tester, TEXT, chunk, 200, 0);
   tk_sync(driver.tk);
   cb_wait_int(a, &a->selections, before + 3, "the large offer");
   {
      struct wl_data_offer *offer = a->offer->offer;
      int fds[2];

      if (pipe(fds)) tk_fail(a->tk, "pipe");
      wl_data_offer_receive(offer, TEXT, fds[1]);
      wl_display_flush(tk_display(a->tk));
      close(fds[1]);
      tk_sync(a->tk);
      tk_disconnect(driver.tk);
      tk_sync(a->tk);
      data = malloc(200 * CHUNK);
      length = 0;
      for (;;)
        {
           ssize_t n = read(fds[0], data + length, (200 * CHUNK) - length);

           if (n < 0) tk_fail(a->tk, "read: %s", strerror(errno));
           if (!n) break;
           length += n;
        }
      close(fds[0]);
      free(data);
      if (length >= 200 * CHUNK)
        tk_fail(a->tk, "all %zu bytes came from a connection that left", length);
   }
   tk_settle(a->tk);
}

int
main(void)
{
   Cb_Peer a, b;

   signal(SIGPIPE, SIG_IGN);
   cb_peer_new(&a, PROG, APP_A);
   cb_peer_new(&b, PROG, APP_B);
   cb_focus(&b, &a);

   _offered_text(&a);
   if (b.selections) tk_fail(b.tk, "a client without the focus was offered the clipboard");
   _offered_large(&a);
   _type_filter(&a);
   _replaced(&a);
   _withdrawn(&a);
   _withdrawn_in_send(&a);
   _second_client(&a, &b);
   _driver_disconnects(&a);

   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
   printf(PROG ": ok\n");
   return 0;
}
