/* E tells its frame listeners about each frame it renders on X11 too: for
 * the zone a window is in, with damage relative to that zone and covering
 * the window. It has no pixels to give them: e_comp_canvas_frame_pixels_get()
 * fails on every engine but the headless one. The frame_test module, loaded
 * in E, publishes what its listener saw as a property of a window of its
 * own; see its source for the layout. */
#include "x11_testkit.h"

#define W 300
#define H 200
#define ZONES_MAX 4
#define ITEMS (5 + (4 * ZONES_MAX))
#define WAIT_SECONDS 10.0

typedef struct
{
   unsigned int frames, pixels_ok, bad_damage, zones, resets;
   int x[ZONES_MAX], y[ZONES_MAX], w[ZONES_MAX], h[ZONES_MAX];
} Stats;

static Ecore_X_Window probe = 0;

static Stats
_stats_get(void)
{
   unsigned int v[ITEMS];
   Stats s = { 0 };
   int i;

   if (ecore_x_window_prop_card32_get(probe, ecore_x_atom_get("_E_TEST_FRAMES"),
                                      v, ITEMS) != ITEMS)
     return s;
   s.frames = v[0];
   s.pixels_ok = v[1];
   s.bad_damage = v[2];
   s.zones = v[3];
   s.resets = v[4];
   for (i = 0; i < ZONES_MAX; i++)
     {
        s.x[i] = v[5 + (4 * i)];
        s.y[i] = v[6 + (4 * i)];
        s.w[i] = v[7 + (4 * i)];
        s.h[i] = v[8 + (4 * i)];
     }
   return s;
}

static void
_probe_find(void)
{
   unsigned int window = 0;
   double end = ecore_time_get() + WAIT_SECONDS;

   while (ecore_time_get() < end)
     {
        if ((ecore_x_window_prop_card32_get(ecore_x_window_root_first_get(),
                                            ecore_x_atom_get("_E_TEST_FRAMES_WINDOW"),
                                            &window, 1) == 1) && window)
          {
             probe = window;
             return;
          }
        xtk_settle(0.05);
     }
   xtk_fail("E has no frame_test window: is the module loaded?");
}

/* Until E has rendered nothing for a while: what was drawn while it started
 * and while the test connected is not what this test is about. */
static void
_quiet_wait(void)
{
   double end = ecore_time_get() + WAIT_SECONDS;
   unsigned int frames = _stats_get().frames;
   int quiet = 0;

   while (quiet < 10)
     {
        xtk_settle(0.05);
        if (_stats_get().frames == frames) quiet++;
        else quiet = 0;
        frames = _stats_get().frames;
        if (ecore_time_get() > end)
          xtk_fail("E keeps rendering: %u frames and counting", frames);
     }
}

static void
_reset(void)
{
   unsigned int resets = _stats_get().resets, one = 1;
   double end = ecore_time_get() + WAIT_SECONDS;

   ecore_x_window_prop_card32_set(probe, ecore_x_atom_get("_E_TEST_FRAMES_RESET"),
                                  &one, 1);
   while (_stats_get().resets == resets)
     {
        xtk_settle(0.05);
        if (ecore_time_get() > end) xtk_fail("the damage was never reset");
     }
}

int
main(int argc, char **argv)
{
   Evas_Object *win;
   Stats s;
   const char *heads_env = getenv("E_TEST_HEADS");
   int heads = heads_env ? atoi(heads_env) : 1;
   int sw, sh, zone, zone_w, wx, wy, x, y;
   double end;

   xtk_init(argc, argv, "test-x11-frame-listener");
   _probe_find();
   _quiet_wait();
   _reset();

   /* In the last head, which is the second one with two. */
   ecore_x_screen_size_get(ecore_x_default_screen_get(), &sw, &sh);
   zone = heads - 1;
   zone_w = sw / heads;
   win = xtk_csd_window_new(sw - W - 200, sh - H - 200, W, H,
                            "frame listener under test");
   xtk_geometry_get(win, &wx, &wy, NULL, NULL);
   x = wx - (zone * zone_w);
   y = wy;

   end = ecore_time_get() + WAIT_SECONDS;
   for (;;)
     {
        s = _stats_get();
        if (s.w[zone] && (s.x[zone] <= x) && (s.y[zone] <= y) &&
            (s.x[zone] + s.w[zone] >= x + W) && (s.y[zone] + s.h[zone] >= y + H))
          break;
        if (ecore_time_get() > end)
          xtk_fail("zone %d damage is %d,%d %dx%d after %u frames, wanted it "
                   "over the window at %d,%d %dx%d", zone, s.x[zone],
                   s.y[zone], s.w[zone], s.h[zone], s.frames, x, y, W, H);
        xtk_settle(0.05);
     }

   if (s.x[zone] + s.w[zone] > zone_w)
     xtk_fail("zone %d damage %d,%d %dx%d is not relative to the zone, "
              "which is %d wide", zone, s.x[zone], s.y[zone], s.w[zone],
              s.h[zone], zone_w);
   if (s.pixels_ok)
     xtk_fail("pixels_get worked for %u frames on an X11 canvas", s.pixels_ok);
   if (s.bad_damage)
     xtk_fail("%u frames had damage empty or outside the zone", s.bad_damage);
   if (!(s.zones & (1u << zone)))
     xtk_fail("no frame for zone %d: zones told %#x", zone, s.zones);

   printf("test-x11-frame-listener: ok (zone %d damage %d,%d %dx%d)\n", zone,
          s.x[zone], s.y[zone], s.w[zone], s.h[zone]);
   xtk_shutdown(win);
   return 0;
}
