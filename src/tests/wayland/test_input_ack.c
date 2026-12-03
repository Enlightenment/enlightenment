/* efl_input_ack_v1: a client says which input a commit reflects, and E
 * turns that into the stamp of the injected input it came from.
 *
 * Input is injected with times that wrap the 32 bit millisecond clock, each
 * event with a stamp of its own, and the stamps are read where a module
 * reads them, in a frame listener's callback. What is checked:
 *
 *   * nothing is acknowledged before the commit that carries the time has
 *     been applied, and then it is the stamp of the latest event before or
 *     the first at that time, across the wrap;
 *   * the frame that shows what the commit drew is the first to read it;
 *   * a commit that says nothing acknowledges nothing, and a time already
 *     acknowledged, or older, does not take it back, from any client;
 *   * a time older than every event, or newer than all of them, and events
 *     without a stamp;
 *   * a commit that damages nothing makes no frame, and is read with the
 *     next one;
 *   * input events sharing a millisecond: the time echoed credits the first;
 *   * commits back to back, each of a colour with an input of its own, on a
 *     window that takes long to render: no frame reads the input of a commit
 *     that it does not show;
 *   * a synchronized sub-surface is acknowledged with its parent;
 *   * the protocol errors, and the object going away in every order.
 */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

#include "e_wl_testkit.h"
#include "efl-input-ack-client-protocol.h"

#define PROG "test-input-ack"
#define APP "e.test.input.ack"
#define LISTENER 1
#define FRAMES_MAX 4096
#define IDLE_SYNCS 10

#define WIN_W 300
#define WIN_H 200
#define WIN_X 200
#define WIN_Y 150

#define COLOR_A 0xffc08020
#define COLOR_B 0xff20c060
#define COLOR_C 0xffc02060
#define COLOR_D 0xff2060c0
#define COLOR_E 0xff80c0e0
#define COLOR_F 0xffe0c080
#define COLOR_G 0xff6020a0

/* The clock of the injected events wraps between the events 10 and 20. */
#define CLOCK_BASE 0xfffffff0u

typedef struct
{
   uint64_t processed, acknowledged;
   uint32_t argb;
} Frame;

static Tk *tk;
static struct wl_test *tester;
static struct wl_shm *shm;
static struct efl_input_ack_manager_v1 *manager;
static struct efl_input_ack_v1 *ack;
static struct wl_surface *surface;
static Tk_Toplevel *top;
static uint32_t *pixels;
static struct wl_buffer *buffer;
static int win_x, win_y;

static int answered;
static unsigned int stamps_ok;
static uint64_t processed, acknowledged;
static Frame frames[FRAMES_MAX];
static int frame_count;
static uint32_t pointer_time;
static int pointer_motions;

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
_stamps_acknowledged(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
                     uint32_t ahi, uint32_t alo)
{
   acknowledged = _u64(ahi, alo);
}

static void
_frame_stamps(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
              uint32_t id __attribute__((unused)), uint32_t zone __attribute__((unused)),
              uint32_t count __attribute__((unused)),
              uint32_t phi, uint32_t plo, uint32_t argb)
{
   if (frame_count == FRAMES_MAX) tk_fail(tk, "too many frames");
   frames[frame_count].processed = _u64(phi, plo);
   frames[frame_count].argb = argb;
   frame_count++;
}

/* Comes right after the frame_stamps event of the same frame. */
static void
_frame_stamps_acknowledged(void *d __attribute__((unused)), struct wl_test *t __attribute__((unused)),
                           uint32_t id __attribute__((unused)), uint32_t zone __attribute__((unused)),
                           uint32_t ahi, uint32_t alo)
{
   frames[frame_count - 1].acknowledged = _u64(ahi, alo);
}

static const struct wl_test_listener _tester_listener =
{
   .stamps = _stamps,
   .frame_stamps = _frame_stamps,
   .stamps_acknowledged = _stamps_acknowledged,
   .frame_stamps_acknowledged = _frame_stamps_acknowledged,
};

static void
_pointer_enter(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
               uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)),
               wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)))
{
}

static void
_pointer_leave(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
               uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)))
{
}

static void
_pointer_motion(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
                uint32_t time, wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)))
{
   pointer_time = time;
   pointer_motions++;
}

static void
_pointer_button(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
                uint32_t serial __attribute__((unused)), uint32_t time __attribute__((unused)),
                uint32_t button __attribute__((unused)), uint32_t state __attribute__((unused)))
{
}

static void
_pointer_axis(void *d __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
              uint32_t time __attribute__((unused)), uint32_t axis __attribute__((unused)),
              wl_fixed_t value __attribute__((unused)))
{
}

static const struct wl_pointer_listener _pointer_listener =
{
   _pointer_enter, _pointer_leave, _pointer_motion, _pointer_button, _pointer_axis
};

/* The stamp of the event numbered k, whose time is k milliseconds after
 * CLOCK_BASE. */
static uint64_t
_stamp(int k)
{
   return 5000 + k;
}

static uint32_t
_time(int k)
{
   return CLOCK_BASE + k;
}

static void
_inject(int k, uint64_t stamp)
{
   wl_test_input_inject(tester, WL_TEST_INJECT_KIND_POINTER_MOTION,
                        win_x + 20 + (k % 40), win_y + 60, 0, _time(k),
                        stamp >> 32, stamp & 0xffffffff);
}

/* Inject the event k with its stamp, and let E dispatch it. */
static void
_event(int k)
{
   _inject(k, _stamp(k));
   tk_sync(tk);
}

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

static void
_quiesce(const char *what);

/* A window of its own that nothing covers, repainted to make a frame: a
 * commit that damages nothing the canvas draws makes none, and what it said
 * is let go with the next. */
static Tk_Toplevel *kicker;

static void
_kick(const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int mark = frame_count;

   tk_toplevel_paint(kicker, 100, 80);
   while (frame_count == mark)
     {
        tk_sync(tk);
        if (tk_now() > end) tk_fail(tk, "%s: no frame after a repaint", what);
     }
}

static void
_acknowledged_now_expect(uint64_t want, const char *what)
{
   _read();
   if (acknowledged != want)
     tk_fail(tk, "%s: acknowledged is %llu, wanted %llu", what,
             (unsigned long long)acknowledged, (unsigned long long)want);
   printf(PROG ": %s\n", what);
}

/* What E reports, once what was sent has been applied and a frame has
 * been rendered. */
static void
_acknowledged_expect(uint64_t want, const char *what)
{
   _kick(what);
   _quiesce(what);
   _read();
   if (acknowledged != want)
     tk_fail(tk, "%s: acknowledged is %llu, wanted %llu", what,
             (unsigned long long)acknowledged, (unsigned long long)want);
   printf(PROG ": %s\n", what);
}

static void
_buffer_new(void)
{
   struct wl_shm_pool *pool;
   int fd, size = WIN_W * WIN_H * 4;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(tk, "cannot make a %dx%d buffer", WIN_W, WIN_H);
   pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (pixels == MAP_FAILED) tk_fail(tk, "cannot map a buffer");
   pool = wl_shm_create_pool(shm, fd, size);
   buffer = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4,
                                      WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
}

/* Commit the window, in this colour if there is one, with a time that the
 * client says it reflects if it has one. */
static void
_commit(struct efl_input_ack_v1 *to, int with_time, int k, uint32_t colour)
{
   int i;

   if (with_time) efl_input_ack_v1_set_time(to, _time(k));
   if (colour)
     {
        for (i = 0; i < WIN_W * WIN_H; i++) pixels[i] = colour;
        wl_surface_attach(surface, buffer, 0, 0);
        wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
     }
   wl_surface_commit(surface);
}

static int _frame_find_any(int mark, int (*is)(const Frame *f, void *data), void *data);

/* Until a frame at or after mark satisfies the condition. */
static int
_frame_find(int mark, int (*is)(const Frame *f, void *data), void *data,
            const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int i;

   for (;;)
     {
        for (i = mark; i < frame_count; i++)
          if (is(&frames[i], data)) return i;
        if (tk_now() > end)
          tk_fail(tk, "%s: no such frame in %d frames since %d", what,
                  frame_count - mark, mark);
        tk_sync(tk);
     }
}

typedef struct
{
   uint64_t ack;
   uint32_t argb;
} Want;

static int
_frame_find_any(int mark, int (*is)(const Frame *f, void *data), void *data)
{
   int i;

   for (i = mark; i < frame_count; i++)
     if (is(&frames[i], data)) return 1;
   return 0;
}

static int
_is_ack(const Frame *f, void *data)
{
   return f->acknowledged == ((Want *)data)->ack;
}

static int
_is_argb(const Frame *f, void *data)
{
   return f->argb == ((Want *)data)->argb;
}

/* The commit made after mark showed itself in a frame, and that frame is
 * the first to carry its acknowledgement: not an earlier one, which would
 * claim a drawing that is not there, and not a later one. */
static void
_frame_expect(int mark, uint64_t before, uint64_t want, uint32_t colour,
              const char *what)
{
   Want w = { want, colour };
   int shown = _frame_find(mark, _is_argb, &w, what);
   int acked = _frame_find(mark, _is_ack, &w, what);
   int i;

   if (acked != shown)
     tk_fail(tk, "%s: the commit was shown by frame %d and acknowledged by "
             "frame %d", what, shown - mark, acked - mark);
   for (i = mark; i < shown; i++)
     if (frames[i].acknowledged != before)
       tk_fail(tk, "%s: frame %d, before the one that shows the commit, read "
               "%llu, wanted %llu", what, i - mark,
               (unsigned long long)frames[i].acknowledged,
               (unsigned long long)before);
   printf(PROG ": %s\n", what);
}

/* A commit that says nothing: the frame that shows it reads what was there. */
static void
_frame_same(int mark, uint64_t want, uint32_t colour, const char *what)
{
   Want w = { want, colour };
   int shown = _frame_find(mark, _is_argb, &w, what);

   if (frames[shown].acknowledged != want)
     tk_fail(tk, "%s: the frame read %llu, wanted %llu", what,
             (unsigned long long)frames[shown].acknowledged,
             (unsigned long long)want);
   printf(PROG ": %s\n", what);
}

/* Until E has stopped rendering: IDLE_SYNCS round trips with no new frame.
 * The theme animates a window being shown. */
static void
_quiesce(const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   int count = frame_count, i;

   for (;;)
     {
        for (i = 0; i < IDLE_SYNCS; i++) tk_sync(tk);
        if (frame_count == count) return;
        count = frame_count;
        if (tk_now() > end)
          tk_fail(tk, "%s: still rendering after %d seconds", what,
                  tk_wait_seconds());
     }
}

static Tk *
_client_new(struct efl_input_ack_manager_v1 **mgr)
{
   Tk *c = tk_connect(PROG);

   if (tk_global_version(c, "efl_input_ack_manager_v1") < 1)
     tk_fail(c, "no efl_input_ack_manager_v1");
   *mgr = tk_bind(c, &efl_input_ack_manager_v1_interface, 1);
   return c;
}

static void
_error_expect(Tk *c, const struct wl_interface *iface, int code,
              const char *what)
{
   const struct wl_interface *got = NULL;
   int err = tk_protocol_error(c, &got);

   if (err < 0) tk_fail(c, "%s was accepted", what);
   if ((err != code) || (got != iface))
     tk_fail(c, "%s: error %d on %s, wanted %d on %s", what, err,
             got ? got->name : "nothing", code, iface->name);
   printf(PROG ": %s is refused\n", what);
}

/* The events of the test have the times 0, 10, 20, 30 and so on, the clock
 * wrapping between 10 and 20. None has been acknowledged. */
static void
_nothing_yet(void)
{
   int k;

   for (k = 0; k <= 30; k += 10) _event(k);
   _read();
   if (processed != _stamp(30))
     tk_fail(tk, "processed is %llu", (unsigned long long)processed);
   if (acknowledged)
     tk_fail(tk, "%llu is acknowledged, nobody said anything",
             (unsigned long long)acknowledged);
   printf(PROG ": the events are processed and not acknowledged\n");
}

static void
_older_than_everything(void)
{
   int mark = frame_count;

   _commit(ack, 1, -5, COLOR_G);
   _frame_find(mark, _is_argb, &(Want){ 0, COLOR_G }, "a commit of an old time");
   _acknowledged_expect(0, "a time older than every event acknowledges nothing");
}

/* The time is the middle of two events, after the clock wrapped. */
static void
_in_the_middle(void)
{
   int mark;

   efl_input_ack_v1_set_time(ack, _time(25));
   tk_sync(tk);
   _acknowledged_expect(0, "a time set and not committed acknowledges nothing");

   mark = frame_count;
   _commit(ack, 0, 0, COLOR_B);
   _frame_expect(mark, 0, _stamp(20), COLOR_B,
                 "a time between two events, the clock wrapped, is the stamp of the "
                 "earlier, and the frame that shows the commit reads it");
}

static void
_never_back(void)
{
   int mark = frame_count;

   _commit(ack, 1, 5, COLOR_C);
   _frame_same(mark, _stamp(20), COLOR_C, "an older time does not go back");
   _acknowledged_expect(_stamp(20), "the stamp is still the later one");

   mark = frame_count;
   _commit(ack, 1, 20, COLOR_D);
   _frame_same(mark, _stamp(20), COLOR_D, "the same time again is the same stamp");
}

/* What a commit says is gone once it has been applied. */
static void
_cleared(void)
{
   int mark = frame_count;

   /* Later than every event: the latest one E has dispatched. */
   _commit(ack, 1, 1000, COLOR_E);
   _frame_expect(mark, _stamp(20), _stamp(30), COLOR_E,
                 "a time later than every event is the latest event");

   _event(40);
   mark = frame_count;
   _commit(ack, 0, 0, COLOR_F);
   _frame_same(mark, _stamp(30), COLOR_F, "a commit that says nothing acknowledges nothing");
   _acknowledged_expect(_stamp(30), "the time of an earlier commit is not said again");

   mark = frame_count;
   _commit(ack, 1, 1000, COLOR_G);
   _frame_expect(mark, _stamp(30), _stamp(40), COLOR_G, "a later time is read as soon as it is said");
}

/* An event without a stamp is no stamp to give back. */
static void
_unstamped(void)
{
   int mark;

   _event(50);
   _inject(55, 0);
   tk_sync(tk);
   mark = frame_count;
   _commit(ack, 1, 55, COLOR_A);
   _frame_expect(mark, _stamp(40), _stamp(50), COLOR_A,
                 "a time of an event without a stamp is the stamp before it");
}

/* A commit that damages nothing makes no frame: its acknowledgement is seen
 * with the next one, whatever that one is for. */
static void
_without_damage(void)
{
   int mark, count;

   _event(60);
   _quiesce("before a commit with no damage");
   count = frame_count;
   efl_input_ack_v1_set_time(ack, _time(60));
   wl_surface_commit(surface);
   _acknowledged_now_expect(_stamp(60), "a commit with no damage, and nothing to render, is acknowledged when applied");
   _quiesce("after a commit with no damage");
   if (frame_count != count)
     tk_fail(tk, "a commit that damages nothing made %d frames",
             frame_count - count);
   printf(PROG ": and makes no frame\n");

   mark = frame_count;
   _commit(ack, 0, 0, COLOR_B);
   _frame_expect(mark, _stamp(50), _stamp(60), COLOR_B,
                 "the next frame reads it");
}

/* The time of an event a client was really sent. */
static void
_real_event(void)
{
   struct wl_seat *seat = tk_bind(tk, &wl_seat_interface, 1);
   struct wl_pointer *pointer;
   int mark;

   if (!seat) tk_fail(tk, "no wl_seat");
   pointer = wl_seat_get_pointer(seat);
   wl_pointer_add_listener(pointer, &_pointer_listener, NULL);
   tk_sync(tk);
   pointer_motions = 0;
   _inject(70, _stamp(70));
   _inject(71, _stamp(71));
   tk_settle(tk);
   if (!pointer_motions)
     tk_fail(tk, "the client was sent no pointer motion");
   if (pointer_time != _time(71))
     tk_fail(tk, "the client was sent the time %u, injected %u", pointer_time,
             _time(71));
   mark = frame_count;
   efl_input_ack_v1_set_time(ack, pointer_time);
   _commit(ack, 0, 0, COLOR_C);
   _frame_expect(mark, _stamp(60), _stamp(71), COLOR_C,
                 "the time a client was sent is the stamp of that event");
   wl_pointer_destroy(pointer);
}

static void
_two_clients(void)
{
   struct efl_input_ack_manager_v1 *mgr;
   struct efl_input_ack_v1 *other_ack;
   struct wl_surface *other_surface;
   Tk_Toplevel *other_top;
   Tk *other = _client_new(&mgr);

   other_top = tk_toplevel_new(other, APP ".other", "other", 100, 80);
   tk_settle(other);
   other_surface = tk_toplevel_surface(other_top);
   other_ack = efl_input_ack_manager_v1_get_input_ack(mgr, other_surface);

   /* A client that is behind does not take it back. */
   efl_input_ack_v1_set_time(other_ack, _time(10));
   tk_toplevel_paint(other_top, 100, 80);
   tk_settle(other);
   _acknowledged_expect(_stamp(71), "a second client's older time does not go back");

   _event(80);
   efl_input_ack_v1_set_time(other_ack, _time(80));
   tk_toplevel_paint(other_top, 100, 80);
   tk_settle(other);
   _acknowledged_expect(_stamp(80), "a second client moves it forward");

   efl_input_ack_v1_set_time(ack, _time(30));
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(80), "the first client's older time does not take it back either");

   tk_toplevel_del(other_top);
   tk_disconnect(other);
}

/* Sub-surfaces: a synchronized one is applied with its parent. */
static void
_sub_surface(void)
{
   struct wl_subcompositor *subcompositor = tk_bind(tk, &wl_subcompositor_interface, 1);
   struct wl_surface *child = tk_surface_new(tk);
   struct wl_subsurface *sub;
   struct efl_input_ack_v1 *child_ack;
   struct wl_surface *child2;
   struct efl_input_ack_v1 *child2_ack;
   struct wl_subsurface *sub2;

   sub = wl_subcompositor_get_subsurface(subcompositor, child, surface);
   child_ack = efl_input_ack_manager_v1_get_input_ack(manager, child);
   tk_settle(tk);

   _event(90);
   efl_input_ack_v1_set_time(child_ack, _time(90));
   tk_surface_paint(tk, child, 40, 40);
   tk_settle(tk);
   _acknowledged_expect(_stamp(80), "a synchronized sub-surface is not acknowledged by its own commit");
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(90), "it is acknowledged by the commit of its parent");

   /* What was said in an earlier commit is kept by the cache. */
   _event(110);
   _event(120);
   efl_input_ack_v1_set_time(child_ack, _time(110));
   tk_surface_paint(tk, child, 40, 40);
   wl_surface_commit(child);
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(110), "a commit of a sub-surface that says nothing keeps what the one "
                        "before it said");

   efl_input_ack_v1_set_time(child_ack, _time(110));
   tk_surface_paint(tk, child, 40, 40);
   efl_input_ack_v1_set_time(child_ack, _time(120));
   wl_surface_commit(child);
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(120), "the last time said before the parent commits wins");

   /* A surface that is gone takes what it had cached with it. */
   _event(130);
   child2 = tk_surface_new(tk);
   sub2 = wl_subcompositor_get_subsurface(subcompositor, child2, surface);
   child2_ack = efl_input_ack_manager_v1_get_input_ack(manager, child2);
   efl_input_ack_v1_set_time(child2_ack, _time(130));
   tk_surface_paint(tk, child2, 40, 40);
   tk_settle(tk);
   wl_subsurface_destroy(sub2);
   wl_surface_destroy(child2);
   tk_settle(tk);
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(120), "a sub-surface destroyed before its parent commits is not acknowledged");

   /* Desynchronized, it is applied by its own commit. */
   wl_subsurface_set_desync(sub);
   _event(140);
   efl_input_ack_v1_set_time(child_ack, _time(140));
   tk_surface_paint(tk, child, 40, 40);
   tk_settle(tk);
   _acknowledged_expect(_stamp(140), "a desynchronized sub-surface is acknowledged by its own commit");

   wl_subsurface_destroy(sub);
   efl_input_ack_v1_destroy(child_ack);
   wl_surface_destroy(child);
   tk_settle(tk);
}

/* The object going away, in every order. */
static void
_destroying(void)
{
   struct efl_input_ack_v1 *again;

   /* A time set and not committed goes with the object. */
   _event(150);
   efl_input_ack_v1_set_time(ack, _time(150));
   efl_input_ack_v1_destroy(ack);
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(140), "a time set and not committed is dropped with the object");

   /* The surface has room for another, which works. */
   again = efl_input_ack_manager_v1_get_input_ack(manager, surface);
   efl_input_ack_v1_set_time(again, _time(150));
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(150), "a new object on the surface works");

   /* What a commit said is not taken back. */
   _event(160);
   efl_input_ack_v1_set_time(again, _time(160));
   wl_surface_commit(surface);
   efl_input_ack_v1_destroy(again);
   tk_settle(tk);
   _acknowledged_expect(_stamp(160), "destroying the object after the commit takes nothing back");

   /* Neither does the manager going first. */
   again = efl_input_ack_manager_v1_get_input_ack(manager, surface);
   efl_input_ack_manager_v1_destroy(manager);
   _event(170);
   efl_input_ack_v1_set_time(again, _time(170));
   wl_surface_commit(surface);
   tk_settle(tk);
   _acknowledged_expect(_stamp(170), "an object still works after its manager was destroyed");
   ack = again;
}

/* A client cannot have seen an event E has not dispatched yet. Here the
 * commit follows the injection in the same batch of requests, so it is
 * applied first: the time is credited to the events before that one, and
 * said again once it is dispatched, it is credited to it. */
static void
_not_yet_dispatched(void)
{
   int mark = frame_count;

   _inject(180, _stamp(180));
   efl_input_ack_v1_set_time(ack, _time(180));
   _commit(ack, 0, 0, COLOR_D);
   _frame_same(mark, _stamp(170), COLOR_D,
               "a time of an event not dispatched yet is not credited to it");
   mark = frame_count;
   _commit(ack, 1, 180, COLOR_E);
   _frame_expect(mark, _stamp(170), _stamp(180), COLOR_E,
                 "and is once it has been");
}

#define BURST_STAMP 100000

/* E remembers the last 1024 stamped events. More than that, posted before
 * the first is dispatched, which takes one call as the socket never delivers
 * so many at once, forgets the oldest: a time that names one of them
 * acknowledges nothing, and one that names a remembered event still works. */
static void
_overflow(void)
{
   int mark = frame_count;

   wl_test_input_burst(tester, 1100, 150, 150, _time(5000), 1, 0, BURST_STAMP);
   tk_sync(tk);
   _commit(ack, 1, 5000, COLOR_F);
   _frame_same(mark, _stamp(180), COLOR_F,
               "a time older than the events E remembers acknowledges nothing");

   mark = frame_count;
   _commit(ack, 1, 5100, COLOR_G);
   _frame_expect(mark, _stamp(180), BURST_STAMP + 100, COLOR_G,
                 "a time inside the events E remembers still does");

   mark = frame_count;
   _commit(ack, 1, 9000, COLOR_A);
   _frame_expect(mark, BURST_STAMP + 100, BURST_STAMP + 1099, COLOR_A,
                 "and the last event is still the last");
}

/* Events injected in the same millisecond cannot be told apart by the time a
 * client echoes: of those it may only have seen the first. The one credited
 * is the earliest, and the others once a later time is echoed. */
static void
_same_millisecond(void)
{
   int mark;

   _event(7000);
   _inject(7010, _stamp(7010));
   _inject(7010, _stamp(7010) + 1);
   _inject(7010, _stamp(7010) + 2);
   tk_sync(tk);

   mark = frame_count;
   _commit(ack, 1, 7010, COLOR_B);
   _frame_expect(mark, BURST_STAMP + 1099, _stamp(7010), COLOR_B,
                 "a time shared by three events acknowledges the first");

   mark = frame_count;
   _commit(ack, 1, 7011, COLOR_C);
   _frame_expect(mark, _stamp(7010), _stamp(7010) + 2, COLOR_C,
                 "and the last of them once a later time is echoed");

   /* The earliest of the same time, with one before and one after it. */
   _inject(7020, _stamp(7020));
   _inject(7030, _stamp(7030));
   _inject(7030, _stamp(7030) + 1);
   _inject(7040, _stamp(7040));
   tk_sync(tk);
   mark = frame_count;
   _commit(ack, 1, 7030, COLOR_D);
   _frame_expect(mark, _stamp(7010) + 2, _stamp(7030), COLOR_D,
                 "a time shared by two events, with others around, acknowledges the first");
}

/* A render made from a request, as a screenshot is, happens before E has
 * updated the client that committed in the same batch of requests: its
 * content is not in the frame, and so its acknowledgement must not be. */
static int
_is_not_ack_of(const Frame *f, void *data)
{
   return (f->acknowledged == ((Want *)data)->ack) &&
     (f->argb != ((Want *)data)->argb);
}

/* A buffer of its own, in this colour: E shows what a client attaches only
 * once it has pushed it to the canvas, where a buffer repainted in place
 * would show at once. */
static struct wl_buffer *
_buffer_of(uint32_t colour)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *b;
   uint32_t *data;
   int fd, size = WIN_W * WIN_H * 4, p;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(tk, "cannot make a %dx%d buffer", WIN_W, WIN_H);
   data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (data == MAP_FAILED) tk_fail(tk, "cannot map a buffer");
   for (p = 0; p < WIN_W * WIN_H; p++) data[p] = colour;
   munmap(data, size);
   pool = wl_shm_create_pool(shm, fd, size);
   b = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4,
                                 WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   return b;
}

static void
_manual_render(void)
{
   int mark = frame_count, k = 7500;
   double end;

   _event(k);
   efl_input_ack_v1_set_time(ack, _time(k));
   wl_surface_attach(surface, _buffer_of(COLOR_E), 0, 0);
   wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
   wl_surface_commit(surface);
   wl_test_render_now(tester);
   _frame_find(mark, _is_argb, &(Want){ 0, COLOR_E }, "the render of the commit");
   end = tk_now() + tk_wait_seconds();
   while ((!_frame_find_any(mark, _is_ack, &(Want){ _stamp(k), 0 })) &&
          (tk_now() < end))
     tk_sync(tk);
   if (_frame_find_any(mark, _is_not_ack_of, &(Want){ _stamp(k), COLOR_E }))
     tk_fail(tk, "a render made before E updated the client read the "
             "acknowledgement without the content");
   _frame_expect(mark, _stamp(7030), _stamp(k), COLOR_E,
                 "the content is shown by the frame that reads the acknowledgement");
}

/* A client that goes away while E holds what it acknowledged: nothing is
 * read from it afterwards, and E does not touch the client it freed. */
static void
_gone_while_held(void)
{
   struct efl_input_ack_manager_v1 *mgr;
   struct efl_input_ack_v1 *gone_ack;
   Tk_Toplevel *t;
   uint64_t before;
   int i;
   Tk *c = _client_new(&mgr);

   t = tk_toplevel_new(c, APP ".gone", "gone", 100, 80);
   tk_settle(c);
   gone_ack = efl_input_ack_manager_v1_get_input_ack(mgr, tk_toplevel_surface(t));
   _read();
   before = acknowledged;
   _event(8000);
   efl_input_ack_v1_set_time(gone_ack, _time(8000));
   tk_toplevel_paint(t, 100, 80);
   tk_toplevel_del(t);
   for (i = 0; i < 3; i++) _kick("a client that went away");
   _acknowledged_expect(before, "what a client that went away had acknowledged is dropped");
   tk_disconnect(c);
}

/* A commit and the input it reflects, over and over without waiting for a
 * frame: each commit has its own colour, an input event of its own and its
 * time. Frames are rendered in the background and come late, so a frame can
 * be told after several commits were handled, and what it reads must not be
 * ahead of what it shows. */
#define BACK_COMMITS 12
#define BACK_ROUNDS 10
#define BACK_SPACING 0.004

static struct wl_buffer *back_buffers[BACK_COMMITS];

static uint32_t
_back_colour(int i)
{
   return 0xff000000 | ((uint32_t)(i + 1) * 0x050a0f);
}

static void
_back_buffers_new(int w, int h)
{
   struct wl_shm_pool *pool;
   uint32_t *data;
   int i, fd, size = w * h * 4, p;

   for (i = 0; i < BACK_COMMITS; i++)
     {
        fd = memfd_create(PROG, MFD_CLOEXEC);
        if ((fd < 0) || (ftruncate(fd, size) < 0))
          tk_fail(tk, "cannot make a %dx%d buffer", w, h);
        data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (data == MAP_FAILED) tk_fail(tk, "cannot map a buffer");
        for (p = 0; p < w * h; p++) data[p] = _back_colour(i);
        munmap(data, size);
        pool = wl_shm_create_pool(shm, fd, size);
        back_buffers[i] = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                                    WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        close(fd);
     }
}

/* Which commit this colour is of, and which this stamp is the input of:
 * both 0 for none, and the order of the commits otherwise. */
static int
_back_index_of_colour(uint32_t argb)
{
   int i;

   for (i = 0; i < BACK_COMMITS; i++)
     if (argb == _back_colour(i)) return i + 1;
   return 0;
}

static int
_back_index_of_stamp(uint64_t stamp, int base)
{
   int i;

   for (i = 0; i < BACK_COMMITS; i++)
     if (stamp == _stamp(base + i)) return i + 1;
   return 0;
}

/* Let the compositor run, with round trips, for this long in seconds, so that
 * the commits are spread over several frames. Not a wait for anything: the
 * test would pass at any speed, and only see less. */
static void
_spin(double seconds)
{
   double end = tk_now() + seconds;

   while (tk_now() < end) tk_sync(tk);
}

static void
_back_to_back(void)
{
   struct efl_input_ack_v1 *heavy_ack;
   struct wl_surface *heavy_surface;
   Tk_Toplevel *heavy;
   double end;
   int round, i, k, n, w = 0, h = 0;
   int mark;
   uint64_t last;

   /* A full screen window, so that a frame takes long enough to render for
    * the commits that follow to be handled before it is told. */
   heavy = tk_toplevel_new(tk, APP ".heavy", "heavy", WIN_W, WIN_H);
   heavy_surface = tk_toplevel_surface(heavy);
   /* The manager of the test was destroyed in _destroying(). */
   heavy_ack = efl_input_ack_manager_v1_get_input_ack
     (tk_bind(tk, &efl_input_ack_manager_v1_interface, 1), heavy_surface);
   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(heavy), NULL);
   end = tk_now() + tk_wait_seconds();
   while ((w < 800) || (h < 600))
     {
        tk_sync(tk);
        tk_toplevel_configured(heavy, &w, &h, NULL);
        if (tk_now() > end) tk_fail(tk, "the window never went fullscreen");
     }
   _back_buffers_new(w, h);
   mark = frame_count;
   wl_surface_attach(heavy_surface, back_buffers[0], 0, 0);
   wl_surface_damage(heavy_surface, 0, 0, w, h);
   wl_surface_commit(heavy_surface);
   _frame_find(mark, _is_argb, &(Want){ 0, _back_colour(0) },
               "showing the full screen window");
   _quiesce("showing the full screen window");
   for (round = 0; round < BACK_ROUNDS; round++)
     {
        mark = frame_count;
        for (i = 0; i < BACK_COMMITS; i++)
          {
             k = 20000 + (round * 100) + i;
             _event(k);
             efl_input_ack_v1_set_time(heavy_ack, _time(k));
             wl_surface_attach(heavy_surface, back_buffers[i], 0, 0);
             wl_surface_damage(heavy_surface, 0, 0, w, h);
             wl_surface_commit(heavy_surface);
             _spin(BACK_SPACING);
          }
        last = _stamp(20000 + (round * 100) + BACK_COMMITS - 1);
        for (;;)
          {
             double end = tk_now() + tk_wait_seconds();

             while ((frame_count == mark) ||
                    (frames[frame_count - 1].acknowledged != last))
               {
                  tk_sync(tk);
                  if (tk_now() > end)
                    tk_fail(tk, "round %d: the last commit was never acknowledged", round);
               }
             break;
          }
        for (n = mark; n < frame_count; n++)
          {
             int shown = _back_index_of_colour(frames[n].argb);
             int said = _back_index_of_stamp(frames[n].acknowledged,
                                             20000 + (round * 100));

             if (said > shown)
               tk_fail(tk, "round %d, frame %d of %d: it reads the input of the "
                       "commit %d, and shows the commit %d", round, n - mark,
                       frame_count - mark, said, shown);
          }
        if (_back_index_of_colour(frames[frame_count - 1].argb) != BACK_COMMITS)
          tk_fail(tk, "round %d: the last frame shows the commit %d", round,
                  _back_index_of_colour(frames[frame_count - 1].argb));
        _quiesce("after a round of commits");
     }
   tk_toplevel_del(heavy);
   printf(PROG ": no frame reads the input of a commit it does not show\n");
}

/* The object outlives the surface. */
static void
_outliving(void)
{
   struct efl_input_ack_manager_v1 *mgr;
   struct efl_input_ack_v1 *dead;
   Tk_Toplevel *t;
   Tk *c = _client_new(&mgr);

   t = tk_toplevel_new(c, APP ".outliving", "outliving", 100, 80);
   tk_settle(c);
   dead = efl_input_ack_manager_v1_get_input_ack(mgr, tk_toplevel_surface(t));
   efl_input_ack_v1_set_time(dead, 0);
   tk_toplevel_del(t);
   tk_sync(c);
   efl_input_ack_v1_set_time(dead, _time(10));
   efl_input_ack_v1_destroy(dead);
   if (tk_protocol_error(c, NULL) >= 0)
     tk_fail(c, "an object that outlived its surface was refused");
   tk_sync(c);
   printf(PROG ": an object outliving its surface is inert\n");
   tk_disconnect(c);
}

static void
_second_object(void)
{
   struct efl_input_ack_manager_v1 *mgr;
   Tk_Toplevel *t;
   Tk *c = _client_new(&mgr);

   t = tk_toplevel_new(c, APP ".second", "second", 100, 80);
   tk_settle(c);
   efl_input_ack_manager_v1_get_input_ack(mgr, tk_toplevel_surface(t));
   efl_input_ack_manager_v1_get_input_ack(mgr, tk_toplevel_surface(t));
   _error_expect(c, &efl_input_ack_manager_v1_interface,
                 EFL_INPUT_ACK_MANAGER_V1_ERROR_ALREADY_CONSTRUCTED,
                 "a second object on one surface");
   tk_disconnect(c);
}

int
main(void)
{
   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 19);
   if (!tester) tk_fail(tk, "no wl_test version 19");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!shm) tk_fail(tk, "no wl_shm");
   if (tk_global_version(tk, "efl_input_ack_manager_v1") < 1)
     tk_fail(tk, "no efl_input_ack_manager_v1");
   manager = tk_bind(tk, &efl_input_ack_manager_v1_interface, 1);

   top = tk_toplevel_new(tk, APP, "input ack", WIN_W, WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(tester, surface, WIN_X, WIN_Y);
   tk_settle(tk);
   tk_surface_geometry(tk, surface, &win_x, &win_y, NULL, NULL);
   ack = efl_input_ack_manager_v1_get_input_ack(manager, surface);
   kicker = tk_toplevel_new(tk, APP ".kick", "kick", 100, 80);
   wl_test_move_surface(tester, tk_toplevel_surface(kicker), 900, 50);
   tk_settle(tk);
   _buffer_new();
   wl_test_frame_listen(tester, LISTENER, 0, win_x + 100, win_y + 100);
   wl_test_frame_stamps_watch(tester, LISTENER);
   tk_sync(tk);
   _commit(ack, 0, 0, COLOR_A);
   _quiesce("showing the window");

   _nothing_yet();
   _older_than_everything();
   _in_the_middle();
   _never_back();
   _cleared();
   _unstamped();
   _without_damage();
   _real_event();
   _two_clients();
   _sub_surface();
   _destroying();
   _not_yet_dispatched();
   _overflow();
   _same_millisecond();
   _manual_render();
   _gone_while_held();
   _back_to_back();
   _outliving();
   _second_object();

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
