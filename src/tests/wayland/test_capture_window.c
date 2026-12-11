/* ext_foreign_toplevel_image_capture_source_manager_v1: a window as a source
 * of ext_image_copy_capture_v1. A frame is the client area as the client
 * drew it, in the size of its buffer, with nothing of what E draws around
 * it, and it is the content of the last commit, wherever the window is: under
 * another one, minimized or on a desktop that is not shown. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "e_wl_capturekit.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#define PROG "test-capture-window"
#define APP_ID "ck.window"
#define COVER_ID "ck.window.cover"
#define DECO_ID "ck.window.deco"
#define PROBE_ID "ck.probe"
#define PROBE_SIZE 50
#define PROBE_SLACK 64
#define UNCAPTURED_ID "ck.uncaptured"
#define LATE_ID "ck.late"
#define ABANDON_ID "ck.abandon"
#define RACE_ID "ck.race"
#define CLOSED_ID "ck.closed"
#define W 200
#define H 100
#define LEFT 0xffff0000
#define RIGHT 0xff0000ff
#define GREEN 0xff00ff00
#define YELLOW 0xffffff00
#define CYAN 0xff00ffff
#define MAGENTA 0xffff00ff
#define SQUARE_X 20
#define SQUARE_Y 20
#define SQUARE_SIZE 16
#define SENTINEL 0xff123456
#define BENCH_FRAMES 100

typedef struct
{
   Tk *tk;
   Ck *ck;
   struct wl_surface *surface;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   struct zxdg_toplevel_decoration_v1 *decoration;
   /* The buffer last committed, which the client keeps to change it. */
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int w, h;
   int configured;
   /* The wl_surface.frame callbacks that came. */
   int callbacks;
} Win;

static void
_win_frame_done(void *data, struct wl_callback *callback, uint32_t time CK_UNUSED)
{
   Win *win = data;

   win->callbacks++;
   wl_callback_destroy(callback);
}

static const struct wl_callback_listener _win_frame_listener = { _win_frame_done };

/* Asks for a callback for the next commit. */
static void
_win_frame_request(Win *win)
{
   wl_callback_add_listener(wl_surface_frame(win->surface), &_win_frame_listener, win);
}

static void
_win_surface_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   Win *win = data;

   xdg_surface_ack_configure(s, serial);
   win->configured++;
}

static const struct xdg_surface_listener _win_surface_listener = { _win_surface_configure };

static void
_win_toplevel_configure(void *d CK_UNUSED,
                        struct xdg_toplevel *t CK_UNUSED,
                        int32_t w CK_UNUSED, int32_t h CK_UNUSED,
                        struct wl_array *s CK_UNUSED)
{
}

static void
_win_toplevel_close(void *d CK_UNUSED,
                    struct xdg_toplevel *t CK_UNUSED)
{
}

static void
_win_toplevel_bounds(void *d CK_UNUSED,
                     struct xdg_toplevel *t CK_UNUSED,
                     int32_t w CK_UNUSED, int32_t h CK_UNUSED)
{
}

static void
_win_toplevel_caps(void *d CK_UNUSED,
                   struct xdg_toplevel *t CK_UNUSED,
                   struct wl_array *c CK_UNUSED)
{
}

static const struct xdg_toplevel_listener _win_toplevel_listener =
{
   _win_toplevel_configure, _win_toplevel_close, _win_toplevel_bounds, _win_toplevel_caps
};

static void
_win_decoration_configure(void *d CK_UNUSED,
                          struct zxdg_toplevel_decoration_v1 *deco CK_UNUSED,
                          uint32_t mode CK_UNUSED)
{
}

static const struct zxdg_toplevel_decoration_v1_listener _win_decoration_listener =
{
   _win_decoration_configure
};

/* Puts a new buffer on the window, drawn left on its left half and right on
 * its right half, and commits it, without waiting for anything: what the
 * client has of the old one is let go. */
static void
_win_paint(Win *win, uint32_t left, uint32_t right, int w, int h)
{
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int x, y;

   buffer = ck_shm_buffer(win->ck, w, h, w * 4, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   for (y = 0; y < h; y++)
     for (x = 0; x < w; x++)
       pixels[(y * w) + x] = (x < (w / 2)) ? left : right;
   wl_surface_attach(win->surface, buffer, 0, 0);
   wl_surface_damage(win->surface, 0, 0, w, h);
   wl_surface_commit(win->surface);
   if (win->buffer)
     {
        wl_buffer_destroy(win->buffer);
        munmap(win->pixels, (size_t)win->w * win->h * 4);
     }
   win->buffer = buffer;
   win->pixels = pixels;
   win->w = w;
   win->h = h;
}

/* Draws a square of GREEN in the buffer last committed, and commits only it
 * as damaged. */
static void
_win_square(Win *win, int sx, int sy)
{
   int x, y;

   for (y = sy; y < (sy + SQUARE_SIZE); y++)
     for (x = sx; x < (sx + SQUARE_SIZE); x++)
       win->pixels[(y * win->w) + x] = GREEN;
   wl_surface_attach(win->surface, win->buffer, 0, 0);
   wl_surface_damage(win->surface, sx, sy, SQUARE_SIZE, SQUARE_SIZE);
   wl_surface_commit(win->surface);
}

/* A toplevel that answers a configure with an ack and nothing else, so that
 * what it shows is only what the test commits, and that has painted a
 * W x H buffer. Asks for a server side decoration when deco: the window E
 * draws a border around. */
static void
_win_new(Win *win, Ck *ck, const char *app_id, int deco)
{
   memset(win, 0, sizeof(*win));
   win->tk = ck->tk;
   win->ck = ck;
   win->surface = tk_surface_new(ck->tk);
   win->xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(ck->tk), win->surface);
   xdg_surface_add_listener(win->xdg_surface, &_win_surface_listener, win);
   win->toplevel = xdg_surface_get_toplevel(win->xdg_surface);
   xdg_toplevel_add_listener(win->toplevel, &_win_toplevel_listener, win);
   xdg_toplevel_set_app_id(win->toplevel, app_id);
   if (deco)
     {
        struct zxdg_decoration_manager_v1 *manager =
          tk_bind(ck->tk, &zxdg_decoration_manager_v1_interface, 1);

        if (!manager) tk_fail(ck->tk, "no zxdg_decoration_manager_v1");
        win->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(manager,
                                                                             win->toplevel);
        zxdg_toplevel_decoration_v1_add_listener(win->decoration, &_win_decoration_listener, win);
        zxdg_toplevel_decoration_v1_set_mode(win->decoration,
                                             ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
     }
   wl_surface_commit(win->surface);
   while (!win->configured)
     if (wl_display_dispatch(tk_display(ck->tk)) < 0) tk_fail(ck->tk, "the display went");
   _win_paint(win, LEFT, RIGHT, W, H);
   tk_settle(ck->tk);
}

/* A window the kit made, to paint on as on one of ours. */
static void
_win_wrap(Win *win, Ck *ck, Tk_Toplevel *top)
{
   memset(win, 0, sizeof(*win));
   win->tk = ck->tk;
   win->ck = ck;
   win->surface = tk_toplevel_surface(top);
}

static void
_win_del(Win *win)
{
   if (win->decoration) zxdg_toplevel_decoration_v1_destroy(win->decoration);
   xdg_toplevel_destroy(win->toplevel);
   xdg_surface_destroy(win->xdg_surface);
   wl_surface_destroy(win->surface);
   tk_settle(win->tk);
}

#define FRAME_LISTENER 1

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   unsigned int frames_seen;
   /* The damage of the frames drawn since the last get_frames. */
   int damage_x, damage_y, damage_w, damage_h;
} Ctx;

static Ctx ctx;

static void
_frames(void *data CK_UNUSED, struct wl_test *t CK_UNUSED,
        uint32_t id CK_UNUSED, uint32_t zone CK_UNUSED, uint32_t count,
        int32_t x, int32_t y, int32_t w, int32_t h,
        uint32_t pixels_ok CK_UNUSED, int32_t pixels_w CK_UNUSED,
        int32_t pixels_h CK_UNUSED, int32_t pixels_stride CK_UNUSED,
        uint32_t argb CK_UNUSED)
{
   ctx.frames_seen = count;
   ctx.damage_x = x;
   ctx.damage_y = y;
   ctx.damage_w = w;
   ctx.damage_h = h;
}

static const struct wl_test_listener _tester_listener = { .frames = _frames };

/* How many frames E drew on the main canvas, in its first zone. */
static unsigned int
_frames_count(void)
{
   wl_test_get_frames(ctx.tester, FRAME_LISTENER, 0);
   tk_sync(ctx.tk);
   return ctx.frames_seen;
}

static void
_ctx_init(Tk *tk)
{
   memset(&ctx, 0, sizeof(ctx));
   ctx.tk = tk;
   ctx.tester = tk_bind(tk, &wl_test_interface, 26);
   if (!ctx.tester) tk_fail(tk, "no wl_test version 26");
   wl_test_add_listener(ctx.tester, &_tester_listener, NULL);
   wl_test_frame_listen(ctx.tester, FRAME_LISTENER, 0, 0, 0);
   /* E animates its pointer, which changes the output and not the window,
    * but the window is the only thing this test looks at. A second desktop
    * is where a window is put to not be shown. */
   wl_test_pointer_hide(ctx.tester);
   wl_test_desk_count_set(ctx.tester, 2, 1);
   tk_sync(tk);
}

/* The toplevel announced with this app_id that is not closed, once there is
 * one. */
static Ck_Toplevel *
_list_open_wait(Ck_List *l, const char *app_id)
{
   double end = tk_now() + tk_wait_seconds();
   int i;

   for (;;)
     {
        tk_sync(l->tk);
        for (i = 0; i < l->count; i++)
          if (l->tops[i].done && (!l->tops[i].closed) && (!strcmp(l->tops[i].app_id, app_id)))
            return &l->tops[i];
        if (tk_now() > end)
          tk_fail(l->tk, "no open toplevel of app_id %s after %d seconds", app_id,
                  tk_wait_seconds());
     }
}

static void
_session_stopped_wait(Ck *ck, Ck_Session *s, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (!s->stopped)
     {
        tk_sync(ck->tk);
        if (tk_now() > end) tk_fail(ck->tk, "%s: the session was not stopped", what);
     }
}

/* A frame asked for when nothing changed does not come: it is made with its
 * buffer holding SENTINEL, and told that the client has all of the window,
 * and is left to wait. */
static void
_frame_idle(Ck *ck, Ck_Session *s, Ck_Frame *f)
{
   static const int32_t whole[1][4] = { { 0, 0, 1 << 20, 1 << 20 } };
   int i;

   memset(f, 0, sizeof(*f));
   f->w = s->w;
   f->h = s->h;
   f->buffer = ck_frame_buffer(ck, s, f, WL_SHM_FORMAT_ARGB8888);
   for (i = 0; i < (f->w * f->h); i++) f->pixels[i] = SENTINEL;
   ck_frame_begin_damaged(s, f, f->buffer, whole, 1);
   tk_sync(ck->tk);
   if (f->ready || f->failed)
     tk_fail(ck->tk, "idle: ready %d failed %d (reason %u) with nothing changed, "
             "damage %d,%d %dx%d", f->ready, f->failed, f->reason, f->dx, f->dy, f->dw, f->dh);
}

/* Waits for the frame, which must be ready, with this colour on the left of
 * the window and at the right edge of it. */
static void
_frame_expect(Ck *ck, Ck_Frame *f, uint32_t left, uint32_t right, const char *what)
{
   ck_frame_wait(ck, f);
   if (!f->ready) tk_fail(ck->tk, "%s: the frame failed with reason %u", what, f->reason);
   if (!ck_pixel_is(ck, ck_pixel(f, 10, f->h / 2), left))
     tk_fail(ck->tk, "%s: %#x at the left, wanted %#x", what, ck_pixel(f, 10, f->h / 2), left);
   if (!ck_pixel_is(ck, ck_pixel(f, f->w - 10, f->h / 2), right))
     tk_fail(ck->tk, "%s: %#x at the right, wanted %#x", what,
             ck_pixel(f, f->w - 10, f->h / 2), right);
}

static void
_constraints(Ck *ck, Ck_Session *s)
{
   if ((s->w != W) || (s->h != H))
     tk_fail(ck->tk, "constraints: buffer size %dx%d, the window is %dx%d", s->w, s->h, W, H);
   if ((s->format_count != 2) || (s->formats[0] != WL_SHM_FORMAT_ARGB8888) ||
       (s->formats[1] != WL_SHM_FORMAT_XRGB8888))
     tk_fail(ck->tk, "constraints: %d formats, the first %#x, wanted ARGB8888 and XRGB8888",
             s->format_count, s->format_count ? s->formats[0] : 0);
}

static void
_first(Ck *ck, Ck_Session *s)
{
   Ck_Frame f;

   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_expect(ck, &f, LEFT, RIGHT, "first");
   if (!f.time_ns) tk_fail(ck->tk, "first: no presentation time");
   ck_frame_end(&f);
}

/* Nothing was committed since the frame: the next one waits, and what comes
 * when the client changes a square is that square. */
static void
_idle_and_change(Ck *ck, Ck_Session *s, Win *win)
{
   Ck_Frame f;

   _frame_idle(ck, s, &f);
   _win_square(win, SQUARE_X, SQUARE_Y);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "change: the frame failed with reason %u", f.reason);
   if ((!ck_pixel_is(ck, ck_pixel(&f, SQUARE_X + 8, SQUARE_Y + 8), GREEN)) || (!f.damage_count) ||
       (f.dx > SQUARE_X) || (f.dy > SQUARE_Y) || ((f.dx + f.dw) < (SQUARE_X + SQUARE_SIZE)) ||
       ((f.dy + f.dh) < (SQUARE_Y + SQUARE_SIZE)))
     tk_fail(ck->tk, "change: %#x at the square, damage %d,%d %dx%d of a square at %d,%d",
             ck_pixel(&f, SQUARE_X + 8, SQUARE_Y + 8), f.dx, f.dy, f.dw, f.dh, SQUARE_X, SQUARE_Y);
   if ((!ck_pixel_is(ck, ck_pixel(&f, SQUARE_X + SQUARE_SIZE + 30, SQUARE_Y + 8), LEFT)) ||
       (!ck_pixel_is(ck, ck_pixel(&f, f.w - 30, SQUARE_Y + 8), RIGHT)))
     tk_fail(ck->tk, "change: %#x and %#x outside the square, the rest of the window is not there",
             ck_pixel(&f, SQUARE_X + SQUARE_SIZE + 30, SQUARE_Y + 8),
             ck_pixel(&f, f.w - 30, SQUARE_Y + 8));
   if ((f.dw >= f.w) && (f.dh >= f.h))
     tk_fail(ck->tk, "change: the damage is %d,%d %dx%d of a %dx%d window, for a square",
             f.dx, f.dy, f.dw, f.dh, f.w, f.h);
   ck_frame_end(&f);
}

/* With a frame waiting, the client repaints, and the frame has the
 * repaint. */
static void
_repaint_seen(Ck *ck, Ck_Session *s, Win *win, uint32_t color, const char *what)
{
   Ck_Frame f;

   _frame_idle(ck, s, &f);
   _win_paint(win, color, color, W, H);
   _frame_expect(ck, &f, color, color, what);
   ck_frame_end(&f);
}

/* Waits for the callbacks of win to be more than count. */
static void
_callback_wait(Ck *ck, Win *win, int count, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (win->callbacks <= count)
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "%s: the frame callback did not come after %d seconds", what,
                  tk_wait_seconds());
     }
}

/* Makes E draw the probe, a window that is shown, and waits for it to have:
 * E draws on its animator tick, so what it was going to draw for anything
 * else by now is drawn with it, and its damage says what that was. */
static void
_probe_drawn(Ck *ck, Win *probe)
{
   int before = probe->callbacks;

   _win_frame_request(probe);
   wl_surface_damage_buffer(probe->surface, 0, 0, PROBE_SIZE, PROBE_SIZE);
   wl_surface_commit(probe->surface);
   _callback_wait(ck, probe, before, "probe");
}

/* A window that is not shown asks for a callback and paints, three times in
 * a row, each time when the callback of the one before has come: a client
 * that paces its drawing on them: a frame has the paint, and the callback
 * comes. Then the window commits nothing while a frame waits: the frame does
 * not come and E draws nothing, and the next commit has the frame and its
 * callback. With quiet_canvas the main canvas is quiet, and the callback does
 * not come before a frame is asked for, and E draws nothing for the idle
 * window but what a probe window, which is shown, makes it draw. It is not
 * for a window moved to another desktop, nor for one the screen shows: the
 * effects of the move may still draw, and a capture render leaves the client
 * on the list the next render of the main canvas sends the callbacks of. */
static void
_callback_hidden(Ck *ck, Ck_Session *s, Win *win, const char *what, int quiet_canvas)
{
   static const uint32_t colors[] = { CYAN, MAGENTA, YELLOW };
   Ck_Frame f;
   Tk_Toplevel *probe_top;
   Win probe;
   int i, before;

   for (i = 0; i < 3; i++)
     {
        before = win->callbacks;
        _win_frame_request(win);
        _win_paint(win, colors[i], colors[i], W, H);
        if (quiet_canvas)
          {
             tk_settle(ck->tk);
             tk_settle(ck->tk);
             if (win->callbacks != before)
               tk_fail(ck->tk, "%s: round %d: the callback came with no frame asked for", what,
                       i);
          }
        ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_ARGB8888);
        _frame_expect(ck, &f, colors[i], colors[i], what);
        ck_frame_end(&f);
        _callback_wait(ck, win, before, what);
     }
   if (quiet_canvas)
     {
        probe_top = tk_toplevel_new(ck->tk, PROBE_ID, "probe", PROBE_SIZE, PROBE_SIZE);
        _win_wrap(&probe, ck, probe_top);
        tk_settle(ck->tk);
        _probe_drawn(ck, &probe);
        _frames_count();
     }
   _frame_idle(ck, s, &f);
   tk_settle(ck->tk);
   tk_settle(ck->tk);
   if (f.ready || f.failed)
     tk_fail(ck->tk, "%s: idle: the frame came (ready %d failed %d) for a window that committed "
             "nothing", what, f.ready, f.failed);
   if (quiet_canvas)
     {
        Tk_Client *c = tk_expect(ck->tk, PROBE_ID);

        _probe_drawn(ck, &probe);
        _frames_count();
        if ((ctx.damage_x < (c->x - PROBE_SLACK)) || (ctx.damage_y < (c->y - PROBE_SLACK)) ||
            ((ctx.damage_x + ctx.damage_w) > (c->x + c->w + PROBE_SLACK)) ||
            ((ctx.damage_y + ctx.damage_h) > (c->y + c->h + PROBE_SLACK)))
          tk_fail(ck->tk, "%s: idle: E drew %d,%d %dx%d for a window that committed nothing, "
                  "and a probe at %d,%d %dx%d", what, ctx.damage_x, ctx.damage_y, ctx.damage_w,
                  ctx.damage_h, c->x, c->y, c->w, c->h);
        tk_toplevel_del(probe_top);
     }
   before = win->callbacks;
   _win_frame_request(win);
   _win_paint(win, LEFT, RIGHT, W, H);
   _frame_expect(ck, &f, LEFT, RIGHT, what);
   ck_frame_end(&f);
   _callback_wait(ck, win, before, what);
}

static void
_covered(Ck *ck, Ck_Session *s, Win *win)
{
   Tk_Toplevel *cover;
   Tk_Client *window, *over;

   cover = tk_toplevel_new(ck->tk, COVER_ID, "cover", 800, 600);
   over = tk_expect(ck->tk, COVER_ID);
   tk_action(ck->tk, over->id, "window_move_to", "+0 +0");
   tk_action(ck->tk, over->id, "window_raise", NULL);
   tk_settle(ck->tk);
   window = tk_expect(ck->tk, APP_ID);
   over = tk_expect(ck->tk, COVER_ID);
   if ((over->x > window->x) || (over->y > window->y) ||
       ((over->x + over->w) < (window->x + window->w)) ||
       ((over->y + over->h) < (window->y + window->h)))
     tk_fail(ck->tk, "covered: the cover %dx%d+%d+%d does not cover the window %dx%d+%d+%d",
             over->w, over->h, over->x, over->y, window->w, window->h, window->x, window->y);
   _repaint_seen(ck, s, win, YELLOW, "covered");
   _callback_hidden(ck, s, win, "callback-covered", 0);
   tk_toplevel_del(cover);
}

static void
_iconified(Ck *ck, Ck_Session *s, Win *win)
{
   unsigned int id = tk_expect(ck->tk, APP_ID)->id;
   unsigned int mask = WL_TEST_CLIENT_STATE_ICONIFIED | WL_TEST_CLIENT_STATE_VISIBLE;

   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, APP_ID, mask, WL_TEST_CLIENT_STATE_ICONIFIED, "iconified");
   _repaint_seen(ck, s, win, CYAN, "iconified");
   _callback_hidden(ck, s, win, "callback-hidden", 1);
   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, APP_ID, mask, WL_TEST_CLIENT_STATE_VISIBLE, "restored");
}

/* A window nobody captures, with no session and no source made for it, is
 * not changed by any of this: while it is minimized it gets no callback, and
 * it gets it when it is shown again. */
static void
_callback_none_without_capture(Ck *ck)
{
   unsigned int mask = WL_TEST_CLIENT_STATE_ICONIFIED | WL_TEST_CLIENT_STATE_VISIBLE;
   Win other;
   unsigned int id;

   _win_new(&other, ck, UNCAPTURED_ID, 0);
   id = tk_expect(ck->tk, UNCAPTURED_ID)->id;
   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, UNCAPTURED_ID, mask, WL_TEST_CLIENT_STATE_ICONIFIED, "none: iconified");
   _win_frame_request(&other);
   _win_paint(&other, YELLOW, YELLOW, W, H);
   tk_settle(ck->tk);
   tk_settle(ck->tk);
   if (other.callbacks)
     tk_fail(ck->tk, "callback-none-without-capture: a window nobody captures got %d callbacks "
             "while minimized", other.callbacks);
   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, UNCAPTURED_ID, mask, WL_TEST_CLIENT_STATE_VISIBLE, "none: restored");
   _callback_wait(ck, &other, 0, "callback-none-without-capture: restored");
   _win_del(&other);
}

static void
_other_desk(Ck *ck, Ck_Session *s, Win *win)
{
   unsigned int id = tk_expect(ck->tk, APP_ID)->id;

   tk_action(ck->tk, id, "window_desk_move_to", "1 0");
   tk_wait_states(ck->tk, APP_ID, WL_TEST_CLIENT_STATE_VISIBLE, 0, "on another desktop");
   _repaint_seen(ck, s, win, MAGENTA, "other-desk");
   _callback_hidden(ck, s, win, "callback-other-desk", 0);
   /* The window stays on the second desktop, which is now the one shown. */
   tk_action(ck->tk, id, "desk_flip_by", "1 0");
   tk_wait_states(ck->tk, APP_ID, WL_TEST_CLIENT_STATE_VISIBLE, WL_TEST_CLIENT_STATE_VISIBLE,
                  "on the desktop shown");
}

/* The window E draws a titlebar on: a frame is the client area, in the size
 * of the buffer, and (0,0) is the client's. */
static void
_no_border(Ck *ck, Ck_List *list)
{
   Win deco;
   Ck_Session s;
   Ck_Frame f;
   Tk_Client *c;

   _win_new(&deco, ck, DECO_ID, 1);
   c = tk_expect(ck->tk, DECO_ID);
   if (c->h <= H)
     tk_fail(ck->tk, "no-border: E draws no titlebar, the %dx%d window is framed as %dx%d", W, H,
             c->w, c->h);
   ck_session_toplevel(ck, &s, ck_list_wait(list, DECO_ID)->handle, 0);
   if ((s.w != W) || (s.h != H))
     tk_fail(ck->tk, "no-border: buffer size %dx%d, the buffer is %dx%d", s.w, s.h, W, H);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "no-border: the frame failed with reason %u", f.reason);
   if (!ck_pixel_is(ck, ck_pixel(&f, 0, 0), LEFT))
     tk_fail(ck->tk, "no-border: %#x at 0,0, wanted the client's %#x", ck_pixel(&f, 0, 0), LEFT);
   ck_frame_end(&f);
   ext_image_copy_capture_session_v1_destroy(s.session);
   _win_del(&deco);
}

/* A frame with a buffer of the size of the session. A size that is not
 * the window's any more is refused, and the session is told of the new
 * one. */
static void
_resize(Ck *ck, Ck_Session *s, Win *win)
{
   Ck_Frame f;
   int done = s->done;

   _frame_idle(ck, s, &f);
   _win_paint(win, LEFT, RIGHT, 300, 150);
   ck_frame_wait(ck, &f);
   if ((!f.failed) ||
       (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS))
     tk_fail(ck->tk, "resize: ready %d failed %d reason %u, wanted buffer_constraints", f.ready,
             f.failed, f.reason);
   ck_frame_end(&f);
   ck_session_wait(ck, s, done + 1);
   if ((s->w != 300) || (s->h != 150))
     tk_fail(ck->tk, "resize: the session is %dx%d, the window is 300x150", s->w, s->h);
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_expect(ck, &f, LEFT, RIGHT, "resize");
   ck_frame_end(&f);
}

/* A toplevel that unmaps is closed in the list and is a new one when it maps
 * again (e_comp_wl_toplevel_list.c): the source of the old handle is
 * stopped, and the new handle makes a source that works. */
static void
_unmapped(Ck *ck, Ck_List *list)
{
   Ck_Session old, now;
   Ck_Frame f;
   Win late;
   int configured;

   /* A window of ours, which paints only what the test commits: one that
    * paints on every configure could repaint after the test's paint. */
   _win_new(&late, ck, LATE_ID, 0);
   ck_session_toplevel(ck, &old, ck_list_wait(list, LATE_ID)->handle, 0);
   wl_surface_attach(late.surface, NULL, 0, 0);
   wl_surface_commit(late.surface);
   tk_settle(ck->tk);
   configured = late.configured;
   wl_surface_commit(late.surface);
   while (late.configured == configured)
     if (wl_display_dispatch(tk_display(ck->tk)) < 0) tk_fail(ck->tk, "the display went");
   _win_paint(&late, LEFT, RIGHT, W, H);
   _session_stopped_wait(ck, &old, "unmapped");
   ck_session_toplevel(ck, &now, _list_open_wait(list, LATE_ID)->handle, 0);
   if (now.stopped) tk_fail(ck->tk, "unmapped: the session of the new handle is stopped");
   _win_paint(&late, YELLOW, CYAN, W, H);
   ck_frame_begin(ck, &now, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_expect(ck, &f, YELLOW, CYAN, "unmapped");
   ck_frame_end(&f);
   _win_del(&late);
}

/* A window that commits and, in the same breath, a source, a session and a
 * frame for it: E reads all of it before it updates the window from the
 * commit. The window then stays idle, and the frame still comes, with the
 * commit. */
static void
_commit_then_source(Ck *ck, Ck_List *list)
{
   struct ext_image_capture_source_v1 *source;
   Ck_Toplevel *top;
   Ck_Session s;
   Ck_Frame f;
   Win win;

   _win_new(&win, ck, RACE_ID, 0);
   top = ck_list_wait(list, RACE_ID);
   memset(&s, 0, sizeof(s));
   s.w = W;
   s.h = H;
   _win_paint(&win, YELLOW, CYAN, W, H);
   source = ext_foreign_toplevel_image_capture_source_manager_v1_create_source(ck->toplevels,
                                                                              top->handle);
   s.session = ext_image_copy_capture_manager_v1_create_session(ck->manager, source, 0);
   ext_image_capture_source_v1_destroy(source);
   ext_image_copy_capture_session_v1_add_listener(s.session, &_ck_session_listener, &s);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_expect(ck, &f, YELLOW, CYAN, "commit-then-source");
   ck_frame_end(&f);
   ext_image_copy_capture_session_v1_destroy(s.session);
   _win_del(&win);
}

/* A client that goes while its frame waits, with or without destroying what
 * it made, leaves the window and E as they were. */
static void
_abandon(Tk *owner)
{
   int variant;

   for (variant = 0; variant < 3; variant++)
     {
        Tk *tk = tk_connect(PROG);
        Ck ck;
        Ck_List list;
        Ck_Session s;
        Ck_Frame f, pending;

        ck_init(&ck, tk);
        ck_list_init(&list, tk);
        ck_session_toplevel(&ck, &s, ck_list_wait(&list, APP_ID)->handle, 0);
        ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
        ck_frame_wait(&ck, &f);
        if (!f.ready) tk_fail(tk, "abandon: the frame failed with reason %u", f.reason);
        ck_frame_end(&f);
        if (variant < 2)
          {
             _frame_idle(&ck, &s, &pending);
             if (variant == 0)
               {
                  ext_image_copy_capture_frame_v1_destroy(pending.frame);
                  ext_image_copy_capture_session_v1_destroy(s.session);
                  tk_sync(tk);
               }
          }
        tk_disconnect(tk);
        tk_expect(owner, APP_ID);
        tk_sync(owner);
     }
}

/* The toplevel goes: its session is stopped, and a frame begun after fails. */
static void
_closed(Ck *ck, Ck_List *list)
{
   Tk_Toplevel *top;
   Ck_Session s;
   Ck_Frame f;

   top = tk_toplevel_new(ck->tk, CLOSED_ID, "closed", W, H);
   ck_session_toplevel(ck, &s, ck_list_wait(list, CLOSED_ID)->handle, 0);
   tk_toplevel_del(top);
   _session_stopped_wait(ck, &s, "closed");
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(ck, &f);
   if ((!f.failed) || (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED))
     tk_fail(ck->tk, "closed: ready %d failed %d reason %u, wanted stopped", f.ready, f.failed,
             f.reason);
   ck_frame_end(&f);
}

static void
_hidden_and_shown(void)
{
   Tk *tk = tk_connect(PROG);

   if (tk_global_version(tk, "ext_foreign_toplevel_image_capture_source_manager_v1"))
     tk_fail(tk, "hidden: the toplevel source is advertised without screen_capture");
   tk_disconnect(tk);

   ck_privilege_grant(PROG);
   tk = tk_connect(PROG);
   if (tk_global_version(tk, "ext_foreign_toplevel_image_capture_source_manager_v1") != 1)
     tk_fail(tk, "shown: the toplevel source is version %u, wanted 1",
             tk_global_version(tk, "ext_foreign_toplevel_image_capture_source_manager_v1"));
   tk_disconnect(tk);
}

/* Where no canvas can be made to draw a window on (E on the wl_wl backend),
 * the source is made and the session has its constraints, and every frame
 * fails. */
static void
_no_canvas(void)
{
   Ck ck;
   Ck_List list;
   Ck_Session s;
   Ck_Frame f;
   Win win;
   Tk *tk;
   int i;

   ck_privilege_grant(PROG);
   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_list_init(&list, tk);
   _win_new(&win, &ck, APP_ID, 0);
   ck_session_toplevel(&ck, &s, ck_list_wait(&list, APP_ID)->handle, 0);
   _constraints(&ck, &s);
   for (i = 0; i < 2; i++)
     {
        ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
        ck_frame_wait(&ck, &f);
        if ((!f.failed) || (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_UNKNOWN))
          tk_fail(tk, "no-canvas: ready %d failed %d reason %u, wanted unknown", f.ready,
                  f.failed, f.reason);
        ck_frame_end(&f);
     }
   if (s.stopped) tk_fail(tk, "no-canvas: the session was stopped");
   tk_disconnect(tk);
}

/* Not a test, and not run by meson: E_TEST_CAPTURE_ONLY=bench has the window
 * captured BENCH_FRAMES times while the client changes a square of it before
 * each, or all of it with E_TEST_CAPTURE_BENCH_REPAINT=1, and tells how long
 * a frame took from its request to its being ready, and how many frames E
 * drew on the main canvas for each. E_TEST_CAPTURE_BENCH_SIZE=WxH sets the
 * size of the window. A frame gets a buffer of its own, allocated within the
 * time measured, unless E_TEST_CAPTURE_BENCH_REUSE=1: then one buffer serves
 * every frame, as a capturer that keeps its buffers does, and the client tells
 * no damage of it. With E_TEST_CAPTURE_DMABUF=1 (a build with dmabuf) the
 * buffers are dmabufs, which are not read back: the time is that of E's. */
static void
_bench(Ck *ck, Ck_List *list, int w, int h, int repaint)
{
   const int reuse = (getenv("E_TEST_CAPTURE_BENCH_REUSE") != NULL);
   double total = 0.0, start;
   unsigned int before;
   Ck_Session s;
   Ck_Frame f;
   Win win;
   int i;

   _win_new(&win, ck, APP_ID, 0);
   _win_paint(&win, LEFT, RIGHT, w, h);
   tk_settle(ck->tk);
   ck_session_toplevel(ck, &s, ck_list_wait(list, APP_ID)->handle, 0);
   ck_session_wait(ck, &s, 1);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait_done(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "bench: the first frame failed with reason %u", f.reason);
   if (!reuse) ck_frame_end(&f);
   before = _frames_count();
   start = tk_now();
   for (i = 0; i < BENCH_FRAMES; i++)
     {
        double asked;

        if (repaint)
          _win_paint(&win, (i & 1) ? RIGHT : LEFT, (i & 1) ? LEFT : RIGHT, w, h);
        else
          _win_square(&win, (i * 37) % (win.w - SQUARE_SIZE), SQUARE_Y);
        asked = tk_now();
        if (reuse)
          {
             ext_image_copy_capture_frame_v1_destroy(f.frame);
             f.ready = f.failed = f.damage_count = 0;
             ck_frame_begin_damaged(&s, &f, f.buffer, NULL, 0);
          }
        else
          ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
        ck_frame_wait_done(ck, &f);
        if (!f.ready) tk_fail(ck->tk, "bench: frame %d failed with reason %u", i, f.reason);
        total += tk_now() - asked;
        if (!reuse) ck_frame_end(&f);
     }
   printf(PROG ": bench %dx%d: %.3f ms from request to ready, %.3f ms per loop, "
          "%.2f frames drawn per frame captured\n", s.w, s.h, (total * 1000.0) / BENCH_FRAMES,
          ((tk_now() - start) * 1000.0) / BENCH_FRAMES,
          (double)(_frames_count() - before) / BENCH_FRAMES);
   if (reuse) ck_frame_end(&f);
   _win_del(&win);
}

/* A window that is minimized gets the callbacks of its frames from the
 * capturer that asks for them, and from nobody once the capturer is gone. */
static void
_abandon_iconified(Ck *owner)
{
   unsigned int mask = WL_TEST_CLIENT_STATE_ICONIFIED | WL_TEST_CLIENT_STATE_VISIBLE;
   Tk *tk;
   Ck ck;
   Ck_List list;
   Ck_Session s;
   Ck_Frame f, pending;
   Win hidden;
   unsigned int id;
   int before;

   _win_new(&hidden, owner, ABANDON_ID, 0);
   id = tk_expect(owner->tk, ABANDON_ID)->id;
   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_list_init(&list, tk);
   ck_session_toplevel(&ck, &s, ck_list_wait(&list, ABANDON_ID)->handle, 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_expect(&ck, &f, LEFT, RIGHT, "abandon: shown");
   ck_frame_end(&f);
   tk_action(owner->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(owner->tk, ABANDON_ID, mask, WL_TEST_CLIENT_STATE_ICONIFIED,
                  "abandon: iconified");
   _frame_idle(&ck, &s, &f);
   before = hidden.callbacks;
   _win_frame_request(&hidden);
   _win_paint(&hidden, CYAN, CYAN, W, H);
   tk_sync(owner->tk);
   _frame_expect(&ck, &f, CYAN, CYAN, "abandon: iconified");
   ck_frame_end(&f);
   _callback_wait(owner, &hidden, before, "abandon: the callback of a captured frame");
   _frame_idle(&ck, &s, &pending);
   tk_disconnect(tk);
   tk_settle(owner->tk);

   before = hidden.callbacks;
   _win_frame_request(&hidden);
   _win_paint(&hidden, MAGENTA, MAGENTA, W, H);
   tk_settle(owner->tk);
   tk_settle(owner->tk);
   if (hidden.callbacks != before)
     tk_fail(owner->tk, "abandon: a minimized window got %d callbacks after its capturer went",
             hidden.callbacks - before);
   tk_action(owner->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(owner->tk, ABANDON_ID, mask, WL_TEST_CLIENT_STATE_VISIBLE, "abandon: restored");
   _callback_wait(owner, &hidden, before, "abandon: restored");
   _win_del(&hidden);
}

#define IN_PLACE_ID "ck.inplace"
#define IN_PLACE_PADDING 0xa5
#define IN_PLACE_CHANGES 7

/* The memory of a buffer, which may not start at a pool's first byte (the
 * kit's ck_shm_buffer() always does), and the frame of the kit that is made
 * on it. */
typedef struct
{
   Ck_Frame f;
   uint8_t *map;
   size_t map_size;
   uint8_t *bytes;
   int stride;
} In_Place_Target;

/* A buffer of w x h whose rows are stride bytes apart and that starts offset
 * bytes into its pool, every byte of it the padding value. */
static void
_in_place_target_new(Ck *ck, In_Place_Target *t, int w, int h, int stride, int offset)
{
   struct wl_shm_pool *pool;
   int fd;

   memset(t, 0, sizeof(*t));
   t->stride = stride;
   t->map_size = ((size_t)stride * h) + offset;
   fd = memfd_create("in-place", MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, t->map_size) < 0)) tk_fail(ck->tk, "in place: no memory");
   t->map = mmap(NULL, t->map_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (t->map == MAP_FAILED) tk_fail(ck->tk, "in place: cannot map a buffer");
   memset(t->map, IN_PLACE_PADDING, t->map_size);
   t->bytes = t->map + offset;
   pool = wl_shm_create_pool(ck->shm, fd, t->map_size);
   t->f.w = w;
   t->f.h = h;
   t->f.stride = stride;
   t->f.buffer = wl_shm_pool_create_buffer(pool, offset, w, h, stride, WL_SHM_FORMAT_ARGB8888);
   wl_shm_pool_destroy(pool);
   close(fd);
}

static void
_in_place_target_del(In_Place_Target *t)
{
   wl_buffer_destroy(t->f.buffer);
   munmap(t->map, t->map_size);
}

/* Captures the window in the target and waits for the frame, telling the
 * capturer's damage of the buffer: what it does not hold of the window. */
static void
_in_place_capture(Ck *ck, Ck_Session *s, In_Place_Target *t, const int32_t (*damage)[4],
                  int count, const char *what)
{
   t->f.ready = t->f.failed = t->f.damage_count = 0;
   ck_frame_begin_damaged(s, &t->f, t->f.buffer, damage, count);
   ck_frame_wait_done(ck, &t->f);
   ext_image_copy_capture_frame_v1_destroy(t->f.frame);
   t->f.frame = NULL;
   if (!t->f.ready) tk_fail(ck->tk, "%s: the frame failed with reason %u", what, t->f.reason);
}

/* The window as the client drew it, and what the capturers must have. */
static uint32_t _in_place_expected[W * H];

/* Where the change n of the client is, and its colour: a square of its own. */
static void
_in_place_square_get(int n, int *x, int *y, uint32_t *color)
{
   static const uint32_t colors[IN_PLACE_CHANGES] =
   {
      GREEN, YELLOW, CYAN, MAGENTA, 0xff808000, 0xff008080, 0xff800080
   };

   *x = 6 + (n * 26);
   *y = 10 + ((n % 3) * 24);
   *color = colors[n];
}

static void
_in_place_change(Win *win, int n)
{
   uint32_t color;
   int x, y, i, j;

   _in_place_square_get(n, &x, &y, &color);
   for (j = y; j < (y + SQUARE_SIZE); j++)
     for (i = x; i < (x + SQUARE_SIZE); i++)
       {
          win->pixels[(j * win->w) + i] = color;
          _in_place_expected[(j * W) + i] = color;
       }
   wl_surface_attach(win->surface, win->buffer, 0, 0);
   wl_surface_damage(win->surface, x, y, SQUARE_SIZE, SQUARE_SIZE);
   wl_surface_commit(win->surface);
}

/* Every pixel of the window, and not a byte of what follows the pixels of a
 * row. */
static void
_in_place_check(Ck *ck, const In_Place_Target *t, const char *what)
{
   int x, y, i;

   for (y = 0; y < H; y++)
     {
        const uint8_t *row = t->bytes + ((size_t)y * t->stride);

        for (x = 0; x < W; x++)
          {
             uint32_t got;

             memcpy(&got, row + (x * 4), 4);
             if (!ck_pixel_is(ck, got, _in_place_expected[(y * W) + x]))
               tk_fail(ck->tk, "%s: %#x at %d,%d, wanted %#x", what, got, x, y,
                       _in_place_expected[(y * W) + x]);
          }
        for (i = W * 4; i < t->stride; i++)
          if (row[i] != IN_PLACE_PADDING)
            tk_fail(ck->tk, "%s: byte %d of row %d, after its pixels, is %#x: not left alone",
                    what, i, y, row[i]);
     }
}

/* A window of an app_id of its own: the list keeps the toplevels that closed,
 * and finds the first of the id. Two sessions are on one source, so that one
 * canvas draws for both. */
static void
_in_place_window_new(Win *win, Ck *ck, Ck_List *list, Ck_Session *sessions, int count)
{
   static int generation;
   char app_id[32];
   int i;

   snprintf(app_id, sizeof(app_id), IN_PLACE_ID ".%d", generation++);
   _win_new(win, ck, app_id, 0);
   for (i = 0; i < (W * H); i++) _in_place_expected[i] = ((i % W) < (W / 2)) ? LEFT : RIGHT;
   if (count == 2)
     ck_session_toplevel_pair(ck, &sessions[0], &sessions[1], ck_list_wait(list, app_id)->handle);
   else
     ck_session_toplevel(ck, &sessions[0], ck_list_wait(list, app_id)->handle, 0);
   for (i = 0; i < count; i++)
     if ((sessions[i].w != W) || (sessions[i].h != H))
       tk_fail(ck->tk, "in place: a session of %dx%d for a window of %dx%d", sessions[i].w,
               sessions[i].h, W, H);
}

/* Two sessions on a window, each with a buffer of its own: they are captured
 * in turns as the client changes the window, so that each has its own
 * history of damage and is right every time, whatever the other did. The
 * layouts of the buffers are given: the sessions are not alike in the strides
 * they draw in. */
static void
_in_place_sessions(Ck *ck, Ck_List *list, const int strides[2], const int offsets[2],
                   const char *name)
{
   /* Which sessions are captured after each change. */
   static const int masks[IN_PLACE_CHANGES] = { 3, 1, 2, 1, 3, 2, 3 };
   static const int32_t whole[1][4] = { { 0, 0, W, H } };
   In_Place_Target targets[2];
   Ck_Session s[2];
   Win win;
   char what[96];
   int i, n;

   _in_place_window_new(&win, ck, list, s, 2);
   for (i = 0; i < 2; i++)
     {
        _in_place_target_new(ck, &targets[i], W, H, strides[i], offsets[i]);
        snprintf(what, sizeof(what), "%s: first frame of session %d", name, i);
        _in_place_capture(ck, &s[i], &targets[i], whole, 1, what);
        _in_place_check(ck, &targets[i], what);
     }
   for (n = 0; n < IN_PLACE_CHANGES; n++)
     {
        _in_place_change(&win, n);
        for (i = 0; i < 2; i++)
          {
             if (!(masks[n] & (1 << i))) continue;
             snprintf(what, sizeof(what), "%s: change %d in session %d", name, n, i);
             _in_place_capture(ck, &s[i], &targets[i], NULL, 0, what);
             _in_place_check(ck, &targets[i], what);
          }
     }
   for (i = 0; i < 2; i++)
     {
        _in_place_target_del(&targets[i]);
        ext_image_copy_capture_session_v1_destroy(s[i].session);
     }
   _win_del(&win);
}

/* One session cycling three buffers, each told what it lacks of the window:
 * the changes of the two frames made in the other two. */
static void
_in_place_three_buffers(Ck *ck, Ck_List *list)
{
   static const int32_t whole[1][4] = { { 0, 0, W, H } };
   In_Place_Target targets[3];
   Ck_Session s;
   Win win;
   char what[96];
   int i, n;

   _in_place_window_new(&win, ck, list, &s, 1);
   for (i = 0; i < 3; i++) _in_place_target_new(ck, &targets[i], W, H, W * 4, 0);
   for (n = 0; n < IN_PLACE_CHANGES; n++)
     {
        int32_t lacks[2][4];
        int back, x, y, count = 0;
        uint32_t color;

        _in_place_change(&win, n);
        for (back = 2; (back >= 1) && (n >= 3); back--)
          {
             _in_place_square_get(n - back, &x, &y, &color);
             lacks[count][0] = x;
             lacks[count][1] = y;
             lacks[count][2] = SQUARE_SIZE;
             lacks[count][3] = SQUARE_SIZE;
             count++;
          }
        snprintf(what, sizeof(what), "three buffers: change %d in buffer %d", n, n % 3);
        _in_place_capture(ck, &s, &targets[n % 3], (n < 3) ? whole : lacks, (n < 3) ? 1 : count,
                          what);
        _in_place_check(ck, &targets[n % 3], what);
     }
   for (i = 0; i < 3; i++) _in_place_target_del(&targets[i]);
   ext_image_copy_capture_session_v1_destroy(s.session);
   _win_del(&win);
}

/* The pool of a buffer is cut short after the buffer was made, as a client
 * that has a bug or means harm does: the capture writes in what the file no
 * longer holds, which ends the client with an error, and E goes on. */
static void
_in_place_truncated(Ck *owner)
{
   const struct wl_interface *iface = NULL;
   static const int32_t whole[1][4] = { { 0, 0, W, H } };
   Ck_List list;
   Ck_Session s;
   Ck_Frame f = { .w = W, .h = H, .stride = W * 4 };
   Win win;
   Tk *tk, *other;
   Ck ck;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   double end;
   int fd, code;

   _win_new(&win, owner, IN_PLACE_ID ".truncated", 0);
   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_list_init(&list, tk);
   ck_session_toplevel(&ck, &s, ck_list_wait(&list, IN_PLACE_ID ".truncated")->handle, 0);
   buffer = ck_shm_buffer(&ck, W, H, W * 4, WL_SHM_FORMAT_ARGB8888, &pixels, &fd);
   if (ftruncate(fd, ((off_t)W * H * 4) / 2) < 0) tk_fail(tk, "ftruncate: %m");
   ck_frame_begin_damaged(&s, &f, buffer, whole, 1);
   end = tk_now() + tk_wait_seconds();
   while ((code = tk_protocol_error(tk, &iface)) < 0)
     if (tk_now() > end) tk_fail(tk, "truncated: no error after %d seconds", tk_wait_seconds());
   if ((iface != &wl_buffer_interface) || (code != WL_SHM_ERROR_INVALID_FD))
     tk_fail(tk, "truncated: error %d on %s, wanted invalid_fd on wl_buffer", code,
             iface ? iface->name : "nothing");
   munmap(pixels, (size_t)W * H * 4);
   close(fd);
   tk_disconnect(tk);

   other = tk_connect(PROG);
   tk_sync(other);
   tk_disconnect(other);
   _win_del(&win);
}

/* The software canvas draws in the memory of the capturer's buffer when it
 * can; what is there must be what a copy of its own buffer gives, for any
 * history of sessions and buffers, and any layout of the memory. */
static void
_in_place(Ck *ck, Ck_List *list)
{
   const int aligned[2] = { W * 4, W * 4 };
   const int padded[2] = { (W * 4) + 32, (W * 4) + 64 };
   /* A row not a multiple of 4 bytes apart, and memory that is not either:
    * they cannot be drawn in, and are beside buffers that can. */
   const int odd_strides[2] = { (W * 4) + 32, (W * 4) + 2 };
   const int skewed_strides[2] = { W * 4, (W * 4) + 32 };
   const int skewed_offsets[2] = { 0, 2 };
   const int no_offsets[2] = { 0, 0 };

   _in_place_sessions(ck, list, aligned, no_offsets, "in place two sessions");
   _in_place_sessions(ck, list, padded, no_offsets, "in place padded rows");
   _in_place_sessions(ck, list, odd_strides, no_offsets, "in place odd stride beside a padded one");
   _in_place_sessions(ck, list, skewed_strides, skewed_offsets,
                      "in place unaligned memory beside aligned");
   _in_place_three_buffers(ck, list);
   _in_place_truncated(ck);
}

int
main(int argc, char **argv)
{
   Ck ck;
   Ck_List list;
   Ck_Session s;
   Win win;
   Tk *tk;

   if ((argc > 1) && (!strcmp(argv[1], "no-canvas")))
     {
        _no_canvas();
        printf(PROG ": ok\n");
        return 0;
     }
   _hidden_and_shown();

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   _ctx_init(tk);
   ck_list_init(&list, tk);
   if ((getenv("E_TEST_CAPTURE_ONLY")) && (!strcmp(getenv("E_TEST_CAPTURE_ONLY"), "bench")))
     {
        const char *size = getenv("E_TEST_CAPTURE_BENCH_SIZE");
        int w = W, h = H;

        if ((size) && (sscanf(size, "%dx%d", &w, &h) != 2)) tk_fail(tk, "bad bench size %s", size);
        if ((w <= SQUARE_SIZE) || (h < (SQUARE_Y + SQUARE_SIZE)))
          tk_fail(tk, "bench size %dx%d: the square of %d pixels at y %d needs a width over "
                  "%d and a height of %d at least", w, h, SQUARE_SIZE, SQUARE_Y, SQUARE_SIZE,
                  SQUARE_Y + SQUARE_SIZE);
        _bench(&ck, &list, w, h, (getenv("E_TEST_CAPTURE_BENCH_REPAINT") != NULL));
        tk_disconnect(tk);
#ifdef CK_WITH_DMABUF
        ck_dmabuf_fini();
#endif
        return 0;
     }
   _win_new(&win, &ck, APP_ID, 0);
   ck_session_toplevel(&ck, &s, ck_list_wait(&list, APP_ID)->handle, 0);
   _constraints(&ck, &s);
   _first(&ck, &s);
   _idle_and_change(&ck, &s, &win);
   _covered(&ck, &s, &win);
   _iconified(&ck, &s, &win);
   _callback_none_without_capture(&ck);
   _other_desk(&ck, &s, &win);
   _no_border(&ck, &list);
   _resize(&ck, &s, &win);
   _unmapped(&ck, &list);
   _commit_then_source(&ck, &list);
   _abandon(tk);
   _abandon_iconified(&ck);
   _closed(&ck, &list);
   _in_place(&ck, &list);
   if (s.stopped) tk_fail(tk, "the session of the window was stopped by none of this");

   printf(PROG ": ok\n");
   _win_del(&win);
   tk_disconnect(tk);
#ifdef CK_WITH_DMABUF
   ck_dmabuf_fini();
#endif
   return 0;
}
