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
 * from the caller.
 *
 * Each also takes a stamp, an opaque number of the caller's, 0 being none,
 * that e_comp_wl_input_stamps_get() reports once E has dealt with the event,
 * so that a remote peer can measure how long its input took to show on its
 * own clock.
 *
 * The last 1024 events with a stamp are remembered, in a ring that costs
 * no allocation on the input path. When more than that wait to be
 * dispatched, which one call can cause by posting a burst, the oldest are
 * forgotten: the stamp reported then catches up with a newer event. An
 * event without a stamp is not remembered, and neither is one that E
 * drops, as each injector below says: its stamp is never reported, though
 * that of a later event is. */

/** The pointer position in canvas coordinates, with a posted motion counted. */
E_API void e_comp_wl_input_pointer_xy_get(int *x, int *y);

/** Move the pointer to a position in canvas coordinates. */
E_API void e_comp_wl_input_inject_pointer_motion(int x, int y,
                                                 unsigned int timestamp, uint64_t stamp);

/** Press or release a pointer button, BTN_* of linux/input.h, where the
 * pointer is, a motion posted just before included. */
E_API void e_comp_wl_input_inject_pointer_button(unsigned int button, Eina_Bool pressed,
                                                 unsigned int timestamp, uint64_t stamp);

/** Turn a wheel by steps, a click for each, negative for up or left. */
E_API void e_comp_wl_input_inject_pointer_axis(Eina_Bool horizontal, int steps, unsigned int timestamp,
                                               uint64_t stamp);

/** Press or release a key by its evdev code, KEY_* of linux/input.h,
 * read through E's current keymap. It is dealt with as a key of a keyboard
 * is: by the bindings first, then sent to the focused client. A code the
 * keymap has no key for is dropped, and so is a press of a key already
 * down or a release of one that is not.
 *
 * E keeps a key down until it is released, as it does for a device. The
 * caller must release every key it pressed, for instance when the remote
 * peer that sent the presses goes away. */
E_API void e_comp_wl_input_inject_key(unsigned int keycode, Eina_Bool pressed, unsigned int timestamp,
                                      uint64_t stamp);

/** Put a touch point down, move it or lift it. The id is positive, as 0 is
 * the pointer, and is kept while the point is down. A move or a lift of an
 * id that is not down is ignored, and a lift ignores x and y: the point
 * lifts where it last was. */
E_API void e_comp_wl_input_inject_touch(int id, int x, int y, E_Comp_Wl_Touch_Phase phase,
                                        unsigned int timestamp, uint64_t stamp);

/** The stamp of the latest injected input E has processed, to be called from
 * a frame listener, see e_comp_canvas_frame_listener_add(): the value is
 * then the one of the render the listener is told about. A stamp of 0 is
 * none yet, and processed may be NULL. Returns EINA_FALSE if E is not a Wayland
 * compositor. Called from anywhere else it gives the value now.
 *
 * An event is processed once its ecore event has been dispatched: every
 * handler of E has run, bindings and grabs included, and what the client is
 * sent has been queued for it. What E draws in answer, the cursor moving, is
 * in the render that follows, or one later if E defers it. An event that an
 * ecore filter rejects is counted as processed too, as ecore frees it. The
 * value is the stamp of the last event of those that are all processed, in
 * the order they were injected, so it never skips back, and a stamp is
 * passed over only when it was forgotten.
 *
 * What a frame listener may conclude: the render began with the value it
 * reads, and an event processed while the render was running, in the
 * background for a canvas that does that, is not in the frame. */
E_API Eina_Bool e_comp_wl_input_stamps_get(uint64_t *processed);

EINTERN int _e_comp_wl_input_keymap_fd_get(void);

# endif
#endif
