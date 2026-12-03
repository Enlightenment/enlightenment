/* The stamp of an injected input comes back once E has dealt with it:
 *
 *   * "processed" moves to the stamp of the latest injected event E has
 *     dispatched, for every kind of input, with no client involved;
 *   * an event with no stamp, and one E drops, do not move it;
 *   * what a frame listener reads in its callback is that value as it is at
 *     the frame, and never goes back.
 *
 * Stamps only ever grow in this test, so that "moved forward" can be told
 * from "changed". */
#include <stdio.h>
#include <string.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"

#define PROG "test-input-stamps"
#define APP "e.test.input.stamps"
#define LISTENER 1
#define FRAMES_MAX 4096

static Tk *tk;
static struct wl_test *tester;
static uint64_t next_stamp = 1000;

static int answered;
static unsigned int stamps_ok;
static uint64_t processed;
static int trap_answered;
static uint64_t trap_processed;

static uint64_t frames[FRAMES_MAX];
static int frame_count;

static uint64_t
_u64(uint32_t hi, uint32_t lo)
{
   return ((uint64_t)hi << 32) | lo;
}

static void
_stamps(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
        uint32_t ok, uint32_t phi, uint32_t plo)
{
   stamps_ok = ok;
   processed = _u64(phi, plo);
   answered = 1;
}

static void
_trap_stamps(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
             uint32_t phi, uint32_t plo)
{
   trap_processed = _u64(phi, plo);
   trap_answered = 1;
}

static void
_frame_stamps(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
              uint32_t id __attribute__((unused)), uint32_t zone __attribute__((unused)),
              uint32_t count __attribute__((unused)),
              uint32_t phi, uint32_t plo, uint32_t argb __attribute__((unused)))
{
   if (frame_count == FRAMES_MAX) tk_fail(tk, "too many frames");
   frames[frame_count++] = _u64(phi, plo);
}

static void
_acknowledged(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
             uint32_t hi __attribute__((unused)), uint32_t lo __attribute__((unused)))
{
}

static void
_frame_acknowledged(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
                    uint32_t id __attribute__((unused)), uint32_t zone __attribute__((unused)),
                    uint32_t hi __attribute__((unused)), uint32_t lo __attribute__((unused)))
{
}

static const struct wl_test_listener _tester_listener =
{
   .stamps = _stamps,
   .frame_stamps = _frame_stamps,
   .trap_stamps = _trap_stamps,
   .stamps_acknowledged = _acknowledged,
   .frame_stamps_acknowledged = _frame_acknowledged,
};

static void
_inject(unsigned int kind, int a, int b, int c, uint64_t stamp)
{
   wl_test_input_inject(tester, kind, a, b, c, (uint32_t)next_stamp,
                        stamp >> 32, stamp & 0xffffffff);
}

/* What E reports once what was posted has been dispatched: the answer to a
 * sync comes after it. */
static void
_read(void)
{
   tk_sync(tk);
   answered = 0;
   wl_test_get_stamps(tester);
   tk_sync(tk);
   if (!answered) tk_fail(tk, "no answer to get_stamps");
   if (!stamps_ok) tk_fail(tk, "e_comp_wl_input_stamps_get() failed");
}

/* The answer to get_stamps, sent right after the requests before it, so
 * before E has dispatched the events they posted. */
static void
_peek(void)
{
   answered = 0;
   wl_test_get_stamps(tester);
   tk_sync(tk);
   if (!answered) tk_fail(tk, "no answer to get_stamps");
}

static void
_processed_expect(uint64_t want, const char *what)
{
   _read();
   if (processed != want)
     tk_fail(tk, "%s: processed is %llu, wanted %llu", what,
             (unsigned long long)processed, (unsigned long long)want);
   printf(PROG ": %s\n", what);
}

static uint64_t
_stamp_new(void)
{
   return ++next_stamp;
}

static void
_kinds(void)
{
   static const struct
   {
      unsigned int kind;
      int a, b, c;
      const char *name;
   } events[] =
     {
        { WL_TEST_INJECT_KIND_POINTER_MOTION, 300, 200, 0, "a pointer motion" },
        { WL_TEST_INJECT_KIND_POINTER_BUTTON, BTN_LEFT, 1, 0, "a button press" },
        { WL_TEST_INJECT_KIND_POINTER_BUTTON, BTN_LEFT, 0, 0, "a button release" },
        { WL_TEST_INJECT_KIND_POINTER_AXIS, 0, 2, 0, "a wheel" },
        { WL_TEST_INJECT_KIND_KEY, KEY_A, 1, 0, "a key press" },
        { WL_TEST_INJECT_KIND_KEY, KEY_A, 0, 0, "a key release" },
        { WL_TEST_INJECT_KIND_TOUCH_DOWN, 1, 310, 210, "a touch down" },
        { WL_TEST_INJECT_KIND_TOUCH_MOVE, 1, 320, 220, "a touch move" },
        { WL_TEST_INJECT_KIND_TOUCH_UP, 1, 0, 0, "a touch up" },
     };
   unsigned int i;
   uint64_t stamp;
   char what[64];

   for (i = 0; i < sizeof(events) / sizeof(events[0]); i++)
     {
        stamp = _stamp_new();
        _inject(events[i].kind, events[i].a, events[i].b, events[i].c, stamp);
        snprintf(what, sizeof(what), "%s is processed", events[i].name);
        _processed_expect(stamp, what);
     }
}

/* Posted is not dispatched: E has not dealt with an event until its handlers
 * have run, and a stamp reported earlier would be a promise it has not kept. */
static void
_not_before_dispatch(void)
{
   uint64_t before, stamp;

   _read();
   before = processed;
   stamp = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 90, 100, 0, stamp);
   _peek();
   if (processed != before)
     tk_fail(tk, "processed is %llu with the event only posted, was %llu",
             (unsigned long long)processed, (unsigned long long)before);
   _processed_expect(stamp, "an event is processed once dispatched, not when posted");
}

static void
_batch(void)
{
   uint64_t first = _stamp_new(), last;

   /* All handled by E before the first of them is dispatched. */
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 100, 100, 0, first);
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 110, 100, 0, _stamp_new());
   last = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 120, 100, 0, last);
   _processed_expect(last, "the last of three events posted together is processed");
}

static void
_unstamped(void)
{
   uint64_t stamp = _stamp_new();

   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 130, 100, 0, stamp);
   _processed_expect(stamp, "a stamped motion");
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 140, 100, 0, 0);
   _processed_expect(stamp, "an event with the stamp 0 changes nothing");
   _inject(WL_TEST_INJECT_KIND_KEY, KEY_C, 1, 0, 0);
   _inject(WL_TEST_INJECT_KIND_KEY, KEY_C, 0, 0, 0);
   _processed_expect(stamp, "unstamped keys change nothing");
}

static void
_dropped(void)
{
   uint64_t down = _stamp_new(), repeat, up, again;

   _inject(WL_TEST_INJECT_KIND_KEY, KEY_B, 1, 0, down);
   _processed_expect(down, "a key press");
   repeat = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_KEY, KEY_B, 1, 0, repeat);
   _processed_expect(down, "a press of a key that is down is dropped, its stamp is not reported");
   up = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_KEY, KEY_B, 0, 0, up);
   _processed_expect(up, "a key release");
   again = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_KEY, KEY_B, 0, 0, again);
   _processed_expect(up, "a release of a key that is up is dropped");
   _inject(WL_TEST_INJECT_KIND_KEY, 0xfff0, 1, 0, _stamp_new());
   _processed_expect(up, "a key that the keymap does not have is dropped");
   _inject(WL_TEST_INJECT_KIND_TOUCH_MOVE, 7, 1, 1, _stamp_new());
   _inject(WL_TEST_INJECT_KIND_TOUCH_UP, 7, 0, 0, _stamp_new());
   _processed_expect(up, "a touch that is not down is dropped");

   /* The dropped events must not have shifted what comes after them. */
   again = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 150, 100, 0, again);
   _processed_expect(again, "an event after dropped ones is processed");
}

/* More events than E remembers, posted before the first is dispatched: the
 * oldest stamps are forgotten, and the last must still be the one reported. */
static void
_flood(void)
{
   uint64_t last = 0;
   int i;

   for (i = 0; i < 3000; i++)
     {
        last = _stamp_new();
        _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 200 + (i % 50), 100, 0, last);
     }
   _processed_expect(last, "the last of three thousand events posted together is processed");
   last = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 201, 101, 0, last);
   _processed_expect(last, "an event after the flood is processed");
}

/* Until a frame has been told the stamp, with nothing but the pointer
 * having moved. */
static void
_frame_wait(uint64_t want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int i;

   for (;;)
     {
        for (i = 0; i < frame_count; i++)
          if (frames[i] == want) return;
        if (tk_now() > end)
          tk_fail(tk, "%s: no frame was told %llu in %d frames", what,
                  (unsigned long long)want, frame_count);
        tk_sync(tk);
     }
}

/* More events than E remembers, in one call so that none is dispatched
 * before the last is posted. The ones that do not fit are forgotten, and
 * the last must still be the one reported. */
static void
_burst(void)
{
   uint64_t before, first = next_stamp + 1;

   _read();
   before = processed;
   next_stamp += 2500;
   /* The event 800 is dispatched while the ones E kept are not, and its slot
    * is that of one of them. */
   trap_answered = 0;
   wl_test_event_trap(tester, 1, 100800);
   wl_test_input_burst(tester, 2500, 120, 120, 100000, 1, first >> 32,
                       first & 0xffffffff);
   _read();
   if (!trap_answered) tk_fail(tk, "the trap was never reached");
   if (trap_processed != before)
     tk_fail(tk, "processed was %llu when a forgotten event was dispatched, "
             "wanted %llu", (unsigned long long)trap_processed,
             (unsigned long long)before);
   printf(PROG ": an event that was forgotten does not mark one that was kept\n");
   _processed_expect(first + 2499, "the last of 2500 events posted by one call is processed");
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 121, 121, 0, _stamp_new());
   _processed_expect(next_stamp, "an event after the burst is processed");
}

/* An event that an ecore filter rejects is never dispatched, and ecore
 * frees it all the same: it counts as processed. Ecore frees it in its turn,
 * so this does not reach what E does if one is freed ahead of the events
 * before it, which it handles by the slot of the event, and is not tested. */
static void
_filtered(void)
{
   uint64_t a = _stamp_new(), b = _stamp_new(), c = _stamp_new();

   wl_test_event_trap(tester, 700002, 0);
   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_POINTER_MOTION, 130, 130, 0,
                        700000, a >> 32, a & 0xffffffff);
   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_POINTER_MOTION, 131, 130, 0,
                        700001, b >> 32, b & 0xffffffff);
   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_POINTER_MOTION, 132, 130, 0,
                        700002, c >> 32, c & 0xffffffff);
   _processed_expect(c, "an event that a filter rejects is processed");
}

static void
_frames_check(void)
{
   uint64_t before;
   int i;

   /* Whatever E reports at a frame is what it has dispatched by then, in
    * order: never ahead of what a later read says, never going back. */
   _read();
   before = processed;
   for (i = 0; i < frame_count; i++)
     {
        if (frames[i] > before)
          tk_fail(tk, "frame %d was told %llu, ahead of %llu", i,
                  (unsigned long long)frames[i], (unsigned long long)before);
        if ((i > 0) && (frames[i] < frames[i - 1]))
          tk_fail(tk, "frame %d was told %llu, after %llu", i,
                  (unsigned long long)frames[i],
                  (unsigned long long)frames[i - 1]);
     }
   printf(PROG ": %d frames were told stamps in order\n", frame_count);
}

static void
_frames(Tk_Toplevel *top)
{
   uint64_t stamp = _stamp_new();

   /* A frame that a client's commit causes. */
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 160, 100, 0, stamp);
   _read();
   tk_toplevel_paint(top, 220, 160);
   _frame_wait(stamp, "a commit after the input");
   printf(PROG ": a frame for a client commit reads the stamp\n");

   /* One that nobody asks for: E draws the pointer moving. */
   stamp = _stamp_new();
   _inject(WL_TEST_INJECT_KIND_POINTER_MOTION, 400, 300, 0, stamp);
   _frame_wait(stamp, "a pointer motion alone");
   printf(PROG ": a frame for the pointer moving reads the stamp\n");
   _frames_check();
}

int
main(void)
{
   Tk_Toplevel *top;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 19);
   if (!tester) tk_fail(tk, "no wl_test version 19");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   top = tk_toplevel_new(tk, APP, "input stamps", 200, 150);
   tk_settle(tk);

   _read();
   if (processed)
     tk_fail(tk, "stamp %llu before any input", (unsigned long long)processed);
   wl_test_frame_listen(tester, LISTENER, 0, 0, 0);
   wl_test_frame_stamps_watch(tester, LISTENER);
   tk_sync(tk);

   _kinds();
   _not_before_dispatch();
   _batch();
   _unstamped();
   _dropped();
   _flood();
   _burst();
   _filtered();
   _frames(top);

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
