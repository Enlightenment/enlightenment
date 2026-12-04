/* A module can ask to be told about each frame E renders: how many, what
 * they damaged and, on the headless backend, the pixels. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include "e_wl_testkit.h"

#define PROG "test-frame-listener"
#define OUTPUT_ID "VIRTUAL-1"
#define WHITE 0xffffffff
#define BACKGROUND 0xff204080
#define COLOR_A 0xffc08020
#define COLOR_B 0xff20c060
#define COLOR_C 0xffc02060

/* The window, where the test puts it, and the part of it that gets
 * repainted, in window coordinates. */
#define WIN_W 400
#define WIN_H 300
#define WIN_X 200
#define WIN_Y 150
#define PATCH_X 100
#define PATCH_Y 80
#define PATCH_W 120
#define PATCH_H 60

#define IDLE_SYNCS 10
#define LISTENERS_MAX 16

typedef struct
{
   int x, y, w, h;
} Rect;

typedef struct
{
   unsigned int count;
   Rect damage;
   unsigned int pixels_ok;
   int pixels_w, pixels_h, pixels_stride;
   unsigned int argb;
} Frames;

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_shm *shm;
   struct wl_surface *surface;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   /* Where the window's top-left pixel is on the screen. */
   int win_x, win_y;
   Frames frames;
   int answered;
   /* The damage each listener was told of across several get_frames. */
   Rect seen[LISTENERS_MAX];
   unsigned int result;
   int result_answered;
} Ctx;

static Ctx ctx;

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
        struct wl_test *t __attribute__((unused)), uint32_t id,
        uint32_t zone __attribute__((unused)), uint32_t count,
        int32_t x, int32_t y, int32_t w, int32_t h, uint32_t pixels_ok,
        int32_t pixels_w, int32_t pixels_h, int32_t pixels_stride,
        uint32_t argb)
{
   ctx.frames = (Frames){ count, { x, y, w, h }, pixels_ok, pixels_w,
                          pixels_h, pixels_stride, argb };
   ctx.answered = 1;
   ctx.seen[id % LISTENERS_MAX] = _union(ctx.seen[id % LISTENERS_MAX],
                                         ctx.frames.damage);
}

static void
_virtual_output_result(void *data __attribute__((unused)),
                       struct wl_test *t __attribute__((unused)), uint32_t ok)
{
   ctx.result = ok;
   ctx.result_answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .frames = _frames,
   .virtual_output_result = _virtual_output_result
};

static Frames
_frames_get(unsigned int id)
{
   ctx.answered = 0;
   wl_test_get_frames(ctx.tester, id, 0);
   tk_sync(ctx.tk);
   if (!ctx.answered) tk_fail(ctx.tk, "no answer to get_frames(%u)", id);
   return ctx.frames;
}

static void
_listen(unsigned int id, unsigned int remove_id, int x, int y)
{
   wl_test_frame_listen(ctx.tester, id, remove_id, x, y);
   tk_sync(ctx.tk);
}

/* The damage the listener was told of since the last call. */
static Rect
_damage_take(unsigned int id)
{
   Rect r;

   _frames_get(id);
   r = ctx.seen[id % LISTENERS_MAX];
   memset(&ctx.seen[id % LISTENERS_MAX], 0, sizeof(r));
   return r;
}

/* The window's one buffer, painted in place and committed again, as a
 * client that reuses its buffers does. */
static void
_buffer_new(void)
{
   struct wl_shm_pool *pool;
   int fd, size = WIN_W * WIN_H * 4;

   fd = memfd_create(PROG, MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(ctx.tk, "cannot make a %dx%d buffer", WIN_W, WIN_H);
   ctx.pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (ctx.pixels == MAP_FAILED) tk_fail(ctx.tk, "cannot map a buffer");
   pool = wl_shm_create_pool(ctx.shm, fd, size);
   ctx.buffer = wl_shm_pool_create_buffer(pool, 0, WIN_W, WIN_H, WIN_W * 4,
                                          WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
}

/* Commit the buffer with this colour in the patch and BACKGROUND around
 * it, damaging the whole window or only the patch. */
static void
_paint(unsigned int patch, int damage_all)
{
   int x, y;

   for (y = 0; y < WIN_H; y++)
     for (x = 0; x < WIN_W; x++)
       ctx.pixels[(y * WIN_W) + x] =
         ((x >= PATCH_X) && (x < PATCH_X + PATCH_W) &&
          (y >= PATCH_Y) && (y < PATCH_Y + PATCH_H)) ? patch : BACKGROUND;
   wl_surface_attach(ctx.surface, ctx.buffer, 0, 0);
   if (damage_all) wl_surface_damage(ctx.surface, 0, 0, WIN_W, WIN_H);
   else wl_surface_damage(ctx.surface, PATCH_X, PATCH_Y, PATCH_W, PATCH_H);
   wl_surface_commit(ctx.surface);
}

/* Until the listener has read this pixel through a frame. */
static Frames
_argb_wait(unsigned int id, unsigned int want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   Frames f;

   for (;;)
     {
        f = _frames_get(id);
        if (f.argb == want) return f;
        if (tk_now() > end)
          tk_fail(ctx.tk, "%s: listener %u read %#x, wanted %#x after %u "
                  "frames", what, id, f.argb, want, f.count);
     }
}

/* Until E has stopped rendering: IDLE_SYNCS round trips in which the
 * listener is told about no frame. The theme animates a window being
 * shown. */
static void
_quiesce(unsigned int id, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   unsigned int count = _frames_get(id).count;
   int i;

   for (;;)
     {
        for (i = 0; i < IDLE_SYNCS; i++) tk_sync(ctx.tk);
        if (_frames_get(id).count == count) return;
        count = ctx.frames.count;
        if (tk_now() > end)
          tk_fail(ctx.tk, "%s: still rendering after %d seconds, %u frames",
                  what, tk_wait_seconds(), count);
     }
}

/* A point inside the patch, on the screen. */
static int
_sample_x(void)
{
   return ctx.win_x + PATCH_X + (PATCH_W / 2);
}

static int
_sample_y(void)
{
   return ctx.win_y + PATCH_Y + (PATCH_H / 2);
}

/* Repaint the patch alone, and wait until this listener has read the new
 * colour through a frame. */
static void
_repaint(unsigned int watch, unsigned int colour, const char *what)
{
   _paint(colour, 0);
   _argb_wait(watch, colour, what);
}

/* What E is told has to cover the patch, and be within the zone, which is
 * the screen: what the canvas says changed, which an engine that redraws all
 * its canvas every frame says is the whole screen. */
static void
_damage_check(Rect r, int screen_w, int screen_h, const char *what)
{
   int px = ctx.win_x + PATCH_X, py = ctx.win_y + PATCH_Y;

   if ((r.x > px) || (r.y > py) || (r.x + r.w < px + PATCH_W) ||
       (r.y + r.h < py + PATCH_H))
     tk_fail(ctx.tk, "%s: damage %d,%d %dx%d does not cover the patch "
             "%d,%d %dx%d", what, r.x, r.y, r.w, r.h, px, py, PATCH_W,
             PATCH_H);
   if ((r.x < 0) || (r.y < 0) || (r.x + r.w > screen_w) ||
       (r.y + r.h > screen_h))
     tk_fail(ctx.tk, "%s: damage %d,%d %dx%d is outside the %dx%d zone",
             what, r.x, r.y, r.w, r.h, screen_w, screen_h);
}

/* A listener added once the canvas has drawn has no frame to be relative to:
 * the first frame it is told of, though only the patch was repainted, is the
 * whole zone. The damage a listener keeps is the union of its frames, so
 * only a frame that came alone can be told apart: try again, with a new
 * listener, if another one followed. */
static void
_late_listener_first_frame(void)
{
   static const unsigned int colours[] = { COLOR_A, COLOR_B, COLOR_C };
   double end = tk_now() + tk_wait_seconds();
   unsigned int id, w, h;
   Frames f;
   Rect r;

   for (id = 10; id < 14; id++)
     {
        _quiesce(1, "before a late listener");
        _listen(id, 0, _sample_x(), _sample_y());
        _paint(colours[id % 3], 0);
        while (!(f = _frames_get(id)).count)
          {
             if (tk_now() > end) tk_fail(ctx.tk, "the late listener got no frame");
             tk_sync(ctx.tk);
          }
        tk_sync(ctx.tk);
        f = _frames_get(id);
        w = f.pixels_w;
        h = f.pixels_h;
        r = _damage_take(id);
        wl_test_frame_unlisten(ctx.tester, id);
        if (f.count != 1) continue;
        if ((r.x != 0) || (r.y != 0) || (r.w != (int)w) || (r.h != (int)h))
          tk_fail(ctx.tk, "the first frame of a listener added after the "
                  "canvas drew damages %d,%d %dx%d, wanted the zone 0,0 %ux%u",
                  r.x, r.y, r.w, r.h, w, h);
        return;
     }
   tk_fail(ctx.tk, "no frame of a late listener came alone");
}

static void
_two_listeners(void)
{
   unsigned int one, two;

   _listen(2, 0, _sample_x(), _sample_y());
   _repaint(1, COLOR_B, "two listeners");
   _argb_wait(2, COLOR_B, "two listeners");
   if (!ctx.frames.count) tk_fail(ctx.tk, "the second listener got no frame");

   wl_test_frame_unlisten(ctx.tester, 2);
   tk_sync(ctx.tk);
   _quiesce(1, "after removing a listener");
   one = _frames_get(1).count;
   two = _frames_get(2).count;
   _repaint(1, COLOR_C, "after removing a listener");
   if (ctx.frames.count <= one)
     tk_fail(ctx.tk, "the listener left got no frame, still %u", one);
   if (_frames_get(2).count != two)
     tk_fail(ctx.tk, "the listener removed was told of %u frames, had %u "
             "when it was removed", ctx.frames.count, two);
}

/* A listener deleted from its own callback, and one deleted by the
 * listener before it, in the middle of the walk. */
static void
_removed_from_callback(void)
{
   unsigned int survivor;

   _listen(3, 3, _sample_x(), _sample_y());
   _listen(4, 0, _sample_x(), _sample_y());
   _listen(5, 6, _sample_x(), _sample_y());
   _listen(6, 0, _sample_x(), _sample_y());

   _repaint(4, COLOR_A, "removal from a callback");
   tk_sync(ctx.tk);
   if (_frames_get(3).count != 1)
     tk_fail(ctx.tk, "the listener that deletes itself was called %u times, "
             "wanted 1", ctx.frames.count);
   if (!_frames_get(5).count)
     tk_fail(ctx.tk, "the listener that deletes the next one got no frame");
   if (_frames_get(6).count)
     tk_fail(ctx.tk, "a listener deleted earlier in the same frame was "
             "called %u times", ctx.frames.count);

   survivor = _frames_get(4).count;
   _repaint(4, COLOR_B, "after removal from a callback");
   if (ctx.frames.count <= survivor)
     tk_fail(ctx.tk, "the listener left got no frame, still %u", survivor);
   if (_frames_get(3).count != 1)
     tk_fail(ctx.tk, "the listener that deleted itself is called again: %u",
             ctx.frames.count);
}

/* A listener whose point is the bottom-right pixel of the new output,
 * which is out of the frame until the output is that big. */
static void
_resized(Tk_Toplevel *top, int screen_w, int screen_h)
{
   int w = (screen_w == 1280) ? 1024 : 1280;
   int h = (screen_h == 720) ? 600 : 720;
   int cw = 0, ch = 0;
   double end = tk_now() + tk_wait_seconds();

   /* Fullscreen, so that the corner is the window's: white. */
   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(top), NULL);
   while ((cw != screen_w) || (ch != screen_h))
     {
        tk_sync(ctx.tk);
        tk_toplevel_configured(top, &cw, &ch, NULL);
        if (tk_now() > end) tk_fail(ctx.tk, "the window never went fullscreen");
     }

   _listen(7, 0, w - 1, h - 1);
   ctx.result_answered = 0;
   wl_test_virtual_output_set(ctx.tester, OUTPUT_ID, w, h, 1);
   tk_sync(ctx.tk);
   if (!ctx.result_answered) tk_fail(ctx.tk, "no answer to virtual_output_set");
   if (!ctx.result) tk_fail(ctx.tk, "E refused to resize to %dx%d", w, h);

   _argb_wait(7, WHITE, "after the resize");
   if (!ctx.frames.pixels_ok)
     tk_fail(ctx.tk, "pixels_get failed after the resize");
   if ((ctx.frames.pixels_w != w) || (ctx.frames.pixels_h != h) ||
       (ctx.frames.pixels_stride != w * 4))
     tk_fail(ctx.tk, "after the resize pixels_get says %dx%d, stride %d, "
             "wanted %dx%d, stride %d", ctx.frames.pixels_w,
             ctx.frames.pixels_h, ctx.frames.pixels_stride, w, h, w * 4);
}

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *top;
   Frames f;
   Rect damage;
   unsigned int before;
   int i;

   tk = tk_connect(PROG);
   ctx.tk = tk;
   ctx.tester = tk_bind(tk, &wl_test_interface, 16);
   if (!ctx.tester) tk_fail(tk, "no wl_test version 16");
   wl_test_add_listener(ctx.tester, &_tester_listener, NULL);
   ctx.shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!ctx.shm) tk_fail(tk, "no wl_shm");

   top = tk_toplevel_new(tk, "e.test.frame_listener", "frames", WIN_W, WIN_H);
   ctx.surface = tk_toplevel_surface(top);
   wl_test_move_surface(ctx.tester, ctx.surface, WIN_X, WIN_Y);
   tk_settle(tk);
   tk_surface_geometry(tk, ctx.surface, &ctx.win_x, &ctx.win_y, NULL, NULL);

   /* A known picture, painted whole. */
   _listen(1, 0, _sample_x(), _sample_y());
   _buffer_new();
   _paint(COLOR_A, 1);
   f = _argb_wait(1, COLOR_A, "the first picture");
   if (!f.pixels_ok) tk_fail(tk, "pixels_get failed on the buffer backend");
   if ((f.pixels_w < WIN_X + WIN_W) || (f.pixels_h < WIN_Y + WIN_H) ||
       (f.pixels_stride != f.pixels_w * 4))
     tk_fail(tk, "pixels_get says %dx%d, stride %d", f.pixels_w, f.pixels_h,
             f.pixels_stride);
   _quiesce(1, "the first picture");
   _damage_take(1);

   /* A patch of a known colour, damaged alone. */
   before = _frames_get(1).count;
   _repaint(1, COLOR_B, "the patch");
   if (ctx.frames.count <= before) tk_fail(tk, "no frame told of the patch");
   if (!ctx.frames.pixels_ok) tk_fail(tk, "pixels_get failed on the patch");
   damage = _damage_take(1);
   _damage_check(damage, f.pixels_w, f.pixels_h, "the patch");

   /* Nothing changes, nothing is told. */
   _quiesce(1, "the patch");
   before = _frames_get(1).count;
   for (i = 0; i < 5; i++)
     {
        tk_sync(tk);
        tk_settle(tk);
     }
   if (_frames_get(1).count != before)
     tk_fail(tk, "E rendered %u frames with nothing changing",
             ctx.frames.count - before);

   _late_listener_first_frame();
   _two_listeners();
   _removed_from_callback();
   _resized(top, f.pixels_w, f.pixels_h);

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
