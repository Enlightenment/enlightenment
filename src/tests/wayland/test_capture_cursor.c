/* ext_image_copy_capture_cursor_session_v1: where the pointer is over a
 * source, in the pixels of the source, and what it looks like. The cursor
 * enters a source when the pointer is on it, and leaves when the pointer
 * goes or the source does; a position is told only when it changes; the
 * image is the cursor surface of the client the pointer is in, with its
 * hotspot. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "e_wl_capturekit.h"

#define PROG "test-capture-cursor"
#define APP_ID "ck.cursor"
#define CLOSED_ID "ck.cursor.closed"
#define W 200
#define H 100
#define INSIDE_X 37
#define INSIDE_Y 21
#define OTHER_X 120
#define OTHER_Y 70
#define CURSOR_SIZE 16
#define CURSOR_BIG 24
#define HOT_X 3
#define HOT_Y 4
#define GREEN 0xff00ff00
#define RED 0xffff0000

typedef struct
{
   Tk *tk;
   Ck *ck;
   struct wl_output *output;
   struct wl_seat *seat;
   struct wl_pointer *pointer;
   /* The origin of the output, and its size. */
   int ox, oy, ow, oh;
   /* The surface the client uses as a cursor, and what it was last painted
    * with. */
   struct wl_surface *cursor;
   int set_cursor;
   int cursor_hot_x, cursor_hot_y;
   struct wl_buffer *cursor_buffer;
   uint32_t *cursor_pixels;
   int cursor_w, cursor_h;
   /* The buffer scale the cursor surface is given, 0 for the default. */
   int cursor_scale;
   int enters;
} Ctx;

static Ctx ctx;

static void
_output_geometry(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
                 int32_t x, int32_t y, int32_t pw __attribute__((unused)),
                 int32_t ph __attribute__((unused)), int32_t subpixel __attribute__((unused)),
                 const char *make __attribute__((unused)),
                 const char *model __attribute__((unused)),
                 int32_t transform __attribute__((unused)))
{
   ctx.ox = x;
   ctx.oy = y;
}

static void
_output_mode(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
             uint32_t flags __attribute__((unused)), int32_t w, int32_t h,
             int32_t refresh __attribute__((unused)))
{
   ctx.ow = w;
   ctx.oh = h;
}

static void
_output_done(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)))
{
}

static void
_output_scale(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
              int32_t scale __attribute__((unused)))
{
}

static void
_output_name(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
             const char *name __attribute__((unused)))
{
}

static void
_output_description(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
                    const char *description __attribute__((unused)))
{
}

static const struct wl_output_listener _output_listener =
{
   _output_geometry, _output_mode, _output_done, _output_scale, _output_name, _output_description
};

/* The client puts the cursor it made on the pointer as soon as the pointer
 * enters it, which is the only moment it may. */
static void
_pointer_enter(void *data __attribute__((unused)), struct wl_pointer *p, uint32_t serial,
               struct wl_surface *s __attribute__((unused)),
               wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)))
{
   ctx.enters++;
   if (ctx.set_cursor)
     wl_pointer_set_cursor(p, serial, ctx.cursor, ctx.cursor_hot_x, ctx.cursor_hot_y);
}

static void
_pointer_leave(void *data __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
               uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)))
{
}

static void
_pointer_motion(void *data __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
                uint32_t t __attribute__((unused)), wl_fixed_t x __attribute__((unused)),
                wl_fixed_t y __attribute__((unused)))
{
}

static void
_pointer_button(void *data __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
                uint32_t serial __attribute__((unused)), uint32_t t __attribute__((unused)),
                uint32_t button __attribute__((unused)), uint32_t state __attribute__((unused)))
{
}

static void
_pointer_axis(void *data __attribute__((unused)), struct wl_pointer *p __attribute__((unused)),
              uint32_t t __attribute__((unused)), uint32_t axis __attribute__((unused)),
              wl_fixed_t value __attribute__((unused)))
{
}

static const struct wl_pointer_listener _pointer_listener =
{
   _pointer_enter, _pointer_leave, _pointer_motion, _pointer_button, _pointer_axis
};

static void
_ctx_init(Ck *ck)
{
   memset(&ctx, 0, sizeof(ctx));
   ctx.tk = ck->tk;
   ctx.ck = ck;
   ctx.output = tk_bind(ck->tk, &wl_output_interface, 4);
   if (!ctx.output) tk_fail(ck->tk, "no wl_output");
   wl_output_add_listener(ctx.output, &_output_listener, NULL);
   ctx.seat = tk_bind(ck->tk, &wl_seat_interface, 1);
   if (!ctx.seat) tk_fail(ck->tk, "no wl_seat");
   ctx.pointer = wl_seat_get_pointer(ctx.seat);
   wl_pointer_add_listener(ctx.pointer, &_pointer_listener, NULL);
   tk_sync(ck->tk);
   if ((!ctx.ow) || (!ctx.oh)) tk_fail(ck->tk, "the output has no mode");
}

/* Puts a new buffer of w x h pixels of color on the cursor surface the
 * client keeps, and commits it. */
static void
_cursor_paint(int w, int h, uint32_t color)
{
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int i;

   if (!ctx.cursor) ctx.cursor = tk_surface_new(ctx.tk);
   wl_surface_set_buffer_scale(ctx.cursor, ctx.cursor_scale ? ctx.cursor_scale : 1);
   buffer = ck_shm_buffer(ctx.ck, w, h, w * 4, WL_SHM_FORMAT_ARGB8888, &pixels, NULL);
   for (i = 0; i < (w * h); i++) pixels[i] = color;
   wl_surface_attach(ctx.cursor, buffer, 0, 0);
   wl_surface_damage(ctx.cursor, 0, 0, w, h);
   wl_surface_commit(ctx.cursor);
   if (ctx.cursor_buffer)
     {
        wl_buffer_destroy(ctx.cursor_buffer);
        munmap(ctx.cursor_pixels, (size_t)ctx.cursor_w * ctx.cursor_h * 4);
     }
   ctx.cursor_buffer = buffer;
   ctx.cursor_pixels = pixels;
   ctx.cursor_w = w;
   ctx.cursor_h = h;
}

/* Until the cursor is inside and at x,y. */
static void
_position_wait(Ck *ck, const Ck_Cursor *c, int x, int y, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while ((!c->inside) || (c->x != x) || (c->y != y))
     {
        tk_sync(ck->tk);
        if (tk_now() > end)
          tk_fail(ck->tk, "%s: the cursor is %s at %d,%d after %d seconds, wanted it inside "
                  "at %d,%d", what, c->inside ? "inside" : "outside", c->x, c->y,
                  tk_wait_seconds(), x, y);
     }
}

/* A point of the output that is not on the window at gx, gy. */
static void
_outside_get(int gx, int gy, int *x, int *y)
{
   *y = gy + (H / 2);
   if ((gx + W + 20) < (ctx.ox + ctx.ow)) *x = gx + W + 20;
   else *x = gx - 20;
}

/* Enter, position and leave, for the cursor over an output and the cursor
 * over a window, the pointer being moved by the test. */
static void
_enter_position_leave(Ck *ck, Ck_List *list)
{
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, APP_ID, "cursor", W, H);
   Ck_Cursor out, win;
   int gx, gy, ox, oy, before;

   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   _outside_get(gx, gy, &ox, &oy);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_settle(ck->tk);

   ck_cursor_output(ck, &out, ctx.output, ctx.pointer);
   ck_cursor_toplevel(ck, &win, ck_list_wait(list, APP_ID)->handle, ctx.pointer);
   _position_wait(ck, &out, ox - ctx.ox, oy - ctx.oy, "enter-position: the output at creation");
   if (out.enters != 1)
     tk_fail(ck->tk, "enter-position: the output had %d enters at creation", out.enters);
   tk_sync(ck->tk);
   if (win.enters || win.positions || win.hotspots)
     tk_fail(ck->tk, "enter-position: the window had %d enters, %d positions, %d hotspots with "
             "the pointer off it", win.enters, win.positions, win.hotspots);

   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   _position_wait(ck, &win, INSIDE_X, INSIDE_Y, "enter-position: the window");
   _position_wait(ck, &out, gx + INSIDE_X - ctx.ox, gy + INSIDE_Y - ctx.oy,
                  "enter-position: the output");
   if ((win.enters != 1) || (out.enters != 1))
     tk_fail(ck->tk, "enter-position: %d enters on the window and %d on the output, wanted 1 "
             "and 1", win.enters, out.enters);
   if (!win.hotspots)
     tk_fail(ck->tk, "enter-position: the window got no hotspot with its enter");

   /* The same place again tells nothing, and the next change tells all of
    * itself: a position is told only when it changes. */
   before = win.positions;
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   tk_pointer_warp(ck->tk, gx + OTHER_X, gy + OTHER_Y);
   _position_wait(ck, &win, OTHER_X, OTHER_Y, "enter-position: moved");
   if (win.positions != (before + 1))
     tk_fail(ck->tk, "enter-position: %d positions for a move after one that changed nothing, "
             "wanted 1", win.positions - before);

   tk_pointer_warp(ck->tk, ox, oy);
   ck_cursor_wait(ck, &win.leaves, 1, "leave of the window");
   _position_wait(ck, &out, ox - ctx.ox, oy - ctx.oy, "leave: the output");
   if (out.leaves || (out.enters != 1))
     tk_fail(ck->tk, "leave: the output had %d leaves and %d enters, the pointer is still on "
             "it", out.leaves, out.enters);
   if (win.inside || (win.enters != 1))
     tk_fail(ck->tk, "leave: the window is %s with %d enters", win.inside ? "inside" : "outside",
             win.enters);

   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   ck_cursor_wait(ck, &win.enters, 2, "the second enter of the window");
   _position_wait(ck, &win, INSIDE_X, INSIDE_Y, "leave: back in");

   ext_image_copy_capture_cursor_session_v1_destroy(out.session);
   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
}

/* The window goes with the pointer on it: the cursor leaves it, and does not
 * come back. */
static void
_closed(Ck *ck, Ck_List *list)
{
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, CLOSED_ID, "closed", W, H);
   Ck_Cursor win;
   int gx, gy, ox, oy;

   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   _outside_get(gx, gy, &ox, &oy);
   ck_cursor_toplevel(ck, &win, ck_list_wait(list, CLOSED_ID)->handle, ctx.pointer);
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   _position_wait(ck, &win, INSIDE_X, INSIDE_Y, "closed");
   tk_toplevel_del(top);
   ck_cursor_wait(ck, &win.leaves, 1, "the leave of a window that closed");
   tk_pointer_warp(ck->tk, gx + OTHER_X, gy + OTHER_Y);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_sync(ck->tk);
   if (win.enters != 1)
     tk_fail(ck->tk, "closed: %d enters, the window went after the first", win.enters);
   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
}

/* A frame of the cursor session that is ready. */
static void
_cursor_frame_expect(Ck *ck, Ck_Session *s, Ck_Frame *f, int w, int h, uint32_t color,
                     const char *what)
{
   ck_frame_wait(ck, f);
   if (!f->ready) tk_fail(ck->tk, "%s: the frame failed with reason %u", what, f->reason);
   if ((f->w != w) || (f->h != h) || (s->w != w) || (s->h != h))
     tk_fail(ck->tk, "%s: a frame of %dx%d from a session of %dx%d, wanted %dx%d", what, f->w,
             f->h, s->w, s->h, w, h);
   if ((ck_pixel(f, 0, 0) != color) || (ck_pixel(f, w / 2, h / 2) != color) ||
       (ck_pixel(f, w - 1, h - 1) != color))
     tk_fail(ck->tk, "%s: %#x, %#x and %#x in the frame, wanted %#x", what, ck_pixel(f, 0, 0),
             ck_pixel(f, w / 2, h / 2), ck_pixel(f, w - 1, h - 1), color);
}

/* The client gives the pointer a cursor: the hotspot is its, and the session
 * of the cursor has its pixels, and follows its changes. */
static void
_client_cursor(Ck *ck, Ck_List *list, int over_output)
{
   const char *app_id = over_output ? APP_ID ".cursor.output" : APP_ID ".cursor";
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, app_id, "cursor", W, H);
   Ck_Cursor win;
   Ck_Session s;
   Ck_Frame f;
   int gx, gy, ox, oy;

   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   _outside_get(gx, gy, &ox, &oy);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_settle(ck->tk);
   if (over_output) ck_cursor_output(ck, &win, ctx.output, ctx.pointer);
   else ck_cursor_toplevel(ck, &win, ck_list_wait(list, app_id)->handle, ctx.pointer);
   ck_cursor_session(&win, &s);
   tk_sync(ck->tk);
   if (s.done || s.w || s.h)
     tk_fail(ck->tk, "client-cursor: the session has constraints, %dx%d, with no cursor",
             s.w, s.h);

   _cursor_paint(CURSOR_SIZE, CURSOR_SIZE, GREEN);
   ctx.cursor_hot_x = HOT_X;
   ctx.cursor_hot_y = HOT_Y;
   ctx.set_cursor = 1;
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   ck_cursor_hotspot_wait(ck, &win, HOT_X, HOT_Y);
   ck_session_wait(ck, &s, 1);
   if ((s.w != CURSOR_SIZE) || (s.h != CURSOR_SIZE))
     tk_fail(ck->tk, "client-cursor: the session is %dx%d, the cursor %dx%d", s.w, s.h,
             CURSOR_SIZE, CURSOR_SIZE);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _cursor_frame_expect(ck, &s, &f, CURSOR_SIZE, CURSOR_SIZE, GREEN, "client-cursor");
   ck_frame_end(&f);

   /* What the client paints on the cursor is what the next frame shows: the
    * frame asked for before waits for it. */
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   tk_sync(ck->tk);
   if (f.ready || f.failed)
     tk_fail(ck->tk, "client-cursor: a frame with the cursor unchanged: ready %d failed %d",
             f.ready, f.failed);
   /* A commit that brings nothing new is not a change. */
   wl_surface_commit(ctx.cursor);
   tk_sync(ck->tk);
   tk_sync(ck->tk);
   if (f.ready || f.failed)
     tk_fail(ck->tk, "client-cursor: a bare commit of the cursor surface: ready %d failed %d",
             f.ready, f.failed);
   _cursor_paint(CURSOR_SIZE, CURSOR_SIZE, RED);
   _cursor_frame_expect(ck, &s, &f, CURSOR_SIZE, CURSOR_SIZE, RED, "client-cursor: repaint");
   ck_frame_end(&f);

   /* A cursor of another size is new constraints. */
   _cursor_paint(CURSOR_BIG, CURSOR_BIG, GREEN);
   ck_session_wait(ck, &s, 2);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _cursor_frame_expect(ck, &s, &f, CURSOR_BIG, CURSOR_BIG, GREEN, "client-cursor: bigger");
   ck_frame_end(&f);

   ext_image_copy_capture_session_v1_destroy(s.session);
   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   ctx.set_cursor = 0;
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
}

/* The cursor the client set before the cursor session existed is the one of
 * the pointer: a larger buffer committed to its surface, with no set_cursor,
 * makes the image reach into the window, and the cursor enters. */
static void
_commit_before_session(Ck *ck, Ck_List *list)
{
   Tk_Toplevel *beside = tk_toplevel_new(ck->tk, APP_ID ".neighbor", "beside", W, H);
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, APP_ID ".commit", "before", W, H);
   unsigned int beside_id = tk_expect(ck->tk, APP_ID ".neighbor")->id;
   unsigned int id = tk_expect(ck->tk, APP_ID ".commit")->id;
   int gx, gy, ox, oy;
   Ck_Cursor win;

   tk_action(ck->tk, id, "window_move_to", "+500 +300");
   tk_action(ck->tk, beside_id, "window_move_to", "+360 +300");
   tk_settle(ck->tk);
   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   _outside_get(gx, gy, &ox, &oy);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_settle(ck->tk);

   /* A cursor surface that no session has seen. */
   if (ctx.cursor)
     {
        wl_surface_destroy(ctx.cursor);
        ctx.cursor = NULL;
     }
   _cursor_paint(CURSOR_SIZE, CURSOR_SIZE, GREEN);
   ctx.cursor_hot_x = HOT_X;
   ctx.cursor_hot_y = HOT_Y;
   ctx.set_cursor = 1;
   ctx.enters = 0;
   tk_pointer_warp(ck->tk, gx - 20, gy + INSIDE_Y);
   ck_cursor_wait(ck, &ctx.enters, 1, "the enter of the window beside");
   tk_settle(ck->tk);

   ck_cursor_toplevel(ck, &win, ck_list_wait(list, APP_ID ".commit")->handle, ctx.pointer);
   tk_sync(ck->tk);
   if (win.enters)
     tk_fail(ck->tk, "commit-before: entered with a %dx%d cursor that is clear of the window",
             CURSOR_SIZE, CURSOR_SIZE);
   _cursor_paint(CURSOR_BIG, CURSOR_BIG, GREEN);
   _position_wait(ck, &win, -20, INSIDE_Y, "commit-before: the larger cursor reaching in");

   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   ctx.set_cursor = 0;
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
   tk_toplevel_del(beside);
}

/* A window the pointer is over, whose client gave the pointer a cursor of
 * CURSOR_SIZE, and a session of the images of that cursor (made on the
 * output, the image being the pointer's whatever the source is), with its
 * first frame taken. The pointer is let go at ox, oy. */
static Tk_Toplevel *
_image_session_make(Ck *ck, const char *app_id, Ck_Cursor *win, Ck_Session *s,
                    int *gx, int *gy, int *ox, int *oy)
{
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, app_id, "image", W, H);
   Ck_Frame f;

   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), gx, gy, NULL, NULL);
   _outside_get(*gx, *gy, ox, oy);
   tk_pointer_warp(ck->tk, *ox, *oy);
   tk_settle(ck->tk);
   ck_cursor_output(ck, win, ctx.output, ctx.pointer);
   ck_cursor_session(win, s);
   _cursor_paint(CURSOR_SIZE, CURSOR_SIZE, GREEN);
   ctx.cursor_hot_x = HOT_X;
   ctx.cursor_hot_y = HOT_Y;
   ctx.set_cursor = 1;
   tk_pointer_warp(ck->tk, *gx + INSIDE_X, *gy + INSIDE_Y);
   ck_session_wait(ck, s, 1);
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_ARGB8888);
   _cursor_frame_expect(ck, s, &f, CURSOR_SIZE, CURSOR_SIZE, GREEN, "image-session");
   ck_frame_end(&f);
   return top;
}

/* A frame that waits is still waiting, and nothing was told. */
static void
_frame_still_waits(Ck *ck, const Ck_Session *s, const Ck_Frame *f, int done, const char *what)
{
   tk_sync(ck->tk);
   tk_sync(ck->tk);
   if (f->ready || f->failed)
     tk_fail(ck->tk, "%s: the frame is %s with reason %u, it should wait", what,
             f->ready ? "ready" : "failed", f->reason);
   if (s->done != done)
     tk_fail(ck->tk, "%s: %d dones, wanted %d, a source of no size has no constraints", what,
             s->done, done);
}

/* The pointer goes off the client, and the image has no size: a frame that
 * waits goes on waiting, and is made when the cursor comes back in the size
 * of its buffer. A cursor that comes back larger fails it, with the
 * constraints sent first. */
static void
_image_none(Ck *ck)
{
   Tk_Toplevel *top;
   Ck_Cursor win;
   Ck_Session s;
   Ck_Frame f;
   int gx, gy, ox, oy;

   top = _image_session_make(ck, APP_ID ".none", &win, &s, &gx, &gy, &ox, &oy);

   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   tk_sync(ck->tk);
   tk_pointer_warp(ck->tk, ox, oy);
   _frame_still_waits(ck, &s, &f, 1, "none: the pointer is off the client");
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   _cursor_frame_expect(ck, &s, &f, CURSOR_SIZE, CURSOR_SIZE, GREEN, "none: back");
   if (s.done != 2)
     tk_fail(ck->tk, "none: %d dones after the size came back, wanted 2", s.done);
   ck_frame_end(&f);

   /* A frame asked for while the image has no size waits as well. */
   tk_pointer_warp(ck->tk, ox, oy);
   tk_sync(ck->tk);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_still_waits(ck, &s, &f, 2, "none: asked with no size");
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   _cursor_frame_expect(ck, &s, &f, CURSOR_SIZE, CURSOR_SIZE, GREEN, "none: asked, back");
   ck_frame_end(&f);

   /* Back in another size. */
   tk_pointer_warp(ck->tk, ox, oy);
   tk_sync(ck->tk);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _frame_still_waits(ck, &s, &f, 3, "none: for a larger cursor");
   _cursor_paint(CURSOR_BIG, CURSOR_BIG, RED);
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   ck_frame_wait(ck, &f);
   if ((!f.failed) ||
       (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS))
     tk_fail(ck->tk, "none: ready %d failed %d reason %u for a larger cursor, wanted "
             "buffer_constraints", f.ready, f.failed, f.reason);
   if ((s.done != 4) || (s.w != CURSOR_BIG) || (f.done_at_fail != 4))
     tk_fail(ck->tk, "none: the session is %dx%d with %d dones, %d when the frame failed, "
             "wanted %dx%d with 4 both", s.w, s.h, s.done, f.done_at_fail, CURSOR_BIG, CURSOR_BIG);
   ck_frame_end(&f);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   _cursor_frame_expect(ck, &s, &f, CURSOR_BIG, CURSOR_BIG, RED, "none: the larger cursor");
   ck_frame_end(&f);

   ext_image_copy_capture_session_v1_destroy(s.session);
   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   ctx.set_cursor = 0;
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
}

/* A grab of the pointer hides the cursor of the client, and the image with it,
 * and the end of the grab brings it back, with no other event than the
 * motion of the pointer. */
static void
_image_grab(Ck *ck)
{
   Tk_Toplevel *top;
   Ck_Cursor win;
   Ck_Session s;
   Ck_Frame f;
   int gx, gy, ox, oy;
   unsigned int id;

   top = _image_session_make(ck, APP_ID ".grab", &win, &s, &gx, &gy, &ox, &oy);
   id = tk_expect(ck->tk, APP_ID ".grab")->id;

   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   tk_sync(ck->tk);
   tk_action(ck->tk, id, "window_move", NULL);
   tk_pointer_move(ck->tk, 4, 0);
   _frame_still_waits(ck, &s, &f, 1, "grab: the cursor is hidden by the move");
   tk_action_end(ck->tk, id, "window_move", NULL);
   tk_pointer_move(ck->tk, 4, 0);
   _cursor_frame_expect(ck, &s, &f, CURSOR_SIZE, CURSOR_SIZE, GREEN, "grab: the move ended");
   ck_frame_end(&f);

   ext_image_copy_capture_session_v1_destroy(s.session);
   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   ctx.set_cursor = 0;
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
}

/* get_capture_session twice is a protocol error, on the cursor session of an
 * output and on that of a window. */
static void
_duplicate(int window)
{
   const struct wl_interface *iface = NULL;
   struct wl_seat *seat;
   Ck_Cursor c;
   Ck_Session s, again;
   Ck_List list;
   Ck ck;
   Tk *tk = tk_connect(PROG);
   int code;

   ck_init(&ck, tk);
   seat = tk_bind(tk, &wl_seat_interface, 1);
   if (!seat) tk_fail(tk, "no wl_seat");
   if (window)
     {
        ck_list_init(&list, tk);
        tk_toplevel_new(tk, APP_ID ".duplicate", "duplicate", W, H);
        ck_cursor_toplevel(&ck, &c, ck_list_wait(&list, APP_ID ".duplicate")->handle,
                           wl_seat_get_pointer(seat));
     }
   else
     ck_cursor_output(&ck, &c, tk_bind(tk, &wl_output_interface, 4), wl_seat_get_pointer(seat));
   ck_cursor_session(&c, &s);
   tk_sync(tk);
   ck_cursor_session(&c, &again);
   code = tk_protocol_error(tk, &iface);
   if ((code != EXT_IMAGE_COPY_CAPTURE_CURSOR_SESSION_V1_ERROR_DUPLICATE_SESSION) ||
       (iface != &ext_image_copy_capture_cursor_session_v1_interface))
     tk_fail(tk, "duplicate: error %d on %s, wanted duplicate_session on the cursor session",
             code, iface ? iface->name : "nothing");
   tk_disconnect(tk);
}

/* A window moved, minimized or restored under a pointer that does not move
 * takes the cursor with it: the position follows, and a window that is not
 * on the screen is not under the pointer. */
static void
_window_changes(Ck *ck, Ck_List *list)
{
   unsigned int mask = WL_TEST_CLIENT_STATE_ICONIFIED | WL_TEST_CLIENT_STATE_VISIBLE;
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, APP_ID ".changes", "changes", W, H);
   Ck_Cursor win;
   unsigned int id = tk_expect(ck->tk, APP_ID ".changes")->id;
   int gx, gy, ox, oy;

   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   _outside_get(gx, gy, &ox, &oy);
   ck_cursor_toplevel(ck, &win, ck_list_wait(list, APP_ID ".changes")->handle, ctx.pointer);
   tk_pointer_warp(ck->tk, gx + INSIDE_X, gy + INSIDE_Y);
   _position_wait(ck, &win, INSIDE_X, INSIDE_Y, "window-changes");

   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, APP_ID ".changes", mask, WL_TEST_CLIENT_STATE_ICONIFIED, "iconified");
   ck_cursor_wait(ck, &win.leaves, 1, "the leave of a window that was minimized");
   tk_action(ck->tk, id, "window_iconic_toggle", NULL);
   tk_wait_states(ck->tk, APP_ID ".changes", mask, WL_TEST_CLIENT_STATE_VISIBLE, "restored");
   ck_cursor_wait(ck, &win.enters, 2, "the enter of a window that was restored");
   _position_wait(ck, &win, INSIDE_X, INSIDE_Y, "window-changes: restored");

   tk_action(ck->tk, id, "window_move_by", "30 20");
   _position_wait(ck, &win, INSIDE_X - 30, INSIDE_Y - 20, "window-changes: moved");
   tk_action(ck->tk, id, "window_move_by", "200 0");
   ck_cursor_wait(ck, &win.leaves, 2, "the leave of a window moved from under the pointer");

   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
}

/* A cursor image that reaches into the source is in it, though the pointer
 * is not: the position is outside of the source, and the cursor leaves when
 * the image is clear of it. The pointer is over a window beside the one
 * captured, whose client gives it the cursor. */
static void
_image_edge(Ck *ck, Ck_List *list)
{
   Tk_Toplevel *beside = tk_toplevel_new(ck->tk, APP_ID ".beside", "beside", W, H);
   Tk_Toplevel *top = tk_toplevel_new(ck->tk, APP_ID ".edge", "edge", W, H);
   unsigned int beside_id = tk_expect(ck->tk, APP_ID ".beside")->id;
   unsigned int id = tk_expect(ck->tk, APP_ID ".edge")->id;
   int gx, gy, bx, by, bw, ox, oy;
   Ck_Cursor win;

   tk_action(ck->tk, id, "window_move_to", "+500 +300");
   tk_action(ck->tk, beside_id, "window_move_to", "+360 +300");
   tk_settle(ck->tk);
   tk_surface_geometry(ck->tk, tk_toplevel_surface(top), &gx, &gy, NULL, NULL);
   tk_surface_geometry(ck->tk, tk_toplevel_surface(beside), &bx, &by, &bw, NULL);
   if (((bx + bw) < (gx + 40)) || (by > gy))
     tk_fail(ck->tk, "image-edge: the window beside is at %d,%d, %d wide, the captured one at "
             "%d,%d", bx, by, bw, gx, gy);
   _outside_get(gx, gy, &ox, &oy);
   tk_pointer_warp(ck->tk, ox, oy);
   tk_settle(ck->tk);
   ck_cursor_toplevel(ck, &win, ck_list_wait(list, APP_ID ".edge")->handle, ctx.pointer);

   _cursor_paint(CURSOR_BIG, CURSOR_BIG, GREEN);
   ctx.cursor_hot_x = HOT_X;
   ctx.cursor_hot_y = HOT_Y;
   ctx.set_cursor = 1;
   tk_pointer_warp(ck->tk, gx - 12, gy + INSIDE_Y);
   _position_wait(ck, &win, -12, INSIDE_Y, "image-edge: reaching in");
   ck_cursor_hotspot_wait(ck, &win, HOT_X, HOT_Y);

   /* The image spans the pointer minus the hotspot to 24 more: its last
    * column is the first of the window with the pointer 20 left of it. */
   tk_pointer_warp(ck->tk, gx - 20, gy + INSIDE_Y);
   _position_wait(ck, &win, -20, INSIDE_Y, "image-edge: the last column in");
   if (win.leaves) tk_fail(ck->tk, "image-edge: left with a column of the image in");
   tk_pointer_warp(ck->tk, gx - 21, gy + INSIDE_Y);
   ck_cursor_wait(ck, &win.leaves, 1, "the leave of a cursor clear of the window");

   /* The same cursor in 48 pixels at scale 2 is 24 of the canvas, and is in
    * and out at the same places as the one of 24 pixels at scale 1: its
    * buffer is not twice as far reaching. */
   ctx.cursor_scale = 2;
   _cursor_paint(2 * CURSOR_BIG, 2 * CURSOR_BIG, GREEN);
   tk_pointer_warp(ck->tk, gx - 20, gy + INSIDE_Y);
   _position_wait(ck, &win, -20, INSIDE_Y, "image-edge: the last column in, at scale 2");
   ck_cursor_hotspot_wait(ck, &win, 2 * HOT_X, 2 * HOT_Y);
   tk_pointer_warp(ck->tk, gx - 21, gy + INSIDE_Y);
   ck_cursor_wait(ck, &win.leaves, 2, "the leave of a cursor of scale 2 clear of the window");
   tk_sync(ck->tk);
   if ((win.leaves != 2) || (win.inside))
     tk_fail(ck->tk, "image-edge: the cursor of scale 2 is %s with %d leaves", win.inside ?
             "still in" : "out", win.leaves);

   ext_image_copy_capture_cursor_session_v1_destroy(win.session);
   ctx.set_cursor = 0;
   ctx.cursor_scale = 0;
   tk_pointer_warp(ck->tk, ox, oy);
   tk_toplevel_del(top);
   tk_toplevel_del(beside);
}

typedef struct
{
   uint32_t names[8];
   int count;
} Outputs;

static void
_registry_global(void *data, struct wl_registry *registry __attribute__((unused)),
                 uint32_t name, const char *iface, uint32_t version __attribute__((unused)))
{
   Outputs *outputs = data;

   if ((!strcmp(iface, wl_output_interface.name)) && (outputs->count < 8))
     outputs->names[outputs->count++] = name;
}

static void
_registry_global_remove(void *data __attribute__((unused)),
                        struct wl_registry *registry __attribute__((unused)),
                        uint32_t name __attribute__((unused)))
{
}

static const struct wl_registry_listener _registry_listener =
{
   _registry_global, _registry_global_remove
};

/* With two outputs, a position is in the pixels of the output the pointer is
 * on, from the origin of that output, and the session of the other output
 * hears nothing of the pointer while it is away. */
static void
_second_output(Ck *ck)
{
   struct wl_registry *registry;
   struct wl_output *second;
   struct wl_test *tester;
   Outputs outputs = { { 0 }, 0 };
   Ck_Cursor first, other;
   int zx = ctx.ox + ctx.ow, zy = ctx.oy, enters, positions;

   tester = tk_bind(ck->tk, &wl_test_interface, 25);
   if (!tester) tk_fail(ck->tk, "second-output: no wl_test version 25");
   tk_pointer_warp(ck->tk, ctx.ox + 10, ctx.oy + 10);
   tk_settle(ck->tk);
   wl_test_zone_add(tester, zx, zy, 400, 300);
   tk_sync(ck->tk);
   registry = wl_display_get_registry(tk_display(ck->tk));
   wl_registry_add_listener(registry, &_registry_listener, &outputs);
   tk_sync(ck->tk);
   if (outputs.count != 2)
     tk_fail(ck->tk, "second-output: %d outputs, wanted 2", outputs.count);
   second = wl_registry_bind(registry, outputs.names[1], &wl_output_interface, 4);

   ck_cursor_output(ck, &first, ctx.output, ctx.pointer);
   ck_cursor_output(ck, &other, second, ctx.pointer);
   _position_wait(ck, &first, 10, 10, "second-output: the first output");
   tk_sync(ck->tk);
   if (other.enters || other.positions)
     tk_fail(ck->tk, "second-output: the second output had %d enters and %d positions with "
             "the pointer on the first", other.enters, other.positions);

   enters = first.enters;
   positions = first.positions;
   tk_pointer_warp(ck->tk, zx + 50, zy + 40);
   _position_wait(ck, &other, 50, 40, "second-output: the second output");
   ck_cursor_wait(ck, &first.leaves, 1, "the leave of the first output");
   if ((first.enters != enters) || (first.positions != positions))
     tk_fail(ck->tk, "second-output: the first output was told of a pointer on the second: "
             "%d enters, %d positions, it had %d and %d", first.enters, first.positions,
             enters, positions);

   tk_pointer_warp(ck->tk, ctx.ox + 10, ctx.oy + 10);
   ck_cursor_wait(ck, &other.leaves, 1, "the leave of the second output");
   _position_wait(ck, &first, 10, 10, "second-output: back on the first output");

   ext_image_copy_capture_cursor_session_v1_destroy(first.session);
   ext_image_copy_capture_cursor_session_v1_destroy(other.session);
   wl_test_output_remove(tester, 1);
   tk_sync(ck->tk);
   wl_output_release(second);
   wl_registry_destroy(registry);
   wl_test_destroy(tester);
}

int
main(void)
{
   Ck ck;
   Ck_List list;
   Tk *tk;

   ck_privilege_grant(PROG);
   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_list_init(&list, tk);
   _ctx_init(&ck);
   _enter_position_leave(&ck, &list);
   _closed(&ck, &list);
   _window_changes(&ck, &list);
   _image_edge(&ck, &list);
   _client_cursor(&ck, &list, 0);
   _client_cursor(&ck, &list, 1);
   _commit_before_session(&ck, &list);
   _image_none(&ck);
   _image_grab(&ck);
   _second_output(&ck);
   tk_disconnect(tk);
   _duplicate(0);
   _duplicate(1);

   printf(PROG ": ok\n");
   return 0;
}
