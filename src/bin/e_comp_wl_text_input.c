/* zwp_text_input_v3 (the application side) and zwp_input_method_v2 (the
 * input method side). Neither client can see the other, so the compositor
 * relays between them: each side's requests are double-buffered and only the
 * state latched by its commit is forwarded, followed by the done event that
 * applies it.
 *
 * Text-input focus follows keyboard focus: e_comp_wl.c calls
 * e_comp_wl_text_input_focus_set/unset where it resolves the surface
 * wl_keyboard enters. */
#define E_COMP_WL
#include "e.h"
#include "text-input-unstable-v3-server-protocol.h"
#include "input-method-unstable-v2-server-protocol.h"
#include "virtual-keyboard-unstable-v1-server-protocol.h"

typedef struct
{
   Eina_Bool enabled;
   /* NULL until set: "does not support surrounding text" is not "" */
   char *surrounding;
   int32_t cursor, anchor;
   uint32_t change_cause;
   Eina_Bool change_cause_set;
   uint32_t content_hint, content_purpose;
   Eina_Bool content_set;
   /* in the focused surface's coordinates */
   int32_t cursor_x, cursor_y, cursor_w, cursor_h;
} Text_Input_State;

typedef struct
{
   struct wl_resource *res;
   Text_Input_State pending, current;
   /* the number of commit requests, echoed in every done event */
   uint32_t serial;
   Eina_Bool entered;
} Text_Input;

typedef struct
{
   struct wl_resource *res;
   struct wl_resource *grab;
   /* a second input method on the seat is sent unavailable and ignored */
   Eina_Bool inert;
   Eina_List *popups;
   struct
   {
      char *preedit;
      int32_t preedit_begin, preedit_end;
      Eina_Bool preedit_set;
      char *commit;
      Eina_Bool commit_set;
      uint32_t delete_before, delete_after;
      Eina_Bool delete_set;
   } pending;
} Input_Method;

static struct wl_global *_text_input_manager_global;
static struct wl_global *_input_method_manager_global;
static struct wl_global *_virtual_keyboard_manager_global;
static Eina_List *_text_inputs;
/* E has one seat, so there is at most one input method and one enabled
 * text input. */
static Input_Method *_input_method;
static Text_Input *_active_ti;
static struct wl_resource *_focus_surface;
static struct wl_client *_focus_client;
static struct wl_listener _focus_surface_destroy;
/* The keys the grab took, by evdev code, of which there are 0x300: their
 * release goes where their press went. */
static Eina_Bool _grabbed_keys[0x300];

static void
_e_text_input_state_reset(Text_Input_State *st)
{
   free(st->surrounding);
   memset(st, 0, sizeof(*st));
   st->change_cause = ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD;
}

static void
_e_text_input_state_copy(Text_Input_State *dst, const Text_Input_State *src)
{
   char *surrounding = src->surrounding ? strdup(src->surrounding) : NULL;

   free(dst->surrounding);
   *dst = *src;
   dst->surrounding = surrounding;
}

static void
_e_input_method_pending_clear(Input_Method *im)
{
   free(im->pending.preedit);
   free(im->pending.commit);
   memset(&im->pending, 0, sizeof(im->pending));
}

static Input_Method *
_e_input_method_get(void)
{
   if ((!_input_method) || _input_method->inert) return NULL;
   return _input_method;
}

/* Only what the client has set is sent: an input method may take a missing
 * surrounding_text before the first done to mean the field cannot give it. */
static void
_e_input_method_state_send(Input_Method *im, Text_Input *ti)
{
   if (ti->current.surrounding)
     zwp_input_method_v2_send_surrounding_text(im->res, ti->current.surrounding,
                                               ti->current.cursor,
                                               ti->current.anchor);
   if (ti->current.change_cause_set)
     zwp_input_method_v2_send_text_change_cause(im->res,
                                                ti->current.change_cause);
   if (ti->current.content_set)
     zwp_input_method_v2_send_content_type(im->res, ti->current.content_hint,
                                           ti->current.content_purpose);
   zwp_input_method_v2_send_done(im->res);
}

static void _e_input_popups_update(Input_Method *im);

static void
_e_input_method_activate(Input_Method *im, Text_Input *ti)
{
   zwp_input_method_v2_send_activate(im->res);
   _e_input_method_pending_clear(im);
   _e_input_method_state_send(im, ti);
   _e_input_popups_update(im);
}

static void
_e_input_method_deactivate(void)
{
   Input_Method *im = _e_input_method_get();

   if (!_active_ti) return;
   _active_ti->current.enabled = EINA_FALSE;
   _active_ti = NULL;
   if (!im) return;
   zwp_input_method_v2_send_deactivate(im->res);
   zwp_input_method_v2_send_done(im->res);
   /* text composed for this field must not reach the next one */
   _e_input_method_pending_clear(im);
   _e_input_popups_update(im);
}

static void
_e_text_input_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_text_input_cb_enable(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   _e_text_input_state_reset(&ti->pending);
   ti->pending.enabled = EINA_TRUE;
}

static void
_e_text_input_cb_disable(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   ti->pending.enabled = EINA_FALSE;
}

static void
_e_text_input_cb_surrounding_text_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *text, int32_t cursor, int32_t anchor)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   free(ti->pending.surrounding);
   ti->pending.surrounding = strdup(text);
   ti->pending.cursor = cursor;
   ti->pending.anchor = anchor;
}

static void
_e_text_input_cb_text_change_cause_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t cause)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   ti->pending.change_cause = cause;
   ti->pending.change_cause_set = EINA_TRUE;
}

static void
_e_text_input_cb_content_type_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t hint, uint32_t purpose)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   ti->pending.content_hint = hint;
   ti->pending.content_purpose = purpose;
   ti->pending.content_set = EINA_TRUE;
}

static void
_e_text_input_cb_cursor_rectangle_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t x, int32_t y, int32_t w, int32_t h)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   if (!ti->entered) return;
   ti->pending.cursor_x = x;
   ti->pending.cursor_y = y;
   ti->pending.cursor_w = w;
   ti->pending.cursor_h = h;
}

static void
_e_text_input_cb_commit(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Text_Input *ti = wl_resource_get_user_data(resource);
   Input_Method *im;
   Eina_Bool was_enabled;

   /* the serial counts every commit, even those of an unfocused object */
   ti->serial++;
   if (!ti->entered) return;
   /* only one text input may be enabled at a time */
   if (ti->pending.enabled && _active_ti && (_active_ti != ti)) return;

   was_enabled = ti->current.enabled;
   _e_text_input_state_copy(&ti->current, &ti->pending);
   /* the change cause describes one change, so it does not carry over */
   ti->pending.change_cause = ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD;
   ti->pending.change_cause_set = EINA_FALSE;

   if (ti->current.enabled)
     {
        _active_ti = ti;
        im = _e_input_method_get();
        if (!im) return;
        if (!was_enabled)
          _e_input_method_activate(im, ti);
        else
          {
             _e_input_method_state_send(im, ti);
             _e_input_popups_update(im);
          }
     }
   else if (was_enabled)
     _e_input_method_deactivate();
}

static const struct zwp_text_input_v3_interface _e_text_input_interface =
{
   _e_text_input_cb_destroy,
   _e_text_input_cb_enable,
   _e_text_input_cb_disable,
   _e_text_input_cb_surrounding_text_set,
   _e_text_input_cb_text_change_cause_set,
   _e_text_input_cb_content_type_set,
   _e_text_input_cb_cursor_rectangle_set,
   _e_text_input_cb_commit,
};

static void
_e_text_input_res_destroy(struct wl_resource *resource)
{
   Text_Input *ti = wl_resource_get_user_data(resource);

   _text_inputs = eina_list_remove(_text_inputs, ti);
   if (_active_ti == ti) _e_input_method_deactivate();
   _e_text_input_state_reset(&ti->pending);
   _e_text_input_state_reset(&ti->current);
   free(ti);
}

static void
_e_text_input_manager_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_text_input_manager_cb_text_input_get(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *seat EINA_UNUSED)
{
   Text_Input *ti;
   struct wl_resource *res;

   ti = E_NEW(Text_Input, 1);
   if (!ti)
     {
        wl_resource_post_no_memory(resource);
        return;
     }
   res = wl_resource_create(client, &zwp_text_input_v3_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        free(ti);
        wl_resource_post_no_memory(resource);
        return;
     }
   ti->res = res;
   ti->current.change_cause = ti->pending.change_cause =
     ZWP_TEXT_INPUT_V3_CHANGE_CAUSE_INPUT_METHOD;
   wl_resource_set_implementation(res, &_e_text_input_interface, ti,
                                  _e_text_input_res_destroy);
   _text_inputs = eina_list_append(_text_inputs, ti);

   /* browsers create a text input per field, long after their window got
    * the focus */
   if (_focus_client != client) return;
   ti->entered = EINA_TRUE;
   zwp_text_input_v3_send_enter(res, _focus_surface);
}

static const struct zwp_text_input_manager_v3_interface _e_text_input_manager_interface =
{
   _e_text_input_manager_cb_destroy,
   _e_text_input_manager_cb_text_input_get,
};

static void
_e_text_input_manager_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;

   res = wl_resource_create(client, &zwp_text_input_manager_v3_interface,
                            version, id);
   if (!res)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(res, &_e_text_input_manager_interface, NULL,
                                  NULL);
}

static void
_e_input_method_cb_commit_string(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *text)
{
   Input_Method *im = wl_resource_get_user_data(resource);

   if (im->inert) return;
   free(im->pending.commit);
   im->pending.commit = strdup(text);
   im->pending.commit_set = EINA_TRUE;
}

static void
_e_input_method_cb_preedit_string_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *text, int32_t cursor_begin, int32_t cursor_end)
{
   Input_Method *im = wl_resource_get_user_data(resource);

   if (im->inert) return;
   free(im->pending.preedit);
   im->pending.preedit = strdup(text);
   im->pending.preedit_begin = cursor_begin;
   im->pending.preedit_end = cursor_end;
   im->pending.preedit_set = EINA_TRUE;
}

static void
_e_input_method_cb_surrounding_text_delete(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t before_length, uint32_t after_length)
{
   Input_Method *im = wl_resource_get_user_data(resource);

   if (im->inert) return;
   im->pending.delete_before = before_length;
   im->pending.delete_after = after_length;
   im->pending.delete_set = EINA_TRUE;
}

/* The serial is not checked: a stale one means the input method answered an
 * older state of the field, and dropping its text would lose what the user
 * typed. */
static void
_e_input_method_cb_commit(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t serial EINA_UNUSED)
{
   Input_Method *im = wl_resource_get_user_data(resource);
   Text_Input *ti = _active_ti;

   if (im->inert) return;
   if (ti)
     {
        if (im->pending.preedit_set)
          zwp_text_input_v3_send_preedit_string(ti->res, im->pending.preedit,
                                                im->pending.preedit_begin,
                                                im->pending.preedit_end);
        if (im->pending.delete_set)
          zwp_text_input_v3_send_delete_surrounding_text(ti->res,
                                                         im->pending.delete_before,
                                                         im->pending.delete_after);
        if (im->pending.commit_set)
          zwp_text_input_v3_send_commit_string(ti->res, im->pending.commit);
        zwp_text_input_v3_send_done(ti->res, ti->serial);
     }
   _e_input_method_pending_clear(im);
}

static void
_e_input_method_cb_resource_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct zwp_input_popup_surface_v2_interface _e_input_popup_surface_interface =
{
   _e_input_method_cb_resource_destroy,
};

/* An input popup, the candidate list, is shown if and only if its input
 * method is active, below the text cursor, or above it when there is no room
 * below. */
typedef struct
{
   struct wl_resource *res;
   E_Client *ec;
   Input_Method *im;
} Input_Popup;

static void
_e_input_popup_place(Input_Popup *ip)
{
   E_Client *ec = ip->ec, *focus = wl_resource_get_user_data(_focus_surface);
   const Text_Input_State *st = &_active_ti->current;
   int cx, cy, x, y, zx, zy, zw, zh;
   int fscale = e_comp_wl_client_scale_get(focus);
   int pscale = e_comp_wl_client_scale_get(ec);

   /* The cursor is in the focused window's surface-local units, and the
    * rectangle goes to the popup in its own. */
   cx = focus->client.x + (st->cursor_x * fscale);
   cy = focus->client.y + (st->cursor_y * fscale);
   x = cx;
   y = cy + (st->cursor_h * fscale);
   e_zone_useful_geometry_get(focus->zone, &zx, &zy, &zw, &zh);
   if (x + ec->w > zx + zw) x = zx + zw - ec->w;
   if (x < zx) x = zx;
   if (y + ec->h > zy + zh) y = cy - ec->h;
   if (y + ec->h > zy + zh) y = zy + zh - ec->h;
   if (y < zy) y = zy;
   e_client_util_move_without_frame(ec, x, y);
   zwp_input_popup_surface_v2_send_text_input_rectangle(ip->res, (cx - x) / pscale,
                                                        (cy - y) / pscale,
                                                        (st->cursor_w * fscale) / pscale,
                                                        (st->cursor_h * fscale) / pscale);
}

static void
_e_input_popup_visible_update(Input_Popup *ip)
{
   E_Client *ec = ip->ec;

   if (e_object_is_del(E_OBJECT(ec))) return;
   if (ip->im && (ip->im == _e_input_method_get()) && _active_ti &&
       ec->comp_data->mapped)
     {
        _e_input_popup_place(ip);
        ec->visible = EINA_TRUE;
        evas_object_show(ec->frame);
        e_comp_object_damage(ec->frame, 0, 0, ec->w, ec->h);
     }
   else
     {
        ec->visible = EINA_FALSE;
        evas_object_hide(ec->frame);
     }
}

static void
_e_input_popups_update(Input_Method *im)
{
   Input_Popup *ip;
   Eina_List *l;

   EINA_LIST_FOREACH(im->popups, l, ip)
     _e_input_popup_visible_update(ip);
}

static void
_e_input_popup_shell_map(struct wl_resource *resource)
{
   Input_Popup *ip = wl_resource_get_user_data(resource);

   ip->ec->comp_data->mapped = EINA_TRUE;
   _e_input_popup_visible_update(ip);
}

static void
_e_input_popup_shell_unmap(struct wl_resource *resource)
{
   Input_Popup *ip = wl_resource_get_user_data(resource);

   ip->ec->comp_data->mapped = EINA_FALSE;
   _e_input_popup_visible_update(ip);
}

/* The client chooses its size, which moves it when it is against an edge. */
static void
_e_input_popup_shell_configure(struct wl_resource *resource, Evas_Coord x EINA_UNUSED, Evas_Coord y EINA_UNUSED, Evas_Coord w EINA_UNUSED, Evas_Coord h EINA_UNUSED)
{
   _e_input_popup_visible_update(wl_resource_get_user_data(resource));
}

static void
_e_input_popup_res_destroy(struct wl_resource *resource)
{
   Input_Popup *ip = wl_resource_get_user_data(resource);
   E_Client *ec = ip->ec;

   if (ip->im) ip->im->popups = eina_list_remove(ip->im->popups, ip);
   if (!e_object_is_del(E_OBJECT(ec)))
     {
        ec->visible = EINA_FALSE;
        evas_object_hide(ec->frame);
        ec->comp_data->mapped = EINA_FALSE;
        ec->comp_data->shell.surface = NULL;
        ec->comp_data->shell.configure = NULL;
        ec->comp_data->shell.map = NULL;
        ec->comp_data->shell.unmap = NULL;
     }
   e_object_unref(E_OBJECT(ec));
   free(ip);
}

static const struct zwp_input_method_keyboard_grab_v2_interface _e_input_method_keyboard_grab_interface =
{
   _e_input_method_cb_resource_destroy,
};

/* Like the input panel of wl_desktop_shell, a window E places but neither
 * decorates nor focuses: the focus going to it would deactivate the input
 * method, and so hide it. */
static void
_e_input_method_cb_input_popup_surface_get(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface)
{
   Input_Method *im = wl_resource_get_user_data(resource);
   E_Client *ec = wl_resource_get_user_data(surface);
   struct wl_resource *res;
   Input_Popup *ip;

   if (ec->comp_data->shell.surface)
     {
        wl_resource_post_error(resource, ZWP_INPUT_METHOD_V2_ERROR_ROLE,
                               "wl_surface already has a role");
        return;
     }
   ip = E_NEW(Input_Popup, 1);
   if (!ip)
     {
        wl_resource_post_no_memory(resource);
        return;
     }
   res = wl_resource_create(client, &zwp_input_popup_surface_v2_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        free(ip);
        wl_resource_post_no_memory(resource);
        return;
     }
   ip->res = res;
   ip->ec = ec;
   e_object_ref(E_OBJECT(ec));
   wl_resource_set_implementation(res, &_e_input_popup_surface_interface, ip,
                                  _e_input_popup_res_destroy);
   if (!im->inert)
     {
        ip->im = im;
        im->popups = eina_list_append(im->popups, ip);
     }

   EC_CHANGED(ec);
   if (!ec->new_client)
     {
        ec->new_client = EINA_TRUE;
        e_comp->new_clients++;
     }
   if (ec->ignored) e_client_unignore(ec);
   ec->borderless = EINA_TRUE;
   ec->argb = EINA_TRUE;
   ec->lock_border = EINA_TRUE;
   ec->lock_focus_in = ec->lock_focus_out = EINA_TRUE;
   ec->netwm.state.skip_taskbar = EINA_TRUE;
   ec->netwm.state.skip_pager = EINA_TRUE;
   ec->no_shape_cut = EINA_TRUE;
   ec->border_size = 0;
   ec->netwm.type = E_WINDOW_TYPE_UTILITY;
   ec->layer = E_LAYER_CLIENT_POPUP;
   evas_object_layer_set(ec->frame, E_LAYER_CLIENT_POPUP);

   ec->comp_data->shell.surface = res;
   ec->comp_data->shell.configure_send = NULL;
   ec->comp_data->shell.configure = _e_input_popup_shell_configure;
   ec->comp_data->shell.ping = NULL;
   ec->comp_data->shell.map = _e_input_popup_shell_map;
   ec->comp_data->shell.unmap = _e_input_popup_shell_unmap;
   /* A buffer committed before the role was given found no map to call. */
   if (e_pixmap_usable_get(ec->pixmap)) _e_input_popup_shell_map(res);
}

EINTERN void
e_comp_wl_text_input_keymap_send(void)
{
   Input_Method *im = _e_input_method_get();
   int fd;

   if ((!im) || (!im->grab)) return;
   fd = _e_comp_wl_input_keymap_fd_get();
   if (fd < 0) return;
   zwp_input_method_keyboard_grab_v2_send_keymap(im->grab, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                                                 fd, e_comp_wl->xkb.map_size);
   close(fd);
}

static void
_e_input_method_keyboard_grab_res_destroy(struct wl_resource *resource)
{
   Input_Method *im = wl_resource_get_user_data(resource);

   if (im && (im->grab == resource)) im->grab = NULL;
}

/* A second grab replaces the first, which then stays silent. */
static void
_e_input_method_cb_keyboard_grab(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
   Input_Method *im = wl_resource_get_user_data(resource);
   struct wl_resource *res;

   res = wl_resource_create(client, &zwp_input_method_keyboard_grab_v2_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(res, &_e_input_method_keyboard_grab_interface,
                                  NULL, _e_input_method_keyboard_grab_res_destroy);
   if (im->inert) return;
   if (im->grab) wl_resource_set_user_data(im->grab, NULL);
   im->grab = res;
   wl_resource_set_user_data(res, im);
   e_comp_wl_text_input_keymap_send();
   zwp_input_method_keyboard_grab_v2_send_repeat_info(res,
                                                      e_config->keyboard.repeat_rate,
                                                      e_config->keyboard.repeat_delay);
   e_comp_wl_text_input_modifiers_send();
}

static const struct zwp_input_method_v2_interface _e_input_method_interface =
{
   _e_input_method_cb_commit_string,
   _e_input_method_cb_preedit_string_set,
   _e_input_method_cb_surrounding_text_delete,
   _e_input_method_cb_commit,
   _e_input_method_cb_input_popup_surface_get,
   _e_input_method_cb_keyboard_grab,
   _e_input_method_cb_resource_destroy,
};

static void
_e_input_method_res_destroy(struct wl_resource *resource)
{
   Input_Method *im = wl_resource_get_user_data(resource);
   Input_Popup *ip;

   if (_input_method == im) _input_method = NULL;
   if (im->grab) wl_resource_set_user_data(im->grab, NULL);
   EINA_LIST_FREE(im->popups, ip)
     {
        ip->im = NULL;
        _e_input_popup_visible_update(ip);
     }
   _e_input_method_pending_clear(im);
   free(im);
}

static void
_e_input_method_manager_cb_input_method_get(struct wl_client *client, struct wl_resource *resource, struct wl_resource *seat EINA_UNUSED, uint32_t id)
{
   Input_Method *im;
   struct wl_resource *res;

   im = E_NEW(Input_Method, 1);
   if (!im)
     {
        wl_resource_post_no_memory(resource);
        return;
     }
   res = wl_resource_create(client, &zwp_input_method_v2_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        free(im);
        wl_resource_post_no_memory(resource);
        return;
     }
   im->res = res;
   wl_resource_set_implementation(res, &_e_input_method_interface, im,
                                  _e_input_method_res_destroy);

   /* the newcomer loses, so a second input method cannot take over the one
    * the user is typing with */
   if (_input_method)
     {
        im->inert = EINA_TRUE;
        zwp_input_method_v2_send_unavailable(res);
        return;
     }
   _input_method = im;
   if (_active_ti) _e_input_method_activate(im, _active_ti);
}

static void
_e_input_method_manager_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct zwp_input_method_manager_v2_interface _e_input_method_manager_interface =
{
   _e_input_method_manager_cb_input_method_get,
   _e_input_method_manager_cb_destroy,
};

static void
_e_input_method_manager_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;

   res = wl_resource_create(client, &zwp_input_method_manager_v2_interface,
                            version, id);
   if (!res)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(res, &_e_input_method_manager_interface, NULL,
                                  NULL);
}

/* The grab only takes keys while a text input is enabled, unlike the
 * protocol's exclusive grab of the seat's keyboard: an input method that
 * stops answering then costs the text fields, not the whole keyboard.
 * Key bindings already ran, so it cannot take them either. */
EINTERN Eina_Bool
e_comp_wl_text_input_key_grab(uint32_t keycode, Eina_Bool pressed, uint32_t timestamp)
{
   Input_Method *im = _e_input_method_get();
   uint32_t serial;

   if (keycode >= EINA_C_ARRAY_LENGTH(_grabbed_keys)) return EINA_FALSE;
   if (pressed)
     {
        if (_grabbed_keys[keycode]) return EINA_TRUE;
        if ((!im) || (!im->grab) || (!_active_ti)) return EINA_FALSE;
        _grabbed_keys[keycode] = EINA_TRUE;
     }
   else
     {
        if (!_grabbed_keys[keycode]) return EINA_FALSE;
        _grabbed_keys[keycode] = EINA_FALSE;
        if ((!im) || (!im->grab)) return EINA_TRUE;
     }

   serial = wl_display_next_serial(e_comp_wl->wl.disp);
   zwp_input_method_keyboard_grab_v2_send_key(im->grab, serial, timestamp, keycode,
                                              pressed ? WL_KEYBOARD_KEY_STATE_PRESSED :
                                              WL_KEYBOARD_KEY_STATE_RELEASED);
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_text_input_modifiers_send(void)
{
   Input_Method *im = _e_input_method_get();

   if ((!im) || (!im->grab)) return;
   zwp_input_method_keyboard_grab_v2_send_modifiers(im->grab,
                                                    wl_display_next_serial(e_comp_wl->wl.disp),
                                                    e_comp_wl->kbd.mod_depressed,
                                                    e_comp_wl->kbd.mod_latched,
                                                    e_comp_wl->kbd.mod_locked,
                                                    e_comp_wl->kbd.mod_group);
}

/* zwp_virtual_keyboard_v1 is how the input method gives back the keys it did
 * not use. They go to the focused window as if typed, without key bindings,
 * which they already went through, and without the grab they came from. */
static void
_e_virtual_keyboard_cb_keymap(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t format, int32_t fd, uint32_t size EINA_UNUSED)
{
   close(fd);
   if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1)
     {
        wl_resource_post_error(resource, ZWP_VIRTUAL_KEYBOARD_V1_ERROR_INVALID_KEYMAP_FORMAT,
                               "keymap format %u is not xkb_v1", format);
        return;
     }
   /* Not applied, as it would change what the keys of every window mean.
    * An input method sends back the keys of the keymap the grab gave it. */
   *(Eina_Bool *)wl_resource_get_user_data(resource) = EINA_TRUE;
}

static void
_e_virtual_keyboard_cb_key(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t time, uint32_t key, uint32_t state)
{
   if (!*(Eina_Bool *)wl_resource_get_user_data(resource))
     {
        wl_resource_post_error(resource, ZWP_VIRTUAL_KEYBOARD_V1_ERROR_NO_KEYMAP,
                               "key sent before a keymap");
        return;
     }
   e_comp_wl_key_inject(key, state == WL_KEYBOARD_KEY_STATE_PRESSED, time);
}

static void
_e_virtual_keyboard_cb_modifiers(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t depressed, uint32_t latched, uint32_t locked, uint32_t group)
{
   struct wl_resource *res;
   Eina_List *l;
   uint32_t serial;

   if (!*(Eina_Bool *)wl_resource_get_user_data(resource))
     {
        wl_resource_post_error(resource, ZWP_VIRTUAL_KEYBOARD_V1_ERROR_NO_KEYMAP,
                               "modifiers sent before a keymap");
        return;
     }
   serial = wl_display_next_serial(e_comp_wl->wl.disp);
   EINA_LIST_FOREACH(e_comp_wl->kbd.focused, l, res)
     wl_keyboard_send_modifiers(res, serial, depressed, latched, locked, group);
}

static const struct zwp_virtual_keyboard_v1_interface _e_virtual_keyboard_interface =
{
   _e_virtual_keyboard_cb_keymap,
   _e_virtual_keyboard_cb_key,
   _e_virtual_keyboard_cb_modifiers,
   _e_input_method_cb_resource_destroy,
};

static void
_e_virtual_keyboard_res_destroy(struct wl_resource *resource)
{
   free(wl_resource_get_user_data(resource));
}

/* The user data says whether a keymap was set. */
static void
_e_virtual_keyboard_manager_cb_create(struct wl_client *client, struct wl_resource *resource, struct wl_resource *seat EINA_UNUSED, uint32_t id)
{
   Eina_Bool *keymap_set;
   struct wl_resource *res;

   keymap_set = E_NEW(Eina_Bool, 1);
   if (!keymap_set)
     {
        wl_resource_post_no_memory(resource);
        return;
     }
   res = wl_resource_create(client, &zwp_virtual_keyboard_v1_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        free(keymap_set);
        wl_resource_post_no_memory(resource);
        return;
     }
   wl_resource_set_implementation(res, &_e_virtual_keyboard_interface, keymap_set,
                                  _e_virtual_keyboard_res_destroy);
}

static const struct zwp_virtual_keyboard_manager_v1_interface _e_virtual_keyboard_manager_interface =
{
   _e_virtual_keyboard_manager_cb_create,
};

static void
_e_virtual_keyboard_manager_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;

   res = wl_resource_create(client, &zwp_virtual_keyboard_manager_v1_interface,
                            version, id);
   if (!res)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(res, &_e_virtual_keyboard_manager_interface,
                                  NULL, NULL);
}

static void
_e_text_input_focus_leave(void)
{
   Text_Input *ti;
   Eina_List *l;

   if (!_focus_surface) return;
   wl_list_remove(&_focus_surface_destroy.link);
   if (_active_ti && (wl_resource_get_client(_active_ti->res) == _focus_client))
     _e_input_method_deactivate();

   EINA_LIST_FOREACH(_text_inputs, l, ti)
     {
        if (!ti->entered) continue;
        if (wl_resource_get_client(ti->res) != _focus_client) continue;
        ti->entered = EINA_FALSE;
        _e_text_input_state_reset(&ti->pending);
        _e_text_input_state_reset(&ti->current);
        zwp_text_input_v3_send_leave(ti->res, _focus_surface);
     }
   _focus_surface = NULL;
   _focus_client = NULL;
}

/* E's surface destructor already moves the focus away, this only makes sure
 * _focus_surface never outlives the resource. */
static void
_e_text_input_focus_surface_destroy_cb(struct wl_listener *listener EINA_UNUSED, void *data EINA_UNUSED)
{
   _e_text_input_focus_leave();
}

EINTERN void
e_comp_wl_text_input_focus_set(E_Client *ec)
{
   struct wl_resource *surface = ec->comp_data->surface;
   Text_Input *ti;
   Eina_List *l;

   if (surface == _focus_surface) return;
   _e_text_input_focus_leave();

   _focus_surface = surface;
   _focus_client = wl_resource_get_client(surface);
   wl_resource_add_destroy_listener(surface, &_focus_surface_destroy);
   EINA_LIST_FOREACH(_text_inputs, l, ti)
     {
        if (wl_resource_get_client(ti->res) != _focus_client) continue;
        ti->entered = EINA_TRUE;
        zwp_text_input_v3_send_enter(ti->res, surface);
     }
}

/* The evas focus callbacks can come in either order, so a late focus out
 * must not take away the focus another surface already got. */
EINTERN void
e_comp_wl_text_input_focus_unset(E_Client *ec)
{
   if (ec->comp_data->surface != _focus_surface) return;
   _e_text_input_focus_leave();
}

EINTERN Eina_Bool
e_comp_wl_text_input_init(void)
{
   _focus_surface_destroy.notify = _e_text_input_focus_surface_destroy_cb;
   _text_input_manager_global =
     wl_global_create(e_comp_wl->wl.disp, &zwp_text_input_manager_v3_interface,
                      1, NULL, _e_text_input_manager_cb_bind);
   if (!_text_input_manager_global)
     {
        ERR("Could not add zwp_text_input_manager_v3 to wayland globals");
        return EINA_FALSE;
     }
   _input_method_manager_global =
     wl_global_create(e_comp_wl->wl.disp,
                      &zwp_input_method_manager_v2_interface, 1, NULL,
                      _e_input_method_manager_cb_bind);
   if (!_input_method_manager_global)
     {
        ERR("Could not add zwp_input_method_manager_v2 to wayland globals");
        return EINA_FALSE;
     }
   _virtual_keyboard_manager_global =
     wl_global_create(e_comp_wl->wl.disp,
                      &zwp_virtual_keyboard_manager_v1_interface, 1, NULL,
                      _e_virtual_keyboard_manager_cb_bind);
   if (!_virtual_keyboard_manager_global)
     {
        ERR("Could not add zwp_virtual_keyboard_manager_v1 to wayland globals");
        return EINA_FALSE;
     }
   return EINA_TRUE;
}
