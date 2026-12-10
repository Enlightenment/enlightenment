/* What the tests of the screen capture protocols share: the screen_capture
 * privilege a .desktop file grants, and a client of
 * ext_foreign_toplevel_list_v1 that keeps what the compositor announced. A
 * wait is a round trip through the compositor's main loop, repeated until
 * the state wanted is reached, and fails after tk_wait_seconds(). */
#ifndef E_WL_CAPTUREKIT_H
#define E_WL_CAPTUREKIT_H

#include <stdio.h>
#include <string.h>

#include "e_wl_testkit.h"
#include "ext-foreign-toplevel-list-v1-client-protocol.h"

#define CK_PRIVILEGE "screen_capture;"

/* Grants screen_capture to this program. The files are read for every
 * connection, so it must run before tk_connect(). */
static void
ck_privilege_grant(const char *name)
{
   tk_privileges_file(name, NULL, CK_PRIVILEGE);
}

typedef struct
{
   struct ext_foreign_toplevel_handle_v1 *handle;
   char title[128], app_id[128], identifier[64];
   int closed, done;
} Ck_Toplevel;

typedef struct
{
   Tk *tk;
   struct ext_foreign_toplevel_list_v1 *list;
   Ck_Toplevel tops[TK_MAX_CLIENTS];
   int count;
   int finished;
} Ck_List;

static void
_ck_handle_closed(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)))
{
   Ck_Toplevel *t = data;

   t->closed = 1;
}

static void
_ck_handle_done(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)))
{
   Ck_Toplevel *t = data;

   t->done++;
}

static void
_ck_handle_title(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                 const char *title)
{
   Ck_Toplevel *t = data;

   snprintf(t->title, sizeof(t->title), "%s", title);
}

static void
_ck_handle_app_id(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                  const char *app_id)
{
   Ck_Toplevel *t = data;

   snprintf(t->app_id, sizeof(t->app_id), "%s", app_id);
}

static void
_ck_handle_identifier(void *data, struct ext_foreign_toplevel_handle_v1 *h __attribute__((unused)),
                      const char *identifier)
{
   Ck_Toplevel *t = data;

   snprintf(t->identifier, sizeof(t->identifier), "%s", identifier);
}

static const struct ext_foreign_toplevel_handle_v1_listener _ck_handle_listener =
{
   .closed = _ck_handle_closed,
   .done = _ck_handle_done,
   .title = _ck_handle_title,
   .app_id = _ck_handle_app_id,
   .identifier = _ck_handle_identifier
};

static void
_ck_list_toplevel(void *data, struct ext_foreign_toplevel_list_v1 *list __attribute__((unused)),
                  struct ext_foreign_toplevel_handle_v1 *handle)
{
   Ck_List *l = data;
   Ck_Toplevel *t;

   if (l->count >= TK_MAX_CLIENTS) tk_fail(l->tk, "too many toplevels announced");
   t = &l->tops[l->count++];
   t->handle = handle;
   ext_foreign_toplevel_handle_v1_add_listener(handle, &_ck_handle_listener, t);
}

static void
_ck_list_finished(void *data, struct ext_foreign_toplevel_list_v1 *list __attribute__((unused)))
{
   Ck_List *l = data;

   l->finished = 1;
}

static const struct ext_foreign_toplevel_list_v1_listener _ck_list_listener =
{
   .toplevel = _ck_list_toplevel,
   .finished = _ck_list_finished
};

/* Binds the list, which fails the test if the compositor does not
 * advertise it to this client. */
static inline void
ck_list_init(Ck_List *l, Tk *tk)
{
   memset(l, 0, sizeof(*l));
   l->tk = tk;
   l->list = tk_bind(tk, &ext_foreign_toplevel_list_v1_interface, 1);
   if (!l->list) tk_fail(tk, "no ext_foreign_toplevel_list_v1");
   ext_foreign_toplevel_list_v1_add_listener(l->list, &_ck_list_listener, l);
}

/* Until a toplevel with this app_id has had done. */
static inline Ck_Toplevel *
ck_list_wait(Ck_List *l, const char *app_id)
{
   double end = tk_now() + tk_wait_seconds();
   int i;

   for (;;)
     {
        tk_sync(l->tk);
        for (i = 0; i < l->count; i++)
          if (l->tops[i].done && (!strcmp(l->tops[i].app_id, app_id)))
            return &l->tops[i];
        if (tk_now() > end)
          tk_fail(l->tk, "no toplevel of app_id %s announced after %d seconds",
                  app_id, tk_wait_seconds());
     }
}

#endif
