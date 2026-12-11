/* ext_image_copy_capture_v1 of an output: the globals need screen_capture,
 * a session says what size and format a buffer must have, a frame carries
 * what E shows, the damage since the last one, and waits for a change when
 * there is none. A session whose output changes size or goes away is told,
 * and a client that vanishes mid-frame, or whose buffer is not there any
 * more, leaves E running. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "e_wl_capturekit.h"

#define PROG "test-capture-output"
#define APP_ID "e.test.capture_output"
#define OUTPUT_ID "VIRTUAL-1"
#define LEFT 0xffff0000
#define RIGHT 0xff0000ff
#define GREEN 0xff00ff00
#define SQUARE_X 100
#define SQUARE_Y 100
#define SQUARE_SIZE 32
#define SQUARE2_X 700
#define SQUARE2_Y 500
#define SQUARE3_X 300
#define SQUARE3_Y 600
#define SQUARE4_X 150
#define SQUARE4_Y 650
#define SQUARE5_X 500
#define SQUARE5_Y 100
#define SQUARE6_X 800
#define SQUARE6_Y 300
#define SQUARE7_X 300
#define SQUARE7_Y 200
#define CHURN_FRAMES 20
#define BENCH_FRAMES 100
#define CHURN_SLACK 2
#define CHURN_Y 400
#define SENTINEL 0xff123456
#define FRAME_LISTENER 1

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_output *output;
   int mode_w, mode_h;
   unsigned int argb;
   int answered;
   int virtual_output_ok;
   unsigned int frames_seen;
   unsigned int held;
} Ctx;

static Ctx ctx;

static void
_pixel(void *data __attribute__((unused)), struct wl_test *t __attribute__((unused)),
       int32_t x __attribute__((unused)), int32_t y __attribute__((unused)), uint32_t argb)
{
   ctx.argb = argb;
   ctx.answered = 1;
}

static void
_virtual_output_result(void *data __attribute__((unused)),
                       struct wl_test *t __attribute__((unused)), uint32_t ok)
{
   ctx.virtual_output_ok = ok;
   ctx.answered = 1;
}

static void
_frames(void *data __attribute__((unused)), struct wl_test *t __attribute__((unused)),
        uint32_t id __attribute__((unused)), uint32_t zone __attribute__((unused)), uint32_t count,
        int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
        int32_t w __attribute__((unused)), int32_t h __attribute__((unused)),
        uint32_t pixels_ok __attribute__((unused)), int32_t pixels_w __attribute__((unused)),
        int32_t pixels_h __attribute__((unused)), int32_t pixels_stride __attribute__((unused)),
        uint32_t argb __attribute__((unused)))
{
   ctx.frames_seen = count;
}

static void
_held_frames(void *data __attribute__((unused)), struct wl_test *t __attribute__((unused)),
             uint32_t count)
{
   ctx.held = count;
   ctx.answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .frames = _frames,
   .held_frames = _held_frames,
   .pixel = _pixel,
   .virtual_output_result = _virtual_output_result
};

static void
_output_geometry(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
                 int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
                 int32_t pw __attribute__((unused)), int32_t ph __attribute__((unused)),
                 int32_t subpixel __attribute__((unused)), const char *make __attribute__((unused)),
                 const char *model __attribute__((unused)),
                 int32_t transform __attribute__((unused)))
{
}

static void
_output_mode(void *data __attribute__((unused)), struct wl_output *o __attribute__((unused)),
             uint32_t flags __attribute__((unused)), int32_t w, int32_t h,
             int32_t refresh __attribute__((unused)))
{
   ctx.mode_w = w;
   ctx.mode_h = h;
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

static void
_ctx_init(Tk *tk)
{
   memset(&ctx, 0, sizeof(ctx));
   ctx.tk = tk;
   ctx.tester = tk_bind(tk, &wl_test_interface, 27);
   if (!ctx.tester) tk_fail(tk, "no wl_test version 27");
   wl_test_add_listener(ctx.tester, &_tester_listener, NULL);
   /* E animates its pointer, and the output changes at each frame of it,
    * which a test that counts what changed has no use for. */
   wl_test_pointer_hide(ctx.tester);
   wl_test_frame_listen(ctx.tester, FRAME_LISTENER, 0, 0, 0);
   ctx.output = tk_bind(tk, &wl_output_interface, 4);
   if (!ctx.output) tk_fail(tk, "no wl_output");
   wl_output_add_listener(ctx.output, &_output_listener, NULL);
   tk_sync(tk);
   if ((!ctx.mode_w) || (!ctx.mode_h)) tk_fail(tk, "the output has no mode");
}

/* What E shows at x,y, with the alpha of an opaque screen. */
static uint32_t
_screen_pixel(int x, int y)
{
   ctx.answered = 0;
   wl_test_get_pixel(ctx.tester, x, y);
   tk_sync(ctx.tk);
   if (!ctx.answered) tk_fail(ctx.tk, "no answer to get_pixel(%d, %d)", x, y);
   return ctx.argb | 0xff000000;
}

/* Until E shows this colour at x,y. */
static void
_screen_wait(int x, int y, uint32_t want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (_screen_pixel(x, y) != want)
     if (tk_now() > end)
       tk_fail(ctx.tk, "%s: the screen shows %#x at %d,%d, wanted %#x", what,
               _screen_pixel(x, y), x, y, want);
}

typedef struct
{
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int w, h;
} Screen;

/* A fullscreen toplevel whose buffer is LEFT on its left half and RIGHT on
 * its right half. */
static void
_screen_paint(Ck *ck, Screen *screen, Tk_Toplevel *top)
{
   struct wl_surface *surface = tk_toplevel_surface(top);
   int x, y;

   xdg_toplevel_set_fullscreen(tk_toplevel_xdg(top), NULL);
   tk_wait_states(ck->tk, APP_ID, WL_TEST_CLIENT_STATE_FULLSCREEN,
                  WL_TEST_CLIENT_STATE_FULLSCREEN, "fullscreen");
   tk_toplevel_configured(top, &screen->w, &screen->h, NULL);
   screen->buffer = ck_shm_buffer(ck, screen->w, screen->h, screen->w * 4,
                                  WL_SHM_FORMAT_ARGB8888, &screen->pixels, NULL);
   for (y = 0; y < screen->h; y++)
     for (x = 0; x < screen->w; x++)
       screen->pixels[(y * screen->w) + x] = (x < screen->w / 2) ? LEFT : RIGHT;
   wl_surface_attach(surface, screen->buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, screen->w, screen->h);
   wl_surface_commit(surface);
   _screen_wait(5, 5, LEFT, "paint left");
   _screen_wait(screen->w - 5, 5, RIGHT, "paint right");
}

static void
_frame_done(void *data, struct wl_callback *cb, uint32_t t __attribute__((unused)))
{
   int *done = data;

   wl_callback_destroy(cb);
   *done = 1;
}

static const struct wl_callback_listener _frame_listener = { _frame_done };

/* How many frames the test listener was told of in a zone. */
static unsigned int
_frames_count(uint32_t zone)
{
   wl_test_get_frames(ctx.tester, FRAME_LISTENER, zone);
   tk_sync(ctx.tk);
   return ctx.frames_seen;
}

/* Repaints all of the screen with what it shows, and waits for E to have
 * drawn it: the listener of a source is told of the frame of it, whole,
 * as the first it hears of. */
static void
_screen_repaint(Tk_Toplevel *top, Screen *screen, uint32_t zone)
{
   struct wl_surface *surface = tk_toplevel_surface(top);
   double end = tk_now() + tk_wait_seconds();
   unsigned int before = _frames_count(zone);
   int done = 0;

   wl_surface_attach(surface, screen->buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, screen->w, screen->h);
   wl_callback_add_listener(wl_surface_frame(surface), &_frame_listener, &done);
   wl_surface_commit(surface);
   while (!done)
     if (wl_display_dispatch(tk_display(ctx.tk)) < 0) tk_fail(ctx.tk, "repaint: the display went");
   /* The frame callback is done once E drew the commit, and a frame that
    * E told the test listener of since is one drawn after what was asked
    * of E before. */
   while (_frames_count(zone) == before)
     if (tk_now() > end) tk_fail(ctx.tk, "repaint: E drew no frame of zone %u", zone);
}

/* Repaints a square of GREEN at sx,sy, damaging only it. */
static void
_screen_square(Tk_Toplevel *top, Screen *screen, int sx, int sy)
{
   struct wl_surface *surface = tk_toplevel_surface(top);
   int x, y;

   for (y = sy; y < sy + SQUARE_SIZE; y++)
     for (x = sx; x < sx + SQUARE_SIZE; x++)
       screen->pixels[(y * screen->w) + x] = GREEN;
   wl_surface_attach(surface, screen->buffer, 0, 0);
   wl_surface_damage(surface, sx, sy, SQUARE_SIZE, SQUARE_SIZE);
   wl_surface_commit(surface);
   /* A test that then waits on another connection would leave the commit in the
    * buffer of this one, and E would have nothing to draw. */
   wl_display_flush(tk_display(ctx.tk));
}

static void
_hidden_and_shown(void)
{
   Tk *tk = tk_connect(PROG);

   if (tk_global_version(tk, "ext_image_copy_capture_manager_v1") ||
       tk_global_version(tk, "ext_output_image_capture_source_manager_v1"))
     tk_fail(tk, "hidden: a capture global is advertised without screen_capture");
   tk_disconnect(tk);

   ck_privilege_grant(PROG);
   tk = tk_connect(PROG);
   if ((tk_global_version(tk, "ext_image_copy_capture_manager_v1") != 1) ||
       (tk_global_version(tk, "ext_output_image_capture_source_manager_v1") != 1))
     tk_fail(tk, "shown: manager %u, output source %u, wanted version 1 of both",
             tk_global_version(tk, "ext_image_copy_capture_manager_v1"),
             tk_global_version(tk, "ext_output_image_capture_source_manager_v1"));
   tk_disconnect(tk);
}

static void
_constraints(Ck *ck, Ck_Session *s)
{
   if ((s->w != ctx.mode_w) || (s->h != ctx.mode_h))
     tk_fail(ck->tk, "constraints: buffer size %dx%d, the output mode is %dx%d",
             s->w, s->h, ctx.mode_w, ctx.mode_h);
   if ((s->format_count != 1) || (s->formats[0] != WL_SHM_FORMAT_XRGB8888))
     tk_fail(ck->tk, "constraints: %d formats, the first %#x, wanted only XRGB8888",
             s->format_count, s->format_count ? s->formats[0] : 0);
}

static void
_first(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen, Ck_Frame *f)
{
   int xs[5], ys[5];
   uint32_t want[5];
   int i;

   xs[0] = 5;
   ys[0] = 5;
   xs[1] = s->w - 5;
   ys[1] = 5;
   xs[2] = s->w / 4;
   ys[2] = s->h / 2;
   xs[3] = (s->w * 3) / 4;
   ys[3] = s->h / 2;
   xs[4] = s->w - 5;
   ys[4] = s->h - 5;
   /* The first frame a listener of E is told of is for the whole canvas: let
    * the source be told of it, and E be done with it, before a change is
    * waited for. */
   _screen_repaint(top, screen, 0);
   /* Before the capture: reading a pixel makes a GL canvas render, which is
    * a change of the output the next frame would be sent for. */
   for (i = 0; i < 5; i++) want[i] = _screen_pixel(xs[i], ys[i]);

   ck_frame_begin(ck, s, f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, f);
   if (!f->ready)
     tk_fail(ck->tk, "first: the frame failed with reason %u", f->reason);
   for (i = 0; i < 5; i++)
     if (!ck_pixel_is(ck, ck_pixel(f, xs[i], ys[i]), want[i]))
       tk_fail(ck->tk, "first: the frame has %#x at %d,%d, the screen %#x",
               ck_pixel(f, xs[i], ys[i]), xs[i], ys[i], want[i]);
   if (f->transform != WL_OUTPUT_TRANSFORM_NORMAL)
     tk_fail(ck->tk, "first: transform %u", f->transform);
   if ((f->damage_count < 1) || (f->dx > 0) || (f->dy > 0) ||
       (f->dx + f->dw < f->w) || (f->dy + f->dh < f->h))
     tk_fail(ck->tk, "first: %d damage events covering %d,%d %dx%d of a %dx%d buffer",
             f->damage_count, f->dx, f->dy, f->dw, f->dh, f->w, f->h);
   if (!f->time_ns) tk_fail(ck->tk, "first: no presentation time");
   ck_frame_end(f);
}

/* A frame asked for when nothing changed does not come: the output is
 * quiet because E has no pointer to animate (pointer_hide), and the frames
 * that follow a capture are for what the client changes. The frame is
 * given with its buffer holding SENTINEL, and held, count rectangles of it,
 * as what the client has of it (NULL: all of it), and is left to wait. */
static void
_idle_frame(Ck *ck, Ck_Session *s, Ck_Frame *f, const int32_t (*held)[4], int count)
{
   static const int32_t whole[1][4] = { { 0, 0, 1 << 20, 1 << 20 } };
   int i;

   if (!held)
     {
        held = whole;
        count = 1;
     }
   memset(f, 0, sizeof(*f));
   f->w = s->w;
   f->h = s->h;
   f->stride = f->w * 4;
   f->buffer = ck_frame_buffer(ck, s, f, WL_SHM_FORMAT_XRGB8888);
   for (i = 0; i < (f->w * f->h); i++) f->pixels[i] = SENTINEL;
   ck_frame_begin_damaged(s, f, f->buffer, held, count);
   tk_sync(ck->tk);
   if (f->ready || f->failed)
     tk_fail(ck->tk, "idle: ready %d failed %d (reason %u) with nothing changed, "
             "damage %d,%d %dx%d", f->ready, f->failed, f->reason, f->dx, f->dy, f->dw, f->dh);
}

static int
_frame_has_square(const Ck *ck, const Ck_Frame *f, int x, int y)
{
   return ck_pixel_is(ck, ck_pixel(f, x + 16, y + 16), GREEN) && (f->damage_count > 0) &&
     (f->dx <= x) && (f->dy <= y) && (f->dx + f->dw >= x + SQUARE_SIZE) &&
     (f->dy + f->dh >= y + SQUARE_SIZE);
}

/* A frame that waits, and a square that E is made to draw: the first frame
 * that comes is the one with the square, and so has the damage of what
 * changed since the last frame, and not all of the output. The frame is
 * left for the caller to check, and end. */
static void
_square_frame(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen, int x, int y,
              const int32_t (*held)[4], int count, Ck_Frame *f)
{
   _idle_frame(ck, s, f, held, count);
   _screen_square(top, screen, x, y);
   ck_frame_wait(ck, f);
   if (!f->ready) tk_fail(ck->tk, "change: the frame failed with reason %u", f->reason);
   if (!_frame_has_square(ck, f, x, y))
     tk_fail(ck->tk, "change: the first frame has %#x at the square, damage %d,%d %dx%d of a "
             "square at %d,%d", ck_pixel(f, x + 16, y + 16), f->dx, f->dy, f->dw, f->dh, x, y);
}

static void
_idle_and_change(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   Ck_Frame f;

   _square_frame(ck, s, top, screen, SQUARE_X, SQUARE_Y, NULL, 0, &f);
   if ((f.dw >= f.w) && (f.dh >= f.h))
     tk_fail(ck->tk, "change: the damage is %d,%d %dx%d of a %dx%d output, for a square",
             f.dx, f.dy, f.dw, f.dh, f.w, f.h);
   ck_frame_end(&f);
}

/* Commits a square at sx,sy and waits for E to have drawn it. */
static void
_screen_square_drawn(Tk_Toplevel *top, Screen *screen, int sx, int sy)
{
   struct wl_surface *surface = tk_toplevel_surface(top);
   unsigned int before = _frames_count(0);
   double end = tk_now() + tk_wait_seconds();
   int done = 0;

   _screen_square(top, screen, sx, sy);
   wl_callback_add_listener(wl_surface_frame(surface), &_frame_listener, &done);
   wl_surface_commit(surface);
   while (!done)
     if (wl_display_dispatch(tk_display(ctx.tk)) < 0) tk_fail(ctx.tk, "square: the display went");
   while (_frames_count(0) == before)
     if (tk_now() > end) tk_fail(ctx.tk, "square: E drew no frame");
}

/* A session that captures every frame of a screen that changes between
 * one frame and the next, as a screen recorder does, costs E one frame
 * drawn per change where the output is read through a snapshot (E nested in
 * another compositor): what it needs to read the output is not made over
 * and over for each frame. The GL canvas of the headless backend is only
 * readable inside the frame that follows a request, which costs one more. */
static void
_churn(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   const char *engine = getenv("E_TEST_ENGINE");
   int per_frame = (engine && !strcmp(engine, "wayland_egl")) ? 1 : 2;
   unsigned int before, drawn;
   int i;

#ifdef CK_WITH_DMABUF
   /* The GPU draws the frames of the main canvas into the capture canvas as
    * they come, so a change that was drawn before it is asked for is already
    * there: one frame drawn per change. */
   if (ck->dmabuf_frames) per_frame = 1;
#endif
   before = _frames_count(0);
   for (i = 0; i < CHURN_FRAMES; i++)
     {
        Ck_Frame f;
        int x = 40 + (i * 40);

        _screen_square_drawn(top, screen, x, CHURN_Y);
        ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
        ck_frame_wait(ck, &f);
        if (!f.ready) tk_fail(ck->tk, "churn: frame %d failed with reason %u", i, f.reason);
        if (!ck_pixel_is(ck, ck_pixel(&f, x + 16, CHURN_Y + 16), GREEN))
          tk_fail(ck->tk, "churn: frame %d has %#x at its square", i,
                  ck_pixel(&f, x + 16, CHURN_Y + 16));
        ck_frame_end(&f);
     }
   drawn = _frames_count(0) - before;
   printf(PROG ": churn: %u frames drawn for %d captured\n", drawn, CHURN_FRAMES);
   if (drawn > (unsigned int)((CHURN_FRAMES * per_frame) + CHURN_SLACK))
     tk_fail(ck->tk, "churn: E drew %u frames for %d changes captured, at most %d wanted", drawn,
             CHURN_FRAMES, (CHURN_FRAMES * per_frame) + CHURN_SLACK);
}

/* A frame carries the damage of the source since the last frame of its
 * session, and not the damage the client says its buffer has accumulated:
 * that is written too, and what neither says is left as it was. */
static void
_partial(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   static const int32_t held[1][4] = { { 10, 10, 40, 40 } };
   Ck_Frame f;

   _square_frame(ck, s, top, screen, SQUARE2_X, SQUARE2_Y, held, 1, &f);
   if ((f.dx < 60) || (f.dy < 60) || ((f.dw >= f.w) && (f.dh >= f.h)))
     tk_fail(ck->tk, "partial: the damage %d,%d %dx%d has the damage of the buffer in it",
             f.dx, f.dy, f.dw, f.dh);
   if (ck_pixel(&f, 20, 20) != LEFT)
     tk_fail(ck->tk, "partial: the damage of the buffer was not written: %#x at 20,20",
             ck_pixel(&f, 20, 20));
   if (ck_pixel(&f, f.w - 20, f.h - 20) != SENTINEL)
     tk_fail(ck->tk, "partial: %#x at %d,%d, which nothing damaged",
             ck_pixel(&f, f.w - 20, f.h - 20), f.w - 20, f.h - 20);
   ck_frame_end(&f);
}

/* The frame keeps only so many rectangles of what a client damages, and
 * merges the rest into one box: rectangles as wide as a buffer can say, more
 * than it keeps, and starting at other columns, whose box is wider than 32
 * bits can tell, still give a box that is written. */
static void
_damage_many(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   int32_t held[17][4];
   uint32_t want = _screen_pixel(20, 0);
   Ck_Frame f;
   int i;

   for (i = 0; i < 17; i++)
     {
        held[i][0] = 1 + i;
        held[i][1] = 0;
        held[i][2] = INT32_MAX;
        held[i][3] = 1;
     }
   _square_frame(ck, s, top, screen, SQUARE7_X, SQUARE7_Y, held, 17, &f);
   if (ck_pixel(&f, 20, 0) != want)
     tk_fail(ck->tk, "many: the damage of the buffer was not written: %#x at 20,0, wanted %#x",
             ck_pixel(&f, 20, 0), want);
   ck_frame_end(&f);
}

/* The frame of a session waits, and another session asks for its first
 * frame at the moment E has something to draw: what makes the first one
 * read E, draws, and the frame that waits is sent when it is done. Each is
 * in a pool of its own. */
static void
_two_sessions(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session first;
   Ck_Frame waiting, fresh;

   _idle_frame(ck, s, &waiting, NULL, 0);
   ck_session_output(ck, &first, ctx.output, 0);
   memset(&fresh, 0, sizeof(fresh));
   fresh.w = first.w;
   fresh.h = first.h;
   fresh.buffer = ck_frame_buffer(ck, &first, &fresh, WL_SHM_FORMAT_XRGB8888);

   /* E has the change in its canvas, and has not drawn it yet. */
   _screen_square(top, screen, SQUARE3_X, SQUARE3_Y);
   tk_sync(ck->tk);
   ck_frame_begin_buffer(&first, &fresh, fresh.buffer);
   ck_frame_wait(ck, &waiting);
   ck_frame_wait(ck, &fresh);
   if (!fresh.ready)
     tk_fail(ck->tk, "two: the first frame failed with reason %u", fresh.reason);
   if (!waiting.ready)
     tk_fail(ck->tk, "two: the waiting frame failed with reason %u", waiting.reason);
   if (!ck_pixel_is(ck, ck_pixel(&fresh, 5, 5), LEFT))
     tk_fail(ck->tk, "two: %#x at 5,5 in the first frame", ck_pixel(&fresh, 5, 5));
   if (!_frame_has_square(ck, &waiting, SQUARE3_X, SQUARE3_Y))
     tk_fail(ck->tk, "two: the waiting frame has %#x at the square, damage %d,%d %dx%d",
             ck_pixel(&waiting, SQUARE3_X + 16, SQUARE3_Y + 16), waiting.dx, waiting.dy,
             waiting.dw, waiting.dh);
   ck_frame_end(&fresh);
   ck_frame_end(&waiting);
   ext_image_copy_capture_session_v1_destroy(first.session);
}

/* A change made while no frame is wanted reaches every session: two sessions
 * hold what a frame of the first made them collect; the first sends it, the
 * output changes elsewhere with nobody waiting, and the second asks. Its
 * frame has both changes, and the first session is told of the second one. */
static void
_lost_change(Ck *ck, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session mine, other;
   Ck_Frame f, g;

   ck_session_output_pair(ck, &mine, &other, ctx.output);
   _screen_repaint(top, screen, 0);
   ck_frame_begin(ck, &mine, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "lost: the first frame of the first session: %u", f.reason);
   ck_frame_end(&f);
   ck_frame_begin(ck, &other, &g, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &g);
   if (!g.ready) tk_fail(ck->tk, "lost: the first frame of the second session: %u", g.reason);
   ck_frame_end(&g);

   _square_frame(ck, &mine, top, screen, SQUARE5_X, SQUARE5_Y, NULL, 0, &f);
   ck_frame_end(&f);
   _screen_square(top, screen, SQUARE6_X, SQUARE6_Y);
   _screen_wait(SQUARE6_X + 16, SQUARE6_Y + 16, GREEN, "lost: the second square");

   ck_frame_begin(ck, &other, &g, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &g);
   if (!g.ready) tk_fail(ck->tk, "lost: the frame of the second session: %u", g.reason);
   if (!ck_pixel_is(ck, ck_pixel(&g, SQUARE5_X + 16, SQUARE5_Y + 16), GREEN))
     tk_fail(ck->tk, "lost: the first change is %#x in the frame",
             ck_pixel(&g, SQUARE5_X + 16, SQUARE5_Y + 16));
   if (!ck_pixel_is(ck, ck_pixel(&g, SQUARE6_X + 16, SQUARE6_Y + 16), GREEN))
     tk_fail(ck->tk, "lost: the change made while no frame was wanted is %#x in the frame",
             ck_pixel(&g, SQUARE6_X + 16, SQUARE6_Y + 16));
   ck_frame_end(&g);

   ck_frame_begin(ck, &mine, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "lost: the frame of the first session: %u", f.reason);
   if ((!ck_pixel_is(ck, ck_pixel(&f, SQUARE6_X + 16, SQUARE6_Y + 16), GREEN)) ||
       (f.dx > SQUARE6_X) ||
       (f.dy > SQUARE6_Y) || ((f.dx + f.dw) < (SQUARE6_X + SQUARE_SIZE)) ||
       ((f.dy + f.dh) < (SQUARE6_Y + SQUARE_SIZE)))
     tk_fail(ck->tk, "lost: the first session was not told of the change: %#x, damage %d,%d %dx%d",
             ck_pixel(&f, SQUARE6_X + 16, SQUARE6_Y + 16), f.dx, f.dy, f.dw, f.dh);
   ck_frame_end(&f);
   ext_image_copy_capture_session_v1_destroy(other.session);
   ext_image_copy_capture_session_v1_destroy(mine.session);
}

/* The output changes while no frame is asked for: the next one is ready at
 * once, with what changed in it. */
static void
_changed_unasked(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   Ck_Frame f;

   _screen_square(top, screen, SQUARE4_X, SQUARE4_Y);
   _screen_wait(SQUARE4_X + 16, SQUARE4_Y + 16, GREEN, "unasked: the square");
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "unasked: the frame failed with reason %u", f.reason);
   if (!ck_pixel_is(ck, ck_pixel(&f, SQUARE4_X + 16, SQUARE4_Y + 16), GREEN))
     tk_fail(ck->tk, "unasked: the square is %#x in the frame",
             ck_pixel(&f, SQUARE4_X + 16, SQUARE4_Y + 16));
   ck_frame_end(&f);
}

/* Each of these ends the connection with a protocol error. */
static void
_error_expect(Tk *tk, const char *what, const struct wl_interface *want_iface, int want)
{
   const struct wl_interface *iface = NULL;
   int code = tk_protocol_error(tk, &iface);

   if ((code != want) || (iface != want_iface))
     tk_fail(tk, "errors: %s: error %d on %s, wanted %d on %s", what, code,
             iface ? iface->name : "nothing", want, want_iface->name);
   tk_disconnect(tk);
}

static void
_errors(void)
{
   const struct wl_interface *frame_iface = &ext_image_copy_capture_frame_v1_interface;
   struct ext_image_capture_source_v1 *source;
   struct ext_image_copy_capture_frame_v1 *frame;
   Ck_Session s;
   Ck_Frame f;
   uint32_t *pixels;
   Ck ck;
   Tk *tk;

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   frame = ext_image_copy_capture_session_v1_create_frame(s.session);
   ext_image_copy_capture_frame_v1_capture(frame);
   _error_expect(tk, "capture without a buffer", frame_iface,
                 EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_NO_BUFFER);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ext_image_copy_capture_frame_v1_capture(f.frame);
   _error_expect(tk, "two captures", frame_iface,
                 EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_ALREADY_CAPTURED);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ext_image_copy_capture_session_v1_create_frame(s.session);
   _error_expect(tk, "two live frames", &ext_image_copy_capture_session_v1_interface,
                 EXT_IMAGE_COPY_CAPTURE_SESSION_V1_ERROR_DUPLICATE_FRAME);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   source = ext_output_image_capture_source_manager_v1_create_source(
      ck.outputs, tk_bind(tk, &wl_output_interface, 4));
   ext_image_copy_capture_manager_v1_create_session(ck.manager, source, 2);
   _error_expect(tk, "option bit 2", &ext_image_copy_capture_manager_v1_interface,
                 EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_ERROR_INVALID_OPTION);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   frame = ext_image_copy_capture_session_v1_create_frame(s.session);
   ext_image_copy_capture_frame_v1_attach_buffer(
      frame, ck_shm_buffer(&ck, s.w, s.h, s.w * 4, WL_SHM_FORMAT_XRGB8888, &pixels, NULL));
   ext_image_copy_capture_frame_v1_damage_buffer(frame, -1, 0, 10, 10);
   _error_expect(tk, "negative buffer damage", frame_iface,
                 EXT_IMAGE_COPY_CAPTURE_FRAME_V1_ERROR_INVALID_BUFFER_DAMAGE);
}

/* What a client holds of its buffer is its own business: damage that goes
 * beyond the buffer is clipped to it, and sizes that overflow a sum of 32
 * bits do not matter. Each case is the first frame of a session of its own,
 * so that there is something to show. */
static void
_damage_clip(void)
{
   static const int32_t damage[][4] =
   {
      { 5, 5, 10, 10 },
      { 1000, 700, 100, 100 },
      { 0, 0, INT32_MAX, INT32_MAX },
      { INT32_MAX, 0, 1, 1 },
      { 0, INT32_MAX - 1, INT32_MAX, INT32_MAX },
      { INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX }
   };
   Ck ck;
   Tk *tk = tk_connect(PROG);
   unsigned int i;

   ck_init(&ck, tk);
   for (i = 0; i < (sizeof(damage) / sizeof(damage[0])); i++)
     {
        Ck_Session s;
        Ck_Frame f;

        ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
        memset(&f, 0, sizeof(f));
        f.w = s.w;
        f.h = s.h;
        f.stride = f.w * 4;
        ck_frame_begin_damaged(&s, &f,
                               ck_shm_buffer(&ck, f.w, f.h, f.stride, WL_SHM_FORMAT_XRGB8888,
                                             &f.pixels, NULL),
                               &damage[i], 1);
        ck_frame_wait(&ck, &f);
        if (!f.ready)
          tk_fail(tk, "damage-clip: the damage %d,%d %dx%d: the frame failed with reason %u",
                  damage[i][0], damage[i][1], damage[i][2], damage[i][3], f.reason);
        if (ck_pixel(&f, 5, 5) != LEFT)
          tk_fail(tk, "damage-clip: the damage %d,%d %dx%d: %#x at 5,5",
                  damage[i][0], damage[i][1], damage[i][2], damage[i][3], ck_pixel(&f, 5, 5));
        ck_frame_end(&f);
        ext_image_copy_capture_session_v1_destroy(s.session);
     }
   tk_disconnect(tk);
}

/* A client's buffer needs rows no further apart than its pixels: it can be
 * a number of bytes that is not a multiple of 4, and then what lies between
 * its rows stays as the client had it. */
static void
_stride_padded(void)
{
   Ck ck;
   Tk *tk = tk_connect(PROG);
   Ck_Session s;
   Ck_Frame f;
   unsigned char *bytes;
   int x, y, k;

   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   memset(&f, 0, sizeof(f));
   f.w = s.w;
   f.h = s.h;
   f.stride = (f.w * 4) + 6;
   f.buffer = ck_shm_buffer(&ck, f.w, f.h, f.stride, WL_SHM_FORMAT_XRGB8888, &f.pixels, NULL);
   bytes = (unsigned char *)f.pixels;
   memset(bytes, 0xa5, (size_t)f.stride * f.h);
   ck_frame_begin_buffer(&s, &f, f.buffer);
   ck_frame_wait(&ck, &f);
   if (!f.ready) tk_fail(tk, "stride-padded: the frame failed with reason %u", f.reason);
   for (y = 0; y < f.h; y++)
     {
        for (k = f.w * 4; k < f.stride; k++)
          if (bytes[((size_t)y * f.stride) + k] != 0xa5)
            tk_fail(tk, "stride-padded: the byte %d of the row %d, past its pixels, was written",
                    k, y);
     }
   for (y = 5; y < f.h; y += (f.h / 2))
     for (x = 5; x < f.w; x += (f.w / 2))
       {
          uint32_t pixel, want;

          memcpy(&pixel, bytes + ((size_t)y * f.stride) + ((size_t)x * 4), sizeof(pixel));
          want = _screen_pixel(x, y);
          if (pixel != want)
            tk_fail(tk, "stride-padded: %#x at %d,%d, the screen has %#x", pixel, x, y, want);
       }
   ck_frame_end(&f);
   ext_image_copy_capture_session_v1_destroy(s.session);
   tk_disconnect(tk);
}

/* A buffer one pixel too narrow, and one of a format the session did not
 * offer. */
static void
_constraints_fail(void)
{
   Ck_Session s;
   Ck_Frame f;
   Ck ck;
   Tk *tk = tk_connect(PROG);

   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);

   memset(&f, 0, sizeof(f));
   f.w = s.w - 1;
   f.h = s.h;
   f.stride = f.w * 4;
   ck_frame_begin_buffer(&s, &f, ck_shm_buffer(&ck, f.w, f.h, f.stride, WL_SHM_FORMAT_XRGB8888,
                                                &f.pixels, NULL));
   ck_frame_wait(&ck, &f);
   if ((!f.failed) ||
       (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS))
     tk_fail(tk, "constraints-fail: a buffer one pixel too narrow: ready %d failed %d reason %u",
             f.ready, f.failed, f.reason);
   ck_frame_end(&f);

   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_ARGB8888);
   ck_frame_wait(&ck, &f);
   if ((!f.failed) ||
       (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS))
     tk_fail(tk, "constraints-fail: a format that was not offered: ready %d failed %d reason %u",
             f.ready, f.failed, f.reason);
   ck_frame_end(&f);
   tk_disconnect(tk);
}

/* The pool's file is cut in half after the buffer was made: reading it is
 * what a SIGBUS stops. The client may be ended for it, E must not be. */
static void
_truncated_capture(void)
{
   Ck_Session s;
   Ck_Frame f;
   Ck ck;
   Tk *tk = tk_connect(PROG), *other;
   const struct wl_interface *iface = NULL;
   double end;
   int fd, code;

   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   memset(&f, 0, sizeof(f));
   f.w = s.w;
   f.h = s.h;
   f.stride = f.w * 4;
   f.buffer = ck_shm_buffer(&ck, f.w, f.h, f.stride, WL_SHM_FORMAT_XRGB8888, &f.pixels, &fd);
   if (ftruncate(fd, ((off_t)f.stride * f.h) / 2) < 0) tk_fail(tk, "ftruncate: %m");
   ck_frame_begin_buffer(&s, &f, f.buffer);
   /* The frame is written when E draws, which on the GL canvas is after the
    * request: the client is told of its pool when that is over. */
   end = tk_now() + tk_wait_seconds();
   while ((code = tk_protocol_error(tk, &iface)) < 0)
     if (tk_now() > end) tk_fail(tk, "truncated-capture: no error after %d seconds",
                                 tk_wait_seconds());
   if ((iface != &wl_buffer_interface) || (code != WL_SHM_ERROR_INVALID_FD))
     tk_fail(tk, "truncated-capture: error %d on %s, wanted invalid_fd on wl_buffer", code,
             iface ? iface->name : "nothing");

   other = tk_connect(PROG);
   tk_sync(other);
   tk_disconnect(other);
   tk_disconnect(tk);
}

/* The same for a window, after a capture has read a pool: what guards the
 * pools of windows is still in place, and the client is told. */
static void
_truncated_window(void)
{
   const struct wl_interface *iface = NULL;
   Tk *tk = tk_connect(PROG), *other;
   Tk_Toplevel *top;
   struct wl_surface *surface;
   struct wl_buffer *buffer;
   uint32_t *pixels;
   Ck ck;
   int fd, frames, done = 0, code;

   ck_init(&ck, tk);
   top = tk_toplevel_new(tk, APP_ID ".truncated", "truncated window", 200, 150);
   tk_expect(tk, APP_ID ".truncated");
   surface = tk_toplevel_surface(top);
   buffer = ck_shm_buffer(&ck, 200, 150, 200 * 4, WL_SHM_FORMAT_ARGB8888, &pixels, &fd);
   wl_display_roundtrip(tk_display(tk));
   if (ftruncate(fd, 0) < 0) tk_fail(tk, "ftruncate: %m");
   close(fd);
   wl_surface_attach(surface, buffer, 0, 0);
   for (frames = 0; frames < 5; frames++)
     {
        done = 0;
        wl_surface_damage(surface, 0, 0, 200, 150);
        wl_callback_add_listener(wl_surface_frame(surface), &_frame_listener, &done);
        wl_surface_commit(surface);
        while (!done)
          if (wl_display_dispatch(tk_display(tk)) < 0) break;
        if (!done) break;
     }
   if (done) tk_fail(tk, "truncated-window: drawn %d times with no error", frames);
   code = tk_protocol_error(tk, &iface);
   if ((iface != &wl_buffer_interface) || (code != WL_SHM_ERROR_INVALID_FD))
     tk_fail(tk, "truncated-window: error %d on %s, wanted invalid_fd on wl_buffer", code,
             iface ? iface->name : "nothing");
   tk_disconnect(tk);

   other = tk_connect(PROG);
   tk_sync(other);
   tk_disconnect(other);
}

/* A client that goes while its frame waits, with or without destroying what
 * it made, leaves nothing that breaks the next one. */
static void
_abandon(void)
{
   Ck_Session s;
   Ck_Frame f, pending;
   Ck ck;
   Tk *tk = tk_connect(PROG);

   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(&ck, &f);
   ck_frame_end(&f);
   ck_frame_begin(&ck, &s, &pending, WL_SHM_FORMAT_XRGB8888);
   tk_settle(tk);
   ext_image_copy_capture_frame_v1_destroy(pending.frame);
   ext_image_copy_capture_session_v1_destroy(s.session);
   tk_sync(tk);
   tk_disconnect(tk);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(&ck, &f);
   ck_frame_end(&f);
   ck_frame_begin(&ck, &s, &pending, WL_SHM_FORMAT_XRGB8888);
   tk_settle(tk);
   tk_disconnect(tk);

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   ck_session_output(&ck, &s, tk_bind(tk, &wl_output_interface, 4), 0);
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(&ck, &f);
   if (!f.ready) tk_fail(tk, "abandon: the frame after a vanished client failed: %u", f.reason);
   ck_frame_end(&f);
   tk_disconnect(tk);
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

#ifdef CK_WITH_DMABUF
#define DMABUF_SQUARES 6
#define SENTINEL_DMABUF CK_DMABUF_SENTINEL
/* How far past the damage a frame can be written. */
#define DAMAGE_TILE 16

typedef struct
{
   int x, y;
} Square;

/* Where each case of the dmabuf frames paints, in canvas pixels: none of them
 * touches the corners or the middle of the screen. */
static const Square _squares[DMABUF_SQUARES] =
{
   { 300, 300 }, { 200, 300 }, { 400, 100 }, { 600, 500 }, { 800, 200 }, { 300, 650 }
};

/* Repaints the screen as it was first, with none of the squares, and waits for
 * E to have drawn it. */
static void
_screen_clear(Tk_Toplevel *top, Screen *screen)
{
   int x, y;

   for (y = 0; y < screen->h; y++)
     for (x = 0; x < screen->w; x++)
       screen->pixels[(y * screen->w) + x] = (x < screen->w / 2) ? LEFT : RIGHT;
   _screen_repaint(top, screen, 0);
}

/* What the canvas shows at x,y when the squares of the first count of
 * _squares are painted on it. */
static uint32_t
_model_pixel(const Screen *screen, int count, int x, int y)
{
   int i;

   for (i = 0; i < count; i++)
     if ((x >= _squares[i].x) && (x < _squares[i].x + SQUARE_SIZE) && (y >= _squares[i].y) &&
         (y < _squares[i].y + SQUARE_SIZE))
       return GREEN;
   return (x < screen->w / 2) ? LEFT : RIGHT;
}

/* Fails unless every pixel of f, the frame of the zone at zx,zy of the canvas,
 * is what the canvas shows with the first count squares, inside the slack. */
static void
_model_check(const Ck *ck, const Screen *screen, const Ck_Frame *f, int zx, int zy, int count,
             const char *what)
{
   int x, y;

   for (y = 0; y < f->h; y++)
     for (x = 0; x < f->w; x++)
       {
          uint32_t want = _model_pixel(screen, count, zx + x, zy + y);

          if (!ck_pixel_is(ck, ck_pixel(f, x, y), want))
            tk_fail(ck->tk, "%s: the frame has %#x at %d,%d, the canvas %#x at %d,%d", what,
                    ck_pixel(f, x, y), x, y, want, zx + x, zy + y);
       }
}

/* How the pixels of two frames of the same size differ: the largest difference
 * of a channel, and how many pixels differ at all. */
static int
_frames_compare(const Ck_Frame *a, const Ck_Frame *b, unsigned int *differing)
{
   int x, y, worst = 0, shift;

   *differing = 0;
   for (y = 0; y < a->h; y++)
     for (x = 0; x < a->w; x++)
       {
          uint32_t pa = ck_pixel(a, x, y), pb = ck_pixel(b, x, y);
          int pixel_worst = 0;

          for (shift = 0; shift < 24; shift += 8)
            {
               int ca = (pa >> shift) & 0xff, cb = (pb >> shift) & 0xff;
               int d = (ca > cb) ? (ca - cb) : (cb - ca);

               if (d > pixel_worst) pixel_worst = d;
            }
          if (pixel_worst) (*differing)++;
          if (pixel_worst > worst) worst = pixel_worst;
       }
   return worst;
}

/* The frame of s, which is made of shared memory whatever the capturer does
 * by default. */
static void
_shm_frame_begin(Ck *ck, Ck_Session *s, Ck_Frame *f)
{
   ck->dmabuf_frames = 0;
   ck_frame_begin(ck, s, f, WL_SHM_FORMAT_XRGB8888);
   ck->dmabuf_frames = 1;
}

/* A frame that is waited for, and given back. */
static void
_first_frame_drop(Ck *ck, Ck_Session *s, const char *what)
{
   Ck_Frame f;

   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "%s: the first frame failed with reason %u", what, f.reason);
   ck_frame_end(&f);
}

/* A source that shows the frames of the main canvas holds one of its buffers,
 * and the canvas draws in a buffer it never drew in whole, which its frames say
 * with all of the output as damage: a few changes later it cycles the ones that
 * are left, and its frames say what changed. Makes those few changes and has s
 * told of all of them, so that the damage of what follows is what the test
 * asks about. */
static void
_dmabuf_warm(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   int i;

   for (i = 0; i < 6; i++) _screen_square_drawn(top, screen, 40 + (i * 100), 700);
   _screen_clear(top, screen);
   _first_frame_drop(ck, s, "warm");
}

/* The frame object of f, which is done, goes: a session has one at a time, and
 * the buffer is kept for another frame. */
static void
_frame_done_drop(Ck_Frame *f)
{
   ext_image_copy_capture_frame_v1_destroy(f->frame);
   f->frame = NULL;
}

/* The frames of two sessions that wait for a change: a change one made the
 * other see (a frame of a source is a change of the canvas for the sources that
 * read it) is delivered to it first, and given back, until neither has
 * anything. Whichever is for shared memory says so. */
static void
_frames_idle(Ck *ck, Ck_Session *a, Ck_Frame *fa, int a_shm, Ck_Session *b, Ck_Frame *fb,
             int b_shm)
{
   int tries;

   for (tries = 0; tries < 10; tries++)
     {
        int i;

        if (a_shm) _shm_frame_begin(ck, a, fa);
        else ck_frame_begin(ck, a, fa, WL_SHM_FORMAT_XRGB8888);
        if (b_shm) _shm_frame_begin(ck, b, fb);
        else ck_frame_begin(ck, b, fb, WL_SHM_FORMAT_XRGB8888);
        for (i = 0; i < 4; i++) tk_sync(ck->tk);
        if ((!fa->ready) && (!fb->ready) && (!fa->failed) && (!fb->failed)) return;
        if (fa->failed || fb->failed)
          tk_fail(ck->tk, "idle pair: a frame failed with reason %u", fa->failed ? fa->reason :
                  fb->reason);
        if (fa->ready) ck_frame_wait(ck, fa);
        if (fb->ready) ck_frame_wait(ck, fb);
        ck_frame_end(fa);
        ck_frame_end(fb);
     }
   tk_fail(ck->tk, "idle pair: the sessions are still told of changes after %d tries", tries);
}

/* The frame of f again on its buffer, which holds what it was given; a client
 * that reuses a buffer tells of what it lacks. The frame of f before is done
 * and gone. */
static void
_frame_again(Ck_Session *s, Ck_Frame *f, const int32_t (*held)[4], int count)
{
   if (f->frame) _frame_done_drop(f);
   f->ready = f->failed = f->damage_count = 0;
   f->dx = f->dy = f->dw = f->dh = 0;
   ck_frame_begin_damaged(s, f, f->buffer, held, count);
}

/* The output shows a gradient in every channel, which the dither of the GL
 * shaders can show on, and the frame of a dmabuf, drawn by the GPU twice, is held
 * to the one of shared memory, drawn once, pixel by pixel. */
static void
_dmabuf_pixels_gradient(Ck *ck, Tk_Toplevel *top, Screen *screen, Ck_Session *sd, Ck_Session *sm)
{
   Ck_Frame fd, fm;
   unsigned int differing, histogram[4] = { 0, 0, 0, 0 };
   int x, y, worst;

   for (y = 0; y < screen->h; y++)
     for (x = 0; x < screen->w; x++)
       screen->pixels[(y * screen->w) + x] = 0xff000000 | (((x * 255) / screen->w) << 16) |
         (((y * 255) / screen->h) << 8) | (((x + y) * 7) & 0xff);
   _screen_repaint(top, screen, 0);
   ck_frame_begin(ck, sd, &fd, WL_SHM_FORMAT_XRGB8888);
   _shm_frame_begin(ck, sm, &fm);
   ck_frame_wait(ck, &fd);
   ck_frame_wait(ck, &fm);
   if ((!fd.ready) || (!fm.ready))
     tk_fail(ck->tk, "dmabuf-gradient: dmabuf frame ready %d (%u), shm frame ready %d (%u)",
             fd.ready, fd.reason, fm.ready, fm.reason);
   worst = _frames_compare(&fd, &fm, &differing);
   for (y = 0; y < fd.h; y++)
     for (x = 0; x < fd.w; x++)
       {
          uint32_t a = ck_pixel(&fd, x, y), b = ck_pixel(&fm, x, y);
          int shift, w = 0;

          for (shift = 0; shift < 24; shift += 8)
            {
               int d = (int)((a >> shift) & 0xff) - (int)((b >> shift) & 0xff);

               if (d < 0) d = -d;
               if (d > w) w = d;
            }
          histogram[(w > 3) ? 3 : w]++;
       }
   printf(PROG ": dmabuf-gradient: against the shared memory frame of a gradient, %u of %d pixels "
          "differ, by at most %d in a channel (by 0: %u, 1: %u, 2: %u, more: %u)\n", differing,
          fd.w * fd.h, worst, histogram[0], histogram[1], histogram[2], histogram[3]);
   if (worst > CK_CHANNEL_SLACK)
     tk_fail(ck->tk, "dmabuf-gradient: the dmabuf frame differs from the shm frame by %d in a "
             "channel", worst);
   ck_frame_end(&fd);
   ck_frame_end(&fm);
}

/* The dmabuf frame of the output holds what the canvas shows, as what the
 * test asks E for says, and what the frame of shared memory of the same
 * output holds, within what the second draw of the GPU changes. */
static void
_dmabuf_pixels(Ck *ck, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session sd, sm;
   Ck_Frame fd, fm;
   unsigned int differing;
   int worst, i, gx, gy;

   _screen_clear(top, screen);
   for (i = 0; i < 3; i++) _screen_square_drawn(top, screen, _squares[i].x, _squares[i].y);
   ck_session_output(ck, &sd, ctx.output, 0);
   ck_session_output(ck, &sm, ctx.output, 0);
   ck_frame_begin(ck, &sd, &fd, WL_SHM_FORMAT_XRGB8888);
   _shm_frame_begin(ck, &sm, &fm);
   ck_frame_wait(ck, &fd);
   ck_frame_wait(ck, &fm);
   if (!fd.ready) tk_fail(ck->tk, "dmabuf-pixels: the frame failed with reason %u", fd.reason);
   if (!fm.ready) tk_fail(ck->tk, "dmabuf-pixels: the shm frame failed with reason %u", fm.reason);
   _model_check(ck, screen, &fd, 0, 0, 3, "dmabuf-pixels");
   /* What the screen says of the same frame, read by E. */
   for (gy = 0; gy < 12; gy++)
     for (gx = 0; gx < 16; gx++)
       {
          int x = (gx * (fd.w - 1)) / 15, y = (gy * (fd.h - 1)) / 11;

          if (!ck_pixel_is(ck, ck_pixel(&fd, x, y), _screen_pixel(x, y)))
            tk_fail(ck->tk, "dmabuf-pixels: the frame has %#x at %d,%d, E reads %#x",
                    ck_pixel(&fd, x, y), x, y, _screen_pixel(x, y));
       }
   worst = _frames_compare(&fd, &fm, &differing);
   printf(PROG ": dmabuf-pixels: against the shared memory frame, %u of %d pixels differ, by at "
          "most %d in a channel\n", differing, fd.w * fd.h, worst);
   if (worst > CK_CHANNEL_SLACK)
     tk_fail(ck->tk, "dmabuf-pixels: the dmabuf frame differs from the shm frame by %d in a "
             "channel", worst);
   ck_frame_end(&fd);
   ck_frame_end(&fm);
   _dmabuf_pixels_gradient(ck, top, screen, &sd, &sm);
   ext_image_copy_capture_session_v1_destroy(sd.session);
   ext_image_copy_capture_session_v1_destroy(sm.session);
}

/* A reused buffer is written where the output changed since the last frame
 * and nowhere else: the rest of it keeps what the client left there. */
static void
_dmabuf_damage(Ck *ck, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session s;
   Ck_Frame f;
   int x, y;

   _screen_clear(top, screen);
   ck_session_output(ck, &s, ctx.output, 0);
   _first_frame_drop(ck, &s, "dmabuf-damage");
   _dmabuf_warm(ck, &s, top, screen);
   ck_frame_begin(ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   _screen_square(top, screen, _squares[0].x, _squares[0].y);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "dmabuf-damage: the first frame failed with reason %u", f.reason);
   _model_check(ck, screen, &f, 0, 0, 1, "dmabuf-damage first");

   ck_dmabuf_fill_rect(ck, &f, 0, 0, f.w, f.h, SENTINEL_DMABUF);
   _frame_again(&s, &f, NULL, 0);
   tk_sync(ck->tk);
   if (f.ready || f.failed)
     tk_fail(ck->tk, "dmabuf-damage: ready %d failed %d with nothing changed", f.ready, f.failed);
   _screen_square(top, screen, _squares[1].x, _squares[1].y);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "dmabuf-damage: the second frame failed with reason %u", f.reason);
   if ((f.damage_count < 1) || (f.dx > _squares[1].x) || (f.dy > _squares[1].y) ||
       ((f.dx + f.dw) < (_squares[1].x + SQUARE_SIZE)) ||
       ((f.dy + f.dh) < (_squares[1].y + SQUARE_SIZE)) || ((f.dw >= f.w) && (f.dh >= f.h)))
     tk_fail(ck->tk, "dmabuf-damage: the damage is %d,%d %dx%d of a %dx%d output, for a square at "
             "%d,%d", f.dx, f.dy, f.dw, f.dh, f.w, f.h, _squares[1].x, _squares[1].y);
   /* The canvas draws in tiles, so a few pixels past the damage can be written, with
    * what the output shows there; the rest is as the client left it. */
   for (y = 0; y < f.h; y++)
     for (x = 0; x < f.w; x++)
       {
          int inside = (x >= f.dx) && (x < f.dx + f.dw) && (y >= f.dy) && (y < f.dy + f.dh);
          int near = (x >= f.dx - DAMAGE_TILE) && (x < f.dx + f.dw + DAMAGE_TILE) &&
            (y >= f.dy - DAMAGE_TILE) && (y < f.dy + f.dh + DAMAGE_TILE);
          uint32_t got = ck_pixel(&f, x, y);
          uint32_t shown = _model_pixel(screen, 2, x, y);

          if (inside ? ck_pixel_is(ck, got, shown) :
              (ck_pixel_is(ck, got, SENTINEL_DMABUF) || (near && ck_pixel_is(ck, got, shown))))
            continue;
          tk_fail(ck->tk, "dmabuf-damage: %#x at %d,%d, %s the damage %d,%d %dx%d, the output "
                  "shows %#x, the client left %#x", got, x, y, inside ? "inside" : "outside",
                  f.dx, f.dy, f.dw, f.dh, shown, SENTINEL_DMABUF);
       }
   ck_frame_end(&f);
   ext_image_copy_capture_session_v1_destroy(s.session);
}

/* Three buffers are cycled over six changes: each frame is right, though the
 * buffer it is drawn in last had the frame three before, and the client says
 * only what that buffer lacks. */
static void
_dmabuf_three_buffers(Ck *ck, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session s;
   Ck_Frame f[3];
   int n;

   _screen_clear(top, screen);
   ck_session_output(ck, &s, ctx.output, 0);
   _first_frame_drop(ck, &s, "dmabuf-three");
   for (n = 0; n < DMABUF_SQUARES; n++)
     {
        Ck_Frame *buf = &f[n % 3];
        char what[32];

        if (n < 3)
          ck_frame_begin(ck, &s, buf, WL_SHM_FORMAT_XRGB8888);
        else
          {
             int32_t held[2][4];
             int i;

             /* It lacks the two changes before this one. */
             for (i = 0; i < 2; i++)
               {
                  const Square *q = &_squares[n - 2 + i];

                  held[i][0] = q->x;
                  held[i][1] = q->y;
                  held[i][2] = SQUARE_SIZE;
                  held[i][3] = SQUARE_SIZE;
                  ck_dmabuf_fill_rect(ck, buf, q->x, q->y, SQUARE_SIZE, SQUARE_SIZE,
                                      SENTINEL_DMABUF);
               }
             _frame_again(&s, buf, held, 2);
          }
        _screen_square(top, screen, _squares[n].x, _squares[n].y);
        ck_frame_wait(ck, buf);
        snprintf(what, sizeof(what), "dmabuf-three %d", n);
        if (!buf->ready) tk_fail(ck->tk, "%s: the frame failed with reason %u", what, buf->reason);
        _model_check(ck, screen, buf, 0, 0, n + 1, what);
        _frame_done_drop(buf);
     }
   for (n = 0; n < 3; n++)
     {
        /* ck_frame_end() with the frame gone: the buffer, and what it is made of. */
        wl_buffer_destroy(f[n].buffer);
        gbm_bo_destroy(f[n].bo);
        free(f[n].pixels);
     }
   ext_image_copy_capture_session_v1_destroy(s.session);
}

/* A session of each kind on the output: every change reaches both, and the
 * two frames hold the same. */
static void
_dmabuf_and_shm(Ck *ck, Tk_Toplevel *top, Screen *screen)
{
   Ck_Session sd, sm;
   int n;

   _screen_clear(top, screen);
   ck_session_output(ck, &sd, ctx.output, 0);
   ck_session_output(ck, &sm, ctx.output, 0);
   _first_frame_drop(ck, &sd, "dmabuf-and-shm");
   ck->dmabuf_frames = 0;
   _first_frame_drop(ck, &sm, "dmabuf-and-shm");
   ck->dmabuf_frames = 1;
   for (n = 0; n < 3; n++)
     {
        Ck_Frame fd, fm;
        unsigned int differing;
        int worst;
        char what[32];

        _frames_idle(ck, &sd, &fd, 0, &sm, &fm, 1);
        _screen_square(top, screen, _squares[n].x, _squares[n].y);
        ck_frame_wait(ck, &fd);
        ck_frame_wait(ck, &fm);
        snprintf(what, sizeof(what), "dmabuf-and-shm %d", n);
        if (!fd.ready)
          tk_fail(ck->tk, "%s: the dmabuf frame failed with reason %u", what, fd.reason);
        if (!fm.ready) tk_fail(ck->tk, "%s: the shm frame failed with reason %u", what, fm.reason);
        _model_check(ck, screen, &fd, 0, 0, n + 1, what);
        ck->dmabuf_frames = 0;
        snprintf(what, sizeof(what), "dmabuf-and-shm %d shm", n);
        _model_check(ck, screen, &fm, 0, 0, n + 1, what);
        ck->dmabuf_frames = 1;
        worst = _frames_compare(&fd, &fm, &differing);
        if (worst > CK_CHANNEL_SLACK)
          tk_fail(ck->tk, "%s: the frames differ by %d in a channel (%u pixels)", what, worst,
                  differing);
        ck_frame_end(&fd);
        ck_frame_end(&fm);
     }
   ext_image_copy_capture_session_v1_destroy(sd.session);
   ext_image_copy_capture_session_v1_destroy(sm.session);
}
#endif

#ifdef CK_WITH_DMABUF
/* The frame of an output of its own: s is a session of the second output, at
 * 200,200 of the canvas, and what is painted at 300,300 of the canvas is at
 * 100,100 of its frames and not of those of the first output. */
static void
_dmabuf_two_outputs(Ck *ck, Tk_Toplevel *top, Screen *screen, Ck_Session *s,
                    struct wl_output *first_output)
{
   Ck_Session first;
   Ck_Frame f, g;

   _screen_clear(top, screen);
   ck_session_output(ck, &first, first_output, 0);
   _first_frame_drop(ck, &first, "dmabuf-two-outputs");
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "dmabuf-two-outputs: a frame failed with reason %u", f.reason);
   ck_frame_end(&f);

   _frames_idle(ck, s, &f, 0, &first, &g, 0);
   _screen_square(top, screen, _squares[0].x, _squares[0].y);
   ck_frame_wait(ck, &f);
   ck_frame_wait(ck, &g);
   if (!f.ready) tk_fail(ck->tk, "dmabuf-two-outputs: the second output failed with reason %u",
                         f.reason);
   if (!g.ready) tk_fail(ck->tk, "dmabuf-two-outputs: the first output failed with reason %u",
                         g.reason);
   if ((f.w != 400) || (f.h != 300))
     tk_fail(ck->tk, "dmabuf-two-outputs: the second output is %dx%d", f.w, f.h);
   _model_check(ck, screen, &f, 200, 200, 1, "dmabuf-two-outputs second");
   _model_check(ck, screen, &g, 0, 0, 1, "dmabuf-two-outputs first");
   if ((f.dx > 100) || (f.dy > 100) || ((f.dx + f.dw) < (100 + SQUARE_SIZE)) ||
       ((f.dy + f.dh) < (100 + SQUARE_SIZE)))
     tk_fail(ck->tk, "dmabuf-two-outputs: the damage of the second output is %d,%d %dx%d, for a "
             "square at 100,100 of it", f.dx, f.dy, f.dw, f.dh);
   ck_frame_end(&f);
   ck_frame_end(&g);
   ext_image_copy_capture_session_v1_destroy(first.session);
}
#endif

#ifdef CK_WITH_DMABUF
#define MANY_ZONES 5
#define MANY_ZONE_W 150
#define MANY_ZONE_H 150
#define MANY_FLUSH 4

/* Commits a square at sx,sy and waits for E to have drawn it, as
 * _screen_square_drawn() does, but fails when E does not rather than waiting
 * for ever: E that cannot render has the frame callback undone. */
static void
_screen_square_deadline(Tk_Toplevel *top, Screen *screen, int sx, int sy, const char *what)
{
   struct wl_surface *surface = tk_toplevel_surface(top);
   double end = tk_now() + tk_wait_seconds();
   int done = 0;

   _screen_square(top, screen, sx, sy);
   wl_callback_add_listener(wl_surface_frame(surface), &_frame_listener, &done);
   wl_surface_commit(surface);
   while (!done)
     {
        tk_sync(ctx.tk);
        if (tk_now() > end) tk_fail(ctx.tk, "%s: E drew nothing in %d seconds", what,
                                    tk_wait_seconds());
     }
}

/* How many buffers of the canvas of E are held by the listeners of E. */
static unsigned int
_held_get(void)
{
   ctx.answered = 0;
   wl_test_get_held_frames(ctx.tester);
   tk_sync(ctx.tk);
   if (!ctx.answered) tk_fail(ctx.tk, "no answer to get_held_frames");
   return ctx.held;
}

/* Changes the screen at an offset of the zone of output i, which is inside it
 * alone and inside the first output, and has the frame of the session of i. */
static void
_many_change(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen, int i, int offset)
{
   Ck_Frame f;
   unsigned int held;
   int zx = 20 + ((i - 1) * 180), x = zx + 10 + offset, y = 450;

   _screen_square_deadline(top, screen, x, y, "many outputs");
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready)
     tk_fail(ck->tk, "many outputs: the frame of output %d failed with %u", i, f.reason);
   if (!ck_pixel_is(ck, ck_pixel(&f, x - zx + 16, 50 + 16), GREEN))
     tk_fail(ck->tk, "many outputs: output %d has %#x in the square", i,
             ck_pixel(&f, x - zx + 16, 50 + 16));
   ck_frame_end(&f);
   /* Whatever the outputs show, the one newest buffer is all that is held. */
   held = _held_get();
   if (held > 1)
     tk_fail(ck->tk, "many outputs: %u buffers of the canvas are held after a change of output %d",
             held, i);
}

/* Many outputs are captured at once, and a change is made in one of them at a
 * time: each session gets its frame, and E keeps drawing. A source that kept
 * the buffer of the last frame told of in its zone would keep one buffer per
 * output that stays idle, and with a few outputs the canvas, which has four,
 * could not draw any more. The zones stay: it is the
 * last case. */
static void
_dmabuf_many_outputs(Tk_Toplevel *top, Screen *screen)
{
   struct wl_registry *registry;
   Outputs outputs = { { 0 }, 0 };
   Ck_Session s[MANY_ZONES + 1];
   Ck_Frame f;
   Ck ck;
   Tk *tk = tk_connect(PROG);
   int i, j, round;

   ck_init(&ck, tk);
   _screen_clear(top, screen);
   for (i = 0; i < MANY_ZONES; i++)
     wl_test_zone_add(ctx.tester, 20 + (i * 180), 400, MANY_ZONE_W, MANY_ZONE_H);
   tk_sync(ctx.tk);
   registry = wl_display_get_registry(tk_display(tk));
   wl_registry_add_listener(registry, &_registry_listener, &outputs);
   tk_sync(tk);
   if (outputs.count != (MANY_ZONES + 1))
     tk_fail(tk, "many outputs: %d outputs, wanted %d", outputs.count, MANY_ZONES + 1);
   for (i = 0; i <= MANY_ZONES; i++)
     {
        ck_session_output(&ck, &s[i], wl_registry_bind(registry, outputs.names[i],
                                                       &wl_output_interface, 4), 0);
        ck_frame_begin(&ck, &s[i], &f, WL_SHM_FORMAT_XRGB8888);
        ck_frame_wait(&ck, &f);
        if (!f.ready) tk_fail(tk, "many outputs: the first frame of output %d failed with %u", i,
                              f.reason);
        ck_frame_end(&f);
     }

   for (round = 0; round < 2; round++)
     for (i = 1; i < MANY_ZONES; i++)
       {
          _many_change(&ck, &s[i], top, screen, i, round * 40);
          for (j = 0; j < MANY_FLUSH; j++)
            _many_change(&ck, &s[MANY_ZONES], top, screen, MANY_ZONES, (j % 3) * 40);
       }
   /* Each output, idle for a while, tells of a change once more. */
   for (i = 1; i <= MANY_ZONES; i++) _many_change(&ck, &s[i], top, screen, i, 80);
   for (i = 0; i <= MANY_ZONES; i++) ext_image_copy_capture_session_v1_destroy(s[i].session);
   tk_disconnect(tk);
}
#endif

/* A second output, made with a zone, is captured; when it goes, the session
 * is stopped, and a frame asked of it then fails with that reason. */
static void
_removed(Tk_Toplevel *top, Screen *screen)
{
   struct wl_registry *registry;
   struct wl_output *second;
   Outputs outputs = { { 0 }, 0 };
   Ck_Session s;
   Ck_Frame f;
   Ck ck;
   Tk *tk = tk_connect(PROG);
   int i;

   ck_init(&ck, tk);
   wl_test_zone_add(ctx.tester, 200, 200, 400, 300);
   tk_sync(ctx.tk);
   registry = wl_display_get_registry(tk_display(tk));
   wl_registry_add_listener(registry, &_registry_listener, &outputs);
   tk_sync(tk);
   if (outputs.count != 2) tk_fail(tk, "removed: %d outputs, wanted 2", outputs.count);
   second = wl_registry_bind(registry, outputs.names[1], &wl_output_interface, 4);

   ck_session_output(&ck, &s, second, 0);
   _screen_repaint(top, screen, 1);
   if ((s.w != 400) || (s.h != 300))
     tk_fail(tk, "removed: the second output is %dx%d, wanted 400x300", s.w, s.h);
   if (s.stopped) tk_fail(tk, "removed: stopped before the output went");
   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(&ck, &f);
   if (!f.ready) tk_fail(tk, "removed: the first frame failed with reason %u", f.reason);
   /* The zone is at 200,200 of the canvas, and the halves of the screen
    * meet at the middle of the canvas: 312 pixels into the zone */
   for (i = 0; i < 2; i++)
     {
        int x = i ? 350 : 50;
        uint32_t want = _screen_pixel(200 + x, 250);

        if (!ck_pixel_is(&ck, ck_pixel(&f, x, 50), want))
          tk_fail(tk, "removed: the second output has %#x at %d,50, the canvas %#x at %d,250",
                  ck_pixel(&f, x, 50), x, want, 200 + x);
        if (want != (i ? RIGHT : LEFT))
          tk_fail(tk, "removed: the canvas has %#x at %d,250, wanted %#x", want, 200 + x,
                  i ? RIGHT : LEFT);
     }
   ck_frame_end(&f);
#ifdef CK_WITH_DMABUF
   if (ck.dmabuf_frames)
     _dmabuf_two_outputs(&ck, top, screen, &s,
                         wl_registry_bind(registry, outputs.names[0], &wl_output_interface, 4));
#endif
   _idle_frame(&ck, &s, &f, NULL, 0);
   wl_test_output_remove(ctx.tester, 1);
   tk_sync(ctx.tk);
   ck_session_wait(&ck, &s, 2);
   if (!s.stopped) tk_fail(tk, "removed: the session was not stopped by the output going");
   ck_frame_wait(&ck, &f);
   if ((!f.failed) || (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED))
     tk_fail(tk, "removed: the frame that waited: ready %d failed %d reason %u", f.ready,
             f.failed, f.reason);
   ck_frame_end(&f);

   ck_frame_begin(&ck, &s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(&ck, &f);
   if ((!f.failed) || (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_STOPPED))
     tk_fail(tk, "removed: a frame of a stopped session: ready %d failed %d reason %u",
             f.ready, f.failed, f.reason);
   ck_frame_end(&f);

   ck_session_output(&ck, &s, second, 0);
   if ((!s.stopped) || s.done)
     tk_fail(tk, "removed: a session of an output that is gone: stopped %d, done %d",
             s.stopped, s.done);
   tk_disconnect(tk);
}

#ifdef CK_WITH_DMABUF
#define FRAMES_ARE_DMABUF(ck) ((ck)->dmabuf_frames)
#else
#define FRAMES_ARE_DMABUF(ck) 0
#endif

/* The pixels E shows of the screen at a grid of the output, as the frame
 * says of them: all of them as the screen was, which is E's own idea of the
 * output, read with get_pixel. */
static void
_screen_grid_check(Ck *ck, const Ck_Frame *f, const char *what)
{
   int gx, gy;

   for (gy = 0; gy < 12; gy++)
     for (gx = 0; gx < 16; gx++)
       {
          int x = (gx * (f->w - 1)) / 15, y = (gy * (f->h - 1)) / 11;

          if (!ck_pixel_is(ck, ck_pixel(f, x, y), _screen_pixel(x, y)))
            tk_fail(ck->tk, "%s: the frame has %#x at %d,%d, E reads %#x", what,
                    ck_pixel(f, x, y), x, y, _screen_pixel(x, y));
       }
}

/* Reads the grid of the screen until it does not change from one read to the
 * next: after the output was resized E draws the canvas more than once before
 * it shows what it will, and reading the screen is one of the draws. */
static void
_screen_settle(Ck *ck)
{
   uint32_t last[16 * 12], now[16 * 12];
   int gx, gy, tries;

   memset(last, 0, sizeof(last));
   for (tries = 0; tries < 20; tries++)
     {
        for (gy = 0; gy < 12; gy++)
          for (gx = 0; gx < 16; gx++)
            now[(gy * 16) + gx] = _screen_pixel((gx * (ctx.mode_w - 64 - 1)) / 15,
                                                (gy * (ctx.mode_h - 48 - 1)) / 11);
        if (!memcmp(last, now, sizeof(last))) return;
        memcpy(last, now, sizeof(last));
        tk_sync(ck->tk);
     }
   tk_fail(ck->tk, "resize: the screen is still changing after %d reads", tries);
}

/* A pending frame fails when the output changes size, and the session then
 * works at the new size. */
static void
_resize(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   Ck_Frame f;
   int done = s->done, w = ctx.mode_w - 64, h = ctx.mode_h - 48, x, y;

   _screen_repaint(top, screen, 0);
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "resize: the frame before: failed with reason %u", f.reason);
   ck_frame_end(&f);

   _idle_frame(ck, s, &f, NULL, 0);

   ctx.answered = 0;
   wl_test_virtual_output_set(ctx.tester, OUTPUT_ID, w, h, 1);
   tk_sync(ck->tk);
   if ((!ctx.answered) || (!ctx.virtual_output_ok))
     tk_fail(ck->tk, "resize: E would not resize the output to %dx%d", w, h);

   ck_frame_wait(ck, &f);
   printf(PROG ": resize: the pending frame: ready %d failed %d reason %u\n", f.ready, f.failed,
          f.reason);
   if (f.ready)
     {
        /* The GL canvas can draw the new size before E tells the source of it,
         * and a frame of the old size drawn before the resize is then a frame
         * the buffer fits: it holds what the screen showed. */
        if ((!getenv("E_TEST_ENGINE")) || FRAMES_ARE_DMABUF(ck))
          tk_fail(ck->tk, "resize: the pending frame was ready");
        if ((f.w != ctx.mode_w) || (f.h != ctx.mode_h))
          tk_fail(ck->tk, "resize: the pending frame that was ready is %dx%d, not %dx%d", f.w,
                  f.h, ctx.mode_w, ctx.mode_h);
        for (y = 0; y < f.h; y++)
          for (x = 0; x < f.w; x++)
            if (!ck_pixel_is(ck, ck_pixel(&f, x, y), (x < screen->w / 2) ? LEFT : RIGHT))
              tk_fail(ck->tk, "resize: the pending frame has %#x at %d,%d", ck_pixel(&f, x, y),
                      x, y);
     }
   else if ((!f.failed) ||
            (f.reason != EXT_IMAGE_COPY_CAPTURE_FRAME_V1_FAILURE_REASON_BUFFER_CONSTRAINTS))
     tk_fail(ck->tk, "resize: the pending frame: ready %d failed %d reason %u", f.ready,
             f.failed, f.reason);
   ck_frame_end(&f);
   ck_session_wait(ck, s, done + 1);
   if ((s->w != w) || (s->h != h))
     tk_fail(ck->tk, "resize: the session is %dx%d, wanted %dx%d", s->w, s->h, w, h);

   _screen_settle(ck);
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "resize: a frame of the new size failed: %u", f.reason);
   if ((f.w != w) || (f.h != h))
     tk_fail(ck->tk, "resize: the frame is %dx%d, wanted %dx%d", f.w, f.h, w, h);
   _screen_grid_check(ck, &f, "resize");
   ck_frame_end(&f);
}

/* Not a test, and not run by meson: E_TEST_CAPTURE_ONLY=bench has the output
 * captured BENCH_FRAMES times while a client changes a square of it before
 * each, and tells how long a frame took from its request to its being
 * ready, and how many frames E drew for each. A frame gets a buffer of its
 * own, allocated within the time measured, unless E_TEST_CAPTURE_BENCH_REUSE=1:
 * then one buffer serves every frame, as a capturer that keeps its buffers
 * does, and the client tells no damage of it. With E_TEST_CAPTURE_DMABUF=1
 * (a build with dmabuf) the buffers are dmabufs, which are not read back: the
 * time is that of E's. */
static void
_bench(Ck *ck, Ck_Session *s, Tk_Toplevel *top, Screen *screen)
{
   const int reuse = (getenv("E_TEST_CAPTURE_BENCH_REUSE") != NULL);
   double total = 0.0, start;
   unsigned int before;
   Ck_Frame f;
   int i;

   _screen_repaint(top, screen, 0);
   ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
   ck_frame_wait_done(ck, &f);
   if (!f.ready) tk_fail(ck->tk, "bench: the first frame failed with reason %u", f.reason);
   if (!reuse) ck_frame_end(&f);
   before = _frames_count(0);
   start = tk_now();
   for (i = 0; i < BENCH_FRAMES; i++)
     {
        double asked;

        _screen_square_drawn(top, screen, (i * 37) % (screen->w - (2 * SQUARE_SIZE)), CHURN_Y);
        asked = tk_now();
        if (reuse)
          {
             ext_image_copy_capture_frame_v1_destroy(f.frame);
             f.ready = f.failed = f.damage_count = 0;
             ck_frame_begin_damaged(s, &f, f.buffer, NULL, 0);
          }
        else
          ck_frame_begin(ck, s, &f, WL_SHM_FORMAT_XRGB8888);
        ck_frame_wait_done(ck, &f);
        if (!f.ready) tk_fail(ck->tk, "bench: frame %d failed with reason %u", i, f.reason);
        total += tk_now() - asked;
        if (!reuse) ck_frame_end(&f);
     }
   printf(PROG ": bench %dx%d: %.3f ms from request to ready, %.3f ms per loop, "
          "%.2f frames drawn per frame captured\n", s->w, s->h, (total * 1000.0) / BENCH_FRAMES,
          ((tk_now() - start) * 1000.0) / BENCH_FRAMES,
          (double)(_frames_count(0) - before) / BENCH_FRAMES);
}

int
main(void)
{
   Ck ck;
   Ck_Session s;
   Ck_Frame f;
   Screen screen;
   Tk_Toplevel *top;
   Tk *tk;
   /* The case that resizes the output runs on its own: where the output is a
    * window of another compositor, it cannot be resized. */
   const char *only = getenv("E_TEST_CAPTURE_ONLY");
   int resize_only = only && !strcmp(only, "resize");

   _hidden_and_shown();

   tk = tk_connect(PROG);
   ck_init(&ck, tk);
   _ctx_init(tk);
   top = tk_toplevel_new(tk, APP_ID, "capture output", 200, 100);
   _screen_paint(&ck, &screen, top);
   ck_session_output(&ck, &s, ctx.output, 0);

   if (only && !strcmp(only, "bench"))
     {
        _bench(&ck, &s, top, &screen);
        tk_disconnect(tk);
        return 0;
     }
   if (resize_only)
     {
        _resize(&ck, &s, top, &screen);
#ifdef CK_WITH_DMABUF
        ck_dmabuf_fini();
#endif
        printf(PROG ": ok\n");
        tk_disconnect(tk);
        return 0;
     }
#ifdef CK_WITH_DMABUF
   /* Frames the GPU draws into dmabufs of the capturer's: the cases that are
    * about shared memory (what is left of a buffer the client damaged, its
    * stride, its pool) are those of the run without. */
   if (ck.dmabuf_frames)
     {
        _constraints(&ck, &s);
        _first(&ck, &s, top, &screen, &f);
        _dmabuf_warm(&ck, &s, top, &screen);
        _idle_and_change(&ck, &s, top, &screen);
        _dmabuf_pixels(&ck, top, &screen);
        _dmabuf_damage(&ck, top, &screen);
        _dmabuf_three_buffers(&ck, top, &screen);
        _dmabuf_and_shm(&ck, top, &screen);
        _dmabuf_warm(&ck, &s, top, &screen);
        _two_sessions(&ck, &s, top, &screen);
        _lost_change(&ck, top, &screen);
        _changed_unasked(&ck, &s, top, &screen);
        _churn(&ck, &s, top, &screen);
        _removed(top, &screen);
        _dmabuf_many_outputs(top, &screen);
        ck_dmabuf_fini();
        printf(PROG ": ok\n");
        tk_disconnect(tk);
        return 0;
     }
#endif
   _constraints(&ck, &s);
   _first(&ck, &s, top, &screen, &f);
   _idle_and_change(&ck, &s, top, &screen);
   _partial(&ck, &s, top, &screen);
   _damage_many(&ck, &s, top, &screen);
   _two_sessions(&ck, &s, top, &screen);
   _lost_change(&ck, top, &screen);
   _changed_unasked(&ck, &s, top, &screen);
   _churn(&ck, &s, top, &screen);
   _damage_clip();
   _stride_padded();
   _errors();
   _constraints_fail();
   _truncated_capture();
   _abandon();
   _removed(top, &screen);
   _truncated_window();

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
