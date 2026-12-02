/* Test-only window into the frame listener, for the X11 tests: they have
 * no channel into E, so this publishes what a listener saw as the property
 * _E_TEST_FRAMES, CARD32s, of a window of its own that the property
 * _E_TEST_FRAMES_WINDOW of the root window names. It is not the root window
 * itself: E watches that one, and a change on every frame upsets it.
 *
 *   0  frames, over all zones
 *   1  frames for which e_comp_canvas_frame_pixels_get() worked
 *   2  frames with damage not inside its zone, or empty
 *   3  mask of the numbers of the zones that had a frame
 *   4  how many times the damage was reset
 *   5+4z .. 8+4z  x, y, w, h: the bounding box of the damage of zone z since
 *      the reset, zone-relative, w 0 for none
 *
 * Setting the property _E_TEST_FRAMES_RESET on that window clears the
 * damage and bumps item 4, once the reset is done.
 *
 * Built only with -Dtests=true, and not for a Wayland-only E.
 */
#include "e.h"

#define ZONES_MAX 4
#define ITEMS (5 + (4 * ZONES_MAX))

E_API E_Module_Api e_modapi = { E_MODULE_API_VERSION, "Frame_Test" };

static E_Comp_Canvas_Frame_Listener *_listener = NULL;
static Ecore_Event_Handler *_property_handler = NULL;
static unsigned int _items[ITEMS];
static Ecore_X_Window _window = 0;

static void
_frame_test_publish(void)
{
   ecore_x_window_prop_card32_set(_window, ecore_x_atom_get("_E_TEST_FRAMES"),
                                  _items, ITEMS);
}

static void
_frame_test_cb_frame(void *data EINA_UNUSED, const E_Comp_Canvas_Frame *frame)
{
   E_Zone *zone = e_comp_canvas_frame_zone_get(frame);
   unsigned int count, i;
   const Eina_Rectangle *damage = e_comp_canvas_frame_damage_get(frame, &count);
   Eina_Rectangle box, *shown;

   _items[0]++;
   if (e_comp_canvas_frame_pixels_get(frame, NULL, NULL, NULL, NULL)) _items[1]++;
   if (!count) _items[2]++;
   for (i = 0; i < count; i++)
     if ((damage[i].x < 0) || (damage[i].y < 0) || (damage[i].w <= 0) ||
         (damage[i].h <= 0) || (damage[i].x + damage[i].w > zone->w) ||
         (damage[i].y + damage[i].h > zone->h))
       _items[2]++;
   _items[3] |= 1 << zone->num;

   if (zone->num < ZONES_MAX)
     {
        shown = (Eina_Rectangle *)&_items[5 + (4 * zone->num)];
        box = *shown;
        for (i = 0; i < count; i++)
          {
             if (box.w) eina_rectangle_union(&box, &damage[i]);
             else box = damage[i];
          }
        *shown = box;
     }
   _frame_test_publish();
}

static Eina_Bool
_frame_test_cb_property(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   Ecore_X_Event_Window_Property *ev = event;

   if ((ev->win != _window) ||
       (ev->atom != ecore_x_atom_get("_E_TEST_FRAMES_RESET")))
     return ECORE_CALLBACK_PASS_ON;
   memset(&_items[5], 0, sizeof(unsigned int) * 4 * ZONES_MAX);
   _items[4]++;
   _frame_test_publish();
   return ECORE_CALLBACK_DONE;
}

E_API void *
e_modapi_init(E_Module *m)
{
   unsigned int window;

   _window = ecore_x_window_input_new(e_comp->root, -1, -1, 1, 1);
   if (!_window)
     {
        ERR("frame_test: could not make a window to publish on");
        return NULL;
     }
   ecore_x_event_mask_set(_window, ECORE_X_EVENT_MASK_WINDOW_PROPERTY);
   _property_handler = ecore_event_handler_add(ECORE_X_EVENT_WINDOW_PROPERTY,
                                               _frame_test_cb_property, NULL);
   _frame_test_publish();
   window = _window;
   ecore_x_window_prop_card32_set(e_comp->root,
                                  ecore_x_atom_get("_E_TEST_FRAMES_WINDOW"),
                                  &window, 1);
   _listener = e_comp_canvas_frame_listener_add(_frame_test_cb_frame, NULL);
   if (!_listener)
     {
        ERR("frame_test: could not add a frame listener");
        E_FREE_FUNC(_property_handler, ecore_event_handler_del);
        ecore_x_window_free(_window);
        _window = 0;
        return NULL;
     }
   INF("frame_test: test module active - this build is not for production");
   return m;
}

E_API int
e_modapi_shutdown(E_Module *m EINA_UNUSED)
{
   E_FREE_FUNC(_listener, e_comp_canvas_frame_listener_del);
   E_FREE_FUNC(_property_handler, ecore_event_handler_del);
   ecore_x_window_free(_window);
   _window = 0;
   return 1;
}

E_API int
e_modapi_save(E_Module *m EINA_UNUSED)
{
   return 1;
}
