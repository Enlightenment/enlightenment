/* X clients of E's own Xwayland. One scenario per run, named by the only
 * argument:
 *
 *   close      The client closes its X connection, as an application does
 *              when it quits. E has to find the window it manages from the
 *              X window id in the DestroyNotify, and delete it.
 *   restore    The window is minimised and restored. E unmaps the frame of
 *              a minimised window, and Xwayland gives it a new wl_surface
 *              when it is mapped again: E has to move the window to it.
 *   early-map  A window mapped before E manages the display. E adopts it
 *              and reparents it into a frame, and Xwayland then gives the
 *              frame a wl_surface of its own, after the one it gave the
 *              window: E has to move the window to the newer surface.
 *              Skipped when E manages the display before the test can map
 *              the window.
 *
 *   paste-saved  A Wayland client copies and destroys its source. E keeps
 *              the copy, which has no wl_data_source of its own, and an X
 *              client pastes it.
 *   keep-owner   An X client takes the clipboard over a Wayland client's
 *              copy. The Wayland client then destroys the source it was
 *              cancelled with, which must not take the clipboard from the
 *              X client. When the X client lets go of the clipboard, it
 *              is empty.
 *   take-while-saving
 *              An X client takes the clipboard while E is still reading a
 *              Wayland client's copy.
 *   paste-while-saving
 *              The same, with a paste of E's copy under way.
 *   old-serial A Wayland client copies, after an X client did, with the
 *              serial of a key from before.
 *   copy-while-focused
 *              An X client copies while a Wayland client has the focus.
 *   double-copy  An X client sets the clipboard twice in a row, and a
 *              Wayland client copies over it.
 *   double-leave Likewise, and the X client then lets go of it.
 *   copy-before-answer
 *              A Wayland client copies after an X client has taken the
 *              clipboard and before E has the answer to what it offers.
 *
 *   watch-x      A module watching the clipboard is told when an X client
 *              takes it and when it lets go, and reads what the X client
 *              owns.
 *   double-offer An X client sets the clipboard twice in a row, and a
 *              module offers over it.
 *   paste-offer  An X client pastes what a module offers, whether the
 *              offer is made before the X window has the focus
 *              (paste-offer) or after (paste-offer-focused).
 *
 * Every scenario ends with the client closing, so each also checks that E
 * still finds the window from its X window id.
 *
 * The X display is the one E opened for its Xwayland: the lock file of an
 * X display holds the pid of the server, and E writes its own pid there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <Ecore.h>
#include <Ecore_X.h>
#include <fcntl.h>
#include <unistd.h>

#include "e_wl_clipboardkit.h"

#define PROG   "test-xwayland"
#define APP_ID "E.test.xwayland"
#define TITLE  "xwayland under test"
#define W 160
#define H 120
#define MAX_DISPLAYS 64

static double
_now(void)
{
   struct timespec ts;

   clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec + (ts.tv_nsec / 1e9);
}

static int
_lock_owner(int disp)
{
   char path[64], buf[16];
   FILE *f;
   int pid = -1;

   snprintf(path, sizeof(path), "/tmp/.X%d-lock", disp);
   f = fopen(path, "r");
   if (!f) return -1;
   if (fgets(buf, sizeof(buf), f)) pid = atoi(buf);
   fclose(f);
   return pid;
}

/* The lock is taken when E loads the xwayland module, which may be after
 * its Wayland socket is up. E locks a display before it binds its sockets
 * and drops the lock again when another server has them, so a lock only
 * counts once E has gone back to its main loop and still holds it. */
static int
_xwayland_display_find(Tk *tk, int e_pid)
{
   double deadline = _now() + TK_WAIT_SECONDS;
   int i;

   for (;;)
     {
        for (i = 0; i < MAX_DISPLAYS; i++)
          {
             if (_lock_owner(i) != e_pid) continue;
             tk_sync(tk);
             if (_lock_owner(i) == e_pid) return i;
          }
        if (_now() > deadline) break;
        tk_sync(tk);
     }
   tk_fail(tk, "no X display locked by the compositor (pid %d) after %ds",
           e_pid, TK_WAIT_SECONDS);
}

/* E sets _NET_SUPPORTING_WM_CHECK once it redirects the root's children. */
static Eina_Bool
_x_window_managed(void)
{
   Ecore_X_Window check;

   return ecore_x_window_prop_window_get(ecore_x_window_root_first_get(),
                                         ECORE_X_ATOM_NET_SUPPORTING_WM_CHECK,
                                         &check, 1) == 1;
}

static Ecore_X_Window
_x_window_show(void)
{
   Ecore_X_Window win;

   win = ecore_x_window_new(0, 0, 0, W, H);
   ecore_x_icccm_name_class_set(win, "xwayland", APP_ID);
   ecore_x_icccm_title_set(win, TITLE);
   ecore_x_window_background_color_set(win, 0xffff, 0x8000, 0);
   ecore_x_window_show(win);
   ecore_x_sync();
   return win;
}

static void
_x_window_wait_shown(Tk *tk)
{
   double deadline = _now() + TK_WAIT_SECONDS;

   /* Before Xwayland names the window's wl_surface, the X window is not a
    * window E shows: visible means E took it over through that surface. */
   while (!tk_find(tk, APP_ID))
     {
        if (_now() > deadline)
          tk_fail(tk, "the X window never became a window of the compositor");
        tk_sync(tk);
     }
   tk_wait_states(tk, APP_ID, WL_TEST_CLIENT_STATE_VISIBLE,
                  WL_TEST_CLIENT_STATE_VISIBLE, "X window shown");
}

static void
_x_window_manager_wait(Tk *tk)
{
   double deadline = _now() + TK_WAIT_SECONDS;

   while (!_x_window_managed())
     {
        if (_now() > deadline)
          tk_fail(tk, "the compositor did not manage its Xwayland display "
                      "after %ds", TK_WAIT_SECONDS);
        tk_sync(tk);
     }
}

static void
_x_close_wait_gone(Tk *tk)
{
   double deadline;

   ecore_x_shutdown();
   deadline = _now() + TK_WAIT_SECONDS;
   while (tk_find(tk, APP_ID))
     {
        if (_now() > deadline)
          tk_fail(tk, "the window is still listed %ds after its X client "
                      "closed its connection", TK_WAIT_SECONDS);
        tk_sync(tk);
     }
}

static void
_x_window_map_managed(Tk *tk)
{
   _x_window_manager_wait(tk);
   _x_window_show();
   _x_window_wait_shown(tk);
}

static void
_restore(Tk *tk)
{
   const unsigned int mask = WL_TEST_CLIENT_STATE_VISIBLE |
                             WL_TEST_CLIENT_STATE_ICONIFIED;
   Tk_Client *c;
   int i;

   _x_window_map_managed(tk);
   /* Twice: the second time, the window is one E already moved. */
   for (i = 0; i < 2; i++)
     {
        tk_action(tk, tk_expect(tk, APP_ID)->id, "window_iconic_toggle", NULL);
        tk_wait_states(tk, APP_ID, mask, WL_TEST_CLIENT_STATE_ICONIFIED,
                       "minimised");
        tk_action(tk, tk_expect(tk, APP_ID)->id, "window_iconic_toggle", NULL);
        c = tk_wait_states(tk, APP_ID, mask, WL_TEST_CLIENT_STATE_VISIBLE,
                           "restored");
        if (strcmp(c->title, TITLE))
          tk_fail(tk, "restored window has title '%s', expected '%s'",
                  c->title, TITLE);
     }
}

#define APP_WL "E.test.xwayland.wl"
#define APP_WL2 "E.test.xwayland.wl2"
#define MIME "text/plain"
#define COPY_TEXT "copied by a client"
/* What E offers of an X client's clipboard, from the targets it answers. */
#define X_TYPE "UTF8_STRING"

static char x_got[256];
static int x_got_count;

static Eina_Bool
_x_selection_notify(void *d EINA_UNUSED, int t EINA_UNUSED, void *event)
{
   Ecore_X_Event_Selection_Notify *ev = event;
   Ecore_X_Selection_Data *sd = ev->data;

   x_got_count++;
   if (sd && sd->data)
     snprintf(x_got, sizeof(x_got), "%.*s", sd->length, (char *)sd->data);
   return ECORE_CALLBACK_RENEW;
}

/* One pass for each side: E answers on the Wayland connection, the X client
 * on its own. */
static void
_both_iterate(Tk *tk)
{
   tk_sync(tk);
   ecore_main_loop_iterate();
}

static void
_paste_saved(Tk *tk)
{
   static const char *const types[] = { MIME };
   Cb_Peer a;
   Cb_Source src;
   Ecore_X_Window win;
   double deadline;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_copy(&a, &src, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);
   /* The owner goes: E keeps what it had read from it. */
   wl_data_source_destroy(src.source);
   tk_settle(a.tk);

   win = _x_window_show();
   _x_window_wait_shown(tk);
   tk_action(tk, tk_expect(tk, APP_ID)->id, "window_focus", NULL);
   tk_wait_states(tk, APP_ID, CB_FOCUS, CB_FOCUS, "the X window has the focus");
   tk_settle(tk);

   /* E takes the X clipboard when the X window gets the focus. */
   deadline = _now() + TK_WAIT_SECONDS;
   while (!ecore_x_selection_owner_get(ECORE_X_ATOM_SELECTION_CLIPBOARD))
     {
        if (_now() > deadline) tk_fail(tk, "E never took the X clipboard");
        _both_iterate(tk);
     }
   ecore_event_handler_add(ECORE_X_EVENT_SELECTION_NOTIFY, _x_selection_notify, NULL);
   ecore_x_selection_clipboard_request(win, MIME);
   ecore_x_sync();
   deadline = _now() + TK_WAIT_SECONDS;
   while (!x_got_count)
     {
        if (_now() > deadline) tk_fail(tk, "the X client got no answer: E is gone or stuck");
        _both_iterate(tk);
     }
   if (strcmp(x_got, COPY_TEXT))
     tk_fail(tk, "the X client pasted '%s', not '%s'", x_got, COPY_TEXT);
   tk_disconnect(a.tk);
}

static Eina_Bool
_x_targets(char *target EINA_UNUSED, void *data EINA_UNUSED, int size EINA_UNUSED,
           void **data_ret, int *size_ret, Ecore_X_Atom *type, int *tsize)
{
   Ecore_X_Atom *atoms = malloc(2 * sizeof(Ecore_X_Atom));

   atoms[0] = ECORE_X_ATOM_UTF8_STRING;
   atoms[1] = ecore_x_atom_get("TARGETS");
   *data_ret = atoms;
   *size_ret = 2;
   *type = ECORE_X_ATOM_ATOM;
   *tsize = 32;
   return EINA_TRUE;
}

/* The X client takes the clipboard. It answers E's questions about it only
 * when the test lets the main loop run. */
static Ecore_X_Window
_x_clipboard_take(void)
{
   Ecore_X_Window win = ecore_x_window_new(0, 0, 0, 10, 10);

   ecore_x_selection_converter_add("TARGETS", _x_targets);
   ecore_x_selection_clipboard_set(win, "from X", 7);
   return win;
}

/* Which Wayland client has the focus decides who hears of the selection:
 * the one gaining it is offered what E holds. Hand the focus from a to b,
 * and back, until b is offered a clipboard that has type among its types,
 * or, with no type, no clipboard. b has the focus on return. */
static void
_offer_wait(Cb_Peer *a, Cb_Peer *b, const char *type, const char *what)
{
   double deadline = _now() + TK_WAIT_SECONDS;

   for (;;)
     {
        cb_focus(a, b);
        if (type ? (b->offer && strstr(b->offer->types, type)) : !b->offer) return;
        if (_now() > deadline) tk_fail(b->tk, "%s", what);
        cb_focus(b, a);
        ecore_main_loop_iterate();
     }
}

static void
_keep_owner(Tk *tk)
{
   static const char *const types[] = { MIME };
   Cb_Peer a, b;
   Cb_Source src;
   Ecore_X_Window win;
   int i;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   cb_copy(&a, &src, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);

   win = _x_clipboard_take();
   ecore_x_sync();

   /* Until E has the X client's types, the focus going to b offers it
    * nothing. */
   _offer_wait(&a, &b, X_TYPE, "the X client's clipboard never reached b");
   cb_focus(&b, &a);
   if (src.cancels != 1)
     tk_fail(a.tk, "a's source was cancelled %d times when X took over", src.cancels);

   /* a's source was cancelled when X took over. Destroying it is not a
    * change of the clipboard. */
   wl_data_source_destroy(src.source);
   tk_settle(a.tk);
   for (i = 0; i < 3; i++) ecore_main_loop_iterate();
   cb_focus(&a, &b);
   if (!b.offer)
     tk_fail(b.tk, "a Wayland client destroying its old source cleared the X client's clipboard");
   cb_focus(&b, &a);

   /* The X client lets go: nothing is left to offer. */
   ecore_x_window_free(win);
   ecore_x_sync();
   _offer_wait(&a, &b, NULL, "b is still offered the clipboard of an X client that left");
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* An X client that sets the clipboard twice in a row is asked twice what it
 * offers, and E hears of the second answer with the first's source in place.
 * The test lets E take in both questions before the X client answers. A
 * guard: the clipboard is the Wayland client's after it copies, and E is
 * still there. */
static Ecore_X_Window
_x_clipboard_take_twice(Cb_Peer *a)
{
   Ecore_X_Window win = _x_clipboard_take();
   int i;

   ecore_x_selection_clipboard_set(win, "from X again", 13);
   ecore_x_sync();
   for (i = 0; i < 3; i++) tk_settle(a->tk);
   return win;
}

/* Answer the X client's questions until b is offered X's types, then a
 * little longer for the second answer. */
static void
_x_answers_wait(Cb_Peer *a, Cb_Peer *b)
{
   int i;

   _offer_wait(a, b, X_TYPE, "the X client's clipboard never reached b");
   cb_focus(b, a);
   for (i = 0; i < 20; i++)
     {
        ecore_main_loop_iterate();
        tk_settle(a->tk);
     }
}

static void
_double_copy(Tk *tk, Eina_Bool leave)
{
   static const char *const types[] = { "text/x-copied" };
   Cb_Peer a, b;
   Cb_Source src;
   Ecore_X_Window win;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   win = _x_clipboard_take_twice(&a);
   _x_answers_wait(&a, &b);

   if (leave)
     {
        /* The X client lets go: nothing is left to offer. */
        ecore_x_window_free(win);
        ecore_x_sync();
        _offer_wait(&a, &b, NULL, "b is still offered the clipboard of an X client that left");
     }
   else
     {
        /* A Wayland client copies over it. */
        cb_copy(&a, &src, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);
        cb_focus(&a, &b);
        if ((!b.offer) || strcmp(b.offer->types, types[0]))
          tk_fail(b.tk, "b is offered '%s', not what a copied", b.offer ? b.offer->types : "nothing");
     }
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* A Wayland client copies while the X client's answer is still on its way:
 * the copy is the newer clipboard, and the answer, which is about a
 * clipboard that is not E's any more, must not take it back. */
static void
_copy_before_answer(Tk *tk)
{
   static const char *const types[] = { "text/x-copied" };
   Cb_Peer a, b;
   Cb_Source first, second;
   Ecore_X_Window win;
   int i;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   cb_copy(&a, &first, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);

   win = _x_clipboard_take();
   ecore_x_sync();
   cb_wait_int(&a, &first.cancels, 1, "E never took the clipboard for the X client");
   cb_copy(&a, &second, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);

   /* Now the X client answers. */
   for (i = 0; i < 20; i++)
     {
        ecore_main_loop_iterate();
        tk_settle(a.tk);
     }
   cb_focus(&a, &b);
   if ((!b.offer) || strcmp(b.offer->types, types[0]))
     tk_fail(b.tk, "b is offered '%s', not what a copied", b.offer ? b.offer->types : "nothing");
   ecore_x_window_free(win);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* An X client takes the clipboard while E is still reading what a Wayland
 * client copied: E drops its copy, and the copy's reader goes with it.
 * Before, the reader went on and, when the Wayland client ended its data,
 * read the X client's source, failed, and dropped the X clipboard. */
static void
_take_while_saving(Tk *tk)
{
   static const char *const types[] = { MIME };
   Cb_Peer a, b;
   Cb_Source src;
   Ecore_X_Window win;
   int i;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   cb_copy(&a, &src, types, 1, NULL, 0, 1);
   cb_wait_int(&a, &src.sends, 1, "E never asked for the data to keep");

   win = _x_clipboard_take();
   ecore_x_sync();
   _offer_wait(&a, &b, X_TYPE, "the X client's clipboard never reached b");
   cb_focus(&b, &a);

   close(src.held_fds[0]);
   tk_settle(a.tk);
   for (i = 0; i < 3; i++) ecore_main_loop_iterate();
   cb_focus(&a, &b);
   if (!b.offer)
     tk_fail(b.tk, "the end of a Wayland client's data cleared the X client's clipboard");
   ecore_x_window_free(win);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* The reader of E's copy of a Wayland client's clipboard is held by a
 * paste in flight when an X client takes the clipboard. The paste still
 * gets the whole copy, and the Wayland client ending its data does not
 * touch the X client's clipboard (the reader read it instead). */
static void
_paste_while_saving(Tk *tk)
{
   static const char *const types[] = { MIME };
   Cb_Peer a, b;
   Cb_Source src;
   Ecore_X_Window win;
   char *chunk = cb_pattern(4096), *got;
   size_t written = 0, length, i;
   int fd, j;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   cb_copy(&a, &src, types, 1, NULL, 0, 1);
   cb_wait_int(&a, &src.sends, 1, "E never asked for the data to keep");
   fcntl(src.held_fds[0], F_SETFL, O_NONBLOCK);
   while (written < 300000)
     {
        ssize_t n = write(src.held_fds[0], chunk, 4096);

        if (n > 0) written += n;
        else tk_sync(a.tk);
     }
   for (j = 0; j < 5; j++) tk_sync(a.tk);

   /* The owner goes and E offers its copy, which it is still saving. */
   wl_data_source_destroy(src.source);
   tk_settle(a.tk);
   cb_focus(&a, &b);
   if ((!b.offer) || strcmp(b.offer->types, MIME))
     tk_fail(b.tk, "b is offered '%s', not E's copy", b.offer ? b.offer->types : "nothing");
   fd = cb_receive_start(&b, b.offer->offer, MIME);
   tk_sync(b.tk);
   cb_focus(&b, &a);

   win = _x_clipboard_take();
   ecore_x_sync();
   _offer_wait(&a, &b, X_TYPE, "the X client's clipboard never reached b");

   /* The owner ends its data. */
   for (j = 0; j < 10; j++)
     {
        ssize_t n = write(src.held_fds[0], chunk, 4096);

        if (n > 0) written += n;
        tk_sync(a.tk);
     }
   close(src.held_fds[0]);
   for (j = 0; j < 5; j++)
     {
        tk_sync(a.tk);
        ecore_main_loop_iterate();
     }
   got = cb_receive_finish(&b, fd, &length);
   if (length != written)
     tk_fail(b.tk, "the paste got %zu bytes of %zu", length, written);
   for (i = 0; i + 4096 <= length; i += 4096)
     if (memcmp(got + i, chunk, 4096)) tk_fail(b.tk, "the paste is damaged at %zu", i);
   free(got);

   cb_focus(&b, &a);
   _offer_wait(&a, &b, X_TYPE, "the X client's clipboard was dropped");
   free(chunk);
   ecore_x_window_free(win);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* A Wayland client copies with the serial of a key it got before the X
 * client copied: as ever, the serial only has to be newer than the one of
 * the last Wayland copy. */
static void
_old_serial(Tk *tk)
{
   static const char *const types[] = { "text/x-late" };
   Cb_Peer a, b;
   Cb_Source first;
   struct wl_data_source *late;
   Ecore_X_Window win;
   uint32_t serial;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&b, &a);
   cb_copy(&a, &first, types, 1, COPY_TEXT, strlen(COPY_TEXT), 0);
   serial = cb_serial_fresh(&a);

   win = _x_clipboard_take();
   ecore_x_sync();
   _offer_wait(&a, &b, X_TYPE, "the X client's clipboard never reached b");
   cb_focus(&b, &a);

   late = wl_data_device_manager_create_data_source(a.manager);
   wl_data_source_offer(late, types[0]);
   wl_data_device_set_selection(a.device, late, serial);
   tk_sync(a.tk);
   cb_focus(&a, &b);
   if ((!b.offer) || strcmp(b.offer->types, types[0]))
     tk_fail(b.tk, "b is offered '%s': the copy was refused", b.offer ? b.offer->types : "nothing");
   ecore_x_window_free(win);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* An X client copies while a Wayland client has the focus: the client is
 * offered it there and then, without the focus changing, and can paste it. */
static void
_copy_while_focused(Tk *tk)
{
   Cb_Peer a, b;
   Ecore_X_Window win;
   char *got;
   size_t length;
   double deadline = _now() + TK_WAIT_SECONDS;
   int fd;

   _x_window_manager_wait(tk);
   cb_peer_new(&a, PROG, APP_WL);
   cb_peer_new(&b, PROG, APP_WL2);
   cb_focus(&a, &b);

   win = _x_clipboard_take();
   ecore_x_sync();
   while ((!b.offer) || (!strstr(b.offer->types, X_TYPE)))
     {
        if (_now() > deadline) tk_fail(b.tk, "the focused client was never offered the X clipboard");
        ecore_main_loop_iterate();
        tk_sync(b.tk);
     }

   fd = cb_receive_start(&b, b.offer->offer, X_TYPE);
   for (;;)
     {
        struct pollfd pfd = { fd, POLLIN, 0 };

        if (_now() > deadline) tk_fail(b.tk, "the X client's data never came");
        if (poll(&pfd, 1, 0) > 0) break;
        ecore_main_loop_iterate();
        tk_sync(b.tk);
     }
   got = cb_receive_finish(&b, fd, &length);
   if (strcmp(got, "from X")) tk_fail(b.tk, "pasted '%s', not 'from X'", got);
   free(got);
   ecore_x_window_free(win);
   tk_disconnect(b.tk);
   tk_disconnect(a.tk);
}

/* Both sides need turns: E answers on the Wayland connections, the X
 * client on its own. */
static void
_driver_iterate(Tk *tk, Cb_Peer *driver)
{
   tk_sync(tk);
   tk_sync(driver->tk);
   ecore_main_loop_iterate();
}

static void
_driver_wait(Tk *tk, Cb_Peer *driver, const int *value, int want, const char *what)
{
   double deadline = _now() + TK_WAIT_SECONDS;

   while (*value < want)
     {
        if (_now() > deadline) tk_fail(tk, "%s: %d, wanted %d", what, *value, want);
        _driver_iterate(tk, driver);
     }
}

static void
_watch_x(Tk *tk)
{
   Cb_Peer driver;
   Ecore_X_Window win;
   int changes, answers;

   _x_window_manager_wait(tk);
   cb_driver_new(&driver, PROG);
   wl_test_selection_watch(driver.tester, 0);
   tk_sync(driver.tk);

   changes = driver.module.changes;
   win = _x_clipboard_take();
   ecore_x_sync();
   _driver_wait(tk, &driver, &driver.module.changes, changes + 1, "the X client taking the clipboard");
   if ((!strstr(driver.module.changed_types, "UTF8_STRING")) || driver.module.changed_owner)
     tk_fail(tk, "told '%s', owner %u", driver.module.changed_types, driver.module.changed_owner);

   answers = driver.module.answers;
   wl_test_selection_read(driver.tester, "UTF8_STRING");
   wl_display_flush(tk_display(driver.tk));
   _driver_wait(tk, &driver, &driver.module.answers, answers + 1, "the data of the X client");
   if ((!driver.module.ok) || strcmp(driver.module.data, "from X"))
     tk_fail(tk, "read ok %u '%s', not 'from X'", driver.module.ok, driver.module.data);

   ecore_x_window_free(win);
   ecore_x_sync();
   _driver_wait(tk, &driver, &driver.module.changes, changes + 2, "the X client letting go");
   if (driver.module.changed_types[0])
     tk_fail(tk, "told '%s' of a clipboard left empty", driver.module.changed_types);
   tk_disconnect(driver.tk);
}

/* The same, and a module offers instead of a Wayland client copying. */
static void
_double_offer(Tk *tk)
{
   Cb_Peer driver;
   Ecore_X_Window win;
   int changes, i;

   _x_window_manager_wait(tk);
   cb_driver_new(&driver, PROG);
   wl_test_selection_watch(driver.tester, 0);
   tk_sync(driver.tk);
   changes = driver.module.changes;
   win = _x_clipboard_take_twice(&driver);
   _driver_wait(tk, &driver, &driver.module.changes, changes + 1, "the X client taking the clipboard");
   for (i = 0; i < 100; i++) _driver_iterate(tk, &driver);

   changes = driver.module.changes;
   wl_test_selection_offer(driver.tester, MIME, "from the module", 1, 0);
   tk_sync(driver.tk);
   _driver_wait(tk, &driver, &driver.module.changes, changes + 1, "the offer over the X client's clipboard");
   if (strcmp(driver.module.changed_types, MIME) || (driver.module.changed_owner != 1))
     tk_fail(tk, "told '%s', owner %u, of the offer", driver.module.changed_types,
             driver.module.changed_owner);
   ecore_x_window_free(win);
   tk_disconnect(driver.tk);
}

static void
_paste_offer(Tk *tk, Eina_Bool focus_first)
{
   Cb_Peer driver;
   Ecore_X_Window win;
   double deadline;

   _x_window_manager_wait(tk);
   cb_driver_new(&driver, PROG);
   if (!focus_first)
     {
        wl_test_selection_offer(driver.tester, MIME, "from the module", 1, 0);
        tk_sync(driver.tk);
     }
   win = _x_window_show();
   _x_window_wait_shown(tk);
   tk_action(tk, tk_expect(tk, APP_ID)->id, "window_focus", NULL);
   tk_wait_states(tk, APP_ID, CB_FOCUS, CB_FOCUS, "the X window has the focus");
   tk_settle(tk);
   if (focus_first)
     {
        wl_test_selection_offer(driver.tester, MIME, "from the module", 1, 0);
        tk_sync(driver.tk);
     }

   deadline = _now() + TK_WAIT_SECONDS;
   while (!ecore_x_selection_owner_get(ECORE_X_ATOM_SELECTION_CLIPBOARD))
     {
        if (_now() > deadline) tk_fail(tk, "E never took the X clipboard");
        _driver_iterate(tk, &driver);
     }
   ecore_event_handler_add(ECORE_X_EVENT_SELECTION_NOTIFY, _x_selection_notify, NULL);
   ecore_x_selection_clipboard_request(win, MIME);
   ecore_x_sync();
   deadline = _now() + TK_WAIT_SECONDS;
   while (!x_got_count)
     {
        if (_now() > deadline) tk_fail(tk, "the X client got no answer");
        _driver_iterate(tk, &driver);
     }
   if (strcmp(x_got, "from the module"))
     tk_fail(tk, "the X client pasted '%s'", x_got);
   tk_disconnect(driver.tk);
}

static void
_early_map(Tk *tk)
{
   Ecore_X_Window win, frame;
   double deadline;

   /* Xwayland was started by this connection, and E becomes its window
    * manager only once it is up. The grab keeps E from doing so before
    * the window is mapped. */
   ecore_x_grab();
   if (_x_window_managed())
     {
        printf(PROG ": early-map skipped: the compositor manages its Xwayland "
                    "display already\n");
        ecore_x_shutdown();
        tk_disconnect(tk);
        exit(77);
     }
   win = _x_window_show();
   ecore_x_ungrab();
   ecore_x_sync();

   /* Xwayland names the frame's surface when E maps the frame. */
   deadline = _now() + TK_WAIT_SECONDS;
   for (;;)
     {
        frame = ecore_x_window_parent_get(win);
        if ((frame != ecore_x_window_root_first_get()) &&
            ecore_x_window_visible_get(frame))
          break;
        if (_now() > deadline)
          tk_fail(tk, "the compositor did not map a frame around the window "
                      "after %ds", TK_WAIT_SECONDS);
        tk_sync(tk);
     }
   tk_settle(tk);
   _x_window_wait_shown(tk);
}

int
main(int argc, char **argv)
{
   Tk *tk;
   const char *e_pid;
   char disp[16];

   if (argc != 2)
     {
        fprintf(stderr, "usage: %s close|restore|early-map|paste-saved|keep-owner|double-copy|double-leave|copy-before-answer|take-while-saving|paste-while-saving|old-serial|copy-while-focused|watch-x|double-offer|paste-offer|paste-offer-focused\n", argv[0]);
        return 2;
     }

   tk = tk_connect(PROG);

   e_pid = getenv("E_TEST_PID");
   if (!e_pid) tk_fail(tk, "E_TEST_PID is not set; run this under run-nested.sh");
   snprintf(disp, sizeof(disp), ":%d", _xwayland_display_find(tk, atoi(e_pid)));
   if (!ecore_x_init(disp))
     tk_fail(tk, "cannot connect to the compositor's Xwayland on %s", disp);

   if (!strcmp(argv[1], "close"))
     _x_window_map_managed(tk);
   else if (!strcmp(argv[1], "restore"))
     _restore(tk);
   else if (!strcmp(argv[1], "paste-saved"))
     _paste_saved(tk);
   else if (!strcmp(argv[1], "keep-owner"))
     _keep_owner(tk);
   else if (!strcmp(argv[1], "take-while-saving"))
     _take_while_saving(tk);
   else if (!strcmp(argv[1], "paste-while-saving"))
     _paste_while_saving(tk);
   else if (!strcmp(argv[1], "old-serial"))
     _old_serial(tk);
   else if (!strcmp(argv[1], "copy-while-focused"))
     _copy_while_focused(tk);
   else if (!strcmp(argv[1], "double-copy"))
     _double_copy(tk, EINA_FALSE);
   else if (!strcmp(argv[1], "double-leave"))
     _double_copy(tk, EINA_TRUE);
   else if (!strcmp(argv[1], "copy-before-answer"))
     _copy_before_answer(tk);
   else if (!strcmp(argv[1], "watch-x"))
     _watch_x(tk);
   else if (!strcmp(argv[1], "double-offer"))
     _double_offer(tk);
   else if (!strcmp(argv[1], "paste-offer"))
     _paste_offer(tk, EINA_FALSE);
   else if (!strcmp(argv[1], "paste-offer-focused"))
     _paste_offer(tk, EINA_TRUE);
   else if (!strcmp(argv[1], "early-map"))
     _early_map(tk);
   else
     tk_fail(tk, "unknown scenario '%s'", argv[1]);
   _x_close_wait_gone(tk);

   printf(PROG ": %s ok (display %s)\n", argv[1], disp);
   tk_disconnect(tk);
   return 0;
}
