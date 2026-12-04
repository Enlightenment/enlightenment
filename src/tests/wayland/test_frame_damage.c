/* What a frame listener is told of the frames, with no pixel to read: how
 * many there are, and the damage. The listener cannot read the pixels of a
 * frame of the E that is a window of another compositor, which is what the
 * frame listener tests do, so this is what can be checked there.
 *
 * The first frame a listener is told of damages the whole zone, which is
 * the output, whenever the listener was added; after it, a patch repainted
 * alone is damaged, within the zone, and nothing is told while nothing
 * changes. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include "e_wl_testkit.h"

#define PROG "test-frame-damage"
#define APP_ID "e.test.frame-damage"
#define WIN_W 200
#define WIN_H 150
#define WIN_X 120
#define WIN_Y 80
#define PATCH_X 50
#define PATCH_Y 40
#define PATCH_W 40
#define PATCH_H 30
#define IDLE_SYNCS 10

typedef struct
{
   int x, y, w, h;
} Rect;

static Tk *tk;
static struct wl_test *tester;
static struct wl_surface *surface;
static struct wl_buffer *buffer;
static uint32_t *pixels;
static int win_x, win_y;
static int output_w, output_h;
static unsigned int count;
static Rect damage;
static int answered;

static Rect
_union(Rect a, Rect b)
{
   int right, bottom;

   if (!a.w) return b;
   if (!b.w) return a;
   right = ((a.x + a.w) > (b.x + b.w)) ? (a.x + a.w) : (b.x + b.w);
   bottom = ((a.y + a.h) > (b.y + b.h)) ? (a.y + a.h) : (b.y + b.h);
   a.x = (b.x < a.x) ? b.x : a.x;
   a.y = (b.y < a.y) ? b.y : a.y;
   a.w = right - a.x;
   a.h = bottom - a.y;
   return a;
}

static void
_frames(void *data __attribute__((unused)),
        struct wl_test *t __attribute__((unused)),
        uint32_t id __attribute__((unused)),
        uint32_t zone __attribute__((unused)), uint32_t n,
        int32_t x, int32_t y, int32_t w, int32_t h,
        uint32_t pixels_ok __attribute__((unused)),
        int32_t pixels_w __attribute__((unused)),
        int32_t pixels_h __attribute__((unused)),
        int32_t pixels_stride __attribute__((unused)),
        uint32_t argb __attribute__((unused)))
{
   count = n;
   damage = (Rect){ x, y, w, h };
   answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .frames = _frames
};

static void
_geometry(void *data __attribute__((unused)),
          struct wl_output *o __attribute__((unused)),
          int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
          int32_t pw __attribute__((unused)), int32_t ph __attribute__((unused)),
          int32_t subpixel __attribute__((unused)),
          const char *make __attribute__((unused)),
          const char *model __attribute__((unused)),
          int32_t transform __attribute__((unused)))
{
}

static void
_mode(void *data __attribute__((unused)),
      struct wl_output *o __attribute__((unused)), uint32_t flags,
      int32_t w, int32_t h, int32_t refresh __attribute__((unused)))
{
   if (flags & WL_OUTPUT_MODE_CURRENT)
     {
        output_w = w;
        output_h = h;
     }
}

static void
_done(void *data __attribute__((unused)),
      struct wl_output *o __attribute__((unused)))
{
}

static void
_scale(void *data __attribute__((unused)),
       struct wl_output *o __attribute__((unused)),
       int32_t factor __attribute__((unused)))
{
}

static const struct wl_output_listener _output_listener =
{
   _geometry, _mode, _done, _scale
};

/* The frames a listener has been told of in all, and the damage since the
 * last time it was asked. */
static unsigned int
_ask(unsigned int id, Rect *seen)
{
   answered = 0;
   wl_test_get_frames(tester, id, 0);
   tk_sync(tk);
   if (!answered) tk_fail(tk, "no answer to get_frames(%u)", id);
   *seen = _union(*seen, damage);
   return count;
}

static void
_paint(uint32_t colour, int patch_only)
{
   int x, y;

   for (y = 0; y < WIN_H; y++)
     for (x = 0; x < WIN_W; x++)
       pixels[(y * WIN_W) + x] =
         ((x >= PATCH_X) && (x < PATCH_X + PATCH_W) &&
          (y >= PATCH_Y) && (y < PATCH_Y + PATCH_H)) ? colour : 0xff204080;
   wl_surface_attach(surface, buffer, 0, 0);
   if (patch_only)
     wl_surface_damage(surface, PATCH_X, PATCH_Y, PATCH_W, PATCH_H);
   else
     wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
   wl_surface_commit(surface);
}

/* Until the listener has been told of a frame after this many. */
static void
_frame_wait(unsigned int id, unsigned int after, Rect *seen, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (_ask(id, seen) <= after)
     if (tk_now() > end)
       tk_fail(tk, "%s: listener %u was told of no frame after %u", what, id,
               after);
}

/* Until E has stopped rendering: IDLE_SYNCS round trips with no frame. The
 * theme animates a window being shown. */
static unsigned int
_quiesce(unsigned int id, Rect *seen)
{
   double end = tk_now() + tk_wait_seconds();
   unsigned int before = _ask(id, seen);
   int i;

   for (;;)
     {
        for (i = 0; i < IDLE_SYNCS; i++) tk_sync(tk);
        if (_ask(id, seen) == before) return before;
        before = count;
        if (tk_now() > end) tk_fail(tk, "E never stopped rendering");
     }
}

int
main(void)
{
   struct wl_shm *shm;
   struct wl_shm_pool *pool;
   Tk_Toplevel *top;
   struct wl_output *output;
   Rect zone, first = { 0 }, seen = { 0 };
   Rect patch;
   unsigned int n, id;
   int fd;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 16);
   if (!tester) tk_fail(tk, "no wl_test version 16");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!shm) tk_fail(tk, "no wl_shm");

   top = tk_toplevel_new(tk, APP_ID, "frame damage", WIN_W, WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(tester, surface, WIN_X, WIN_Y);
   tk_settle(tk);
   tk_surface_geometry(tk, surface, &win_x, &win_y, NULL, NULL);

   output = tk_bind(tk, &wl_output_interface, 2);
   if (!output) tk_fail(tk, "no wl_output");
   wl_output_add_listener(output, &_output_listener, NULL);
   tk_sync(tk);
   if ((!output_w) || (!output_h)) tk_fail(tk, "the output has no mode");
   zone = (Rect){ 0, 0, output_w, output_h };

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, WIN_W * WIN_H * 4) < 0))
     tk_fail(tk, "cannot make a buffer");
   pixels = mmap(NULL, WIN_W * WIN_H * 4, PROT_READ | PROT_WRITE, MAP_SHARED,
                 fd, 0);
   if (pixels == MAP_FAILED) tk_fail(tk, "cannot map a buffer");
   pool = wl_shm_create_pool(shm, fd, WIN_W * WIN_H * 4);
   buffer = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4,
                                      WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);

   /* The first frame the first listener is told of: the zone. */
   wl_test_frame_listen(tester, 1, 0, 0, 0);
   tk_sync(tk);
   _paint(0xffc08020, 0);
   _frame_wait(1, 0, &first, "the first picture");
   _quiesce(1, &first);
   if ((first.x != zone.x) || (first.y != zone.y) || (first.w != zone.w) ||
       (first.h != zone.h))
     tk_fail(tk, "the damage of the first frames is %d,%d %dx%d, wanted the "
             "output 0,0 %dx%d", first.x, first.y, first.w, first.h, zone.w,
             zone.h);

   /* A patch repainted alone is covered by what is damaged, within the zone. */
   n = _ask(1, &seen);
   memset(&seen, 0, sizeof(seen));
   _paint(0xff20c060, 1);
   _frame_wait(1, n, &seen, "the patch");
   _quiesce(1, &seen);
   patch = (Rect){ win_x + PATCH_X, win_y + PATCH_Y, PATCH_W, PATCH_H };
   if ((seen.x > patch.x) || (seen.y > patch.y) ||
       (seen.x + seen.w < patch.x + patch.w) ||
       (seen.y + seen.h < patch.y + patch.h))
     tk_fail(tk, "the damage %d,%d %dx%d does not cover the patch %d,%d %dx%d",
             seen.x, seen.y, seen.w, seen.h, patch.x, patch.y, patch.w,
             patch.h);
   if ((seen.x < zone.x) || (seen.y < zone.y) ||
       (seen.x + seen.w > zone.x + zone.w) ||
       (seen.y + seen.h > zone.y + zone.h))
     tk_fail(tk, "the damage %d,%d %dx%d is outside the zone %d,%d %dx%d",
             seen.x, seen.y, seen.w, seen.h, zone.x, zone.y, zone.w, zone.h);

   /* Nothing changes, nothing is told. */
   n = _ask(1, &seen);
   for (id = 0; id < 5; id++)
     {
        tk_sync(tk);
        tk_settle(tk);
     }
   if (_ask(1, &seen) != n)
     tk_fail(tk, "E rendered %u frames with nothing changing", count - n);

   /* A listener added now has no frame to be relative to: the first it is
    * told of, though only the patch is repainted, is the whole zone. Only a
    * frame that came alone can be told apart, so try again if not. */
   for (id = 10; id < 14; id++)
     {
        Rect late = { 0 };

        _quiesce(1, &seen);
        wl_test_frame_listen(tester, id, 0, 0, 0);
        tk_sync(tk);
        _paint((id & 1) ? 0xffc02060 : 0xffc08020, 1);
        _frame_wait(id, 0, &late, "a late listener");
        tk_sync(tk);
        n = _ask(id, &late);
        wl_test_frame_unlisten(tester, id);
        if (n != 1) continue;
        if ((late.x != zone.x) || (late.y != zone.y) || (late.w != zone.w) ||
            (late.h != zone.h))
          tk_fail(tk, "the first frame of a listener added late damages "
                  "%d,%d %dx%d, wanted the zone %d,%d %dx%d", late.x, late.y,
                  late.w, late.h, zone.x, zone.y, zone.w, zone.h);
        tk_toplevel_del(top);
        tk_disconnect(tk);
        printf(PROG ": ok\n");
        return 0;
     }
   tk_fail(tk, "no frame of a late listener came alone");
}
