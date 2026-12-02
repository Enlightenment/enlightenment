/* E keeps a copy of the clipboard for when its owner goes. Pasting it must
 * not stall E, however slow the client pasting is. */
#include <signal.h>

#include "e_wl_clipboardkit.h"

#define PROG "test-clipboard-saved"
#define APP_A "e.test.clipboard.saved.a"
#define APP_B "e.test.clipboard.saved.b"
#define TEXT "text/plain"
#define BIG (200 * 1024)

static Tk *observer;

/* tk_fail asks E for its windows, which is what is stuck. */
static void
_stuck(int sig __attribute__((unused)))
{
   static const char msg[] = PROG ": E stopped answering while a client pasted\n";

   if (write(2, msg, sizeof(msg) - 1) < 0) _exit(2);
   _exit(1);
}

int
main(void)
{
   static const char *const types[] = { TEXT };
   Cb_Peer a, b;
   Cb_Source src;
   char *big, *data;
   size_t length;
   int fd, i;

   signal(SIGPIPE, SIG_IGN);
   cb_peer_new(&a, PROG, APP_A);
   cb_peer_new(&b, PROG, APP_B);
   observer = tk_connect(PROG);
   cb_focus(&b, &a);

   /* More than a pipe holds, copied and left behind by its owner. */
   big = cb_pattern(BIG);
   cb_copy(&a, &src, types, 1, big, BIG, 0);
   wl_data_source_destroy(src.source);
   for (i = 0; i < 20; i++) tk_settle(a.tk);

   /* The client gaining the focus asks for it and does not read. */
   cb_focus(&a, &b);
   if (!b.offer) tk_fail(b.tk, "the saved copy was not offered");
   fd = cb_receive_start(&b, b.offer->offer, TEXT);
   tk_sync(b.tk);

   /* Everyone else is still served. */
   signal(SIGALRM, _stuck);
   alarm(tk_wait_seconds());
   for (i = 0; i < 5; i++) tk_settle(observer);
   alarm(0);

   data = cb_receive_finish(&b, fd, &length);
   if ((length != BIG) || memcmp(data, big, BIG))
     tk_fail(b.tk, "pasted %zu bytes, wanted %d", length, BIG);
   free(data);

   free(big);
   tk_disconnect(observer);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
   printf(PROG ": ok\n");
   return 0;
}
