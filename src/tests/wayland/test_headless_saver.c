/* With a frame listener attached, E stops rendering once the screensaver
 * is on, whatever the client commits, and starts again when input
 * arrives through the injectors a remote desktop server uses: the frames
 * then show the latest content. */
#define _GNU_SOURCE 1
#include <linux/input-event-codes.h>
#include "e_wl_framekit.h"

#define PROG "test-headless-saver"
#define APP_ID "e.test.headless-saver"
#define WIN_W 400
#define WIN_H 300
#define WIN_X 200
#define WIN_Y 150
#define TIMEOUT 1
/* E freezes its canvas a second after the screensaver's fade ends, on a
 * timer: a commit is not drawn only from then on. */
#define SETTLE_MSEC 150
#define FROZEN_COMMITS 3

typedef struct
{
   struct wl_surface *surface;
   Fk_Buffer buffer;
   unsigned int seed;
   unsigned int latest;
} Saver;

static Fk fk;
static Saver saver;

static int
_saver_get(void)
{
   fk.saver = -1;
   wl_test_get_screensaver(fk.tester);
   tk_sync(fk.tk);
   if (fk.saver < 0) tk_fail(fk.tk, "no answer to get_screensaver");
   return fk.saver;
}

static void
_saver_wait(int on, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (_saver_get() != on)
     {
        if (tk_now() > end)
          tk_fail(fk.tk, "screensaver still %s: %s", on ? "off" : "on", what);
        fk_pause(50);
     }
}

static void
_commit(void)
{
   saver.latest = fk_colour_next(&saver.seed);
   fk_paint(saver.surface, &saver.buffer, saver.latest);
}

/* Whether E renders a frame within a moment. There is no event for a frame
 * that never comes. */
static int
_rendered_within(unsigned int count, int msec)
{
   double end = tk_now() + (msec / 1000.0);

   for (;;)
     {
        fk_frames_get(&fk, 1);
        if (fk.count != count) return 1;
        if (tk_now() > end) return 0;
        fk_pause(10);
     }
}

/* A commit E does not render, with the screensaver on. While it fades the
 * screen the frames show a dimmed picture, so what counts is whether a
 * frame comes, not what is in it. */
static int
_commit_rendered(void)
{
   unsigned int count;

   fk_frames_get(&fk, 1);
   count = fk.count;
   _commit();
   return _rendered_within(count, SETTLE_MSEC);
}

/* Keep committing until FROZEN_COMMITS in a row are not rendered. A frame
 * starts the count again: a commit drawn late is the canvas not frozen
 * yet. A build that never freezes is caught at the deadline. */
static void
_frozen_wait(const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int quiet = 0;

   _saver_wait(1, what);
   while (quiet < FROZEN_COMMITS)
     {
        if (_commit_rendered()) quiet = 0;
        else quiet++;
        if ((quiet < FROZEN_COMMITS) && (tk_now() > end))
          tk_fail(fk.tk, "%s: still rendering %d seconds after the "
                  "screensaver came on", what, tk_wait_seconds());
     }
}

/* The screensaver is on: commits are not drawn, and do not wake it. */
static void
_frozen_check(const char *what)
{
   int i;

   for (i = 0; i < 3; i++)
     if (_commit_rendered())
       tk_fail(fk.tk, "%s: a commit was drawn with the screensaver on", what);
   if (!_saver_get())
     tk_fail(fk.tk, "%s: client commits woke the screensaver", what);
}

/* Input has woken E: the frames show what the client committed while it
 * was frozen. */
static void
_woken_check(const char *what)
{
   _saver_wait(0, what);
   fk_argb_wait(&fk, 1, saver.latest, what);
}

int
main(void)
{
   Tk_Toplevel *top;
   int x, y;

   fk.tk = tk_connect(PROG);
   fk_init(&fk, fk.tk);
   top = tk_toplevel_new(fk.tk, APP_ID, "saver", WIN_W, WIN_H);
   saver.surface = tk_toplevel_surface(top);
   wl_test_move_surface(fk.tester, saver.surface, WIN_X, WIN_Y);
   tk_settle(fk.tk);
   tk_surface_geometry(fk.tk, saver.surface, &x, &y, NULL, NULL);

   fk_buffer_new(&fk, &saver.buffer, WIN_W, WIN_H, WL_SHM_FORMAT_XRGB8888);
   fk_listen(&fk, 1, x + (WIN_W / 2), y + (WIN_H / 2));
   _commit();
   fk_argb_wait(&fk, 1, saver.latest, "before the screensaver");

   wl_test_screensaver_configure(fk.tester, TIMEOUT);
   _frozen_wait("the screensaver comes on");
   _frozen_check("the screensaver comes on");

   tk_pointer_move(fk.tk, 1, 0);
   _woken_check("a pointer motion");

   _frozen_wait("the screensaver comes on again");
   _frozen_check("the screensaver comes on again");
   wl_test_key_code(fk.tester, KEY_LEFTSHIFT, 1);
   tk_sync(fk.tk);
   _woken_check("a key press");
   wl_test_key_code(fk.tester, KEY_LEFTSHIFT, 0);
   tk_sync(fk.tk);

   tk_toplevel_del(top);
   tk_disconnect(fk.tk);
   printf(PROG ": ok\n");
   return 0;
}
