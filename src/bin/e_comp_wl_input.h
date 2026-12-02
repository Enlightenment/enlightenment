#ifdef E_TYPEDEFS
#else
# ifndef E_COMP_WL_INPUT_H
#  define E_COMP_WL_INPUT_H

E_API extern int E_EVENT_TEXT_INPUT_PANEL_VISIBILITY_CHANGE;

typedef struct _E_Event_Text_Input_Panel_Visibility_Change E_Event_Text_Input_Panel_Visibility_Change;

struct _E_Event_Text_Input_Panel_Visibility_Change
{
   Eina_Bool visible;
};

EINTERN Eina_Bool e_comp_wl_input_init(void);
EINTERN void e_comp_wl_input_shutdown(void);
EINTERN Eina_Bool e_comp_wl_input_pointer_check(struct wl_resource *res);
EINTERN Eina_Bool e_comp_wl_input_keyboard_check(struct wl_resource *res);
EINTERN Eina_Bool e_comp_wl_input_touch_check(struct wl_resource *res);

EINTERN void e_comp_wl_input_pointer_cursor_update(E_Comp_Wl_Pointer *ptr);

EINTERN Eina_Bool e_comp_wl_input_keyboard_modifiers_serialize(void);
EINTERN void e_comp_wl_input_keyboard_modifiers_update(void);
EINTERN void e_comp_wl_input_keyboard_state_update(uint32_t keycode, Eina_Bool pressed);
EINTERN void e_comp_wl_input_keyboard_enter_send(E_Client *client);

EINTERN void e_comp_wl_input_keyboard_modifers_clear(void);

E_API void e_comp_wl_input_pointer_enabled_set(Eina_Bool enabled);
E_API void e_comp_wl_input_keyboard_enabled_set(Eina_Bool enabled);
E_API void e_comp_wl_input_touch_enabled_set(Eina_Bool enabled);


E_API void e_comp_wl_input_keymap_index_set(xkb_layout_index_t index);
E_API void e_comp_wl_input_keymap_set(const char *rules, const char *model, const char *layout, const char *variant, const char *options);

E_API void e_comp_wl_input_keyboard_event_generate(const char *key, int mods, Eina_Bool up);

typedef enum
{
   E_COMP_WL_TOUCH_DOWN,
   E_COMP_WL_TOUCH_MOVE,
   E_COMP_WL_TOUCH_UP
} E_Comp_Wl_Touch_Phase;

/* Input injected below is posted as an ecore event on the canvas, so it takes
 * the path hardware input takes: key and mouse bindings, grabs, pointer
 * constraints, relative motion, popup dismissal and the idle timer. A
 * motion, a button or a key is not acted on before the call returns, but
 * on the next main loop iteration. The timestamp of each is in milliseconds,
 * from the caller. */

/** The pointer position in canvas coordinates, with a posted motion counted. */
E_API void e_comp_wl_input_pointer_xy_get(int *x, int *y);

/** Move the pointer to a position in canvas coordinates. */
E_API void e_comp_wl_input_inject_pointer_motion(int x, int y,
                                                 unsigned int timestamp);

/** Press or release a pointer button, BTN_* of linux/input.h, where the
 * pointer is, a motion posted just before included. */
E_API void e_comp_wl_input_inject_pointer_button(unsigned int button, Eina_Bool pressed,
                                                 unsigned int timestamp);

/** Turn a wheel by steps, a click for each, negative for up or left. */
E_API void e_comp_wl_input_inject_pointer_axis(Eina_Bool horizontal, int steps, unsigned int timestamp);

/** Press or release a key by its evdev code, KEY_* of linux/input.h,
 * read through E's current keymap. It is dealt with as a key of a keyboard
 * is: by the bindings first, then sent to the focused client. A code the
 * keymap has no key for is dropped, and so is a press of a key already
 * down or a release of one that is not.
 *
 * E keeps a key down until it is released, as it does for a device. The
 * caller must release every key it pressed, for instance when the remote
 * peer that sent the presses goes away. */
E_API void e_comp_wl_input_inject_key(unsigned int keycode, Eina_Bool pressed, unsigned int timestamp);

/** Put a touch point down, move it or lift it. The id is positive, as 0 is
 * the pointer, and is kept while the point is down. A move or a lift of an
 * id that is not down is ignored, and a lift ignores x and y: the point
 * lifts where it last was. */
E_API void e_comp_wl_input_inject_touch(int id, int x, int y, E_Comp_Wl_Touch_Phase phase,
                                        unsigned int timestamp);

EINTERN int _e_comp_wl_input_keymap_fd_get(void);

# endif
#endif
