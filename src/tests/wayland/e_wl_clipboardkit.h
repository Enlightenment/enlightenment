/* What the tests of the clipboard seam share: a client with a data device and
 * a keyboard, its sources and offers, and the module side of the seam as
 * wl_test events. Nothing waits on a timer: a wait is a round trip through
 * the compositor's main loop, repeated until the state wanted is reached, and
 * fails after TK_WAIT_SECONDS. */
#ifndef E_WL_CLIPBOARDKIT_H
#define E_WL_CLIPBOARDKIT_H

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <linux/input-event-codes.h>

#include "e_wl_testkit.h"
#include "xdg-activation-v1-client-protocol.h"

#define CB_WL_TEST_VERSION 17
#define CB_FOCUS WL_TEST_CLIENT_STATE_FOCUSED
#define CB_TYPES_MAX 256

/* A wl_data_offer and the types it announced, in order, space separated. */
typedef struct
{
   struct wl_data_offer *offer;
   char types[CB_TYPES_MAX];
} Cb_Offer;

/* What the module side told this connection. */
typedef struct
{
   int cancelled;
   int changes;
   char changed_types[CB_TYPES_MAX];
   unsigned int changed_owner; /* as selection_changed.offer says */
   int served;
   int answers;
   char mime_type[CB_TYPES_MAX];
   unsigned int ok, length, checksum;
   char data[1025];
} Cb_Module;

typedef struct
{
   Tk *tk;
   struct wl_test *tester;
   Cb_Module module;
   /* Only for a client with a window. */
   Tk_Toplevel *top;
   const char *app_id;
   struct xdg_activation_v1 *activation;
   struct wl_data_device_manager *manager;
   struct wl_data_device *device;
   Cb_Offer *offer; /* the selection, NULL if none */
   int selections;
   uint32_t key_serial;
} Cb_Peer;

/* A client's own source. It writes its data when asked, or, held, keeps
 * every fd it is given open and never writes. */
typedef struct
{
   struct wl_data_source *source;
   const char *data;
   size_t length;
   int sends, cancels;
   int held;
   int held_fds[4];
   int held_count;
} Cb_Source;

static inline unsigned int
cb_fnv1a(const void *data, size_t length)
{
   const unsigned char *p = data;
   unsigned int hash = 2166136261u;
   size_t i;

   for (i = 0; i < length; i++)
     hash = (hash ^ p[i]) * 16777619u;
   return hash;
}

/* A payload that shows where a byte went missing or came twice. */
static inline char *
cb_pattern(size_t length)
{
   char *data = malloc(length + 1);
   size_t i;

   for (i = 0; i < length; i++)
     data[i] = 'a' + ((i * 7 + (i / 26)) % 26);
   data[length] = 0;
   return data;
}

static inline void
_cb_data_offer_offer(void *data, struct wl_data_offer *o __attribute__((unused)), const char *mime)
{
   Cb_Offer *offer = data;
   size_t len = strlen(offer->types);

   snprintf(offer->types + len, sizeof(offer->types) - len, "%s%s", len ? " " : "", mime);
}

static inline void
_cb_data_offer_source_actions(void *d __attribute__((unused)), struct wl_data_offer *o __attribute__((unused)), uint32_t a __attribute__((unused)))
{
}

static inline void
_cb_data_offer_action(void *d __attribute__((unused)), struct wl_data_offer *o __attribute__((unused)), uint32_t a __attribute__((unused)))
{
}

static const struct wl_data_offer_listener _cb_data_offer_listener =
{
   _cb_data_offer_offer,
   _cb_data_offer_source_actions,
   _cb_data_offer_action
};

static inline void
_cb_device_data_offer(void *d __attribute__((unused)), struct wl_data_device *dd __attribute__((unused)), struct wl_data_offer *offer)
{
   Cb_Offer *o = calloc(1, sizeof(*o));

   o->offer = offer;
   wl_data_offer_add_listener(offer, &_cb_data_offer_listener, o);
}

static inline void
_cb_device_enter(void *d __attribute__((unused)), struct wl_data_device *dd __attribute__((unused)), uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)), wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)), struct wl_data_offer *o __attribute__((unused)))
{
}

static inline void
_cb_device_leave(void *d __attribute__((unused)), struct wl_data_device *dd __attribute__((unused)))
{
}

static inline void
_cb_device_motion(void *d __attribute__((unused)), struct wl_data_device *dd __attribute__((unused)), uint32_t t __attribute__((unused)), wl_fixed_t x __attribute__((unused)), wl_fixed_t y __attribute__((unused)))
{
}

static inline void
_cb_device_drop(void *d __attribute__((unused)), struct wl_data_device *dd __attribute__((unused)))
{
}

static inline void
_cb_device_selection(void *data, struct wl_data_device *dd __attribute__((unused)), struct wl_data_offer *offer)
{
   Cb_Peer *p = data;

   /* An offer that is replaced is kept: a test may read through it. */
   p->offer = offer ? wl_data_offer_get_user_data(offer) : NULL;
   p->selections++;
}

static const struct wl_data_device_listener _cb_device_listener =
{
   _cb_device_data_offer,
   _cb_device_enter,
   _cb_device_leave,
   _cb_device_motion,
   _cb_device_drop,
   _cb_device_selection
};

static inline void
_cb_keyboard_keymap(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)), uint32_t format __attribute__((unused)), int32_t fd, uint32_t size __attribute__((unused)))
{
   close(fd);
}

static inline void
_cb_keyboard_enter(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)), uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)), struct wl_array *keys __attribute__((unused)))
{
}

static inline void
_cb_keyboard_leave(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)), uint32_t serial __attribute__((unused)), struct wl_surface *s __attribute__((unused)))
{
}

static inline void
_cb_keyboard_key(void *data, struct wl_keyboard *k __attribute__((unused)), uint32_t serial, uint32_t time __attribute__((unused)), uint32_t key __attribute__((unused)), uint32_t state __attribute__((unused)))
{
   Cb_Peer *p = data;

   p->key_serial = serial;
}

static inline void
_cb_keyboard_modifiers(void *d __attribute__((unused)), struct wl_keyboard *k __attribute__((unused)), uint32_t serial __attribute__((unused)), uint32_t dep __attribute__((unused)), uint32_t lat __attribute__((unused)), uint32_t lock __attribute__((unused)), uint32_t group __attribute__((unused)))
{
}

static const struct wl_keyboard_listener _cb_keyboard_listener =
{
   _cb_keyboard_keymap,
   _cb_keyboard_enter,
   _cb_keyboard_leave,
   _cb_keyboard_key,
   _cb_keyboard_modifiers
};

static inline void
_cb_test_selection_offer_cancelled(void *data, struct wl_test *t __attribute__((unused)))
{
   Cb_Peer *p = data;

   p->module.cancelled++;
}

static inline void
_cb_test_selection_changed(void *data, struct wl_test *t __attribute__((unused)), const char *mime_types, uint32_t from_module)
{
   Cb_Peer *p = data;

   p->module.changes++;
   snprintf(p->module.changed_types, sizeof(p->module.changed_types), "%s", mime_types);
   p->module.changed_owner = from_module;
}

static inline void
_cb_test_selection_served(void *data, struct wl_test *t __attribute__((unused)), const char *mime_type __attribute__((unused)))
{
   Cb_Peer *p = data;

   p->module.served++;
}

static inline void
_cb_test_selection_data(void *data, struct wl_test *t __attribute__((unused)), const char *mime_type, uint32_t ok, uint32_t length, uint32_t checksum, const char *text)
{
   Cb_Peer *p = data;

   p->module.answers++;
   snprintf(p->module.mime_type, sizeof(p->module.mime_type), "%s", mime_type);
   p->module.ok = ok;
   p->module.length = length;
   p->module.checksum = checksum;
   snprintf(p->module.data, sizeof(p->module.data), "%s", text);
}

/* Only the events of the clipboard seam: the rest are never asked for on
 * this binding. */
static const struct wl_test_listener _cb_test_listener =
{
   .selection_offer_cancelled = _cb_test_selection_offer_cancelled,
   .selection_changed = _cb_test_selection_changed,
   .selection_served = _cb_test_selection_served,
   .selection_data = _cb_test_selection_data,
};

static inline void
_cb_listen_to_module(Cb_Peer *p)
{
   p->tester = tk_bind(p->tk, &wl_test_interface, CB_WL_TEST_VERSION);
   if (!p->tester) tk_fail(p->tk, "no wl_test version %d", CB_WL_TEST_VERSION);
   wl_test_add_listener(p->tester, &_cb_test_listener, p);
}

/* A connection with no window, to drive the module side from. */
static inline void
cb_driver_new(Cb_Peer *p, const char *prog)
{
   memset(p, 0, sizeof(*p));
   p->tk = tk_connect(prog);
   _cb_listen_to_module(p);
}

/* A client with a window, a keyboard (E only tells a client it has the
 * focus through its wl_keyboard) and a data device. */
static inline void
cb_peer_new(Cb_Peer *p, const char *prog, const char *app_id)
{
   struct wl_seat *seat;

   memset(p, 0, sizeof(*p));
   p->tk = tk_connect(prog);
   p->app_id = app_id;
   p->top = tk_toplevel_new(p->tk, app_id, app_id, 200, 150);
   p->activation = tk_bind(p->tk, &xdg_activation_v1_interface, 1);
   p->manager = tk_bind(p->tk, &wl_data_device_manager_interface, 3);
   seat = tk_bind(p->tk, &wl_seat_interface, 1);
   if ((!p->activation) || (!p->manager) || (!seat)) tk_fail(p->tk, "missing global");
   wl_keyboard_add_listener(wl_seat_get_keyboard(seat), &_cb_keyboard_listener, p);
   p->device = wl_data_device_manager_get_data_device(p->manager, seat);
   wl_data_device_add_listener(p->device, &_cb_device_listener, p);
   _cb_listen_to_module(p);
   tk_sync(p->tk);
}

/* Round trips until *value reaches want. */
static inline void
cb_wait_int(Cb_Peer *p, const int *value, int want, const char *what)
{
   double deadline = tk_now() + tk_wait_seconds();

   while (*value < want)
     {
        if (tk_now() > deadline) tk_fail(p->tk, "%s: %d, wanted %d", what, *value, want);
        tk_sync(p->tk);
     }
}

/* A key press and release, which gives the focused client a serial newer
 * than anything E has handed out so far, as a user copying would. */
static inline uint32_t
cb_serial_fresh(Cb_Peer *p)
{
   uint32_t before = p->key_serial;
   double deadline = tk_now() + tk_wait_seconds();

   wl_test_key_code(p->tester, KEY_LEFTSHIFT, 1);
   wl_test_key_code(p->tester, KEY_LEFTSHIFT, 0);
   while (p->key_serial == before)
     {
        if (tk_now() > deadline) tk_fail(p->tk, "no key event, is the client focused?");
        tk_sync(p->tk);
     }
   tk_settle(p->tk);
   return p->key_serial;
}

static inline void
_cb_source_target(void *d __attribute__((unused)), struct wl_data_source *s __attribute__((unused)), const char *m __attribute__((unused)))
{
}

static inline void
_cb_source_send(void *data, struct wl_data_source *s __attribute__((unused)), const char *mime __attribute__((unused)), int32_t fd)
{
   Cb_Source *src = data;
   size_t done = 0;
   ssize_t n;

   src->sends++;
   if (src->held)
     {
        if (src->held_count < 4) src->held_fds[src->held_count++] = fd;
        else close(fd);
        return;
     }
   while (done < src->length)
     {
        n = write(fd, src->data + done, src->length - done);
        if (n < 0)
          {
             if (errno == EINTR) continue;
             break;
          }
        done += n;
     }
   close(fd);
}

static inline void
_cb_source_cancelled(void *data, struct wl_data_source *s __attribute__((unused)))
{
   Cb_Source *src = data;

   src->cancels++;
}

static inline void
_cb_source_dnd_drop_performed(void *d __attribute__((unused)), struct wl_data_source *s __attribute__((unused)))
{
}

static inline void
_cb_source_dnd_finished(void *d __attribute__((unused)), struct wl_data_source *s __attribute__((unused)))
{
}

static inline void
_cb_source_action(void *d __attribute__((unused)), struct wl_data_source *s __attribute__((unused)), uint32_t a __attribute__((unused)))
{
}

static const struct wl_data_source_listener _cb_source_listener =
{
   _cb_source_target,
   _cb_source_send,
   _cb_source_cancelled,
   _cb_source_dnd_drop_performed,
   _cb_source_dnd_finished,
   _cb_source_action
};

/* The client copies: a source offering these types, set as the selection
 * with a serial from a key it just got. */
static inline void
cb_copy(Cb_Peer *p, Cb_Source *src, const char *const *types, int count, const char *data, size_t length, int held)
{
   uint32_t serial = cb_serial_fresh(p);
   int i;

   memset(src, 0, sizeof(*src));
   src->data = data;
   src->length = length;
   src->held = held;
   src->source = wl_data_device_manager_create_data_source(p->manager);
   wl_data_source_add_listener(src->source, &_cb_source_listener, src);
   for (i = 0; i < count; i++)
     wl_data_source_offer(src->source, types[i]);
   wl_data_device_set_selection(p->device, src->source, serial);
   tk_sync(p->tk);
}

/* Ask for the data through an offer, without reading it: the read end. */
static inline int
cb_receive_start(Cb_Peer *p, struct wl_data_offer *offer, const char *mime)
{
   int fds[2];

   if (pipe(fds)) tk_fail(p->tk, "pipe");
   wl_data_offer_receive(offer, mime, fds[1]);
   wl_display_flush(tk_display(p->tk));
   close(fds[1]);
   return fds[0];
}

/* Read until the owner closes its end. Returns what came, malloc'd and NUL
 * terminated. */
static inline char *
cb_receive_finish(Cb_Peer *p, int fd, size_t *length)
{
   double deadline = tk_now() + tk_wait_seconds();
   size_t size = 0, alloc = 4096;
   char *data = malloc(alloc);
   ssize_t n;

   for (;;)
     {
        struct pollfd pfd = { fd, POLLIN, 0 };

        if (tk_now() > deadline) tk_fail(p->tk, "the data did not end");
        if (poll(&pfd, 1, 100) <= 0) continue;
        if (size + 4096 + 1 > alloc)
          {
             alloc *= 2;
             data = realloc(data, alloc);
          }
        n = read(fd, data + size, alloc - size - 1);
        if (n < 0)
          {
             if (errno == EINTR) continue;
             tk_fail(p->tk, "read: %s", strerror(errno));
          }
        if (!n) break;
        size += n;
     }
   close(fd);
   data[size] = 0;
   *length = size;
   return data;
}

static inline char *
cb_receive(Cb_Peer *p, struct wl_data_offer *offer, const char *mime, size_t *length)
{
   return cb_receive_finish(p, cb_receive_start(p, offer, mime), length);
}

/* The module reads the clipboard, and the answer is awaited. An owner that
 * is a client has to dispatch the request for the data meanwhile: see
 * cb_wait_int. */
static inline void
cb_module_read(Cb_Peer *driver, const char *mime)
{
   int answers = driver->module.answers;

   wl_test_selection_read(driver->tester, mime);
   cb_wait_int(driver, &driver->module.answers, answers + 1, "the module's read");
}

static inline void
_cb_token_done(void *data, struct xdg_activation_token_v1 *o __attribute__((unused)), const char *token)
{
   snprintf(data, 64, "%s", token);
}

static const struct xdg_activation_token_v1_listener _cb_token_listener =
{
   _cb_token_done
};

/* Hand the focus from one client to the other, and let both hear of it. */
static inline void
cb_focus(Cb_Peer *from, Cb_Peer *to)
{
   struct xdg_activation_token_v1 *obj;
   char token[64] = "";

   obj = xdg_activation_v1_get_activation_token(from->activation);
   xdg_activation_token_v1_add_listener(obj, &_cb_token_listener, token);
   xdg_activation_token_v1_commit(obj);
   tk_sync(from->tk);
   xdg_activation_token_v1_destroy(obj);
   xdg_activation_v1_activate(to->activation, token, tk_toplevel_surface(to->top));
   tk_settle(to->tk);
   tk_wait_states(to->tk, to->app_id, CB_FOCUS, CB_FOCUS, "the focus moved");
   tk_wait_states(from->tk, from->app_id, CB_FOCUS, 0, "the focus left");
   tk_sync(from->tk);
   tk_sync(to->tk);
}

#endif
