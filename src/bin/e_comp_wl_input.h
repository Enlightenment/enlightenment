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
/* Whether a client's cursor is what the seat shows, in place of E's own
 * pointer. *ec is its surface, NULL when the client hides the cursor, and
 * *x, *y the hotspot in canvas pixels of that surface. */
EINTERN Eina_Bool e_comp_wl_input_pointer_cursor_get(E_Client **ec, int *x, int *y);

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
 * that of a later event is.
 *
 * The timestamps are expected not to go back, modulo 2^32 milliseconds, and
 * to be on the clock of the other input E sends, as clients report the time
 * they were sent. */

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

/** Get the stamps of the injected input that E has dealt with.
 *
 * Call it from a frame listener, see e_comp_canvas_frame_listener_add().
 * It then gives the values of the render that the listener is told about.
 * Called from anywhere else, it gives the values now. Each pointer may be
 * NULL. A stamp of 0 means none yet. It returns EINA_FALSE if E is not a
 * Wayland compositor.
 *
 * processed
 *
 * It is the stamp of the latest injected event that E has processed. An
 * event is processed once its ecore event has been dispatched: every handler
 * of E has run, bindings and grabs included, and what the client is sent has
 * been queued. An event that an ecore filter rejects counts as processed.
 * Events are taken in the order they were injected, and the value is the last
 * of those that are all processed. It never goes back. It skips a stamp only
 * if that stamp was forgotten.
 *
 * acknowledged
 *
 * It is the stamp of the latest injected event that a client says one of its
 * commits reflects, with efl_input_ack_v1. This is the client's claim. E does
 * not check that anything was drawn from the event. A commit that says
 * nothing acknowledges nothing. It never goes back. An older time, from
 * whichever client, changes nothing.
 *
 * The time rule
 *
 * The client gives a time T. E takes the latest processed event whose time
 * is not after T. If that event's time is T, E takes instead the earliest
 * processed event of the run of events at exactly T. This is because
 * milliseconds are coarse. The client may have seen only the first event of
 * a millisecond. A sender that wants every event acknowledged gives each
 * its own millisecond. T is compared modulo 2^32. A T before every
 * remembered event, or before every stamped one, acknowledges nothing. A T
 * after all of them takes the latest processed event. A T that names an
 * event that is not processed yet is credited to the events before it, as
 * no client can have been sent it. If injected times go back, the latest in
 * injection order that is not after T is taken.
 *
 * What a frame listener may conclude
 *
 * The frame of a render never reads an acknowledgement earlier than the
 * first frame that can contain the content of the commit. It may read it
 * later, and a few cases make it so:
 * - E holds an acknowledgement until the update of the client that sent it
 *   has run. A client has one held value. A newer acknowledged commit
 *   replaces it, so a frame can show an older commit without its
 *   acknowledgement.
 * - A commit that damages nothing and leaves nothing queued is acknowledged
 *   at once. It makes no frame itself. It is read with the next frame there
 *   is, whichever surface causes it.
 * - A synchronized sub-surface is acknowledged when its parent commits.
 * - A surface that is not shown (unmapped, hidden, iconified, on another
 *   desk) is acknowledged when E has updated it, with the frame that is
 *   rendered next. That frame does not show the content, except for an
 *   iconified client that a live preview keeps drawing, which it does.
 * - A window covered by another is acknowledged when E has updated it. The
 *   frame that reads it does not show the window.
 * A client that acknowledges with one surface says nothing of its others. An
 * event processed while a render runs is not in that render's frame.
 *
 * Limits
 *
 * While the screensaver has stopped E's rendering, or a client is blanked
 * (e_comp.c, _e_comp_client_update()), E does not take the content of its
 * clients, and its update leaves the queue without it. A frame made then,
 * by a request such as a screenshot, can read the acknowledgement of a commit
 * whose content is not in it. A frame listener is not called while the
 * canvas is not rendered, so only such a forced render can. This is not
 * handled and not tested. */
E_API Eina_Bool e_comp_wl_input_stamps_get(uint64_t *processed, uint64_t *acknowledged);

/* The commit of the surface of ec has been applied, and the client said with
 * efl_input_ack_v1.set_time that it reflects the input up to this time if
 * has_time. It is acknowledged now unless E has a render of the client to
 * make, and otherwise by the next render. */
EINTERN void e_comp_wl_input_ack_commit(E_Client *ec, Eina_Bool has_time, unsigned int time);

/* The client is going away. */
EINTERN void e_comp_wl_input_ack_client_del(E_Client *ec);

EINTERN int _e_comp_wl_input_keymap_fd_get(void);

# endif
#endif
