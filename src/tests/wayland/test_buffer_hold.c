/* Does E hand back a wl_shm buffer when it is done with it, and not before?
 *
 * E draws an shm buffer from the client's memory, so a buffer on screen
 * must not be released: the client would draw into it. Its replacement
 * releases it, once. A client may also destroy a buffer it has not got
 * back; E must then still let go of its memory once another replaces it,
 * which shows as the pools E has mapped. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "e_wl_testkit.h"

#define PROG "test-buffer-hold"
#define APP_ID "e.test.buffer_hold"
#define POOL "e-test-buffer-hold"
#define W 200
#define H 150
#define ROUNDS 20

typedef struct
{
   struct wl_buffer *buffer;
   int released;
} Buffer;

static void
_release(void *data, struct wl_buffer *buffer __attribute__((unused)))
{
   Buffer *b = data;

   b->released++;
}

static const struct wl_buffer_listener _buffer_listener = { _release };

static void
_buffer_new(Tk *tk, Buffer *b)
{
   struct wl_shm *shm = tk_bind(tk, &wl_shm_interface, 1);
   struct wl_shm_pool *pool;
   int fd;

   fd = memfd_create(POOL, MFD_CLOEXEC);
   if (fd < 0) tk_fail(tk, "memfd_create: %m");
   if (ftruncate(fd, W * H * 4) < 0) tk_fail(tk, "ftruncate: %m");
   pool = wl_shm_create_pool(shm, fd, W * H * 4);
   b->buffer = wl_shm_pool_create_buffer(pool, 0, W, H, W * 4,
                                         WL_SHM_FORMAT_XRGB8888);
   b->released = 0;
   wl_buffer_add_listener(b->buffer, &_buffer_listener, b);
   wl_shm_pool_destroy(pool);
   wl_shm_destroy(shm);
   close(fd);
}

/* Commit b, or nothing for NULL, and give E time to draw it. */
static void
_show(Tk *tk, struct wl_surface *surface, Buffer *b)
{
   wl_surface_attach(surface, b ? b->buffer : NULL, 0, 0);
   wl_surface_damage(surface, 0, 0, W, H);
   wl_surface_commit(surface);
   tk_sync(tk);
   tk_settle(tk);
}

static void
_released_expect(Tk *tk, const Buffer *b, int want, const char *what)
{
   struct timespec step = { 0, 50000000 };
   int i;

   for (i = 0; (i < TK_WAIT_SECONDS * 20) && (b->released < want); i++)
     {
        nanosleep(&step, NULL);
        tk_sync(tk);
     }
   if (b->released != want)
     tk_fail(tk, "%s: released %d times, wanted %d", what, b->released, want);
}

/* How many of this test's pools E has mapped. */
static int
_pools_mapped(Tk *tk)
{
   char path[64], line[512];
   const char *pid = getenv("E_TEST_PID");
   FILE *f;
   int n = 0;

   if (!pid) tk_fail(tk, "no E_TEST_PID");
   snprintf(path, sizeof(path), "/proc/%s/maps", pid);
   f = fopen(path, "r");
   if (!f) tk_fail(tk, "cannot open %s: %m", path);
   while (fgets(line, sizeof(line), f))
     if (strstr(line, POOL)) n++;
   fclose(f);
   return n;
}

int
main(void)
{
   struct wl_subcompositor *subcompositor;
   struct wl_subsurface *subsurface;
   struct wl_surface *surface;
   struct timespec step = { 0, 50000000 };
   Buffer a, b, c, d, x;
   Tk_Toplevel *top;
   Tk *tk;
   int i, mapped;

   tk = tk_connect(PROG);
   subcompositor = tk_bind(tk, &wl_subcompositor_interface, 1);
   top = tk_toplevel_new(tk, APP_ID, "buffer hold", W, H);
   surface = tk_surface_new(tk);
   subsurface = wl_subcompositor_get_subsurface(subcompositor, surface,
                                                tk_toplevel_surface(top));
   wl_subsurface_set_desync(subsurface);
   wl_surface_commit(tk_toplevel_surface(top));

   _buffer_new(tk, &a);
   _buffer_new(tk, &b);
   _buffer_new(tk, &c);
   _show(tk, surface, &a);
   _released_expect(tk, &a, 0, "the first buffer, on screen");
   _show(tk, surface, &b);
   _released_expect(tk, &a, 1, "the first buffer, replaced");
   _released_expect(tk, &b, 0, "the second buffer, on screen");
   _show(tk, surface, &c);
   _released_expect(tk, &b, 1, "the second buffer, replaced");
   _released_expect(tk, &c, 0, "the third buffer, on screen");
   _released_expect(tk, &a, 1, "the first buffer, two replacements later");

   /* A null attach in between must not make E forget the buffer. */
   _show(tk, surface, NULL);
   _buffer_new(tk, &d);
   _show(tk, surface, &d);
   _released_expect(tk, &c, 1, "the buffer before a null attach, replaced");
   _released_expect(tk, &d, 0, "the buffer after a null attach, on screen");

   for (i = 0; i < ROUNDS; i++)
     {
        _buffer_new(tk, &x);
        _show(tk, surface, &x);
        wl_buffer_destroy(x.buffer);
        tk_sync(tk);
     }
   /* a to d still exist, and the last destroyed one may be on screen. The
    * others go once the render that might be reading them is over. */
   for (i = 0; i < TK_WAIT_SECONDS * 20; i++)
     {
        mapped = _pools_mapped(tk);
        if (mapped <= 5) break;
        nanosleep(&step, NULL);
        tk_sync(tk);
     }
   if (mapped > 5)
     tk_fail(tk, "%d pools mapped after destroying %d buffers on screen",
             mapped, ROUNDS);

   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
