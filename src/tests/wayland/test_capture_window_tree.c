/* A window as a source of ext_image_copy_capture_v1 holds all of its surface
 * tree: the subsurfaces, stacked, placed and scaled as they are shown, with
 * the viewport, buffer scale and buffer transform of each. A frame is the
 * size of the toplevel's surface in buffer pixels, and subsurfaces beyond it
 * are cut. A popup is not part of the window.
 *
 * The cases that change the tree capture once before they do, so that what a
 * change of the tree makes of the next frame is what is looked at, not only
 * the first one. The ones that only build a tree (clipped, nested, viewport,
 * scale, transform) look at the first frame, as a capturer that starts late
 * does. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "e_wl_capturekit.h"
#include "viewporter-client-protocol.h"

#define PROG "test-capture-window-tree"
#define SIZE 200
#define RED 0xffff0000
#define GREEN 0xff00ff00
#define BLUE 0xff0000ff
#define YELLOW 0xffffff00

typedef struct
{
   Tk *tk;
   Ck ck;
   Ck_List list;
   struct wl_test *tester;
   struct wl_subcompositor *subcompositor;
   struct wp_viewporter *viewporter;
   unsigned int argb;
   int answered;
} Env;

typedef struct
{
   Env *env;
   struct wl_surface *surface;
   struct xdg_surface *xdg_surface;
   struct xdg_toplevel *toplevel;
   int configured;
   Ck_Session session;
   /* The frame last captured, whose buffer the next one reuses: what the
    * compositor does not report as damaged stays as it was. */
   Ck_Frame kept;
   int has_kept;
} Win;

typedef struct
{
   struct wl_surface *surface;
   struct wl_subsurface *sub;
   struct wp_viewport *viewport;
} Sub;

static void
_win_surface_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   Win *win = data;

   xdg_surface_ack_configure(s, serial);
   win->configured++;
}

static const struct xdg_surface_listener _win_surface_listener = { _win_surface_configure };

static void
_win_toplevel_configure(void *d CK_UNUSED, struct xdg_toplevel *t CK_UNUSED,
                        int32_t w CK_UNUSED, int32_t h CK_UNUSED, struct wl_array *s CK_UNUSED)
{
}

static void
_win_toplevel_close(void *d CK_UNUSED, struct xdg_toplevel *t CK_UNUSED)
{
}

static void
_win_toplevel_bounds(void *d CK_UNUSED, struct xdg_toplevel *t CK_UNUSED,
                     int32_t w CK_UNUSED, int32_t h CK_UNUSED)
{
}

static void
_win_toplevel_caps(void *d CK_UNUSED, struct xdg_toplevel *t CK_UNUSED,
                   struct wl_array *c CK_UNUSED)
{
}

static const struct xdg_toplevel_listener _win_toplevel_listener =
{
   _win_toplevel_configure, _win_toplevel_close, _win_toplevel_bounds, _win_toplevel_caps
};

static void
_env_pixel(void *data, struct wl_test *t CK_UNUSED, int32_t x CK_UNUSED, int32_t y CK_UNUSED,
           uint32_t argb)
{
   Env *env = data;

   env->argb = argb;
   env->answered = 1;
}

static const struct wl_test_listener _env_listener = { .pixel = _env_pixel };

static void
_env_init(Env *env)
{
   ck_privilege_grant(PROG);
   memset(env, 0, sizeof(*env));
   env->tk = tk_connect(PROG);
   ck_init(&env->ck, env->tk);
   ck_list_init(&env->list, env->tk);
   env->subcompositor = tk_bind(env->tk, &wl_subcompositor_interface, 1);
   if (!env->subcompositor) tk_fail(env->tk, "no wl_subcompositor");
   env->viewporter = tk_bind(env->tk, &wp_viewporter_interface, 1);
   if (!env->viewporter) tk_fail(env->tk, "no wp_viewporter");
   env->tester = tk_bind(env->tk, &wl_test_interface, 25);
   if (!env->tester) tk_fail(env->tk, "no wl_test version 25");
   wl_test_add_listener(env->tester, &_env_listener, env);
   /* E animates its pointer, which changes the output and not the window. */
   wl_test_pointer_hide(env->tester);
   tk_sync(env->tk);
}

/* A buffer of one colour, or with this colour on its left half and that one
 * on its right half. */
static struct wl_buffer *
_buffer(Env *env, int w, int h, uint32_t left, uint32_t right)
{
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int x, y;

   buffer = ck_shm_buffer(&env->ck, w, h, w * 4, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   for (y = 0; y < h; y++)
     for (x = 0; x < w; x++)
       pixels[(y * w) + x] = (x < (w / 2)) ? left : right;
   return buffer;
}

static void
_paint(Env *env, struct wl_surface *surface, int w, int h, uint32_t left, uint32_t right)
{
   wl_surface_attach(surface, _buffer(env, w, h, left, right), 0, 0);
   wl_surface_damage_buffer(surface, 0, 0, w, h);
   wl_surface_commit(surface);
}

/* A toplevel that does nothing but ack a configure, so that what it shows is
 * what the test commits, painted in its colour. */
static void
_win_new(Win *win, Env *env, const char *app_id, uint32_t color)
{
   memset(win, 0, sizeof(*win));
   win->env = env;
   win->surface = tk_surface_new(env->tk);
   win->xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(env->tk), win->surface);
   xdg_surface_add_listener(win->xdg_surface, &_win_surface_listener, win);
   win->toplevel = xdg_surface_get_toplevel(win->xdg_surface);
   xdg_toplevel_add_listener(win->toplevel, &_win_toplevel_listener, win);
   xdg_toplevel_set_app_id(win->toplevel, app_id);
   wl_surface_commit(win->surface);
   while (!win->configured)
     if (wl_display_dispatch(tk_display(env->tk)) < 0) tk_fail(env->tk, "the display went");
   _paint(env, win->surface, SIZE, SIZE, color, color);
   tk_settle(env->tk);
}

static void
_win_del(Win *win)
{
   if (win->has_kept) ck_frame_end(&win->kept);
   ext_image_copy_capture_session_v1_destroy(win->session.session);
   xdg_toplevel_destroy(win->toplevel);
   xdg_surface_destroy(win->xdg_surface);
   wl_surface_destroy(win->surface);
   tk_settle(win->env->tk);
}

static void
_win_session(Win *win, const char *app_id)
{
   ck_session_toplevel(&win->env->ck, &win->session, ck_list_wait(&win->env->list, app_id)->handle,
                       0);
}

/* A synchronized subsurface of parent, w x h and of one colour, with its
 * state cached until the parent commits. */
static void
_sub_new(Sub *sub, Env *env, struct wl_surface *parent, int x, int y, int w, int h,
         uint32_t color)
{
   memset(sub, 0, sizeof(*sub));
   sub->surface = tk_surface_new(env->tk);
   sub->sub = wl_subcompositor_get_subsurface(env->subcompositor, sub->surface, parent);
   wl_subsurface_set_position(sub->sub, x, y);
   _paint(env, sub->surface, w, h, color, color);
}

static void
_sub_del(Sub *sub)
{
   if (sub->viewport) wp_viewport_destroy(sub->viewport);
   wl_subsurface_destroy(sub->sub);
   wl_surface_destroy(sub->surface);
}

/* A frame of the window that reuses the buffer of the one before, with no
 * damage of the client's own: only what E reports as changed is written. */
static Ck_Frame *
_frame_get(Win *win)
{
   Env *env = win->env;
   Ck_Frame *f = &win->kept;

   if (!win->has_kept)
     {
        ck_frame_begin(&env->ck, &win->session, f, WL_SHM_FORMAT_ARGB8888);
        win->has_kept = 1;
     }
   else
     {
        ext_image_copy_capture_frame_v1_destroy(f->frame);
        f->ready = f->failed = f->damage_count = 0;
        ck_frame_begin_damaged(&win->session, f, f->buffer, NULL, 0);
     }
   ck_frame_wait(&env->ck, f);
   if (!f->ready)
     tk_fail(env->tk, "the frame failed with reason %u", f->reason);
   return f;
}

static void
_expect(Env *env, const Ck_Frame *f, int x, int y, uint32_t want, const char *what)
{
   uint32_t got = ck_pixel(f, x, y);

   if (!ck_pixel_is(&env->ck, got, want))
     tk_fail(env->tk, "%s: %#x at %d,%d, wanted %#x", what, got, x, y, want);
}

/* Captures the window, and checks the pixels given as x, y, colour. */
static void
_look(Win *win, const char *what, const uint32_t (*points)[3], int count)
{
   Ck_Frame *f = _frame_get(win);
   int i;

   for (i = 0; i < count; i++)
     _expect(win->env, f, points[i][0], points[i][1], points[i][2], what);
}

#define LOOK(win, what, ...) \
  do \
    { \
       static const uint32_t _points[][3] = { __VA_ARGS__ }; \
       _look(win, what, _points, (sizeof(_points) / sizeof(_points[0]))); \
    } \
  while (0)

/* Asks for a frame when nothing changed since the last one: it waits, its
 * buffer holding what the last one wrote. The caller changes the window and
 * waits for it. */
static void
_frame_idle(Win *win)
{
   static const int32_t whole[1][4] = { { 0, 0, 1 << 20, 1 << 20 } };
   Ck_Frame *f = &win->kept;

   ext_image_copy_capture_frame_v1_destroy(f->frame);
   f->ready = f->failed = f->damage_count = 0;
   ck_frame_begin_damaged(&win->session, f, f->buffer, whole, 1);
   tk_sync(win->env->tk);
   if (f->ready || f->failed)
     tk_fail(win->env->tk, "idle: a frame came, ready %d failed %d, with nothing changed",
             f->ready, f->failed);
}

/* The frame asked for by _frame_idle(), once the window changed. */
static Ck_Frame *
_frame_idle_wait(Win *win)
{
   Ck_Frame *f = &win->kept;

   ck_frame_wait(&win->env->ck, f);
   if (!f->ready)
     tk_fail(win->env->tk, "the frame failed with reason %u", f->reason);
   return f;
}

static void
_above(Env *env)
{
   Win win;
   Sub sub;

   _win_new(&win, env, "ck.tree.above", RED);
   _win_session(&win, "ck.tree.above");
   LOOK(&win, "above: before", { 20, 20, RED });
   _sub_new(&sub, env, win.surface, 10, 10, 50, 50, GREEN);
   wl_surface_commit(win.surface);
   LOOK(&win, "above", { 20, 20, GREEN }, { 59, 59, GREEN }, { 60, 60, RED },
        { 9, 9, RED }, { 100, 100, RED });
   _sub_del(&sub);
   _win_del(&win);
}

/* Two overlapping subsurfaces restacked against each other. A subsurface
 * placed below its parent is not covered: E keeps it above (sub.list has no
 * place under the parent). */
static void
_restack(Env *env)
{
   Win win;
   Sub below, above;

   _win_new(&win, env, "ck.tree.restack", RED);
   _win_session(&win, "ck.tree.restack");
   _sub_new(&below, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&above, env, win.surface, 30, 30, 50, 50, BLUE);
   wl_surface_commit(win.surface);
   LOOK(&win, "restack: created", { 40, 40, BLUE }, { 20, 20, GREEN }, { 70, 70, BLUE });
   wl_subsurface_place_below(above.sub, below.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "restack: placed below", { 40, 40, GREEN }, { 20, 20, GREEN }, { 70, 70, BLUE });
   wl_subsurface_place_above(above.sub, below.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "restack: placed above", { 40, 40, BLUE });
   _sub_del(&above);
   _sub_del(&below);
   _win_del(&win);
}

static void
_moved(Env *env)
{
   Win win;
   Sub sub;

   _win_new(&win, env, "ck.tree.moved", RED);
   _win_session(&win, "ck.tree.moved");
   _sub_new(&sub, env, win.surface, 10, 10, 50, 50, GREEN);
   wl_surface_commit(win.surface);
   LOOK(&win, "moved: before", { 20, 20, GREEN }, { 110, 110, RED });
   wl_subsurface_set_position(sub.sub, 100, 100);
   wl_surface_commit(win.surface);
   LOOK(&win, "moved", { 20, 20, RED }, { 110, 110, GREEN });
   _sub_del(&sub);
   _win_del(&win);
}

static void
_clipped(Env *env)
{
   Win win;
   Sub sub;

   _win_new(&win, env, "ck.tree.clipped", RED);
   _win_session(&win, "ck.tree.clipped");
   _sub_new(&sub, env, win.surface, 180, 180, 50, 50, GREEN);
   wl_surface_commit(win.surface);
   if ((win.session.w != SIZE) || (win.session.h != SIZE))
     tk_fail(env->tk, "clipped: the session is %dx%d, the window is %dx%d", win.session.w,
             win.session.h, SIZE, SIZE);
   LOOK(&win, "clipped", { 190, 190, GREEN }, { 179, 179, RED }, { 199, 199, GREEN });
   _sub_del(&sub);
   _win_del(&win);
}

static void
_nested(Env *env)
{
   Win win;
   Sub sub, subsub;

   _win_new(&win, env, "ck.tree.nested", RED);
   _win_session(&win, "ck.tree.nested");
   _sub_new(&sub, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&subsub, env, sub.surface, 5, 5, 10, 10, BLUE);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "nested", { 20, 20, BLUE }, { 14, 14, GREEN }, { 25, 25, GREEN }, { 40, 40, GREEN });
   _sub_del(&subsub);
   _sub_del(&sub);
   _win_del(&win);
}

/* A tree captured in a buffer whose rows are longer than its pixels, as a
 * capturer that aligns its rows has: what the software canvas draws in place
 * must leave the bytes after the pixels as they were, and the change of a
 * subsurface, told by the compositor alone, must reach the same buffer. */
#define PADDING 0xa5
#define PADDING_BYTES 32

static void
_padded_expect(Env *env, const Ck_Frame *f, uint32_t sub_color, const char *what)
{
   const uint8_t *rows = (const uint8_t *)f->pixels;
   int y, i;

   _expect(env, f, 20, 20, sub_color, what);
   _expect(env, f, 5, 5, RED, what);
   _expect(env, f, SIZE - 5, SIZE - 5, RED, what);
   for (y = 0; y < f->h; y++)
     for (i = SIZE * 4; i < f->stride; i++)
       if (rows[((size_t)y * f->stride) + i] != PADDING)
         tk_fail(env->tk, "%s: byte %d of row %d, after its pixels, is %#x: not left alone",
                 what, i, y, rows[((size_t)y * f->stride) + i]);
}

static void
_padded(Env *env)
{
   static const int32_t whole[1][4] = { { 0, 0, SIZE, SIZE } };
   Ck_Frame f = { .w = SIZE, .h = SIZE, .stride = (SIZE * 4) + PADDING_BYTES };
   Win win;
   Sub sub;

   _win_new(&win, env, "ck.tree.padded", RED);
   _win_session(&win, "ck.tree.padded");
   _sub_new(&sub, env, win.surface, 10, 10, 50, 50, GREEN);
   wl_surface_commit(win.surface);
   f.buffer = ck_shm_buffer(&env->ck, SIZE, SIZE, f.stride, WL_SHM_FORMAT_ARGB8888, &f.pixels,
                            NULL);
   memset(f.pixels, PADDING, (size_t)f.stride * f.h);
   ck_frame_begin_damaged(&win.session, &f, f.buffer, whole, 1);
   ck_frame_wait_done(&env->ck, &f);
   if (!f.ready) tk_fail(env->tk, "padded: the frame failed with reason %u", f.reason);
   _padded_expect(env, &f, GREEN, "padded: first frame");

   _paint(env, sub.surface, 50, 50, BLUE, BLUE);
   wl_surface_commit(win.surface);
   ext_image_copy_capture_frame_v1_destroy(f.frame);
   f.ready = f.failed = f.damage_count = 0;
   ck_frame_begin_damaged(&win.session, &f, f.buffer, NULL, 0);
   ck_frame_wait_done(&env->ck, &f);
   if (!f.ready) tk_fail(env->tk, "padded: the frame failed with reason %u", f.reason);
   _padded_expect(env, &f, BLUE, "padded: the subsurface changed");

   ck_frame_end(&f);
   _sub_del(&sub);
   _win_del(&win);
}

/* A viewport destination sizes the subsurface, a later one resizes it, and a
 * source rectangle crops it. */
static void
_viewport(Env *env)
{
   Win win;
   Sub sub;

   _win_new(&win, env, "ck.tree.viewport", RED);
   _win_session(&win, "ck.tree.viewport");
   _sub_new(&sub, env, win.surface, 10, 10, 100, 100, GREEN);
   sub.viewport = wp_viewporter_get_viewport(env->viewporter, sub.surface);
   wp_viewport_set_destination(sub.viewport, 50, 50);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "viewport", { 10, 10, GREEN }, { 59, 59, GREEN }, { 60, 60, RED }, { 9, 9, RED });
   wp_viewport_set_destination(sub.viewport, 30, 30);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "viewport: smaller", { 10, 10, GREEN }, { 39, 39, GREEN }, { 40, 40, RED },
        { 59, 59, RED });
   _paint(env, sub.surface, 100, 100, GREEN, BLUE);
   wp_viewport_set_source(sub.viewport, wl_fixed_from_int(50), 0, wl_fixed_from_int(50),
                          wl_fixed_from_int(100));
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "viewport: source", { 10, 10, BLUE }, { 39, 39, BLUE }, { 40, 40, RED });
   _sub_del(&sub);
   _win_del(&win);
}

/* A toplevel of buffer scale 2 is captured in its buffer pixels, and a
 * subsurface of scale 2 covers half as many surface units as its pixels. */
static void
_scale(Env *env)
{
   Win win;
   Sub sub;
   Ck_Frame *f;

   _win_new(&win, env, "ck.tree.scale", RED);
   wl_surface_set_buffer_scale(win.surface, 2);
   _paint(env, win.surface, 2 * SIZE, 2 * SIZE, RED, BLUE);
   tk_settle(env->tk);
   _win_session(&win, "ck.tree.scale");
   if ((win.session.w != 2 * SIZE) || (win.session.h != 2 * SIZE))
     tk_fail(env->tk, "scale: the session is %dx%d, the buffer is %dx%d", win.session.w,
             win.session.h, 2 * SIZE, 2 * SIZE);
   LOOK(&win, "scale", { 10, 200, RED }, { 390, 200, BLUE });
   _sub_new(&sub, env, win.surface, 10, 10, 100, 100, GREEN);
   wl_surface_set_buffer_scale(sub.surface, 2);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   /* The subsurface is 50x50 units at 10,10, which are 100x100 pixels at
    * 20,20 of the toplevel. */
   f = _frame_get(&win);
   _expect(env, f, 20, 20, GREEN, "scale: sub");
   _expect(env, f, 119, 119, GREEN, "scale: sub");
   _expect(env, f, 120, 120, RED, "scale: sub");
   _expect(env, f, 19, 19, RED, "scale: sub");
   _sub_del(&sub);
   _win_del(&win);
}

/* The colours the screen shows at the corners of the window. */
static uint32_t
_screen_pixel(Env *env, int x, int y)
{
   env->answered = 0;
   wl_test_get_pixel(env->tester, x, y);
   tk_sync(env->tk);
   if (!env->answered) tk_fail(env->tk, "no answer to get_pixel");
   return env->argb;
}

/* Until the screen shows want at x, y: the theme animates a window being
 * shown. Each look is a round trip to E, which draws in between. */
static void
_screen_wait(Env *env, int x, int y, uint32_t want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();
   uint32_t got;

   for (;;)
     {
        got = _screen_pixel(env, x, y);
        if (got == want) return;
        if (tk_now() > end) break;
     }
   tk_fail(env->tk, "%s: the screen shows %#x at %d,%d, wanted %#x", what, got, x, y, want);
}

/* A 200x100 buffer of four quadrants, turned by 90 degrees by the client: the
 * window is 100x200, upright as the screen shows it. */
static void
_transform(Env *env)
{
   static const uint32_t turned[4] = { BLUE, RED, YELLOW, GREEN };
   Win win;
   Ck_Frame *f;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int i, x, y, wx, wy;

   _win_new(&win, env, "ck.tree.transform", RED);
   wl_surface_set_buffer_transform(win.surface, WL_OUTPUT_TRANSFORM_90);
   buffer = ck_shm_buffer(&env->ck, 200, 100, 800, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   for (y = 0; y < 100; y++)
     for (x = 0; x < 200; x++)
       pixels[(y * 200) + x] = (y < 50) ? ((x < 100) ? RED : GREEN) : ((x < 100) ? BLUE : YELLOW);
   wl_surface_attach(win.surface, buffer, 0, 0);
   wl_surface_damage_buffer(win.surface, 0, 0, 200, 100);
   wl_surface_commit(win.surface);
   tk_settle(env->tk);
   tk_surface_geometry(env->tk, win.surface, &wx, &wy, NULL, NULL);
   for (i = 0; i < 4; i++)
     _screen_wait(env, wx + ((i & 1) ? 75 : 25), wy + ((i & 2) ? 150 : 50), turned[i],
                  "transform");
   _win_session(&win, "ck.tree.transform");
   if ((win.session.w != 100) || (win.session.h != 200))
     tk_fail(env->tk, "transform: the session is %dx%d, the window is 100x200", win.session.w,
             win.session.h);
   f = _frame_get(&win);
   for (i = 0; i < 4; i++)
     {
        int sx = (i & 1) ? 75 : 25, sy = (i & 2) ? 150 : 50;

        _expect(env, f, sx, sy, _screen_pixel(env, wx + sx, wy + sy), "transform");
        _expect(env, f, sx, sy, turned[i], "transform");
     }
   _win_del(&win);
}

/* One commit of the parent moves two subsurfaces: the frame that was waiting
 * has both moved, not the first of them. */
static void
_moved_together(Env *env)
{
   Win win;
   Sub first, second;
   Ck_Frame *f;

   _win_new(&win, env, "ck.tree.together", RED);
   _win_session(&win, "ck.tree.together");
   _sub_new(&first, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&second, env, win.surface, 100, 100, 50, 50, BLUE);
   wl_surface_commit(win.surface);
   LOOK(&win, "together: before", { 20, 20, GREEN }, { 110, 110, BLUE });
   _frame_idle(&win);
   wl_subsurface_set_position(first.sub, 10, 100);
   wl_subsurface_set_position(second.sub, 100, 10);
   wl_surface_commit(win.surface);
   f = _frame_idle_wait(&win);
   _expect(env, f, 20, 110, GREEN, "together: first moved");
   _expect(env, f, 110, 20, BLUE, "together: second moved");
   _expect(env, f, 20, 20, RED, "together: first left");
   _expect(env, f, 110, 110, RED, "together: second left");
   _sub_del(&second);
   _sub_del(&first);
   _win_del(&win);
}

/* The parent's commit that moves subsurfaces also attaches a new buffer to
 * the parent: the frame has the new buffer and the subsurfaces moved. A move
 * alone does not queue the update job of E again, which stays ahead of the
 * tree job of the source. */
static void
_moved_with_buffer(Env *env)
{
   Win win;
   Sub first, second;
   Ck_Frame *f;

   _win_new(&win, env, "ck.tree.withbuffer", RED);
   _win_session(&win, "ck.tree.withbuffer");
   _sub_new(&first, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&second, env, win.surface, 30, 30, 50, 50, BLUE);
   wl_surface_commit(win.surface);
   LOOK(&win, "with buffer: before", { 20, 20, GREEN }, { 40, 40, BLUE }, { 150, 150, RED });
   _frame_idle(&win);
   wl_subsurface_set_position(first.sub, 10, 100);
   wl_subsurface_set_position(second.sub, 100, 10);
   _paint(env, win.surface, SIZE, SIZE, YELLOW, YELLOW);
   f = _frame_idle_wait(&win);
   _expect(env, f, 150, 150, YELLOW, "with buffer: new buffer");
   _expect(env, f, 20, 110, GREEN, "with buffer: first moved");
   _expect(env, f, 110, 20, BLUE, "with buffer: second moved");
   _expect(env, f, 20, 20, YELLOW, "with buffer: first left");
   _expect(env, f, 40, 40, YELLOW, "with buffer: second left");
   _sub_del(&second);
   _sub_del(&first);
   _win_del(&win);
}

/* The same with a restack, which queues the update job of E behind the tree
 * job of the source. */
static void
_restacked_with_buffer(Env *env)
{
   Win win;
   Sub first, second;
   Ck_Frame *f;

   _win_new(&win, env, "ck.tree.restackbuffer", RED);
   _win_session(&win, "ck.tree.restackbuffer");
   _sub_new(&first, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&second, env, win.surface, 30, 30, 50, 50, BLUE);
   wl_surface_commit(win.surface);
   LOOK(&win, "restack buffer: before", { 40, 40, BLUE });
   _frame_idle(&win);
   wl_subsurface_place_above(first.sub, second.surface);
   _paint(env, win.surface, SIZE, SIZE, YELLOW, YELLOW);
   f = _frame_idle_wait(&win);
   _expect(env, f, 150, 150, YELLOW, "restack buffer: new buffer");
   _expect(env, f, 40, 40, GREEN, "restack buffer: restacked");
   _sub_del(&second);
   _sub_del(&first);
   _win_del(&win);
}

/* A restack is the parent's state: placing a subsurface does not show
 * before the parent commits, whatever else is committed meanwhile. */
static void
_restack_uncommitted(Env *env)
{
   Win win;
   Sub below, above, other;

   _win_new(&win, env, "ck.tree.uncommitted", RED);
   _win_session(&win, "ck.tree.uncommitted");
   _sub_new(&below, env, win.surface, 10, 10, 50, 50, GREEN);
   _sub_new(&above, env, win.surface, 30, 30, 50, 50, BLUE);
   _sub_new(&other, env, win.surface, 150, 150, 10, 10, YELLOW);
   wl_subsurface_set_desync(other.sub);
   wl_surface_commit(other.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "uncommitted: before", { 40, 40, BLUE }, { 155, 155, YELLOW });
   wl_subsurface_place_below(above.sub, below.surface);
   _paint(env, other.surface, 10, 10, GREEN, GREEN);
   LOOK(&win, "uncommitted: placed", { 155, 155, GREEN }, { 40, 40, BLUE });
   wl_surface_commit(win.surface);
   LOOK(&win, "uncommitted: committed", { 40, 40, GREEN });
   _sub_del(&other);
   _sub_del(&above);
   _sub_del(&below);
   _win_del(&win);
}

/* The surface of a subsurface is destroyed before its wl_subsurface, and a
 * subsurface of it commits: E must live and the frame show the tree that is
 * left. */
static void
_orphan(Env *env)
{
   Win win;
   Sub middle, leaf;

   _win_new(&win, env, "ck.tree.orphan", RED);
   _win_session(&win, "ck.tree.orphan");
   _sub_new(&middle, env, win.surface, 10, 10, 50, 50, GREEN);
   wl_subsurface_set_desync(middle.sub);
   wl_surface_commit(middle.surface);
   _sub_new(&leaf, env, middle.surface, 5, 5, 10, 10, BLUE);
   wl_subsurface_set_desync(leaf.sub);
   wl_surface_commit(leaf.surface);
   wl_surface_commit(middle.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "orphan: before", { 20, 20, BLUE }, { 40, 40, GREEN });
   wl_surface_destroy(middle.surface);
   wl_subsurface_destroy(middle.sub);
   _paint(env, leaf.surface, 10, 10, YELLOW, YELLOW);
   tk_sync(env->tk);
   LOOK(&win, "orphan", { 20, 20, RED }, { 40, 40, RED });
   tk_sync(env->tk);
   wl_subsurface_destroy(leaf.sub);
   wl_surface_destroy(leaf.surface);
   _win_del(&win);
}

/* The subsurface goes, with its buffer and surface, between two frames. */
static void
_gone(Env *env, int surface_first)
{
   Win win;
   Sub sub;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   const char *app_id = surface_first ? "ck.tree.gone.surface" : "ck.tree.gone.subsurface";

   _win_new(&win, env, app_id, RED);
   _win_session(&win, app_id);
   memset(&sub, 0, sizeof(sub));
   sub.surface = tk_surface_new(env->tk);
   sub.sub = wl_subcompositor_get_subsurface(env->subcompositor, sub.surface, win.surface);
   wl_subsurface_set_position(sub.sub, 10, 10);
   buffer = ck_shm_buffer(&env->ck, 50, 50, 200, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   memset(pixels, 0xff, 50 * 50 * 4);
   wl_surface_attach(sub.surface, buffer, 0, 0);
   wl_surface_damage_buffer(sub.surface, 0, 0, 50, 50);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "gone: before", { 20, 20, 0xffffffff });
   wl_buffer_destroy(buffer);
   if (surface_first)
     {
        wl_surface_destroy(sub.surface);
        wl_subsurface_destroy(sub.sub);
     }
   else
     {
        wl_subsurface_destroy(sub.sub);
        wl_surface_destroy(sub.surface);
     }
   LOOK(&win, "gone", { 20, 20, RED }, { 40, 40, RED });
   tk_sync(env->tk);
   _win_del(&win);
}

/* Only the buffer of the subsurface is destroyed, and the subsurface and its
 * surface stay: what it showed stays, until the client commits another. */
static void
_buffer_gone(Env *env)
{
   Win win;
   Sub sub;
   struct wl_buffer *buffer;
   uint32_t *pixels;

   _win_new(&win, env, "ck.tree.buffergone", RED);
   _win_session(&win, "ck.tree.buffergone");
   memset(&sub, 0, sizeof(sub));
   sub.surface = tk_surface_new(env->tk);
   sub.sub = wl_subcompositor_get_subsurface(env->subcompositor, sub.surface, win.surface);
   wl_subsurface_set_position(sub.sub, 10, 10);
   buffer = ck_shm_buffer(&env->ck, 50, 50, 200, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   memset(pixels, 0xff, 50 * 50 * 4);
   wl_surface_attach(sub.surface, buffer, 0, 0);
   wl_surface_damage_buffer(sub.surface, 0, 0, 50, 50);
   wl_surface_commit(sub.surface);
   wl_surface_commit(win.surface);
   LOOK(&win, "buffer gone: before", { 20, 20, 0xffffffff });
   _frame_idle(&win);
   wl_buffer_destroy(buffer);
   tk_settle(env->tk);
   if (win.kept.ready || win.kept.failed)
     tk_fail(env->tk, "buffer gone: a frame came, ready %d failed %d, with nothing changed",
             win.kept.ready, win.kept.failed);
   _paint(env, sub.surface, 50, 50, YELLOW, YELLOW);
   wl_surface_commit(win.surface);
   LOOK(&win, "buffer gone: new buffer", { 20, 20, YELLOW }, { 70, 70, RED });
   _sub_del(&sub);
   _win_del(&win);
}

static void
_callback_done(void *data, struct wl_callback *callback, uint32_t time __attribute__((unused)))
{
   int *count = data;

   (*count)++;
   wl_callback_destroy(callback);
}

static const struct wl_callback_listener _callback_listener = { _callback_done };

/* A window that is minimized does not draw, and its client paces itself on
 * the callbacks of every surface it has: the frame of the window delivers
 * those of the parent and of the subsurface, which come before the frame is
 * ready. */
static void
_callback_iconified(Env *env)
{
   Win win;
   Sub sub;
   int parent_done = 0, sub_done = 0;

   _win_new(&win, env, "ck.tree.callback", RED);
   _win_session(&win, "ck.tree.callback");
   _sub_new(&sub, env, win.surface, 10, 10, 50, 50, GREEN);
   wl_surface_commit(win.surface);
   LOOK(&win, "callback: before", { 20, 20, GREEN });
   tk_action(env->tk, tk_expect(env->tk, "ck.tree.callback")->id, "window_iconic_toggle", NULL);
   tk_wait_states(env->tk, "ck.tree.callback", WL_TEST_CLIENT_STATE_ICONIFIED,
                  WL_TEST_CLIENT_STATE_ICONIFIED, "callback: iconified");
   wl_callback_add_listener(wl_surface_frame(sub.surface), &_callback_listener, &sub_done);
   _paint(env, sub.surface, 50, 50, YELLOW, YELLOW);
   wl_callback_add_listener(wl_surface_frame(win.surface), &_callback_listener, &parent_done);
   _paint(env, win.surface, SIZE, SIZE, BLUE, BLUE);
   LOOK(&win, "callback", { 20, 20, YELLOW }, { 100, 100, BLUE });
   if ((parent_done != 1) || (sub_done != 1))
     tk_fail(env->tk, "callback: the callbacks of the iconified window came %d times for the "
             "toplevel and %d for the subsurface, wanted once each", parent_done, sub_done);
   _sub_del(&sub);
   _win_del(&win);
}

static void
_popup_surface_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   int *configured = data;

   xdg_surface_ack_configure(s, serial);
   (*configured)++;
}

static const struct xdg_surface_listener _popup_surface_listener = { _popup_surface_configure };

/* A popup over the window is a window of its own: the frames of the window
 * do not have it. */
static void
_popup(Env *env)
{
   Win win;
   struct xdg_positioner *positioner;
   struct wl_surface *surface;
   struct xdg_surface *xdg_surface;
   struct xdg_popup *popup;
   int configured = 0;
   int x, y, w, h;

   _win_new(&win, env, "ck.tree.popup", RED);
   _win_session(&win, "ck.tree.popup");
   LOOK(&win, "popup: before", { 20, 20, RED });
   positioner = xdg_wm_base_create_positioner(tk_wm_base(env->tk));
   xdg_positioner_set_size(positioner, 100, 100);
   xdg_positioner_set_anchor_rect(positioner, 10, 10, 1, 1);
   xdg_positioner_set_anchor(positioner, XDG_POSITIONER_ANCHOR_TOP_LEFT);
   xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
   surface = tk_surface_new(env->tk);
   xdg_surface = xdg_wm_base_get_xdg_surface(tk_wm_base(env->tk), surface);
   xdg_surface_add_listener(xdg_surface, &_popup_surface_listener, &configured);
   popup = xdg_surface_get_popup(xdg_surface, win.xdg_surface, positioner);
   wl_surface_commit(surface);
   while (!configured)
     if (wl_display_dispatch(tk_display(env->tk)) < 0) tk_fail(env->tk, "the display went");
   _paint(env, surface, 100, 100, YELLOW, YELLOW);
   tk_settle(env->tk);
   tk_surface_geometry(env->tk, surface, &x, &y, &w, &h);
   if ((w != 100) || (h != 100) || (!tk_surface_visible(env->tk, surface)))
     tk_fail(env->tk, "popup: the popup is %dx%d, shown %d", w, h,
             tk_surface_visible(env->tk, surface));
   /* A frame waits for a change of the window: the popup is not one. */
   _paint(env, win.surface, SIZE, SIZE, RED, BLUE);
   LOOK(&win, "popup", { 20, 20, RED }, { 50, 50, RED }, { 150, 150, BLUE });
   xdg_popup_destroy(popup);
   xdg_surface_destroy(xdg_surface);
   wl_surface_destroy(surface);
   xdg_positioner_destroy(positioner);
   _win_del(&win);
}

int
main(void)
{
   Env env;

   _env_init(&env);
   _above(&env);
   _restack(&env);
   _moved(&env);
   _moved_together(&env);
   _moved_with_buffer(&env);
   _restacked_with_buffer(&env);
   _restack_uncommitted(&env);
   _orphan(&env);
   _clipped(&env);
   _nested(&env);
   _padded(&env);
   _viewport(&env);
   _scale(&env);
   _transform(&env);
   _gone(&env, 0);
   _gone(&env, 1);
   _buffer_gone(&env);
   _popup(&env);
   _callback_iconified(&env);
   printf(PROG ": ok\n");
   tk_disconnect(env.tk);
#ifdef CK_WITH_DMABUF
   ck_dmabuf_fini();
#endif
   return 0;
}
