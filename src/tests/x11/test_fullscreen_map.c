/* A window that is fullscreen from the moment it maps, as a video player
 * or a remote desktop viewer asks with _NET_WM_STATE_FULLSCREEN before
 * mapping, is drawn where E puts it. It asks to be at the origin, where
 * fullscreen keeps it, so taking its frame away for fullscreen leaves the
 * window where it already is, and it must still be drawn there.
 *
 * The window is a bare ecore_x one whose background the X server paints, so
 * what is on screen at its centre is either that colour or something else.
 *
 * The Wayland side of this is test_xdg_decoration_fullscreen.c. The frame
 * change happens in e_comp_object.c, which both compositors share. On X11 it
 * comes after the window is first shown, where on Wayland it can come
 * before. */
#include "x11_testkit.h"

#define W 400
#define H 300
#define WAIT_SECONDS 10.0
/* The X server's 16 bit channels, and what the root window reads back. */
#define RED 0x0000
#define GREEN 0xffff
#define BLUE 0x0000
#define PIXEL 0x00ff00

static Eina_Bool
_fullscreen_get(Ecore_X_Window win)
{
   Ecore_X_Window_State *states = NULL;
   unsigned int num = 0, i;
   Eina_Bool found = EINA_FALSE;

   if (!ecore_x_netwm_window_state_get(win, &states, &num)) return EINA_FALSE;
   for (i = 0; i < num; i++)
     if (states[i] == ECORE_X_WINDOW_STATE_FULLSCREEN) found = EINA_TRUE;
   free(states);
   return found;
}

/* Where the X window is on the root window: E reparents it into its own
 * frame, so the position is the sum down from the root. */
static void
_root_geometry_get(Ecore_X_Window win, int *x, int *y, int *w, int *h)
{
   Ecore_X_Window root = ecore_x_window_root_get(win), p;
   int px, py;

   ecore_x_sync();
   ecore_x_window_geometry_get(win, x, y, w, h);
   for (p = ecore_x_window_parent_get(win); p && (p != root); p = ecore_x_window_parent_get(p))
     {
        ecore_x_window_geometry_get(p, &px, &py, NULL, NULL);
        *x += px;
        *y += py;
     }
}

/* What the screen shows at a point of the root window. */
static unsigned int
_screen_pixel_get(int x, int y)
{
   Ecore_X_Window root = ecore_x_window_root_first_get();
   Ecore_X_Image *img;
   unsigned int *data, pixel;
   int bpl, rows, bpp;

   img = ecore_x_image_new(1, 1, ecore_x_default_visual_get(ecore_x_display_get(),
                                                            ecore_x_default_screen_get()),
                           ecore_x_default_depth_get(ecore_x_display_get(),
                                                     ecore_x_default_screen_get()));
   if (!img) xtk_fail("cannot make an image to read the screen with");
   if (!ecore_x_image_get(img, root, x, y, 0, 0, 1, 1))
     xtk_fail("cannot read the screen at %d,%d", x, y);
   data = ecore_x_image_data_get(img, &bpl, &rows, &bpp);
   if ((!data) || (bpp != 4))
     xtk_fail("the screen reads back at %d bytes a pixel, not 4", bpp);
   pixel = data[0] & 0xffffff;
   ecore_x_image_free(img);
   return pixel;
}

int
main(int argc, char **argv)
{
   Ecore_X_Window_State fullscreen = ECORE_X_WINDOW_STATE_FULLSCREEN;
   Ecore_X_Window win;
   unsigned int pixel = 0;
   double end;
   int x, y, w, h;

   xtk_init(argc, argv, "test-x11-fullscreen-map");
   win = ecore_x_window_new(0, 0, 0, W, H);
   ecore_x_icccm_title_set(win, "fullscreen map");
   ecore_x_icccm_size_pos_hints_set(win, EINA_TRUE, ECORE_X_GRAVITY_NW, 0, 0, 0, 0,
                                    0, 0, 0, 0, 0.0, 0.0);
   ecore_x_window_background_color_set(win, RED, GREEN, BLUE);
   /* Before the window is shown: E reads it when it starts managing it. */
   ecore_x_netwm_window_state_set(win, &fullscreen, 1);
   ecore_x_window_show(win);

   end = ecore_time_get() + WAIT_SECONDS;
   while (!_fullscreen_get(win))
     {
        if (ecore_time_get() > end) xtk_fail("the window never became fullscreen");
        xtk_settle(0.05);
     }

   /* The theme animates a window being shown. */
   end = ecore_time_get() + WAIT_SECONDS;
   for (;;)
     {
        _root_geometry_get(win, &x, &y, &w, &h);
        pixel = _screen_pixel_get(x + (w / 2), y + (h / 2));
        if (pixel == PIXEL) break;
        if (ecore_time_get() > end)
          xtk_fail("the window at %d,%d %dx%d is not drawn: the screen shows %#x at its "
                   "centre, wanted %#x", x, y, w, h, pixel, PIXEL);
        xtk_settle(0.05);
     }

   ecore_x_window_free(win);
   ecore_x_shutdown();
   elm_shutdown();
   printf("test-x11-fullscreen-map: ok\n");
   return 0;
}
