/* ext_foreign_toplevel_list_v1: the toplevels E maps, for clients granted
 * screen_capture (see e_comp_wl_privileges.c).
 *
 * A toplevel is the E_Client of an xdg_toplevel or of Xwayland that has a
 * buffer: not an internal window, an override-redirect one, a subsurface or
 * a popup. It is announced when it maps and closed when it unmaps or is
 * deleted. Mapped again, it is a new toplevel with a new identifier.
 *
 * Nothing is kept until the first list is bound: the commit of a surface
 * costs nothing here for a compositor that nobody lists the toplevels of.
 * The first bind makes the toplevels of the clients that are mapped then. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_toplevel_list.h"
#include "e_comp_wl_capture.h"
#include "ext-foreign-toplevel-list-v1-server-protocol.h"

typedef struct
{
   E_Client *ec;
   char identifier[24];
   Eina_Stringshare *title, *app_id;
   /* The ext_foreign_toplevel_handle_v1 resources, whose user data is this
    * toplevel until it is closed. */
   Eina_List *handles;
} Toplevel;

static struct wl_global *_global = NULL;
/* The lists that have not been sent stop, as resources. */
static Eina_List *_lists = NULL;
/* The toplevels announced, by E_Client, so that the check made at every
 * commit of every surface costs one lookup. */
static Eina_Hash *_toplevels = NULL;
static unsigned int _identifier_count = 0;
/* A list was bound once, and the toplevels are kept up to date. */
static Eina_Bool _built = EINA_FALSE;
static E_Client_Hook *_hook_del = NULL;
static Ecore_Event_Handler *_property_handler = NULL;

static Eina_Bool
_e_comp_wl_toplevel_list_listable(const E_Client *ec)
{
   if (e_object_is_del(E_OBJECT(ec)) || (!ec->comp_data)) return EINA_FALSE;
   if (!ec->comp_data->mapped) return EINA_FALSE;
   if (ec->internal || ec->override || ec->comp_data->sub.data) return EINA_FALSE;
   if ((!ec->comp_data->is_xdg_surface) && (!e_client_has_xwindow(ec))) return EINA_FALSE;
   return !e_client_util_is_popup(ec);
}

static void
_e_comp_wl_toplevel_list_handle_destroy_cb(struct wl_resource *handle)
{
   Toplevel *top = wl_resource_get_user_data(handle);

   if (top) top->handles = eina_list_remove(top->handles, handle);
}

static void
_e_comp_wl_toplevel_list_handle_cb_destroy(struct wl_client *client EINA_UNUSED,
                                           struct wl_resource *handle)
{
   wl_resource_destroy(handle);
}

static const struct ext_foreign_toplevel_handle_v1_interface _handle_interface =
{
   _e_comp_wl_toplevel_list_handle_cb_destroy
};

static void
_e_comp_wl_toplevel_list_handle_send(struct wl_resource *list, Toplevel *top)
{
   struct wl_resource *handle;

   handle = wl_resource_create(wl_resource_get_client(list),
                               &ext_foreign_toplevel_handle_v1_interface,
                               wl_resource_get_version(list), 0);
   if (!handle)
     {
        wl_client_post_no_memory(wl_resource_get_client(list));
        return;
     }
   wl_resource_set_implementation(handle, &_handle_interface, top,
                                  _e_comp_wl_toplevel_list_handle_destroy_cb);
   top->handles = eina_list_append(top->handles, handle);

   ext_foreign_toplevel_list_v1_send_toplevel(list, handle);
   ext_foreign_toplevel_handle_v1_send_identifier(handle, top->identifier);
   ext_foreign_toplevel_handle_v1_send_title(handle, top->title);
   ext_foreign_toplevel_handle_v1_send_app_id(handle, top->app_id);
   ext_foreign_toplevel_handle_v1_send_done(handle);
}

static void
_e_comp_wl_toplevel_list_announce(E_Client *ec)
{
   Toplevel *top;
   Eina_List *l;
   struct wl_resource *list;

   top = E_NEW(Toplevel, 1);
   if (!top)
     {
        ERR("no memory to announce toplevel %p", ec);
        return;
     }
   top->ec = ec;
   snprintf(top->identifier, sizeof(top->identifier), "e-%u", ++_identifier_count);
   top->title = eina_stringshare_add(e_client_util_name_get(ec) ?: "");
   top->app_id = eina_stringshare_add(ec->icccm.class ?: "");
   eina_hash_add(_toplevels, &ec, top);

   EINA_LIST_FOREACH(_lists, l, list)
     _e_comp_wl_toplevel_list_handle_send(list, top);
}

static void
_e_comp_wl_toplevel_list_close(Toplevel *top)
{
   struct wl_resource *handle;

   e_comp_wl_capture_window_closed(top->ec);
   eina_hash_del_by_key(_toplevels, &top->ec);
   EINA_LIST_FREE(top->handles, handle)
     {
        wl_resource_set_user_data(handle, NULL);
        ext_foreign_toplevel_handle_v1_send_closed(handle);
     }
   eina_stringshare_del(top->title);
   eina_stringshare_del(top->app_id);
   free(top);
}

static void
_e_comp_wl_toplevel_list_refresh(Toplevel *top)
{
   Eina_List *l;
   struct wl_resource *handle;
   const char *title_now = e_client_util_name_get(top->ec) ?: "";
   const char *app_id_now = top->ec->icccm.class ?: "";
   Eina_Bool title, app_id;

   title = !eina_streq(top->title, title_now);
   app_id = !eina_streq(top->app_id, app_id_now);
   if ((!title) && (!app_id)) return;
   if (title) eina_stringshare_replace(&top->title, title_now);
   if (app_id) eina_stringshare_replace(&top->app_id, app_id_now);

   EINA_LIST_FOREACH(top->handles, l, handle)
     {
        if (title) ext_foreign_toplevel_handle_v1_send_title(handle, top->title);
        if (app_id) ext_foreign_toplevel_handle_v1_send_app_id(handle, top->app_id);
        ext_foreign_toplevel_handle_v1_send_done(handle);
     }
}

EINTERN void
e_comp_wl_toplevel_list_client_update(E_Client *ec)
{
   Toplevel *top;

   if ((!_global) || (!_built)) return;
   top = eina_hash_find(_toplevels, &ec);
   if (!_e_comp_wl_toplevel_list_listable(ec))
     {
        if (top) _e_comp_wl_toplevel_list_close(top);
     }
   else if (top) _e_comp_wl_toplevel_list_refresh(top);
   else _e_comp_wl_toplevel_list_announce(ec);
}

static void
_e_comp_wl_toplevel_list_hook_del(void *data EINA_UNUSED, E_Client *ec)
{
   Toplevel *top = eina_hash_find(_toplevels, &ec);

   if (top) _e_comp_wl_toplevel_list_close(top);
}

static Eina_Bool
_e_comp_wl_toplevel_list_property(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   E_Event_Client_Property *ev = event;

   e_comp_wl_toplevel_list_client_update(ev->ec);
   return ECORE_CALLBACK_PASS_ON;
}

static void
_e_comp_wl_toplevel_list_cb_stop(struct wl_client *client EINA_UNUSED,
                                 struct wl_resource *list)
{
   if (!eina_list_data_find(_lists, list)) return;
   _lists = eina_list_remove(_lists, list);
   ext_foreign_toplevel_list_v1_send_finished(list);
}

static void
_e_comp_wl_toplevel_list_cb_destroy(struct wl_client *client EINA_UNUSED,
                                    struct wl_resource *list)
{
   wl_resource_destroy(list);
}

static const struct ext_foreign_toplevel_list_v1_interface _list_interface =
{
   _e_comp_wl_toplevel_list_cb_stop,
   _e_comp_wl_toplevel_list_cb_destroy
};

static void
_e_comp_wl_toplevel_list_destroy_cb(struct wl_resource *list)
{
   _lists = eina_list_remove(_lists, list);
}

static void
_e_comp_wl_toplevel_list_bind(struct wl_client *client, void *data EINA_UNUSED,
                              uint32_t version, uint32_t id)
{
   struct wl_resource *list;
   Eina_Iterator *it;
   Toplevel *top;

   list = wl_resource_create(client, &ext_foreign_toplevel_list_v1_interface, version, id);
   if (!list)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(list, &_list_interface, NULL,
                                  _e_comp_wl_toplevel_list_destroy_cb);
   if (!_built)
     {
        E_Client *ec;

        _built = EINA_TRUE;
        E_CLIENT_FOREACH(ec)
          if (_e_comp_wl_toplevel_list_listable(ec)) _e_comp_wl_toplevel_list_announce(ec);
     }
   _lists = eina_list_append(_lists, list);

   it = eina_hash_iterator_data_new(_toplevels);
   EINA_ITERATOR_FOREACH(it, top)
     _e_comp_wl_toplevel_list_handle_send(list, top);
   eina_iterator_free(it);
}

EINTERN E_Client *
e_comp_wl_toplevel_list_handle_client_get(struct wl_resource *handle)
{
   Toplevel *top = wl_resource_get_user_data(handle);

   return top ? top->ec : NULL;
}

EINTERN Eina_Bool
e_comp_wl_toplevel_list_init(void)
{
   _global = wl_global_create(e_comp_wl->wl.disp, &ext_foreign_toplevel_list_v1_interface, 1,
                              NULL, _e_comp_wl_toplevel_list_bind);
   if (!_global)
     {
        ERR("Could not add ext_foreign_toplevel_list_v1 to wayland globals");
        return EINA_FALSE;
     }
   _toplevels = eina_hash_pointer_new(NULL);
   _hook_del = e_client_hook_add(E_CLIENT_HOOK_DEL, _e_comp_wl_toplevel_list_hook_del, NULL);
   _property_handler = ecore_event_handler_add(E_EVENT_CLIENT_PROPERTY,
                                               _e_comp_wl_toplevel_list_property, NULL);
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_toplevel_list_shutdown(void)
{
   if (!_global) return;
   while (eina_hash_population(_toplevels))
     {
        Eina_Iterator *it = eina_hash_iterator_data_new(_toplevels);
        Toplevel *top = NULL;

        if (!eina_iterator_next(it, (void **)&top)) top = NULL;
        eina_iterator_free(it);
        if (!top) break;
        _e_comp_wl_toplevel_list_close(top);
     }
   eina_hash_free(_toplevels);
   _toplevels = NULL;
   _built = EINA_FALSE;
   wl_global_destroy(_global);
   _global = NULL;
   e_client_hook_del(_hook_del);
   _hook_del = NULL;
   ecore_event_handler_del(_property_handler);
   _property_handler = NULL;
   _lists = eina_list_free(_lists);
}
