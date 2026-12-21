/* Test-only window into e_config for the X11 tests: they have no channel
 * into E, so this exposes saving and changing the desktop count as
 * properties of a window of its own that _E_TEST_CONFIG_WINDOW of the root
 * window names.
 *
 * Setting _E_TEST_CONFIG_SAVE on that window runs e_config_save(); the
 * window's _E_TEST_CONFIG_SAVED becomes the number of saves run.
 *
 * Setting _E_TEST_CONFIG_DESK_COUNT on that window to two CARD32s sets the
 * current zone's desktop count to them; _E_TEST_CONFIG_DESK_COUNTED becomes
 * the number of times that was done.
 *
 * Setting _E_TEST_CONFIG_LOAD_BINDINGS on that window loads the user's
 * e_bindings.cfg with e_config_domain_load() and discards it, as E does for
 * a startup baseline; _E_TEST_CONFIG_LOADED becomes the number of times
 * that was done.
 *
 * Built only with -Dtests=true, and not for a Wayland-only E.
 */
#include "e.h"

E_API E_Module_Api e_modapi = { E_MODULE_API_VERSION, "Config_Test" };

static Ecore_Event_Handler *_property_handler = NULL;
static Ecore_X_Window _window = 0;
static unsigned int _saves;
static unsigned int _desk_counts;
static unsigned int _loads;

static Eina_Bool
_config_test_cb_property(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   Ecore_X_Event_Window_Property *ev = event;
   Ecore_X_Atom atom;

   if (ev->win != _window) return ECORE_CALLBACK_PASS_ON;
   atom = ecore_x_atom_get("_E_TEST_CONFIG_SAVE");
   if (ev->atom == atom)
     {
        _saves++;
        e_config_save();
        ecore_x_window_prop_card32_set(_window,
                                       ecore_x_atom_get("_E_TEST_CONFIG_SAVED"),
                                       &_saves, 1);
        return ECORE_CALLBACK_DONE;
     }
   atom = ecore_x_atom_get("_E_TEST_CONFIG_DESK_COUNT");
   if (ev->atom == atom)
     {
        unsigned int count[2];

        if (ecore_x_window_prop_card32_get(_window, atom, count, 2) == 2)
          e_zone_desk_count_set(e_zone_current_get(), count[0], count[1]);
        _desk_counts++;
        ecore_x_window_prop_card32_set(_window,
                                       ecore_x_atom_get("_E_TEST_CONFIG_DESK_COUNTED"),
                                       &_desk_counts, 1);
        return ECORE_CALLBACK_DONE;
     }
   atom = ecore_x_atom_get("_E_TEST_CONFIG_LOAD_BINDINGS");
   if (ev->atom == atom)
     {
        E_Config_Bindings *ecb;

        ecb = e_config_domain_load("e_bindings",
                                   e_config_descriptor_find("E_Config_Bindings"));
        e_config_bindings_free(ecb);
        _loads++;
        ecore_x_window_prop_card32_set(_window,
                                       ecore_x_atom_get("_E_TEST_CONFIG_LOADED"),
                                       &_loads, 1);
        return ECORE_CALLBACK_DONE;
     }
   return ECORE_CALLBACK_PASS_ON;
}

E_API void *
e_modapi_init(E_Module *m)
{
   unsigned int window;

   _window = ecore_x_window_input_new(e_comp->root, -1, -1, 1, 1);
   if (!_window)
     {
        ERR("config_test: could not make a window to publish on");
        return NULL;
     }
   ecore_x_event_mask_set(_window, ECORE_X_EVENT_MASK_WINDOW_PROPERTY);
   _property_handler = ecore_event_handler_add(ECORE_X_EVENT_WINDOW_PROPERTY,
                                               _config_test_cb_property, NULL);
   window = _window;
   ecore_x_window_prop_card32_set(e_comp->root,
                                  ecore_x_atom_get("_E_TEST_CONFIG_WINDOW"),
                                  &window, 1);
   INF("config_test: test module active - this build is not for production");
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
