/* Test-only window into e_sys, for the X11 tests: they have no channel into
 * E, so this publishes which system actions E takes as possible as the
 * property _E_TEST_SYS_ACTIONS, CARD32s, of a window of its own that the
 * property _E_TEST_SYS_WINDOW of the root window names.
 *
 *   0  how many times the answer was published
 *   1  the possible actions, bit (1 << a) for each E_Sys_Action a
 *
 * Setting the property _E_TEST_SYS_QUERY on that window asks: the answer
 * is published once e_sys has heard from logind, see e_sys_probe.h.
 *
 * Built only with -Dtests=true, and not for a Wayland-only E.
 */
#include "e.h"
#include "../../tests/e_sys_probe.h"

E_API E_Module_Api e_modapi = { E_MODULE_API_VERSION, "Sys_Test" };

static Ecore_Event_Handler *_property_handler = NULL;
static unsigned int _items[2];
static Ecore_X_Window _window = 0;

static void
_sys_test_cb_possible(void *data EINA_UNUSED, unsigned int possible)
{
   if (!_window) return;
   _items[0]++;
   _items[1] = possible;
   ecore_x_window_prop_card32_set(_window,
                                  ecore_x_atom_get("_E_TEST_SYS_ACTIONS"),
                                  _items, 2);
}

static Eina_Bool
_sys_test_cb_property(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   Ecore_X_Event_Window_Property *ev = event;

   if ((ev->win != _window) ||
       (ev->atom != ecore_x_atom_get("_E_TEST_SYS_QUERY")))
     return ECORE_CALLBACK_PASS_ON;
   e_sys_probe(_sys_test_cb_possible, NULL);
   return ECORE_CALLBACK_DONE;
}

E_API void *
e_modapi_init(E_Module *m)
{
   unsigned int window;

   _window = ecore_x_window_input_new(e_comp->root, -1, -1, 1, 1);
   if (!_window)
     {
        ERR("sys_test: could not make a window to publish on");
        return NULL;
     }
   ecore_x_event_mask_set(_window, ECORE_X_EVENT_MASK_WINDOW_PROPERTY);
   _property_handler = ecore_event_handler_add(ECORE_X_EVENT_WINDOW_PROPERTY,
                                               _sys_test_cb_property, NULL);
   window = _window;
   ecore_x_window_prop_card32_set(e_comp->root,
                                  ecore_x_atom_get("_E_TEST_SYS_WINDOW"),
                                  &window, 1);
   INF("sys_test: test module active - this build is not for production");
   return m;
}

E_API int
e_modapi_shutdown(E_Module *m EINA_UNUSED)
{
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
