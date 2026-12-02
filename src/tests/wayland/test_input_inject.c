/* e_comp_wl_input_inject_key(): a key code injected as a backend would
 * deliver it reaches the focused client and E's key bindings. The test
 * profile binds Super+i to window_maximized_toggle. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"

#define PROG "test-input-inject"
#define APP "e.test.input.inject"
#define FOCUS WL_TEST_CLIENT_STATE_FOCUSED
#define MAX (WL_TEST_CLIENT_STATE_MAXIMIZED_H | WL_TEST_CLIENT_STATE_MAXIMIZED_V)
#define LOG_MAX 64

typedef struct
{
   uint32_t key, state;
   uint32_t depressed;
} Key_Event;

static Tk *tk;
static struct wl_test *tester;
static Key_Event events[LOG_MAX];
static int event_count;
static uint32_t depressed;

static void
_keymap(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)),
        uint32_t format __attribute__((unused)), int32_t fd, uint32_t size __attribute__((unused)))
{
   close(fd);
}

static void
_enter(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)),
       uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)),
       struct wl_array *keys __attribute__((unused)))
{
}

static void
_leave(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)),
       uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)))
{
}

static void
_key(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)),
     uint32_t serial __attribute__((unused)), uint32_t time __attribute__((unused)),
     uint32_t key, uint32_t state)
{
   if (event_count == LOG_MAX) tk_fail(tk, "too many key events");
   events[event_count].key = key;
   events[event_count].state = state;
   events[event_count].depressed = depressed;
   event_count++;
}

static void
_modifiers(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)),
           uint32_t serial __attribute__((unused)), uint32_t dep,
           uint32_t lat __attribute__((unused)), uint32_t lock __attribute__((unused)),
           uint32_t group __attribute__((unused)))
{
   depressed = dep;
}

static const struct wl_keyboard_listener _keyboard_listener =
{
   _keymap, _enter, _leave, _key, _modifiers
};

/* The answer to a sync comes after what was posted has been dispatched. */
static void
_flush(void)
{
   tk_sync(tk);
   tk_settle(tk);
}

/* Requests sent together are all handled before the first key they post is
 * dispatched: the keys are queued behind one another. */
static void
_post(uint32_t keycode, int pressed)
{
   wl_test_key_code(tester, keycode, pressed);
}

static void
_inject(uint32_t keycode, int pressed)
{
   _post(keycode, pressed);
   _flush();
}

static void
_expect_event(int i, uint32_t key, uint32_t state, const char *what)
{
   if (i >= event_count) tk_fail(tk, "%s: no event %d", what, i);
   if ((events[i].key != key) || (events[i].state != state))
     tk_fail(tk, "%s: event %d is key %u state %u, not key %u state %u", what, i,
             events[i].key, events[i].state, key, state);
}

static void
_test_shifted_key(void)
{
   event_count = 0;
   _inject(KEY_LEFTSHIFT, 1);
   if (!depressed) tk_fail(tk, "shift down did not change the modifiers");
   _inject(KEY_A, 1);
   _inject(KEY_A, 0);
   _inject(KEY_LEFTSHIFT, 0);
   if (depressed) tk_fail(tk, "shift up left a modifier depressed");

   if (event_count != 4) tk_fail(tk, "%d key events, not 4", event_count);
   _expect_event(0, KEY_LEFTSHIFT, WL_KEYBOARD_KEY_STATE_PRESSED, "shifted key");
   _expect_event(1, KEY_A, WL_KEYBOARD_KEY_STATE_PRESSED, "shifted key");
   _expect_event(2, KEY_A, WL_KEYBOARD_KEY_STATE_RELEASED, "shifted key");
   _expect_event(3, KEY_LEFTSHIFT, WL_KEYBOARD_KEY_STATE_RELEASED, "shifted key");
   if (!events[1].depressed) tk_fail(tk, "the client got key a with no shift held");
   if (events[1].depressed != events[2].depressed)
     tk_fail(tk, "the modifiers changed between a down and a up");
}

static void
_expect_no_key(uint32_t key, const char *what)
{
   int i;

   for (i = 0; i < event_count; i++)
     {
        if (events[i].key == key) tk_fail(tk, "%s: the client got key %u", what, key);
     }
}

/* Super+i, the keys of the binding injected one after the other, sent
 * with a sync between each or all together. The modifier is not consumed,
 * the key it binds is. */
static void
_toggle_maximized(int together, int maximized, const char *what)
{
   event_count = 0;
   _post(KEY_LEFTMETA, 1);
   if (!together) _flush();
   _post(KEY_I, 1);
   if (!together) _flush();
   _post(KEY_I, 0);
   if (!together) _flush();
   _post(KEY_LEFTMETA, 0);
   _flush();
   tk_wait_states(tk, APP, MAX, maximized ? MAX : 0, what);
   _expect_no_key(KEY_I, what);
}

static void
_test_binding(void)
{
   _toggle_maximized(0, 1, "an injected binding ran");
   _toggle_maximized(0, 0, "an injected binding ran again");
}

/* The modifiers of a key are the keys injected before it, even when they
 * have not been dispatched yet: E's own state does not have them. */
static void
_test_queued_keys(void)
{
   event_count = 0;
   _post(KEY_LEFTSHIFT, 1);
   _post(KEY_A, 1);
   _post(KEY_A, 0);
   _post(KEY_LEFTSHIFT, 0);
   _flush();
   if (event_count != 4) tk_fail(tk, "%d key events, not 4", event_count);
   if (!events[1].depressed) tk_fail(tk, "queued keys: key a without shift held");
   if (events[1].depressed != events[2].depressed)
     tk_fail(tk, "queued keys: the modifiers changed between a down and a up");
   if (depressed) tk_fail(tk, "queued keys: shift is still held");

   _toggle_maximized(1, 1, "queued keys of a binding");
   _toggle_maximized(1, 0, "queued keys of a binding, again");
}

/* A remote peer repeats the press of a key it holds. That is not a second
 * press: the release that follows must leave no modifier behind, or the
 * bindings would see a Shift nobody holds. */
static void
_test_repeated_press(void)
{
   event_count = 0;
   _inject(KEY_LEFTSHIFT, 1);
   _inject(KEY_LEFTSHIFT, 1);
   _inject(KEY_LEFTSHIFT, 0);
   _inject(KEY_LEFTSHIFT, 0);
   if (event_count != 2) tk_fail(tk, "%d events for a repeated press, not 2", event_count);
   _expect_event(0, KEY_LEFTSHIFT, WL_KEYBOARD_KEY_STATE_PRESSED, "repeated press");
   _expect_event(1, KEY_LEFTSHIFT, WL_KEYBOARD_KEY_STATE_RELEASED, "repeated press");
   if (depressed) tk_fail(tk, "a repeated press left a modifier depressed");

   _toggle_maximized(0, 1, "a binding after a repeated press");
   _toggle_maximized(0, 0, "a binding after a repeated press, again");
}

/* The locks come from other devices as well: Caps Lock turned on by a key of
 * the name-based generator must not keep the binding from running. */
static void
_test_lock_from_another_path(void)
{
   wl_test_key(tester, "Caps_Lock", 1);
   wl_test_key(tester, "Caps_Lock", 0);
   _flush();
   _toggle_maximized(0, 1, "a binding with caps lock on");
   _toggle_maximized(0, 0, "a binding with caps lock on, again");
   wl_test_key(tester, "Caps_Lock", 1);
   wl_test_key(tester, "Caps_Lock", 0);
   _flush();
}

/* A key the keymap does not have is dropped: it reaches neither the
 * bindings nor the client, and the keyboard keeps working. */
static void
_test_unknown_keycode(void)
{
   static const uint32_t unknown[] = { 1000, 0xffffffff };
   unsigned int i;

   event_count = 0;
   for (i = 0; i < sizeof(unknown) / sizeof(unknown[0]); i++)
     {
        _inject(unknown[i], 1);
        _inject(unknown[i], 0);
     }
   if (event_count) tk_fail(tk, "the client got a key that is not in the keymap");
   if (depressed) tk_fail(tk, "a key that is not in the keymap set a modifier");

   _inject(KEY_B, 1);
   _inject(KEY_B, 0);
   if (event_count != 2) tk_fail(tk, "the keyboard did not survive an unknown key");
   _expect_event(0, KEY_B, WL_KEYBOARD_KEY_STATE_PRESSED, "after unknown keys");
   _expect_event(1, KEY_B, WL_KEYBOARD_KEY_STATE_RELEASED, "after unknown keys");
}

int
main(void)
{
   struct wl_seat *seat;
   Tk_Toplevel *top;

   tk = tk_connect(PROG);
   seat = tk_bind(tk, &wl_seat_interface, 1);
   tester = tk_bind(tk, &wl_test_interface, 15);
   if ((!seat) || (!tester)) tk_fail(tk, "missing global, wl_test needs version 15");
   wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &_keyboard_listener, NULL);
   top = tk_toplevel_new(tk, APP, APP, 200, 150);
   tk_wait_states(tk, APP, FOCUS, FOCUS, "a new window has the focus");

   _test_shifted_key();
   _test_binding();
   _test_queued_keys();
   _test_repeated_press();
   _test_lock_from_another_path();
   _test_unknown_keycode();

   tk_toplevel_del(top);
   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
