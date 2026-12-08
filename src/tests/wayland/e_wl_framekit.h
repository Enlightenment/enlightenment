/* What the tests of a session with a frame listener share: a window the
 * client paints in one colour, and a listener that reads that colour back
 * through the frames E renders. A wait is a round trip through the
 * compositor's main loop, repeated until the state wanted is reached, and
 * fails after TK_WAIT_SECONDS. Needs _GNU_SOURCE for memfd_create. */
#ifndef E_WL_FRAMEKIT_H
#define E_WL_FRAMEKIT_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>

#include "e_wl_testkit.h"

#define FK_WL_TEST_VERSION 24

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   struct wl_shm *shm;
   int answered;
   unsigned int count;
   unsigned int argb;
   int pixels_w, pixels_h;
   /* The last answer to get_screensaver, -1 if none. */
   int saver;
   /* The last answer to get_kept. */
   unsigned int kept_state, kept_argb;
} Fk;

/* A buffer the client repaints in place and commits again. */
typedef struct
{
   struct wl_buffer *buffer;
   uint32_t *pixels;
   int w, h;
} Fk_Buffer;

static void
_fk_frames(void *data, struct wl_test *t __attribute__((unused)),
           uint32_t id __attribute__((unused)),
           uint32_t zone __attribute__((unused)), uint32_t count,
           int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
           int32_t w __attribute__((unused)), int32_t h __attribute__((unused)),
           uint32_t pixels_ok __attribute__((unused)), int32_t pixels_w,
           int32_t pixels_h, int32_t pixels_stride __attribute__((unused)),
           uint32_t argb)
{
   Fk *fk = data;

   fk->count = count;
   fk->argb = argb;
   fk->pixels_w = pixels_w;
   fk->pixels_h = pixels_h;
   fk->answered = 1;
}

static void
_fk_screensaver(void *data, struct wl_test *t __attribute__((unused)),
                uint32_t on)
{
   Fk *fk = data;

   fk->saver = !!on;
}

static void
_fk_kept(void *data, struct wl_test *t __attribute__((unused)),
         uint32_t id __attribute__((unused)), uint32_t state, uint32_t argb)
{
   Fk *fk = data;

   fk->kept_state = state;
   fk->kept_argb = argb;
   fk->answered = 1;
}

static const struct wl_test_listener _fk_listener =
{
   .frames = _fk_frames,
   .screensaver = _fk_screensaver,
   .kept = _fk_kept
};

static void
fk_init(Fk *fk, Tk *tk)
{
   memset(fk, 0, sizeof(*fk));
   fk->tk = tk;
   fk->tester = tk_bind(tk, &wl_test_interface, FK_WL_TEST_VERSION);
   if (!fk->tester) tk_fail(tk, "no wl_test version %d", FK_WL_TEST_VERSION);
   wl_test_add_listener(fk->tester, &_fk_listener, fk);
   fk->shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!fk->shm) tk_fail(tk, "no wl_shm");
}

/* A listener reading the pixel x,y of the screen. */
static void
fk_listen(Fk *fk, unsigned int id, int x, int y)
{
   wl_test_frame_listen(fk->tester, id, 0, x, y);
   tk_sync(fk->tk);
}

/* What the listener saw so far: the frame count and the pixel it reads. */
static void
fk_frames_get(Fk *fk, unsigned int id)
{
   fk->answered = 0;
   wl_test_get_frames(fk->tester, id, 0);
   tk_sync(fk->tk);
   if (!fk->answered) tk_fail(fk->tk, "no answer to get_frames(%u)", id);
}

/* The frame the listener kept after frame_keep, and its pixel x,y now. */
static void
fk_kept_get(Fk *fk, unsigned int id, int x, int y)
{
   fk->answered = 0;
   wl_test_get_kept(fk->tester, id, x, y);
   tk_sync(fk->tk);
   if (!fk->answered) tk_fail(fk->tk, "no answer to get_kept(%u)", id);
}

/* Until the listener has read this pixel through a frame. */
static void
fk_argb_wait(Fk *fk, unsigned int id, unsigned int want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   for (;;)
     {
        fk_frames_get(fk, id);
        if (fk->argb == want) return;
        if (tk_now() > end)
          tk_fail(fk->tk, "%s: listener %u read %#x, wanted %#x after %u "
                  "frames", what, id, fk->argb, want, fk->count);
     }
}

static void
fk_buffer_new(Fk *fk, Fk_Buffer *buf, int w, int h, uint32_t format)
{
   struct wl_shm_pool *pool;
   int fd, size = w * h * 4;

   fd = memfd_create("framekit", MFD_CLOEXEC);
   if ((fd < 0) || (ftruncate(fd, size) < 0))
     tk_fail(fk->tk, "cannot make a %dx%d buffer", w, h);
   buf->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (buf->pixels == MAP_FAILED) tk_fail(fk->tk, "cannot map a buffer");
   pool = wl_shm_create_pool(fk->shm, fd, size);
   buf->buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4, format);
   wl_shm_pool_destroy(pool);
   close(fd);
   buf->w = w;
   buf->h = h;
}

/* Fill the buffer with one colour and commit it, all of it damaged. */
static void
fk_paint(struct wl_surface *surface, Fk_Buffer *buf, unsigned int argb)
{
   int i;

   for (i = 0; i < buf->w * buf->h; i++) buf->pixels[i] = argb;
   wl_surface_attach(surface, buf->buffer, 0, 0);
   wl_surface_damage(surface, 0, 0, buf->w, buf->h);
   wl_surface_commit(surface);
}

/* Wait a moment for an answer there is no event to wait on. */
static void
fk_pause(int msec)
{
   struct timespec step = { 0, msec * 1000000L };

   nanosleep(&step, NULL);
}

/* A colour that is a new one each time, opaque. */
static unsigned int
fk_colour_next(unsigned int *seed)
{
   *seed += 1;
   return 0xff000000 | ((*seed * 0x0b1d27) & 0xffffff) | 0x101010;
}

#endif
