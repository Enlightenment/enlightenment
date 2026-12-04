/* A frame listener is called once per zone: with the damage clipped to the
 * zone and relative to its corner, and with the zone's own pixels. A zone
 * that has nothing on the canvas gets no call, and one that sticks out of
 * it has no pixels. The last listener may delete itself, and a new one is
 * called again. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include "e_wl_testkit.h"

#define PROG "test-frame-listener-zones"
#define BACKGROUND 0xff204080
#define PATCH_COLOR 0xff20c060
#define OTHER_COLOR 0xffc02060

/* A zone over part of the screen, and one past its right edge. */
#define ZONE_X 100
#define ZONE_Y 100
#define ZONE_W 300
#define ZONE_H 200
#define OUTSIDE_W 300
#define STICKING_OUT 100

#define WIN_X 200
#define WIN_Y 150
#define WIN_W 100
#define WIN_H 100

typedef struct
{
   unsigned int count;
   int x, y, w, h;
   unsigned int pixels_ok;
   int pixels_w, pixels_h, pixels_stride;
   unsigned int argb;
} Frames;

static Tk *tk;
static Frames frames;
static int answered;

static void
_frames(void *data __attribute__((unused)),
        struct wl_test *t __attribute__((unused)),
        uint32_t id __attribute__((unused)),
        uint32_t zone __attribute__((unused)), uint32_t count,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t pixels_ok,
        int32_t pixels_w, int32_t pixels_h, int32_t pixels_stride,
        uint32_t argb)
{
   frames = (Frames){ count, x, y, w, h, pixels_ok, pixels_w, pixels_h,
                      pixels_stride, argb };
   answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .frames = _frames
};

static Frames
_frames_get(struct wl_test *tester, unsigned int id, unsigned int zone)
{
   answered = 0;
   wl_test_get_frames(tester, id, zone);
   tk_sync(tk);
   if (!answered) tk_fail(tk, "no answer to get_frames(%u, %u)", id, zone);
   return frames;
}

static void
_paint(struct wl_shm *shm, struct wl_surface *surface, unsigned int color)
{
   struct wl_shm_pool *pool;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int fd, i, size = WIN_W * WIN_H * 4;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(tk, "cannot make a buffer");
   pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (pixels == MAP_FAILED) tk_fail(tk, "cannot map a buffer");
   for (i = 0; i < WIN_W * WIN_H; i++) pixels[i] = color;
   munmap(pixels, size);
   pool = wl_shm_create_pool(shm, fd, size);
   buffer = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4,
                                      WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
   wl_surface_attach(surface, buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, WIN_W, WIN_H);
   wl_surface_commit(surface);
}

/* Until this listener has read this colour in this zone through a frame. */
static Frames
_color_wait(struct wl_test *tester, unsigned int id, unsigned int zone,
            unsigned int color, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   Frames f;

   while ((f = _frames_get(tester, id, zone)).argb != color)
     if (tk_now() > end)
       tk_fail(tk, "%s: listener %u read %#x in zone %u, wanted %#x after "
               "%u frames", what, id, f.argb, zone, color, f.count);
   return f;
}

int
main(void)
{
   Tk_Toplevel *top;
   struct wl_test *tester;
   struct wl_shm *shm;
   struct wl_surface *surface;
   Frames inside, whole, outside, partial, f;
   int win_x, win_y;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 16);
   if (!tester) tk_fail(tk, "no wl_test version 16");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!shm) tk_fail(tk, "no wl_shm");

   top = tk_toplevel_new(tk, "e.test.frame_listener_zones", "zones", WIN_W,
                         WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(tester, surface, WIN_X, WIN_Y);
   tk_settle(tk);
   tk_surface_geometry(tk, surface, &win_x, &win_y, NULL, NULL);

   /* One pixel of the window, read through the frame of the zone over it:
    * 10,10 in the window is the same offset in zone 0, which starts at the
    * canvas's corner. */
   wl_test_zone_add(tester, ZONE_X, ZONE_Y, ZONE_W, ZONE_H);
   wl_test_zone_add(tester, 1024, 0, OUTSIDE_W, ZONE_H);
   tk_settle(tk);
   wl_test_frame_listen(tester, 1, 0, win_x - ZONE_X + 10, win_y - ZONE_Y + 10);
   tk_sync(tk);
   _paint(shm, surface, OTHER_COLOR);
   while (!(whole = _frames_get(tester, 1, 0)).count)
     tk_sync(tk);

   /* Zone 3 sticks out of the canvas on the right. */
   wl_test_zone_add(tester, whole.pixels_w - STICKING_OUT, 0, OUTSIDE_W, ZONE_H);
   tk_settle(tk);
   _paint(shm, surface, PATCH_COLOR);
   inside = _color_wait(tester, 1, 1, PATCH_COLOR, "the window");

   whole = _frames_get(tester, 1, 0);
   if (!inside.pixels_ok) tk_fail(tk, "pixels_get failed for zone 1");
   if ((inside.pixels_w != ZONE_W) || (inside.pixels_h != ZONE_H))
     tk_fail(tk, "pixels_get says zone 1 is %dx%d, wanted %dx%d",
             inside.pixels_w, inside.pixels_h, ZONE_W, ZONE_H);
   if (inside.pixels_stride != whole.pixels_stride)
     tk_fail(tk, "the stride of zone 1 is %d, the canvas's is %d",
             inside.pixels_stride, whole.pixels_stride);
   if ((inside.x < 0) || (inside.y < 0) || (inside.x + inside.w > ZONE_W) ||
       (inside.y + inside.h > ZONE_H) || (inside.x > win_x - ZONE_X) ||
       (inside.y > win_y - ZONE_Y) ||
       (inside.x + inside.w < win_x - ZONE_X + WIN_W) ||
       (inside.y + inside.h < win_y - ZONE_Y + WIN_H))
     tk_fail(tk, "zone 1 damage is %d,%d %dx%d, wanted it within 0,0 %dx%d "
             "and over the window at %d,%d", inside.x, inside.y, inside.w,
             inside.h, ZONE_W, ZONE_H, win_x - ZONE_X, win_y - ZONE_Y);

   /* The first zone saw the same frames, relative to itself. */
   if (!whole.count) tk_fail(tk, "zone 0 got no frame");
   if (whole.w <= ZONE_W) tk_fail(tk, "zone 0 damage is only %dx%d", whole.w,
                                  whole.h);

   outside = _frames_get(tester, 1, 2);
   if (outside.count)
     tk_fail(tk, "a zone past the edge of the canvas was called %u times",
             outside.count);

   /* Frames arrive for the part that is on the canvas, and there are no
    * pixels for a zone that is not all on it. */
   partial = _frames_get(tester, 1, 3);
   if (!partial.count) tk_fail(tk, "a zone sticking out of the canvas got no frame");
   if (partial.pixels_ok)
     tk_fail(tk, "pixels_get worked for a zone sticking out of the canvas");
   if ((partial.x < 0) || (partial.y < 0) || !partial.w ||
       (partial.x + partial.w > STICKING_OUT) || (partial.y + partial.h > ZONE_H))
     tk_fail(tk, "damage of the zone sticking out is %d,%d %dx%d, wanted it "
             "within the %d columns that are on the canvas", partial.x,
             partial.y, partial.w, partial.h, STICKING_OUT);

   /* The last listener deletes itself from its callback: E stops listening
    * to the canvas, and starts again for the next one. */
   wl_test_frame_unlisten(tester, 1);
   wl_test_frame_listen(tester, 8, 8, 10, 10);
   tk_sync(tk);
   _paint(shm, surface, OTHER_COLOR);
   while (!(f = _frames_get(tester, 8, 0)).count)
     tk_sync(tk);
   tk_settle(tk);
   _paint(shm, surface, PATCH_COLOR);
   tk_settle(tk);
   if (_frames_get(tester, 8, 0).count != 1)
     tk_fail(tk, "the last listener deleted itself and was called %u times",
             frames.count);

   wl_test_frame_listen(tester, 9, 0, win_x + 10, win_y + 10);
   tk_sync(tk);
   _paint(shm, surface, OTHER_COLOR);
   _color_wait(tester, 9, 0, OTHER_COLOR, "a listener added after the last one left");

   /* A zone added to a canvas that keeps its size changes the zones that
    * are there: what a listener kept of them is not what its damage is
    * relative to, so the frames after it cover each zone whole again. Asking
    * a listener forgets its damage, so another one watches for the window
    * and this one is asked once. */
   wl_test_frame_listen(tester, 11, 0, win_x + 10, win_y + 10);
   tk_sync(tk);
   _color_wait(tester, 11, 0, OTHER_COLOR, "before another zone is added");
   tk_settle(tk);
   _frames_get(tester, 9, 0);
   wl_test_zone_add(tester, 0, 300, ZONE_W, ZONE_H);
   tk_settle(tk);
   _paint(shm, surface, PATCH_COLOR);
   _color_wait(tester, 11, 0, PATCH_COLOR, "after another zone is added");
   f = _frames_get(tester, 9, 0);
   if ((f.x != 0) || (f.y != 0) || (f.w != f.pixels_w) || (f.h != f.pixels_h))
     tk_fail(tk, "the frames after a zone was added damage %d,%d %dx%d, "
             "wanted the whole zone 0,0 %dx%d", f.x, f.y, f.w, f.h,
             f.pixels_w, f.pixels_h);

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
