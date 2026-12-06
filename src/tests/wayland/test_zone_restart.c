/* E started after a restart covers its screens until it has set them up,
 * and then shows them. A screen added after that, as a monitor plugged in
 * later, is shown at once: a window on it can be seen. Run by E_TEST_RESTART,
 * which starts E as after a restart. */
#define _GNU_SOURCE 1
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/mman.h>
#include "e_wl_testkit.h"

#define PROG "test-zone-restart"
#define COLOR 0xff20c060

#define ZONE_X 100
#define ZONE_Y 100
#define ZONE_W 300
#define ZONE_H 200

#define WIN_X 200
#define WIN_Y 150
#define WIN_W 100
#define WIN_H 100

static Tk *tk;
static unsigned int pixel;
static int answered;

static void
_pixel(void *data __attribute__((unused)),
       struct wl_test *t __attribute__((unused)),
       int32_t x __attribute__((unused)), int32_t y __attribute__((unused)),
       uint32_t argb)
{
   pixel = argb;
   answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .pixel = _pixel
};

static unsigned int
_pixel_get(struct wl_test *tester, int x, int y)
{
   answered = 0;
   wl_test_get_pixel(tester, x, y);
   tk_sync(tk);
   if (!answered) tk_fail(tk, "no answer to get_pixel(%d, %d)", x, y);
   return pixel;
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

int
main(void)
{
   Tk_Toplevel *top;
   struct wl_test *tester;
   struct wl_shm *shm;
   struct wl_surface *surface;
   double end;
   int x, y;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 9);
   if (!tester) tk_fail(tk, "no wl_test version 9");
   wl_test_add_listener(tester, &_tester_listener, NULL);
   shm = tk_bind(tk, &wl_shm_interface, 1);
   if (!shm) tk_fail(tk, "no wl_shm");

   wl_test_zone_add(tester, ZONE_X, ZONE_Y, ZONE_W, ZONE_H);
   tk_settle(tk);

   top = tk_toplevel_new(tk, "e.test.zone_restart", "zone restart", WIN_W,
                         WIN_H);
   surface = tk_toplevel_surface(top);
   wl_test_move_surface(tester, surface, WIN_X, WIN_Y);
   tk_settle(tk);
   _paint(shm, surface, COLOR);
   tk_settle(tk);
   tk_surface_geometry(tk, surface, &x, &y, NULL, NULL);
   if ((x < ZONE_X) || (y < ZONE_Y) || (x + WIN_W > ZONE_X + ZONE_W) ||
       (y + WIN_H > ZONE_Y + ZONE_H))
     tk_fail(tk, "the window is at %d,%d, not in the zone added at %d,%d %dx%d",
             x, y, ZONE_X, ZONE_Y, ZONE_W, ZONE_H);

   end = tk_now() + tk_wait_seconds();
   while (_pixel_get(tester, x + WIN_W / 2, y + WIN_H / 2) != COLOR)
     if (tk_now() > end)
       tk_fail(tk, "the window on the zone added after a restart reads %#x, "
               "wanted %#x", pixel, COLOR);

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
