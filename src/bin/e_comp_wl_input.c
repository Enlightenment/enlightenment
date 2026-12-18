#define EXECUTIVE_MODE_ENABLED
#define E_COMP_WL
#include "e.h"
#include <sys/mman.h>
#ifdef HAVE_WL_DRM
#include <Ecore_Drm2.h>
#endif
#include <Efl_Canvas_Wl.h>
#include "e_comp_wl_capture.h"

E_API int E_EVENT_TEXT_INPUT_PANEL_VISIBILITY_CHANGE = -1;
static xkb_keycode_t (*_xkb_keymap_key_by_name)(void *, const char *);
static void _e_comp_wl_input_context_keymap_set(struct xkb_keymap *keymap, struct xkb_context *context);
static void _e_comp_wl_input_inject_init(void);
static void _e_comp_wl_input_inject_shutdown(void);
static void _e_comp_wl_input_inject_motion_free(void *data, void *ev);

static Eina_Hash *input_gen_modifiers;

//the following two fields are just set by e_comp_wl_input_keymap_set if it is called before e_comp_wl is valid.
//when then later init is called those two fields are used in the keymap of the e_comp_wl struct
static struct xkb_context *cached_context;
static struct xkb_keymap *cached_keymap;
static xkb_layout_index_t choosen_group;

/* what every bound seat resource was last told; -1 so the first call sends */
static int _seat_caps_sent = -1;

static enum wl_seat_capability
_e_comp_wl_input_seat_caps(void)
{
   enum wl_seat_capability caps = 0;

   if (e_comp_wl->ptr.enabled)
     caps |= WL_SEAT_CAPABILITY_POINTER;
   if (e_comp_wl->kbd.enabled)
     caps |= WL_SEAT_CAPABILITY_KEYBOARD;
   if (e_comp_wl->touch.enabled)
     caps |= WL_SEAT_CAPABILITY_TOUCH;

   return caps;
}

/* wl_seat.capabilities is only sent when the seat gains or loses a device:
 * a client may create a new wl_pointer each time it arrives. */
static void
_e_comp_wl_input_update_seat_caps(void)
{
   Eina_List *l;
   struct wl_resource *res;
   enum wl_seat_capability caps = _e_comp_wl_input_seat_caps();

   if ((int)caps == _seat_caps_sent) return;
   _seat_caps_sent = (int)caps;

   EINA_LIST_FOREACH(e_comp_wl->seat.resources, l, res)
     wl_seat_send_capabilities(res, caps);
}

static void
_e_comp_wl_input_cb_resource_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_comp_wl_input_pointer_cb_cursor_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t serial, struct wl_resource *surface_resource, int32_t x, int32_t y)
{
   E_Client *ec;
   E_Comp_Wl_Pointer *ptr = wl_resource_get_user_data(resource);

   /* wl_pointer.set_cursor: a serial that is not the one of the latest
    * enter is ignored. A client may send it late, from the handler of an
    * enter that a leave has already followed. */
   if ((!ptr->entered) || (serial != ptr->enter_serial)) return;
   if (!surface_resource)
     {
        ptr->cursor_set = 1;
        ptr->cursor = NULL;
        ptr->offset.x = x;
        ptr->offset.y = y;
        ecore_evas_cursor_unset(e_comp->ee);
        evas_object_hide(e_comp->pointer->o_ptr);
        e_comp_wl_capture_cursor_changed();
        return;
     }
   ec = wl_resource_get_user_data(surface_resource);
   /* I think this only happens when we've deleted the resource from
    * the client del callback - so the client is gone and shouldn't be
    * setting a cursor, but the surface still exists so stale requests
    * are being processed... let's BAIL.
    */
   if (!ec) return;
   ptr->cursor_set = 1;
   ptr->cursor = ec;
   /* The hotspot is in the cursor surface's own surface-local units. */
   ptr->offset.x = x * e_comp_wl_client_scale_get(ec);
   ptr->offset.y = y * e_comp_wl_client_scale_get(ec);
   if (ec->comp_data->pending.input)
     eina_tiler_clear(ec->comp_data->pending.input);
   else
     {
        ec->comp_data->pending.input = eina_tiler_new(65535, 65535);
        eina_tiler_tile_size_set(ec->comp_data->pending.input, 1, 1);
     }
   if (!ec->re_manage)
     {
        ec->comp_data->cursor = ec->re_manage = 1;
        ec->ignored = 0;
        evas_object_layer_set(ec->frame, E_LAYER_CLIENT_PRIO);

        ec->lock_focus_out = ec->layer_block = ec->visible = ec->override = 1;
        ec->icccm.title = eina_stringshare_add("noshadow");
        evas_object_pass_events_set(ec->frame, 1);
        if (e_comp_object_damage_exists(ec->frame))
          e_comp_object_render_update_add(ec->frame);
        ec->comp_data->mapped = 1;
        e_client_focus_stack_set(eina_list_remove(e_client_focus_stack_get(), ec));
        EC_CHANGED(ec);
     }

   e_comp_wl_input_pointer_cursor_update(ptr);
}

static const struct wl_pointer_interface _e_pointer_interface =
{
   _e_comp_wl_input_pointer_cb_cursor_set,
   _e_comp_wl_input_cb_resource_destroy
};

static const struct wl_keyboard_interface _e_keyboard_interface =
{
   _e_comp_wl_input_cb_resource_destroy
};

static const struct wl_touch_interface _e_touch_interface =
{
   _e_comp_wl_input_cb_resource_destroy
};

static void
_e_comp_wl_input_cb_pointer_unbind(struct wl_resource *resource)
{
   E_Comp_Wl_Pointer *ptr = wl_resource_get_user_data(resource);

   if (ptr->cursor_set && ptr->entered)
     e_pointer_object_set(e_comp->pointer, NULL, 0, 0);
   e_comp_wl->ptr.resources =
     eina_list_remove(e_comp_wl->ptr.resources, resource);
   free(ptr);
   e_comp_wl_capture_cursor_changed();
}

static void
_e_comp_wl_input_cb_pointer_get(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
   struct wl_resource *res;
   E_Comp_Wl_Pointer *ptr;

   /* try to create pointer resource */
   res = wl_resource_create(client, &wl_pointer_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        ERR("Could not create pointer on seat %s",
            e_comp_wl->seat.name);
        wl_client_post_no_memory(client);
        return;
     }
   ptr = E_NEW(E_Comp_Wl_Pointer, 1);

   e_comp_wl->ptr.resources =
     eina_list_append(e_comp_wl->ptr.resources, res);
   wl_resource_set_implementation(res, &_e_pointer_interface,
                                 ptr,
                                 _e_comp_wl_input_cb_pointer_unbind);
}

static void
_e_comp_wl_input_cb_keyboard_unbind(struct wl_resource *resource)
{
   Eina_List *l, *ll;
   struct wl_resource *res;

   e_comp_wl->kbd.resources =
     eina_list_remove(e_comp_wl->kbd.resources, resource);
   EINA_LIST_FOREACH_SAFE(e_comp_wl->kbd.focused, l, ll, res)
     {
        if (res == resource)
          {
             e_comp_wl->kbd.focused =
               eina_list_remove_list(e_comp_wl->kbd.focused, l);
          }
     }
}

void
e_comp_wl_input_keyboard_enter_send(E_Client *ec)
{
   struct wl_resource *res;
   Eina_List *l;
   uint32_t serial;

   if (!ec->comp_data->surface) return;

   if (!e_comp_wl->kbd.focused) return;

   e_comp_wl_input_keyboard_modifiers_serialize();

   serial = wl_display_next_serial(e_comp_wl->wl.disp);

   EINA_LIST_FOREACH(e_comp_wl->kbd.focused, l, res)
     {
        wl_keyboard_send_enter(res, serial, ec->comp_data->surface,
                               &e_comp_wl->kbd.keys);
        wl_keyboard_send_modifiers(res, serial,
                                   e_comp_wl->kbd.mod_depressed,
                                   e_comp_wl->kbd.mod_latched,
                                   e_comp_wl->kbd.mod_locked,
                                   e_comp_wl->kbd.mod_group);
     }
}

static void
_e_comp_wl_input_cb_keyboard_get(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
   E_Client *focused;
   struct wl_resource *res;

   /* try to create keyboard resource */
   res = wl_resource_create(client, &wl_keyboard_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        ERR("Could not create keyboard on seat %s", e_comp_wl->seat.name);
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_user_data(res, resource);

   e_comp_wl->kbd.resources =
     eina_list_append(e_comp_wl->kbd.resources, res);
   wl_resource_set_implementation(res, &_e_keyboard_interface,
                                  e_comp->wl_comp_data,
                                  _e_comp_wl_input_cb_keyboard_unbind);

   /* send current repeat_info */
   if (wl_resource_get_version(res) >= WL_KEYBOARD_REPEAT_INFO_SINCE_VERSION)
     wl_keyboard_send_repeat_info(res, e_config->keyboard.repeat_rate, e_config->keyboard.repeat_delay);

   /* send current keymap */
   e_comp_wl_input_keymap_send(res);

   /* if the client owns the focused surface, we need to send an enter */
   focused = e_client_focused_get();
   if (!focused) return;

   if (client != wl_resource_get_client(focused->comp_data->surface)) return;
   e_comp_wl->kbd.focused = eina_list_append(e_comp_wl->kbd.focused, res);

   e_comp_wl_input_keyboard_enter_send(focused);
}

static void
_e_comp_wl_input_cb_touch_unbind(struct wl_resource *resource)
{
   e_comp_wl->touch.resources =
     eina_list_remove(e_comp_wl->touch.resources, resource);
}

static void
_e_comp_wl_input_cb_touch_get(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id EINA_UNUSED)
{
   struct wl_resource *res;

    /* try to create pointer resource */
   res = wl_resource_create(client, &wl_touch_interface,
                            wl_resource_get_version(resource), id);
   if (!res)
     {
        ERR("Could not create touch on seat %s",
            e_comp_wl->seat.name);
        wl_client_post_no_memory(client);
        return;
     }

   e_comp_wl->touch.resources =
     eina_list_append(e_comp_wl->touch.resources, res);
   wl_resource_set_implementation(res, &_e_touch_interface,
                                  e_comp->wl_comp_data,
                                  _e_comp_wl_input_cb_touch_unbind);
}

static void
_e_comp_wl_input_cb_release(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct wl_seat_interface _e_seat_interface =
{
   _e_comp_wl_input_cb_pointer_get,
   _e_comp_wl_input_cb_keyboard_get,
   _e_comp_wl_input_cb_touch_get,
   _e_comp_wl_input_cb_release,
};

static void
_e_comp_wl_input_cb_unbind_seat(struct wl_resource *resource)
{
   e_comp_wl->seat.resources =
     eina_list_remove(e_comp_wl->seat.resources, resource);
}

static void
_e_comp_wl_input_cb_bind_seat(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;

   res = wl_resource_create(client, &wl_seat_interface, version, id);
   if (!res)
     {
        ERR("Could not create seat resource");
        return;
     }

   /* store version of seat interface for reuse in updating capabilities */
   e_comp_wl->seat.version = version;
   e_comp_wl->seat.resources =
     eina_list_append(e_comp_wl->seat.resources, res);

   wl_resource_set_implementation(res, &_e_seat_interface,
                                  e_comp->wl_comp_data,
                                  _e_comp_wl_input_cb_unbind_seat);

   wl_seat_send_capabilities(res, _e_comp_wl_input_seat_caps());
   /* This client's version: seat.version is whoever bound last. */
   if (version >= WL_SEAT_NAME_SINCE_VERSION)
     wl_seat_send_name(res, e_comp_wl->seat.name);
}

int
_e_comp_wl_input_keymap_fd_get(void)
{
   int fd = 0, blen = 0, len = 0;
   const char *path;
   char tmp[PATH_MAX];
   long flags;
   void *mm;
   Eina_Tmpstr *tmpstr = NULL;

   blen = sizeof(tmp) - 1;

   if (!(path = getenv("XDG_RUNTIME_DIR")))
     return -1;

   len = strlen(path);
   if (len < blen)
     {
        strcpy(tmp, path);
        strcat(tmp, "/e-wl-keymap-XXXXXX");
     }
   else
     return -1;

   if ((fd = eina_file_mkstemp(tmp, &tmpstr)) < 0) return -1;

   flags = fcntl(fd, F_GETFD);
   if (flags < 0)
     {
        eina_tmpstr_del(tmpstr);
        close(fd);
        return -1;
     }

   if (fcntl(fd, F_SETFD, (flags | FD_CLOEXEC)) == -1)
     {
        eina_tmpstr_del(tmpstr);
        close(fd);
        return -1;
     }

   if (ftruncate(fd, e_comp_wl->xkb.map_size) < 0)
     {
        eina_tmpstr_del(tmpstr);
        close(fd);
        return -1;
     }

   unlink(tmpstr);
   eina_tmpstr_del(tmpstr);

   mm = mmap(NULL, e_comp_wl->xkb.map_size, (PROT_READ | PROT_WRITE),
             MAP_SHARED, fd, 0);
   if (mm == MAP_FAILED)
     {
        ERR("Failed to mmap keymap area: %m");
        close(fd);
        return -1;
     }

   memcpy(mm, e_comp_wl->xkb.map_string, e_comp_wl->xkb.map_size);
   munmap(mm, e_comp_wl->xkb.map_size);

   return fd;
}

static void
_e_comp_wl_input_state_update(void)
{
   xkb_mod_mask_t latched = 0, locked = 0;

   /* unreference any existing keyboard state */
   if (e_comp_wl->xkb.state)
     {
        latched =
          xkb_state_serialize_mods(e_comp_wl->xkb.state,
                                   XKB_STATE_MODS_LATCHED);
        locked =
          xkb_state_serialize_mods(e_comp_wl->xkb.state,
                                   XKB_STATE_MODS_LOCKED);
        xkb_state_unref(e_comp_wl->xkb.state);
     }

   /* create a new xkb state */
   e_comp_wl->xkb.state = xkb_state_new(e_comp_wl->xkb.keymap);

   xkb_state_update_mask(e_comp_wl->xkb.state, 0,
                         latched, locked, e_comp_wl->kbd.choosen_group,
                         0, 0);
}

void
e_comp_wl_input_keymap_send(struct wl_resource *res)
{
   int fd;

   fd = _e_comp_wl_input_keymap_fd_get();
   if (fd == -1)
     return;

   wl_keyboard_send_keymap(res, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1,
                           fd, e_comp_wl->xkb.map_size);

   close(fd);
}

static void
nested_keymap_update(void)
{
   Eina_List *l;
   Evas_Object *obj;

   EINA_LIST_FOREACH(e_comp_wl->efl_wls, l, obj)
     efl_canvas_wl_seat_keymap_set(obj, NULL, e_comp_wl->xkb.state, e_comp_wl->xkb.map_string, &e_comp_wl->kbd.keys);
}

static void
_e_comp_wl_input_keymap_update(struct xkb_keymap *keymap)
{
   struct wl_resource *res;
   Eina_List *l;

   /* unreference any existing keymap */
   if (e_comp_wl->xkb.keymap)
     xkb_map_unref(e_comp_wl->xkb.keymap);

   /* free any existing keyboard map string */
   free(e_comp_wl->xkb.map_string);
   e_comp_wl->xkb.map_string = NULL;

   /* increment keymap reference */
   e_comp_wl->xkb.keymap = keymap;

   /* update the state */
   _e_comp_wl_input_state_update();

   if (!(e_comp_wl->xkb.map_string = xkb_map_get_as_string(keymap)))
     {
        ERR("Could not get keymap string");
        return;
     }

   e_comp_wl->xkb.map_size = strlen(e_comp_wl->xkb.map_string) + 1;

   /* send updated keymap */
   EINA_LIST_FOREACH(e_comp_wl->kbd.resources, l, res)
     e_comp_wl_input_keymap_send(res);
   e_comp_wl_text_input_keymap_send();

   /* update modifiers */
   e_comp_wl_input_keyboard_modifiers_update();
   nested_keymap_update();
}

EINTERN Eina_Bool
e_comp_wl_input_init(void)
{
   /* set default seat name */
   if (!e_comp_wl->seat.name)
     e_comp_wl->seat.name = "seat0";

   /* Version 8 for wl_pointer.axis_value120. v6 adds wl_touch.shape and
    * orientation, which are optional and not sent: Evas reports a touch as
    * a point. v7 lets a client map the keymap privately, which is safe
    * because every wl_keyboard gets a keymap file of its own. */
   e_comp_wl->seat.global =
     wl_global_create(e_comp_wl->wl.disp, &wl_seat_interface, 8,
                      e_comp->wl_comp_data, _e_comp_wl_input_cb_bind_seat);
   if (!e_comp_wl->seat.global)
     {
        ERR("Could not create global for seat");
        return EINA_FALSE;
     }

   wl_array_init(&e_comp_wl->kbd.keys);

   E_EVENT_TEXT_INPUT_PANEL_VISIBILITY_CHANGE = ecore_event_type_new();

   _xkb_keymap_key_by_name = dlsym(NULL, "xkb_keymap_key_by_name");

   _e_comp_wl_input_inject_init();

    if (cached_keymap)
      _e_comp_wl_input_context_keymap_set(cached_keymap, cached_context);
    else
      e_comp_wl_input_keymap_set(NULL, NULL, NULL, NULL, NULL);

    if (choosen_group)
      e_comp_wl_input_keymap_index_set(choosen_group);
    else
      e_comp_wl_input_keymap_index_set(0);

   e_comp_wl_input_keyboard_modifiers_update();

   return EINA_TRUE;
}

EINTERN void
e_comp_wl_input_shutdown(void)
{
   struct wl_resource *res;

   E_FREE_FUNC(input_gen_modifiers, eina_hash_free);
   _e_comp_wl_input_inject_shutdown();

   /* destroy pointer resources */
   EINA_LIST_FREE(e_comp_wl->ptr.resources, res)
     wl_resource_destroy(res);

   /* destroy keyboard resources */
   EINA_LIST_FREE(e_comp_wl->kbd.resources, res)
     wl_resource_destroy(res);
   e_comp_wl->kbd.resources = eina_list_free(e_comp_wl->kbd.resources);

   /* destroy touch resources */
   EINA_LIST_FREE(e_comp_wl->touch.resources, res)
     wl_resource_destroy(res);

   /* destroy e_comp_wl->kbd.keys array */
   wl_array_release(&e_comp_wl->kbd.keys);

   /* free the string copy of the keyboard map */
   free(e_comp_wl->xkb.map_string);

   /* unreference any existing keyboard state */
   if (e_comp_wl->xkb.state)
     xkb_state_unref(e_comp_wl->xkb.state);

   /* unreference any existing keymap */
   if (e_comp_wl->xkb.keymap)
     xkb_map_unref(e_comp_wl->xkb.keymap);

   /* unreference any existing context */
   if (e_comp_wl->xkb.context)
     xkb_context_unref(e_comp_wl->xkb.context);

   /* destroy the global seat resource */
   if (e_comp_wl->seat.global)
     wl_global_destroy(e_comp_wl->seat.global);
   e_comp_wl->seat.global = NULL;
}

EINTERN void
e_comp_wl_input_pointer_cursor_update(E_Comp_Wl_Pointer *ptr)
{
   EINA_SAFETY_ON_TRUE_RETURN(!ptr->entered);
   if (ptr->cursor_set && (!e_comp_util_mouse_grabbed()))
     {
        if (ptr->cursor)
          e_pointer_object_set(e_comp->pointer, ptr->cursor->frame, ptr->offset.x, ptr->offset.y);
        else
          {
             ecore_evas_cursor_unset(e_comp->ee);
             evas_object_hide(e_comp->pointer->o_ptr);
          }
     }
   else
     e_pointer_object_set(e_comp->pointer, NULL, 0, 0);
   e_comp_wl_capture_cursor_changed();
}

EINTERN Eina_Bool
e_comp_wl_input_pointer_cursor_get(E_Client **ec, int *x, int *y)
{
   E_Comp_Wl_Pointer *ptr;
   struct wl_resource *res;
   Eina_List *l;

   EINA_LIST_FOREACH(e_comp_wl->ptr.resources, l, res)
     {
        ptr = wl_resource_get_user_data(res);
        if (!ptr->entered) continue;
        if ((!ptr->cursor_set) || e_comp_util_mouse_grabbed()) return EINA_FALSE;
        *ec = ptr->cursor;
        *x = ptr->offset.x;
        *y = ptr->offset.y;
        return EINA_TRUE;
     }
   return EINA_FALSE;
}

EINTERN Eina_Bool
e_comp_wl_input_pointer_check(struct wl_resource *res)
{
   return wl_resource_instance_of(res, &wl_pointer_interface,
                                  &_e_pointer_interface);
}

EINTERN Eina_Bool
e_comp_wl_input_keyboard_check(struct wl_resource *res)
{
   return wl_resource_instance_of(res, &wl_keyboard_interface,
                                  &_e_keyboard_interface);
}

EINTERN Eina_Bool
e_comp_wl_input_keyboard_modifiers_serialize(void)
{
   Eina_Bool changed = EINA_FALSE;
   xkb_mod_mask_t mod;
   xkb_layout_index_t grp;

   mod = xkb_state_serialize_mods(e_comp_wl->xkb.state, XKB_STATE_DEPRESSED);
   changed |= mod != e_comp_wl->kbd.mod_depressed;
   e_comp_wl->kbd.mod_depressed = mod;

   mod = xkb_state_serialize_mods(e_comp_wl->xkb.state, XKB_STATE_MODS_LATCHED);
   changed |= mod != e_comp_wl->kbd.mod_latched;
   e_comp_wl->kbd.mod_latched = mod;

   mod = xkb_state_serialize_mods(e_comp_wl->xkb.state, XKB_STATE_MODS_LOCKED);
   changed |= mod != e_comp_wl->kbd.mod_locked;
   e_comp_wl->kbd.mod_locked = mod;

   grp = xkb_state_serialize_layout(e_comp_wl->xkb.state,
                                    XKB_STATE_LAYOUT_EFFECTIVE);
   if (grp != e_comp_wl->kbd.mod_group)
     {
        e_config->xkb.cur_group = grp;
        ecore_event_add(E_EVENT_XKB_CHANGED, NULL, NULL, NULL);
     }
   changed |= grp != e_comp_wl->kbd.mod_group;
   e_comp_wl->kbd.mod_group = grp;
   return changed;
}

EINTERN void
e_comp_wl_input_keyboard_modifiers_update(void)
{
   uint32_t serial;
   struct wl_resource *res;
   Eina_List *l;

   if (!e_comp_wl_input_keyboard_modifiers_serialize()) return;
   e_comp_wl_text_input_modifiers_send();

   if ((!e_comp_wl->kbd.focused) || e_comp->input_key_grabs) return;

   serial = wl_display_next_serial(e_comp_wl->wl.disp);
   EINA_LIST_FOREACH(e_comp_wl->kbd.focused, l, res)
     wl_keyboard_send_modifiers(res, serial,
                                e_comp_wl->kbd.mod_depressed,
                                e_comp_wl->kbd.mod_latched,
                                e_comp_wl->kbd.mod_locked,
                                e_comp_wl->kbd.mod_group);
}

EINTERN void
e_comp_wl_input_keyboard_state_update(uint32_t keycode, Eina_Bool pressed)
{
   enum xkb_key_direction dir;

   if (!e_comp_wl->xkb.state) return;

   if (pressed) dir = XKB_KEY_DOWN;
   else dir = XKB_KEY_UP;

   e_comp_wl->kbd.mod_changed =
     xkb_state_update_key(e_comp_wl->xkb.state, keycode + 8, dir);

   e_comp_wl_input_keyboard_modifiers_update();
}

E_API void
e_comp_wl_input_pointer_enabled_set(Eina_Bool enabled)
{
   /* check for valid compositor data */
   if (!e_comp->wl_comp_data)
     {
        ERR("No compositor data");
        return;
     }

   e_comp_wl->ptr.enabled = !!enabled;
   _e_comp_wl_input_update_seat_caps();
}

E_API void
e_comp_wl_input_keyboard_enabled_set(Eina_Bool enabled)
{
   /* check for valid compositor data */
   if (!e_comp->wl_comp_data)
     {
        ERR("No compositor data");
        return;
     }

   e_comp_wl->kbd.enabled = !!enabled;
   _e_comp_wl_input_update_seat_caps();
}

static void
_e_comp_wl_input_context_keymap_set(struct xkb_keymap *keymap, struct xkb_context *context)
{
   if (e_comp_wl)
     {
        //we have a initializied and running compositor here
        if (e_comp_wl->xkb.context)
          xkb_context_unref(e_comp_wl->xkb.context);
        e_comp_wl->xkb.context = context;

        /* update compositor keymap */
        _e_comp_wl_input_keymap_update(keymap);
     }
   else
     {
        //we dont have a running compositor here, cache the values, init will pick them
        cached_context = context;
        cached_keymap = keymap;
     }

   if (!e_comp->ee) return;
//set the values to the drm devices
#ifdef HAVE_WL_DRM
   if (strstr(ecore_evas_engine_name_get(e_comp->ee), "drm"))
     {
        Ecore_Drm2_Device *dev;

        dev = ecore_evas_data_get(e_comp->ee, "device");
        if (dev)
          ecore_drm2_device_keyboard_info_set(dev, context, keymap,
            e_comp_wl ? e_comp_wl->kbd.choosen_group : choosen_group);
     }
#endif
}

E_API void
e_comp_wl_input_keymap_index_set(xkb_layout_index_t index)
{
#ifdef HAVE_WL_DRM
   if (e_comp && e_comp->ee && strstr(ecore_evas_engine_name_get(e_comp->ee), "drm"))
     {
        Ecore_Drm2_Device *dev;

        dev = ecore_evas_data_get(e_comp->ee, "device");
        if (dev)
          ecore_drm2_device_keyboard_group_set(dev, index);
     }
#endif
   if (e_comp_wl)
     {
        e_comp_wl->kbd.choosen_group = index;
        _e_comp_wl_input_state_update();
        e_comp_wl_input_keyboard_modifiers_update();
        nested_keymap_update();
     }
   else
     choosen_group = index;
}

E_API void
e_comp_wl_input_keymap_set(const char *rules, const char *model, const char *layout, const char *variant, const char *options)
{
   struct xkb_keymap *keymap;
   struct xkb_context *context;
   struct xkb_rule_names names;

   /* DBG("COMP_WL: Keymap Set: %s %s %s", rules, model, layout); */

   /* assemble xkb_rule_names so we can fetch keymap */
   memset(&names, 0, sizeof(names));

   if (rules) names.rules = rules;
   else names.rules = "evdev";

   if (model) names.model = model;
   else names.model = "pc105";

   if (layout) names.layout = layout;
   else names.layout = "us";

   if (variant) names.variant = variant;
   else names.variant = NULL;

   if (options) names.options = options;
   else names.options = NULL;

   /* create a new xkb context */
   context = xkb_context_new(0);

   /* fetch new keymap based on names */
   keymap = xkb_map_new_from_names(context, &names, 0);

   if (!keymap)
     {
        ERR("Failed to compile keymap");
        return;
     }

   _e_comp_wl_input_context_keymap_set(keymap, context);
}

E_API void
e_comp_wl_input_touch_enabled_set(Eina_Bool enabled)
{
   /* check for valid compositor data */
   if (!e_comp->wl_comp_data)
     {
        ERR("No compositor data");
        return;
     }

   e_comp_wl->touch.enabled = !!enabled;
   _e_comp_wl_input_update_seat_caps();
}

EINTERN Eina_Bool
e_comp_wl_input_touch_check(struct wl_resource *res)
{
   return wl_resource_instance_of(res, &wl_touch_interface,
                                  &_e_touch_interface);
}

EINTERN void
e_comp_wl_input_keyboard_modifers_clear(void)
{
   e_comp_wl->kbd.mod_depressed = 0;
   e_comp_wl->kbd.mod_latched = 0;
   e_comp_wl->kbd.mod_locked = 0;
   e_comp_wl->kbd.mod_group = 0;

   e_comp_wl_input_keyboard_modifiers_serialize();
}

static void
_event_generate(const char *key, const char *keyname, int mods, Eina_Bool up)
{
   Ecore_Event_Key *ev;
   int keycode;

   keycode = _xkb_keymap_key_by_name(e_comp_wl->xkb.keymap, keyname ?: key);
   if (keycode == -1)
     {
        ERR("no keycode found for key '%s'", keyname ?: key);
        return;
     }
   ev = calloc(1, sizeof(Ecore_Event_Key) + (2 * (strlen(key) + 1)));

   ev->keyname = (char *)(ev + 1);
   ev->key = ev->keyname + strlen(key) + 1;

   strcpy((char *)ev->keyname, key);
   strcpy((char *)ev->key, key);

   ev->window = e_comp->ee_win;
   ev->event_window = e_comp->ee_win;
   ev->timestamp = 0;
   ev->modifiers = mods;
   ev->keycode = keycode;
   ecore_event_add(up ? ECORE_EVENT_KEY_UP : ECORE_EVENT_KEY_DOWN, ev, NULL, NULL);
}

static void
_event_generate_mods(int mods, Eina_Bool up)
{
   if (!mods) return;
   if (mods & ECORE_EVENT_MODIFIER_SHIFT)
     _event_generate("Shift", "LFSH", mods, up);
   if (mods & ECORE_EVENT_MODIFIER_CTRL)
     _event_generate("Control_L", "LCTL", mods, up);
   if (mods & ECORE_EVENT_MODIFIER_ALT)
     _event_generate("Alt_L", "LALT", mods, up);
   if (mods & ECORE_EVENT_MODIFIER_WIN)
     _event_generate("Super_L", "LWIN", mods, up);
   if (mods & ECORE_EVENT_MODIFIER_ALTGR)
     _event_generate("Mode_switch", "ALGR", mods, up);
}

E_API void
e_comp_wl_input_keyboard_event_generate(const char *key, int mods, Eina_Bool up)
{
   const char *keyname = NULL;
   /* assumes qwerty layout */
   /* /usr/share/X11/xkb/keycodes/evdev */
   static const char *keycodes[] =
   {
      ['`'] = "TLDE",
      ['1'] = "AE01",
      ['2'] = "AE02",
      ['3'] = "AE03",
      ['4'] = "AE04",
      ['5'] = "AE05",
      ['6'] = "AE06",
      ['7'] = "AE07",
      ['8'] = "AE08",
      ['9'] = "AE09",
      ['0'] = "AE10",
      ['-'] = "AE11",
      ['='] = "AE12",
      //''] = "BKSP",
      ['\t'] = "TAB",
      ['q'] = "AD01",
      ['w'] = "AD02",
      ['e'] = "AD03",
      ['r'] = "AD04",
      ['t'] = "AD05",
      ['y'] = "AD06",
      ['u'] = "AD07",
      ['i'] = "AD08",
      ['o'] = "AD09",
      ['p'] = "AD10",
      ['['] = "AD11",
      [']'] = "AD12",
      ['\\'] = "BKSL",
      ['\r'] = "RTRN",
      //''] = "CAPS",
      ['a'] = "AC01",
      ['s'] = "AC02",
      ['d'] = "AC03",
      ['f'] = "AC04",
      ['g'] = "AC05",
      ['h'] = "AC06",
      ['j'] = "AC07",
      ['k'] = "AC08",
      ['l'] = "AC09",
      [';'] = "AC10",
      ['\''] = "AC11",
      //''] = "LFSH",
      ['z'] = "AB01",
      ['x'] = "AB02",
      ['c'] = "AB03",
      ['v'] = "AB04",
      ['b'] = "AB05",
      ['n'] = "AB06",
      ['m'] = "AB07",
      [','] = "AB08",
      ['.'] = "AB09",
      ['/'] = "AB10",
      //''] = "RTSH",
      [' '] = "SPCE",
   };

   if (!_xkb_keymap_key_by_name)
     {
        ERR("xkbcommon >= 0.6.0 required for keyboard event generation!");
        return;
     }
   EINA_SAFETY_ON_NULL_RETURN(key);
   EINA_SAFETY_ON_TRUE_RETURN(!key[0]);
   if (!input_gen_modifiers)
     {
//<RTSH> = 62;
//<LALT> = 64;
//<LCTL> = 37;
//<RCTL> = 105;
//<RALT> = 108;
//<LWIN> = 133;
//<RWIN> = 134;
//<COMP> = 135;
//alias <MENU> = <COMP>;
//<ESC> = 9;
        static const char *modcodes[] =
        {
           "Shift_L",
           "LFSH",

           "Control_L",
           "LCTL",

           "Super_L",
           "LWIN",

           "Alt_L",
           "LALT",

           "Escape",
           "ESC",

           "Alt_R",
           "RALT",

           "Super_R",
           "RWIN",

           "Menu",
           "MENU",

           "Control_R",
           "RCTRL",

           "Mode_switch",
           "ALGR",

           "Return",
           "RTRN",

           "BackSpace",
           "BKSP",

           "Caps_Lock",
           "CAPS",
        };
        unsigned int i;

        input_gen_modifiers = eina_hash_string_superfast_new(NULL);
        for (i = 0; i < EINA_C_ARRAY_LENGTH(modcodes); i += 2)
          eina_hash_add(input_gen_modifiers, modcodes[i], modcodes[i + 1]);
     }

   if (!up)
     _event_generate_mods(mods, up);
   keyname = eina_hash_find(input_gen_modifiers, key);
   if ((!keyname) && (!key[1]))
     {
        if (key[0] < (int)EINA_C_ARRAY_LENGTH(keycodes))
          keyname = keycodes[(unsigned char)key[0]];
     }
   _event_generate(key, keyname, mods, up);
   if (up)
     _event_generate_mods(mods, up);
}

/* Input is posted as ecore events, the way a backend delivers it, rather than
 * fed to evas directly. Wayland clients are reached through evas callbacks
 * on their frame, but a good part of E listens on the ecore side of the same
 * event: wl_keyboard.key and key bindings, relative pointer motion, pointer
 * constraints, popup grab dismissal and the idle timer. Feeding evas would
 * skip all of it. The buffer canvas is registered with ecore_input_evas,
 * which carries the event on to evas after E's own handlers have run. */

typedef struct
{
   int id, x, y;
} E_Comp_Wl_Input_Touch;

/* The last pointer position posted and how many posted motions are still
 * queued. */
static int _inject_x = 0, _inject_y = 0;
static int _inject_motions_queued = 0;

/* The position of the last pointer motion dispatched, whoever posted it. */
static int _dispatched_x = 0, _dispatched_y = 0;
static Eina_Bool _dispatched_seen = EINA_FALSE;

static Eina_List *_inject_handlers = NULL;

/* Touch points that are down, so a touch lifts where it last was. */
static Eina_List *_inject_touches = NULL;

/* What the keys injected so far add up to. E's own state only follows once
 * a posted key is dispatched, and a key posted right after a modifier must
 * already see it. So this state exists for the keys posted and not yet
 * dispatched: while none is queued, it takes the locks and the layout from
 * E's state again, which other devices may have changed. The keymap is held
 * so that it is told from a new one. */
static struct xkb_keymap *_inject_keymap = NULL;
static struct xkb_state *_inject_state = NULL;
static int _inject_keys_queued = 0;

/* The evdev codes of the injected keys that are down, as a key is down once
 * however often a remote peer repeats its press. */
static Eina_List *_inject_held = NULL;

/* The stamps of the injected events, kept in a ring of the last STAMPS_MAX
 * events that carry one, so that nothing is allocated on the input path.
 * An event is given a slot when it is posted, and the slot, as the data
 * ecore keeps with the event, tells the free callback which one is the
 * event's, whatever order ecore frees them in. A slot also holds the event it
 * is for, so that an event whose slot was reused is told from the one that
 * has it now. More than STAMPS_MAX events waiting to be dispatched, which
 * takes a burst from one call, make the oldest forgotten: the stamp reported
 * then catches up with a newer event. */
#define STAMPS_MAX 1024

typedef struct
{
   const void *event;
   unsigned int time;
   uint64_t stamp;
   Eina_Bool done;
} E_Comp_Wl_Input_Stamp;

/* What E reports. */
typedef struct
{
   uint64_t processed;
   uint64_t acknowledged;
} E_Comp_Wl_Input_Stamps;

static E_Comp_Wl_Input_Stamp _stamps[STAMPS_MAX];
/* The number of the next event to be recorded, and the number below which
 * every event is dispatched or forgotten. The slot of the event numbered n is
 * n % STAMPS_MAX. */
static uint64_t _stamps_next = 0;
static uint64_t _stamps_prefix = 0;
static E_Comp_Wl_Input_Stamps _stamps_live;
/* The number, from 1, of the event the acknowledged stamp is of, so that an
 * acknowledgement never goes back. */
static uint64_t _stamps_acknowledged_number = 0;

/* What a client has acknowledged and no frame can show yet is kept in its
 * client data, as the number and stamp of the event, the greatest of them,
 * and its client is on this list. A client has one value: a newer commit that
 * is acknowledged while the content of an older one is queued replaces it, so
 * that an acknowledgement is never read before the first frame that can
 * contain the content, but may be read later.
 *
 * It is let go when nothing is queued for the client: E updates a client
 * from a job that runs before it renders, so the render that begins next
 * takes the content. It is not enough to let it go when a render begins: a
 * render made on request, as a screenshot is, can come before the job. */
static Eina_List *_ack_waiting = NULL;

static void _e_comp_wl_input_ack_release_ready(void);
static void _e_comp_wl_input_frame_callbacks_ensure(void);
/* The values E reports from a frame listener: those of the canvas when the
 * render began, since what happens while it renders is not in the frame. A
 * render in the background is not started before the previous one is
 * finished, so a begin is followed by its end. */
static E_Comp_Wl_Input_Stamps _stamps_render;
static E_Comp_Wl_Input_Stamps _stamps_frame;
static Eina_Bool _stamps_in_frame = EINA_FALSE;
static Eina_Bool _stamps_callbacks = EINA_FALSE;

/* An event is done once ecore frees it, whether it was dispatched or dropped
 * by a filter, and not necessarily in the order they were posted. What is
 * reported is the stamp of the last of the events that are all done. */
static void
_e_comp_wl_input_stamp_done(E_Comp_Wl_Input_Stamp *slot, const void *ev)
{
   if (slot->event != ev) return;
   slot->event = NULL;
   slot->done = EINA_TRUE;
   while ((_stamps_prefix < _stamps_next) &&
          _stamps[_stamps_prefix % STAMPS_MAX].done)
     {
        _stamps_live.processed = _stamps[_stamps_prefix % STAMPS_MAX].stamp;
        _stamps_prefix++;
     }
}

/* Called once a posted event is dispatched, which is after every handler
 * has run: E's own, then ecore_input_evas, which hands the event to evas and
 * so to the client. The data is the one given to
 * _e_comp_wl_input_inject_post(): the slot of the event, or NULL. */
static void
_e_comp_wl_input_inject_free(void *data, void *ev)
{
   if (data) _e_comp_wl_input_stamp_done(data, ev);
   free(ev);
}

/* Post an event from the injectors, remembering its stamp if it has one. A
 * stamp of 0 is none, and is not remembered. free_cb is called with the
 * event once it has been dispatched, or if it could not be posted, and has
 * to end with _e_comp_wl_input_inject_free(). Nothing is written to the
 * ring unless the event is posted. */
static void
_e_comp_wl_input_inject_post(int type, void *ev, Ecore_End_Cb free_cb,
                             unsigned int timestamp, uint64_t stamp)
{
   E_Comp_Wl_Input_Stamp *slot = &_stamps[_stamps_next % STAMPS_MAX];

   _e_comp_wl_input_frame_callbacks_ensure();
   if (!ecore_event_add(type, ev, free_cb, stamp ? slot : NULL))
     {
        free_cb(NULL, ev);
        return;
     }
   if (!stamp) return;

   if ((_stamps_next - _stamps_prefix) >= STAMPS_MAX)
     _stamps_prefix = _stamps_next - STAMPS_MAX + 1;
   slot->event = ev;
   slot->time = timestamp;
   slot->stamp = stamp;
   slot->done = EINA_FALSE;
   _stamps_next++;
}

static void
_e_comp_wl_input_inject_mouse_post(int type, int device, int button,
                                   int x, int y, unsigned int timestamp, uint64_t stamp)
{
   Ecore_Event_Mouse_Button *ev;

   ev = calloc(1, sizeof(*ev));
   if (!ev) return;

   ev->window = e_comp->ee_win;
   ev->event_window = e_comp->ee_win;
   ev->root_window = e_comp->ee_win;
   ev->timestamp = timestamp;
   ev->same_screen = 1;
   ev->buttons = button;
   ev->x = ev->root.x = x;
   ev->y = ev->root.y = y;
   ev->multi.device = device;
   ev->multi.x = ev->multi.root.x = x;
   ev->multi.y = ev->multi.root.y = y;
   ev->multi.radius = 1;
   ev->multi.radius_x = 1;
   ev->multi.radius_y = 1;
   ev->multi.pressure = 1.0;

   _e_comp_wl_input_inject_post(type, ev, _e_comp_wl_input_inject_free, timestamp, stamp);
}

/* Called once the event has been dispatched, whatever became of it. */
static void
_e_comp_wl_input_inject_motion_free(void *data, void *ev)
{
   _inject_motions_queued--;
   _e_comp_wl_input_inject_free(data, ev);
}

static void
_e_comp_wl_input_inject_move_post(int device, int x, int y, unsigned int timestamp, uint64_t stamp)
{
   Ecore_Event_Mouse_Move *ev;

   ev = calloc(1, sizeof(*ev));
   if (!ev) return;

   ev->window = e_comp->ee_win;
   ev->event_window = e_comp->ee_win;
   ev->root_window = e_comp->ee_win;
   ev->timestamp = timestamp;
   ev->same_screen = 1;
   ev->x = ev->root.x = x;
   ev->y = ev->root.y = y;
   ev->multi.device = device;
   ev->multi.x = ev->multi.root.x = x;
   ev->multi.y = ev->multi.root.y = y;
   ev->multi.radius = 1;
   ev->multi.radius_x = 1;
   ev->multi.radius_y = 1;
   ev->multi.pressure = 1.0;

   if (device)
     {
        _e_comp_wl_input_inject_post(ECORE_EVENT_MOUSE_MOVE, ev,
                                     _e_comp_wl_input_inject_free, timestamp, stamp);
        return;
     }
   _inject_motions_queued++;
   _e_comp_wl_input_inject_post(ECORE_EVENT_MOUSE_MOVE, ev,
                                _e_comp_wl_input_inject_motion_free, timestamp, stamp);
}

static Eina_Bool
_e_comp_wl_input_inject_cb_mouse_move(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   Ecore_Event_Mouse_Move *ev = event;

   if ((ev->window == e_comp->ee_win) && (!ev->multi.device))
     {
        _dispatched_x = ev->x;
        _dispatched_y = ev->y;
        _dispatched_seen = EINA_TRUE;
     }
   return ECORE_CALLBACK_PASS_ON;
}

/* The canvas takes what it draws from its objects as they are when the
 * render begins, and may deliver the end of a render only after the main
 * loop has run again. Whatever E does in between is for the next frame,
 * which is why what a frame listener reads is taken here and not when it is
 * called. The two callbacks for the end of the render are the first and the
 * last of the canvas, so every listener is called between them. */
static void
_e_comp_wl_input_cb_render_pre(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   _e_comp_wl_input_ack_release_ready();
   _stamps_render = _stamps_live;
}

static void
_e_comp_wl_input_cb_render_post_begin(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   _stamps_frame = _stamps_render;
   _stamps_in_frame = EINA_TRUE;
}

static void
_e_comp_wl_input_cb_render_post_end(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   _stamps_in_frame = EINA_FALSE;
}

/* The canvas does not exist yet when the input is initialized, so the
 * callbacks are added when the first input is injected, which comes before
 * any acknowledgement and any render they are to cover. */
static void
_e_comp_wl_input_frame_callbacks_ensure(void)
{
   if (_stamps_callbacks || (!e_comp) || (!e_comp->evas)) return;
   _stamps_callbacks = EINA_TRUE;
   evas_event_callback_priority_add(e_comp->evas, EVAS_CALLBACK_RENDER_PRE,
                                    EVAS_CALLBACK_PRIORITY_BEFORE,
                                    _e_comp_wl_input_cb_render_pre, NULL);
   evas_event_callback_priority_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                    EVAS_CALLBACK_PRIORITY_BEFORE,
                                    _e_comp_wl_input_cb_render_post_begin, NULL);
   evas_event_callback_priority_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                    EVAS_CALLBACK_PRIORITY_AFTER,
                                    _e_comp_wl_input_cb_render_post_end, NULL);
}

static void
_e_comp_wl_input_inject_init(void)
{
   /* Before E's own handler, which cancels a motion a pointer constraint
    * swallowed: this one must still see it to know where the pointer is. */
   E_LIST_HANDLER_APPEND_PRE(_inject_handlers, ECORE_EVENT_MOUSE_MOVE,
                             _e_comp_wl_input_inject_cb_mouse_move, NULL);

}

static void
_e_comp_wl_input_inject_shutdown(void)
{
   E_FREE_LIST(_inject_handlers, ecore_event_handler_del);
   E_FREE_LIST(_inject_touches, free);
   _inject_held = eina_list_free(_inject_held);
   _dispatched_seen = EINA_FALSE;
   _ack_waiting = eina_list_free(_ack_waiting);
   _stamps_next = _stamps_prefix = _stamps_acknowledged_number = 0;
   memset(&_stamps_live, 0, sizeof(_stamps_live));
   memset(&_stamps_render, 0, sizeof(_stamps_render));
   memset(&_stamps_frame, 0, sizeof(_stamps_frame));
   _stamps_in_frame = EINA_FALSE;
   if (_stamps_callbacks && e_comp && e_comp->evas)
     {
        evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_PRE,
                                     _e_comp_wl_input_cb_render_pre, NULL);
        evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                     _e_comp_wl_input_cb_render_post_begin, NULL);
        evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                     _e_comp_wl_input_cb_render_post_end, NULL);
     }
   _stamps_callbacks = EINA_FALSE;
   E_FREE_FUNC(_inject_state, xkb_state_unref);
   E_FREE_FUNC(_inject_keymap, xkb_keymap_unref);
}

/* The latest event, in the order they were posted, that was dispatched and
 * whose time is not later than the time of a client. The difference is read
 * as signed so that the 32 bit millisecond clock can wrap. Only dispatched
 * events are candidates, as a client cannot have been sent the others.
 * Milliseconds are coarse: of several events with that very time, a client
 * that says it may have seen only the first, so it is the one credited. The
 * number returned is the one of the event from 1. */
static Eina_Bool
_e_comp_wl_input_stamp_resolve(unsigned int time, uint64_t *number, uint64_t *stamp)
{
   uint64_t n, k, oldest = (_stamps_next > STAMPS_MAX) ? (_stamps_next - STAMPS_MAX) : 0;
   const E_Comp_Wl_Input_Stamp *slot;

   for (n = _stamps_next; n > oldest; n--)
     {
        slot = &_stamps[(n - 1) % STAMPS_MAX];
        if ((!slot->done) || ((int32_t)(time - slot->time) < 0)) continue;

        if (slot->time == time)
          {
             for (k = n - 1; k > oldest; k--)
               {
                  if (_stamps[(k - 1) % STAMPS_MAX].time != time) break;
                  if (_stamps[(k - 1) % STAMPS_MAX].done) n = k;
               }
             slot = &_stamps[(n - 1) % STAMPS_MAX];
          }
        *number = n;
        *stamp = slot->stamp;
        return EINA_TRUE;
     }
   return EINA_FALSE;
}

/* See _e_comp_wl_input_ack_ready(). */
static Eina_Bool
_e_comp_wl_input_ack_ready(E_Client *ec)
{
   return !eina_list_data_find(e_comp->updates, ec);
}

static void
_e_comp_wl_input_ack_release(E_Client *ec)
{
   E_Comp_Wl_Client_Data *cdata = ec->comp_data;

   _ack_waiting = eina_list_remove(_ack_waiting, ec);
   if (cdata->input_ack_number > _stamps_acknowledged_number)
     {
        _stamps_acknowledged_number = cdata->input_ack_number;
        _stamps_live.acknowledged = cdata->input_ack_stamp;
     }
   cdata->input_ack_number = 0;
}

static void
_e_comp_wl_input_ack_release_ready(void)
{
   E_Client *ec;
   Eina_List *l, *ll;

   EINA_LIST_FOREACH_SAFE(_ack_waiting, l, ll, ec)
     {
        if (_e_comp_wl_input_ack_ready(ec)) _e_comp_wl_input_ack_release(ec);
     }
}

EINTERN void
e_comp_wl_input_ack_commit(E_Client *ec, Eina_Bool has_time, unsigned int time)
{
   E_Comp_Wl_Client_Data *cdata = ec->comp_data;
   uint64_t number, stamp;

   if (has_time && _e_comp_wl_input_stamp_resolve(time, &number, &stamp) &&
       (number > cdata->input_ack_number))
     {
        cdata->input_ack_number = number;
        cdata->input_ack_stamp = stamp;
     }
   if (!cdata->input_ack_number) return;

   if (_e_comp_wl_input_ack_ready(ec)) _e_comp_wl_input_ack_release(ec);
   else if (!eina_list_data_find(_ack_waiting, ec))
     _ack_waiting = eina_list_append(_ack_waiting, ec);
}

EINTERN void
e_comp_wl_input_ack_client_del(E_Client *ec)
{
   _ack_waiting = eina_list_remove(_ack_waiting, ec);
}

E_API Eina_Bool
e_comp_wl_input_stamps_get(uint64_t *processed, uint64_t *acknowledged)
{
   const E_Comp_Wl_Input_Stamps *stamps = _stamps_in_frame ? &_stamps_frame : &_stamps_live;

   if (processed) *processed = stamps->processed;
   if (acknowledged) *acknowledged = stamps->acknowledged;
   return !!e_comp_wl;
}

/* ecore_event_add queues, so until a posted motion has been dispatched evas
 * still reports the position from before it. A button pressed in between
 * must use the posted position, or it clicks where the pointer used to be.
 * Once dispatched, the position is the one of the last motion, not evas's,
 * as e_comp_wl_grab_client_mouse_move() moves the pointer during a popup
 * grab without telling evas, as only the popup may see it. */
E_API void
e_comp_wl_input_pointer_xy_get(int *x, int *y)
{
   if (_inject_motions_queued)
     {
        if (x) *x = _inject_x;
        if (y) *y = _inject_y;
     }
   else if (_dispatched_seen)
     {
        if (x) *x = _dispatched_x;
        if (y) *y = _dispatched_y;
     }
   else
     evas_pointer_canvas_xy_get(e_comp->evas, x, y);
}

E_API void
e_comp_wl_input_inject_pointer_motion(int x, int y, unsigned int timestamp, uint64_t stamp)
{
   _inject_x = x;
   _inject_y = y;
   _e_comp_wl_input_inject_move_post(0, x, y, timestamp, stamp);
}

E_API void
e_comp_wl_input_inject_pointer_button(unsigned int button, Eina_Bool pressed, unsigned int timestamp,
                                      uint64_t stamp)
{
   int b, x, y;

   /* evas numbers buttons from 1 in X11 order, where right and middle are
    * the other way round from linux/input.h. */
   switch (button)
     {
      case BTN_LEFT:   b = 1; break;
      case BTN_MIDDLE: b = 2; break;
      case BTN_RIGHT:  b = 3; break;
      default: b = (int)(button - BTN_LEFT) + 1; break;
     }

   e_comp_wl_input_pointer_xy_get(&x, &y);
   _e_comp_wl_input_inject_mouse_post(pressed ? ECORE_EVENT_MOUSE_BUTTON_DOWN
                              : ECORE_EVENT_MOUSE_BUTTON_UP, 0, b, x, y, timestamp, stamp);
}

E_API void
e_comp_wl_input_inject_pointer_axis(Eina_Bool horizontal, int steps, unsigned int timestamp,
                                    uint64_t stamp)
{
   Ecore_Event_Mouse_Wheel *ev;
   int x, y;

   ev = calloc(1, sizeof(*ev));
   if (!ev) return;

   e_comp_wl_input_pointer_xy_get(&x, &y);
   ev->window = e_comp->ee_win;
   ev->event_window = e_comp->ee_win;
   ev->root_window = e_comp->ee_win;
   ev->timestamp = timestamp;
   ev->same_screen = 1;
   ev->direction = horizontal ? 1 : 0;
   ev->z = steps;
   ev->x = ev->root.x = x;
   ev->y = ev->root.y = y;

   _e_comp_wl_input_inject_post(ECORE_EVENT_MOUSE_WHEEL, ev, _e_comp_wl_input_inject_free,
                                timestamp, stamp);
}

static E_Comp_Wl_Input_Touch *
_e_comp_wl_input_inject_touch_find(int id)
{
   E_Comp_Wl_Input_Touch *t;
   Eina_List *l;

   EINA_LIST_FOREACH(_inject_touches, l, t)
     {
        if (t->id == id) return t;
     }
   return NULL;
}

/* ecore_input_evas turns an event with a non-zero multi.device into an evas
 * multi event, and E forwards that device number as the wl_touch id. Device
 * 0 is the pointer, which is why a touch id has to be positive. */
E_API void
e_comp_wl_input_inject_touch(int id, int x, int y, E_Comp_Wl_Touch_Phase phase,
                             unsigned int timestamp, uint64_t stamp)
{
   E_Comp_Wl_Input_Touch *t;

   EINA_SAFETY_ON_TRUE_RETURN(id <= 0);

   t = _e_comp_wl_input_inject_touch_find(id);
   switch (phase)
     {
      case E_COMP_WL_TOUCH_DOWN:
        if (!t)
          {
             t = calloc(1, sizeof(*t));
             if (!t) return;
             t->id = id;
             _inject_touches = eina_list_append(_inject_touches, t);
          }
        t->x = x;
        t->y = y;
        _e_comp_wl_input_inject_mouse_post(ECORE_EVENT_MOUSE_BUTTON_DOWN, id, 1, x, y, timestamp,
                                           stamp);
        break;

      case E_COMP_WL_TOUCH_MOVE:
        if (!t) return;
        t->x = x;
        t->y = y;
        _e_comp_wl_input_inject_move_post(id, x, y, timestamp, stamp);
        break;

      case E_COMP_WL_TOUCH_UP:
        if (!t) return;
        _inject_touches = eina_list_remove(_inject_touches, t);
        _e_comp_wl_input_inject_mouse_post(ECORE_EVENT_MOUSE_BUTTON_UP, id, 1, t->x, t->y,
                                           timestamp, stamp);
        free(t);
        break;
     }
}

/* An Ecore_Event_Key modifier for each xkb modifier a key event reports.
 * The lock bits are set when the modifier is locked rather than held. AltGr
 * is the level three modifier, which the ISO_Level3_Shift key sets. */
static const struct
{
   const char *name;
   unsigned int modifier;
   unsigned int lock;
} _inject_modifiers[] =
{
   { XKB_MOD_NAME_CTRL, ECORE_EVENT_MODIFIER_CTRL, 0 },
   { XKB_MOD_NAME_ALT, ECORE_EVENT_MODIFIER_ALT, 0 },
   { XKB_MOD_NAME_SHIFT, ECORE_EVENT_MODIFIER_SHIFT, 0 },
   { XKB_MOD_NAME_LOGO, ECORE_EVENT_MODIFIER_WIN, 0 },
   { "LevelThree", ECORE_EVENT_MODIFIER_ALTGR, 0 },
   { XKB_MOD_NAME_NUM, ECORE_EVENT_MODIFIER_NUM, ECORE_EVENT_LOCK_NUM },
   { XKB_MOD_NAME_CAPS, ECORE_EVENT_MODIFIER_CAPS, ECORE_EVENT_LOCK_CAPS },
};

static struct xkb_state *
_e_comp_wl_input_inject_key_state_get(void)
{
   struct xkb_state *state = _inject_state;

   if (!e_comp_wl->xkb.keymap) return NULL;
   if (_inject_keymap != e_comp_wl->xkb.keymap)
     {
        E_FREE_FUNC(_inject_state, xkb_state_unref);
        E_FREE_FUNC(_inject_keymap, xkb_keymap_unref);
        _inject_held = eina_list_free(_inject_held);
        _inject_keymap = xkb_keymap_ref(e_comp_wl->xkb.keymap);
        state = _inject_state = xkb_state_new(_inject_keymap);
        if (!state) return NULL;
     }

   if ((!_inject_keys_queued) && e_comp_wl->xkb.state)
     xkb_state_update_mask(state,
                           xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED),
                           xkb_state_serialize_mods(e_comp_wl->xkb.state,
                                                    XKB_STATE_MODS_LATCHED),
                           xkb_state_serialize_mods(e_comp_wl->xkb.state,
                                                    XKB_STATE_MODS_LOCKED),
                           0, 0,
                           xkb_state_serialize_layout(e_comp_wl->xkb.state,
                                                      XKB_STATE_LAYOUT_EFFECTIVE));
   return state;
}

static void
_e_comp_wl_input_inject_keysym_name_get(xkb_keysym_t sym, xkb_keycode_t code, char *buf, int size)
{
   if (xkb_keysym_get_name(sym, buf, size) > 0) return;
   snprintf(buf, size, "Keycode-%u", code);
}

/* Called once the event has been dispatched, whatever became of it. */
static void
_e_comp_wl_input_inject_key_free(void *data, void *ev)
{
   _inject_keys_queued--;
   _e_comp_wl_input_inject_free(data, ev);
}

E_API void
e_comp_wl_input_inject_key(unsigned int keycode, Eina_Bool pressed, unsigned int timestamp,
                           uint64_t stamp)
{
   Ecore_Event_Key *ev;
   Eina_List *held;
   struct xkb_state *state;
   const xkb_keysym_t *syms;
   xkb_keycode_t code;
   xkb_keysym_t sym;
   xkb_layout_index_t layout;
   char key[64], keyname[64], string[16] = "";
   unsigned int modifiers = 0, i;
   int key_len, name_len, string_len;

   EINA_SAFETY_ON_NULL_RETURN(e_comp_wl);
   state = _e_comp_wl_input_inject_key_state_get();
   EINA_SAFETY_ON_NULL_RETURN(state);

   /* A code that is not a key of the keymap is dropped here, before it
    * could be taken for one by the bindings or the client. Evdev codes
    * are 8 below the xkb ones. */
   if (keycode > (XKB_KEYCODE_MAX - 8))
     {
        WRN("key code %u is out of range", keycode);
        return;
     }
   code = keycode + 8;
   layout = xkb_state_key_get_layout(state, code);
   if ((layout == XKB_LAYOUT_INVALID) ||
       (xkb_keymap_key_get_syms_by_level(_inject_keymap, code, layout, 0, &syms) < 1))
     {
        WRN("key code %u is not in the keymap", keycode);
        return;
     }

   /* A press of a key that is down is a repeat, and a release of one that is
    * not down is nothing: E drops the first, and the xkb state would count
    * the press twice and keep the key's modifier after its release. */
   held = eina_list_data_find_list(_inject_held, (void *)(uintptr_t)keycode);
   if (pressed == !!held) return;
   if (pressed)
     _inject_held = eina_list_append(_inject_held, (void *)(uintptr_t)keycode);
   else
     _inject_held = eina_list_remove_list(_inject_held, held);

   /* As ecore_wl2 and ecore_x report it: the name is the key without
    * modifiers, the key what the held modifiers make of it, and the
    * modifiers are those held before this key. */
   sym = xkb_state_key_get_one_sym(state, code);
   _e_comp_wl_input_inject_keysym_name_get(syms[0], code, keyname, sizeof(keyname));
   _e_comp_wl_input_inject_keysym_name_get(sym, code, key, sizeof(key));
   if (xkb_state_key_get_utf8(state, code, string, sizeof(string)) < 1)
     string[0] = '\0';
   for (i = 0; i < EINA_C_ARRAY_LENGTH(_inject_modifiers); i++)
     {
        if (xkb_state_mod_name_is_active(state, _inject_modifiers[i].name,
                                         XKB_STATE_MODS_DEPRESSED |
                                         XKB_STATE_MODS_LATCHED) > 0)
          modifiers |= _inject_modifiers[i].modifier;
        if (_inject_modifiers[i].lock &&
            (xkb_state_mod_name_is_active(state, _inject_modifiers[i].name,
                                          XKB_STATE_MODS_LOCKED) > 0))
          modifiers |= _inject_modifiers[i].lock;
     }
   xkb_state_update_key(state, code, pressed ? XKB_KEY_DOWN : XKB_KEY_UP);

   name_len = strlen(keyname);
   key_len = strlen(key);
   string_len = strlen(string);
   ev = calloc(1, sizeof(*ev) + name_len + key_len + string_len + 3);
   if (!ev) return;

   ev->keyname = (char *)(ev + 1);
   ev->key = ev->keyname + name_len + 1;
   ev->compose = string_len ? ev->key + key_len + 1 : NULL;
   ev->string = ev->compose;
   strcpy((char *)ev->keyname, keyname);
   strcpy((char *)ev->key, key);
   if (string_len) strcpy((char *)ev->compose, string);

   ev->window = e_comp->ee_win;
   ev->event_window = e_comp->ee_win;
   ev->timestamp = timestamp;
   ev->modifiers = modifiers;
   ev->keycode = code;
   _inject_keys_queued++;
   _e_comp_wl_input_inject_post(pressed ? ECORE_EVENT_KEY_DOWN : ECORE_EVENT_KEY_UP, ev,
                                _e_comp_wl_input_inject_key_free, timestamp, stamp);
}
