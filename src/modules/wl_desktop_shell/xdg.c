#define E_COMP_WL
#include "e.h"
#include "e_mod_main.h"

#include "xdg-shell-server-protocol.h"
#include "xdg-decoration-unstable-v1-server-protocol.h"

/* Every object is created at the version xdg_wm_base was bound at. */
#define XDG_WM_BASE_SERVER_VERSION 6

typedef enum
{
   STATE_MAXIMIZED = (1 << 0),
   STATE_UNMAXIMIZED = (1 << 1),
   STATE_FULLSCREEN = (1 << 2),
   STATE_UNFULLSCREEN = (1 << 3),
} State;

typedef struct Pending_State
{
   State state;
   uint32_t serial;
} Pending_State;

typedef struct vF_Shell_Data
{
   struct wl_resource *resource;
   Eina_List *surfaces;
   Eina_List *positioners;
} vF_Shell_Data;

typedef struct Positioner
{
   vF_Shell_Data *v;
   struct wl_resource *res;
   Evas_Coord_Size size;
   Eina_Rectangle anchor_rect;
   enum xdg_positioner_anchor anchor;
   enum xdg_positioner_gravity gravity;
   enum xdg_positioner_constraint_adjustment constrain;
   Evas_Coord_Point offset;
   Eina_Bool reactive;
} Positioner;

/* E_Client -> a copy of the Positioner that placed it. A client may destroy
 * the positioner as soon as get_popup returns, and a reactive popup has to
 * be placed again later. */
static Eina_Hash *xdg_popup_positioners;
static Ecore_Event_Handler *xdg_popup_move_handler;

static void _apply_positioner(E_Client *ec, Positioner *p);

static void
_e_xdg_shell_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   vF_Shell_Data *v = wl_resource_get_user_data(resource);
   if (v->surfaces)
     wl_resource_post_error(resource, XDG_WM_BASE_ERROR_DEFUNCT_SURFACES, "shell destroyed before surfaces");
   wl_resource_destroy(resource);
}

static void
_validate_size(struct wl_resource *resource, int32_t value)
{
   if (value <= 0)
     wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT, "Invalid size passed");
}

static void
_validate_size_negative(struct wl_resource *resource, int32_t value)
{
   if (value < 0)
     wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT, "Invalid size passed");
}

static void
_e_xdg_positioner_set_size(struct wl_client *wl_client EINA_UNUSED, struct wl_resource *resource, int32_t w, int32_t h)
{
   Positioner *p = wl_resource_get_user_data(resource);

   _validate_size(resource, w);
   _validate_size(resource, h);

   p->size.w = w;
   p->size.h = h;
}

static void
_e_xdg_positioner_set_anchor_rect(struct wl_client *wl_client EINA_UNUSED, struct wl_resource *resource, int32_t x, int32_t y, int32_t w, int32_t h)
{
   Positioner *p = wl_resource_get_user_data(resource);

   _validate_size_negative(resource, w);
   _validate_size_negative(resource, h);

   EINA_RECTANGLE_SET(&p->anchor_rect, x, y, w, h);
}

/* In stable xdg-shell, anchor and gravity are sequential enums (none=0,
 * top=1, bottom=2, left=3, right=4, top_left=5, ...), not the bitmasks
 * zxdg_positioner_v6 used, so they cannot be tested with &.
 * constraint_adjustment is a real bitfield. */
static Eina_Bool
_anchor_is_left(enum xdg_positioner_anchor a)
{
   return (a == XDG_POSITIONER_ANCHOR_LEFT) ||
          (a == XDG_POSITIONER_ANCHOR_TOP_LEFT) ||
          (a == XDG_POSITIONER_ANCHOR_BOTTOM_LEFT);
}

static Eina_Bool
_anchor_is_right(enum xdg_positioner_anchor a)
{
   return (a == XDG_POSITIONER_ANCHOR_RIGHT) ||
          (a == XDG_POSITIONER_ANCHOR_TOP_RIGHT) ||
          (a == XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
}

static Eina_Bool
_anchor_is_top(enum xdg_positioner_anchor a)
{
   return (a == XDG_POSITIONER_ANCHOR_TOP) ||
          (a == XDG_POSITIONER_ANCHOR_TOP_LEFT) ||
          (a == XDG_POSITIONER_ANCHOR_TOP_RIGHT);
}

static Eina_Bool
_anchor_is_bottom(enum xdg_positioner_anchor a)
{
   return (a == XDG_POSITIONER_ANCHOR_BOTTOM) ||
          (a == XDG_POSITIONER_ANCHOR_BOTTOM_LEFT) ||
          (a == XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
}

/* Mirror one axis and keep the other half of a corner: flipping x on
 * top_left gives top_right. */
static enum xdg_positioner_anchor
_anchor_flip_x(enum xdg_positioner_anchor a)
{
   switch (a)
     {
      case XDG_POSITIONER_ANCHOR_LEFT:         return XDG_POSITIONER_ANCHOR_RIGHT;
      case XDG_POSITIONER_ANCHOR_RIGHT:        return XDG_POSITIONER_ANCHOR_LEFT;
      case XDG_POSITIONER_ANCHOR_TOP_LEFT:     return XDG_POSITIONER_ANCHOR_TOP_RIGHT;
      case XDG_POSITIONER_ANCHOR_TOP_RIGHT:    return XDG_POSITIONER_ANCHOR_TOP_LEFT;
      case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:  return XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT;
      case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT: return XDG_POSITIONER_ANCHOR_BOTTOM_LEFT;
      default:                                 return a;  /* none, top, bottom */
     }
}

static enum xdg_positioner_anchor
_anchor_flip_y(enum xdg_positioner_anchor a)
{
   switch (a)
     {
      case XDG_POSITIONER_ANCHOR_TOP:          return XDG_POSITIONER_ANCHOR_BOTTOM;
      case XDG_POSITIONER_ANCHOR_BOTTOM:       return XDG_POSITIONER_ANCHOR_TOP;
      case XDG_POSITIONER_ANCHOR_TOP_LEFT:     return XDG_POSITIONER_ANCHOR_BOTTOM_LEFT;
      case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:  return XDG_POSITIONER_ANCHOR_TOP_LEFT;
      case XDG_POSITIONER_ANCHOR_TOP_RIGHT:    return XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT;
      case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT: return XDG_POSITIONER_ANCHOR_TOP_RIGHT;
      default:                                 return a;  /* none, left, right */
     }
}

/* The gravity enum has the same values as the anchor one. */
#define _gravity_is_left(g)   _anchor_is_left((enum xdg_positioner_anchor)(g))
#define _gravity_is_right(g)  _anchor_is_right((enum xdg_positioner_anchor)(g))
#define _gravity_is_top(g)    _anchor_is_top((enum xdg_positioner_anchor)(g))
#define _gravity_is_bottom(g) _anchor_is_bottom((enum xdg_positioner_anchor)(g))
#define _gravity_flip_x(g) \
  ((enum xdg_positioner_gravity)_anchor_flip_x((enum xdg_positioner_anchor)(g)))
#define _gravity_flip_y(g) \
  ((enum xdg_positioner_gravity)_anchor_flip_y((enum xdg_positioner_anchor)(g)))

static void
_e_xdg_positioner_set_anchor(struct wl_client *wl_client EINA_UNUSED, struct wl_resource *resource, enum xdg_positioner_anchor anchor)
{
   Positioner *p = wl_resource_get_user_data(resource);

   if (anchor > XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT)
     {
        wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
                               "anchor %u is not a value of the anchor enum", anchor);
        return;
     }
   p->anchor = anchor;
}

static void
_e_xdg_positioner_set_gravity(struct wl_client *wl_client EINA_UNUSED, struct wl_resource *resource, enum xdg_positioner_gravity gravity)
{
   Positioner *p = wl_resource_get_user_data(resource);

   if (gravity > XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT)
     {
        wl_resource_post_error(resource, XDG_POSITIONER_ERROR_INVALID_INPUT,
                               "gravity %u is not a value of the gravity enum", gravity);
        return;
     }
   p->gravity = gravity;
}

static void
_e_xdg_positioner_set_constraint_adjustment(struct wl_client *wl_client EINA_UNUSED, struct wl_resource *resource, enum xdg_positioner_constraint_adjustment constraint_adjustment)
{
   Positioner *p = wl_resource_get_user_data(resource);

   p->constrain = constraint_adjustment;
}

static void
_e_xdg_positioner_set_offset(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t x, int32_t y)
{
   Positioner *p = wl_resource_get_user_data(resource);

   p->offset.x = x;
   p->offset.y = y;
}

static void
_e_xdg_positioner_set_reactive(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Positioner *p = wl_resource_get_user_data(resource);

   p->reactive = EINA_TRUE;
}

/* A popup is placed against the parent's current geometry, not against
 * the one a pending configure will give it, so these two are not used. */
static void
_e_xdg_positioner_set_parent_size(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, int32_t w EINA_UNUSED, int32_t h EINA_UNUSED)
{
}

static void
_e_xdg_positioner_set_parent_configure(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t serial EINA_UNUSED)
{
}

static void
_e_xdg_positioner_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct xdg_positioner_interface _e_xdg_positioner_interface =
{
   .destroy = _e_xdg_positioner_destroy,
   .set_size = _e_xdg_positioner_set_size,
   .set_anchor_rect = _e_xdg_positioner_set_anchor_rect,
   .set_anchor = _e_xdg_positioner_set_anchor,
   .set_gravity = _e_xdg_positioner_set_gravity,
   .set_constraint_adjustment = _e_xdg_positioner_set_constraint_adjustment,
   .set_offset = _e_xdg_positioner_set_offset,
   .set_reactive = _e_xdg_positioner_set_reactive,
   .set_parent_size = _e_xdg_positioner_set_parent_size,
   .set_parent_configure = _e_xdg_positioner_set_parent_configure,
};

static void
_e_xdg_shell_positioner_destroy(struct wl_resource *resource)
{
   Positioner *p;

   p = wl_resource_get_user_data(resource);
   if (!p) return;
   if (p->v) p->v->positioners = eina_list_remove(p->v->positioners, p);
   free(p);
}

static void
_e_xdg_shell_cb_positioner_create(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
   struct wl_resource *res;
   vF_Shell_Data *v;
   Positioner *p;

   v = wl_resource_get_user_data(resource);
   res = wl_resource_create(client, &xdg_positioner_interface,
                            wl_resource_get_version(resource), id);
   p = E_NEW(Positioner, 1);
   p->v = v;
   p->res = res;
   p->anchor_rect.w = p->anchor_rect.h = -1;
   v->positioners = eina_list_append(v->positioners, p);
   wl_resource_set_implementation(res, &_e_xdg_positioner_interface, p, _e_xdg_shell_positioner_destroy);
   wl_resource_set_user_data(res, p);
}

static void
_e_xdg_shell_surface_configure(struct wl_resource *resource, Evas_Coord x, Evas_Coord y, Evas_Coord w, Evas_Coord h)
{
   E_Shell_Data *shd;
   E_Client *ec;

   /* DBG("XDG_SHELL: Surface Configure: %d \t%d %d %d %d",  */
   /*     wl_resource_get_id(resource), x, y, w, h); */

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   shd = ec->comp_data->shell.data;
   if (shd->size_serial && (shd->acked_serial >= shd->size_serial))
     shd->size_serial = 0;
   if (e_client_util_is_popup(ec))
     {
        /* A popup's size comes from its positioner, possibly shrunk by
         * constraint_adjustment, not from the buffer the client attaches. */
        e_comp_object_frame_wh_unadjust(ec->frame, ec->w, ec->h, &w, &h);
        e_client_util_move_resize_without_frame(ec, x, y, w, h);
        return;
     }
   if (ec->placed)
     e_client_util_move_resize_without_frame(ec, x, y, w, h);
   else
     e_client_util_resize_without_frame(ec, w, h);
}

static void
_e_xdg_shell_surface_ping(struct wl_resource *resource)
{
   E_Client *ec;
   uint32_t serial;
   struct wl_client *client;
   struct wl_resource *xdg_shell;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   client = wl_resource_get_client(resource);
   xdg_shell = eina_hash_find(xdg_shell_resources, &client);

   if (!xdg_shell) return;
   serial = wl_display_next_serial(e_comp_wl->wl.disp);
   xdg_wm_base_send_ping(xdg_shell, serial);
}

static void
_e_xdg_shell_surface_map(struct wl_resource *resource)
{
   E_Client *ec;

   /* DBG("XDG_SHELL: Map Surface: %d", wl_resource_get_id(resource)); */

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if ((!ec->comp_data->mapped) && (e_pixmap_usable_get(ec->pixmap)))
     {
        /* map this surface if needed */
        ec->visible = EINA_TRUE;
        ec->comp_data->mapped = EINA_TRUE;
        evas_object_show(ec->frame);
        if (!e_client_util_desk_visible(ec, e_desk_current_get(ec->zone)))
          evas_object_hide(ec->frame);

        /* FIXME: sometimes popup surfaces Do Not raise above their
         * respective parents... */
        /* if (e_client_util_is_popup(ec)) */
        /*   e_client_raise_latest_set(ec); */

        /* xdg_popup.grab gives the popup the keyboard; the request comes
         * before the first commit, so focus it once it maps. */
        if (ec->comp_data->grab)
          evas_object_focus_set(ec->frame, 1);
     }
}

static void
_e_xdg_shell_surface_unmap(struct wl_resource *resource)
{
   E_Client *ec;

   /* DBG("XDG_SHELL: Unmap Surface: %d", wl_resource_get_id(resource)); */

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   if (!ec->comp_data->mapped) return;
   ec->visible = EINA_FALSE;
   evas_object_hide(ec->frame);
   ec->comp_data->mapped = EINA_FALSE;
   while (ec->transients)
     {
        E_Client *cec = eina_list_data_get(ec->transients);
        e_shell_surface_parent_set(cec, ec->parent ? ec->parent->comp_data->surface : NULL);
     }
   ec->comp_data->need_xdg_configure = 1;
}

static void
_e_xdg_surface_state_add(struct wl_resource *resource, struct wl_array *states, uint32_t state)
{
  uint32_t *s;

   s = wl_array_add(states, sizeof(*s));
  if (s)
    *s = state;
  else
    wl_resource_post_no_memory(resource);
}

/* An edge is tiled when it is up against something, so the client draws
 * no shadow or rounded corner there. E_MAXIMIZE_LEFT and RIGHT include
 * both direction bits, so test for them before the plain axes. */
static void
_e_xdg_surface_tiled_states_add(struct wl_resource *resource, struct wl_array *states, E_Maximize dir)
{
   if ((dir == E_MAXIMIZE_LEFT) || (dir == E_MAXIMIZE_HORIZONTAL) ||
       (dir == E_MAXIMIZE_BOTH))
     _e_xdg_surface_state_add(resource, states, XDG_TOPLEVEL_STATE_TILED_LEFT);
   if ((dir == E_MAXIMIZE_RIGHT) || (dir == E_MAXIMIZE_HORIZONTAL) ||
       (dir == E_MAXIMIZE_BOTH))
     _e_xdg_surface_state_add(resource, states, XDG_TOPLEVEL_STATE_TILED_RIGHT);
   if ((dir == E_MAXIMIZE_LEFT) || (dir == E_MAXIMIZE_RIGHT) ||
       (dir == E_MAXIMIZE_VERTICAL) || (dir == E_MAXIMIZE_BOTH))
     {
        _e_xdg_surface_state_add(resource, states, XDG_TOPLEVEL_STATE_TILED_TOP);
        _e_xdg_surface_state_add(resource, states, XDG_TOPLEVEL_STATE_TILED_BOTTOM);
     }
}

/* Sent once, when the role is taken, which is before the first configure. */
static void
_e_xdg_toplevel_wm_capabilities_send(struct wl_resource *resource)
{
   struct wl_array caps;
   uint32_t *c;

   if (wl_resource_get_version(resource) < XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
     return;

   wl_array_init(&caps);
   c = wl_array_add(&caps, sizeof(*c) * 4);
   if (c)
     {
        c[0] = XDG_TOPLEVEL_WM_CAPABILITIES_WINDOW_MENU;
        c[1] = XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE;
        c[2] = XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN;
        c[3] = XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE;
        xdg_toplevel_send_wm_capabilities(resource, &caps);
     }
   wl_array_release(&caps);
}

static void
_e_xdg_toplevel_configure_bounds_send(struct wl_resource *resource, E_Client *ec)
{
   int zw, zh, scale;

   if (wl_resource_get_version(resource) < XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION)
     return;
   if (!ec->zone) return;

   e_zone_useful_geometry_get(ec->zone, NULL, NULL, &zw, &zh);
   scale = e_comp_wl_client_scale_get(ec);
   xdg_toplevel_send_configure_bounds(resource, zw / scale, zh / scale);
}

static Eina_Bool
_e_xdg_toplevel_suspended_get(struct wl_resource *resource, E_Client *ec)
{
   return ec->iconic &&
     (wl_resource_get_version(resource) >= XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION) &&
     (!e_comp_object_iconic_preview_visibility_check(ec->frame));
}

static void
_xdg_shell_surface_send_configure(struct wl_resource *resource, Eina_Bool fullscreen, Eina_Bool maximized, uint32_t edges, int32_t width, int32_t height)
{
   struct wl_array states;
   uint32_t serial;
   E_Client *focused, *ec;
   E_Shell_Data *shd;
   State pending = 0;
   Eina_Bool suspended, activated = EINA_FALSE;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_client_util_is_popup(ec)) return;
   /* Canvas pixels in, surface-local units out. */
   width /= e_comp_wl_client_scale_get(ec);
   height /= e_comp_wl_client_scale_get(ec);
   focused = e_client_focused_get();
   if (ec == focused)
     activated = 1;
   else if (focused && focused->parent)
     {
        do
          {
             if (focused->parent != ec)
               focused = focused->parent;
             else
               activated = 1;
          } while (focused && (!activated));
     }
   shd = ec->comp_data->shell.data;
   suspended = _e_xdg_toplevel_suspended_get(resource, ec);
   /* 0x0 lets the client choose its size, and would take back a size it was
    * given but has not drawn yet: the latest configure wins. */
   if (shd->size_serial && (!width) && (!height))
     width = shd->width, height = shd->height;
   /* A surface mapping again waits for a configure, however like the last
    * one it would be. */
   if ((!ec->comp_data->need_xdg_configure) &&
       (shd->edges == edges) && (shd->width == width) && (shd->height == height) &&
       (shd->fullscreen == fullscreen) &&
       (shd->maximized == maximized) &&
       (shd->activated == activated) &&
       (shd->suspended == suspended)) return;
   //L("CONFIGURE %dx%d | max(%d) | full(%d)", width, height, maximized, fullscreen);
   shd->edges = edges;
   shd->width = width;
   shd->height = height;
   if (shd->fullscreen != fullscreen)
     {
        if (fullscreen)
          pending |= STATE_FULLSCREEN;
        else if (ec->fullscreen)
          pending |= STATE_UNFULLSCREEN;
     }
   shd->fullscreen = fullscreen;
   if (shd->maximized != maximized)
     {
        if (maximized)
          pending |= STATE_MAXIMIZED;
        else if (ec->maximized || ec->comp_data->unmax)
          pending |= STATE_UNMAXIMIZED;
     }
   shd->maximized = maximized;
   shd->activated = activated;
   shd->suspended = suspended;
   wl_array_init(&states);

   if (fullscreen)
     _e_xdg_surface_state_add(resource, &states, XDG_TOPLEVEL_STATE_FULLSCREEN);
   else if (maximized)
     {
        E_Maximize dir = ec->maximized & E_MAXIMIZE_DIRECTION;

        /* A half-screen snap or a one-axis maximize is not maximized: a
         * client told so lays itself out for the whole work area. Before
         * v2 there is no other word for it. The configure can also go out
         * before ec->maximized is set, and then it is a plain maximize. */
        if (!dir) dir = E_MAXIMIZE_BOTH;
        if ((dir == E_MAXIMIZE_BOTH) ||
            (wl_resource_get_version(resource) < XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION))
          _e_xdg_surface_state_add(resource, &states, XDG_TOPLEVEL_STATE_MAXIMIZED);
        /* A maximized window is against all four edges too. A client that
         * draws its own shadow uses them to drop it: Chromium told only
         * maximized keeps its shadow insets, and on restore takes them out
         * of the size it is given, shrinking by 32px each cycle. */
        if (wl_resource_get_version(resource) >= XDG_TOPLEVEL_STATE_TILED_LEFT_SINCE_VERSION)
          _e_xdg_surface_tiled_states_add(resource, &states, dir);
     }
   if (edges)
     _e_xdg_surface_state_add(resource, &states, XDG_TOPLEVEL_STATE_RESIZING);
   if (activated)
     _e_xdg_surface_state_add(resource, &states, XDG_TOPLEVEL_STATE_ACTIVATED);
   if (suspended)
     _e_xdg_surface_state_add(resource, &states, XDG_TOPLEVEL_STATE_SUSPENDED);

   _e_xdg_toplevel_configure_bounds_send(resource, ec);
   serial = wl_display_next_serial(e_comp_wl->wl.disp);
   if (width || height) shd->size_serial = serial;
   xdg_toplevel_send_configure(resource, width, height, &states);
   {
      Pending_State *ps;

      ps = E_NEW(Pending_State, 1);
      ps->state = pending;
      ps->serial = serial;
      shd->pending = eina_list_append(shd->pending, ps);
   }
   xdg_surface_send_configure(shd->surface, serial);

   wl_array_release(&states);
   ec->comp_data->need_xdg_configure = 0;
}

static void
_e_xdg_shell_surface_configure_send(struct wl_resource *resource, uint32_t edges, int32_t width, int32_t height)
{
   E_Client *ec;
   int scale;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   /* Canvas pixels in, surface-local units out. */
   scale = e_comp_wl_client_scale_get(ec);
   if (e_client_util_is_popup(ec))
     {
        E_Shell_Data *shd;
        uint32_t serial;

        shd = ec->comp_data->shell.data;
        serial = wl_display_next_serial(e_comp_wl->wl.disp);
        xdg_popup_send_configure(resource,
                                (ec->x - ec->parent->x) / scale, (ec->y - ec->parent->y) / scale,
                                (width ?: ec->w) / scale, (height ?: ec->h) / scale);
        xdg_surface_send_configure(shd->surface, serial);
        ec->comp_data->need_xdg_configure = 0;
        return;
     }

   _xdg_shell_surface_send_configure(resource, ec->fullscreen, !!ec->maximized || ec->comp_data->max, edges, width, height);
}

static void
_e_xdg_toplevel_suspension_update(struct wl_resource *resource)
{
   E_Client *ec = wl_resource_get_user_data(resource);
   E_Shell_Data *shd = ec->comp_data->shell.data;

   if (shd->suspended != _e_xdg_toplevel_suspended_get(resource, ec))
     _e_xdg_shell_surface_configure_send(resource, shd->edges, 0, 0);
}

static void
_e_xdg_popup_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_xdg_popup_grab_dismiss(E_Client *ec)
{
   xdg_popup_send_popup_done(ec->comp_data->shell.surface);
   ec->comp_data->grab = 0;
}

static void
_e_xdg_popup_cb_grab(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *seat EINA_UNUSED, uint32_t serial EINA_UNUSED)
{
   E_Client *ec;

   ec = wl_resource_get_user_data(resource);
   if ((!ec) || e_object_is_del(E_OBJECT(ec)))
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                                "No Client For Shell Surface");
        return;
     }
   if (ec->comp_data->mapped)
     {
        wl_resource_post_error(resource, XDG_POPUP_ERROR_INVALID_GRAB,
                                "grab requested on mapped popup");
        return;
     }
   if (e_client_util_is_popup(ec->parent) && (!ec->parent->comp_data->grab))
     {
        wl_resource_post_error(resource, XDG_POPUP_ERROR_INVALID_GRAB,
                                "grab requested on ungrabbed nested popup");
        return;
     }
   e_comp_wl_grab_client_add(ec, _e_xdg_popup_grab_dismiss);
}

static void
_xdg_popup_positioner_remember(E_Client *ec, Positioner *p)
{
   Positioner *copy;

   if (!p->reactive)
     {
        if (xdg_popup_positioners)
          eina_hash_del_by_key(xdg_popup_positioners, &ec);
        return;
     }
   if (!xdg_popup_positioners)
     xdg_popup_positioners = eina_hash_pointer_new(free);
   copy = malloc(sizeof(*copy));
   if (!copy) return;
   memcpy(copy, p, sizeof(*copy));
   copy->res = NULL;
   copy->v = NULL;
   eina_hash_set(xdg_popup_positioners, &ec, copy);
}

static void
_xdg_popup_positioner_forget(E_Client *ec)
{
   if (xdg_popup_positioners) eina_hash_del_by_key(xdg_popup_positioners, &ec);
}

/* _apply_positioner writes ec->x and ec->y, which places a popup that is
 * not mapped yet. A mapped one has to be moved. */
static void
_xdg_popup_place(E_Client *ec, Positioner *p)
{
   int ox = ec->x, oy = ec->y, nx, ny;

   _apply_positioner(ec, p);
   nx = ec->x;
   ny = ec->y;
   ec->client.x = nx;
   ec->client.y = ny;
   if (!ec->comp_data->mapped) return;

   ec->x = ox;
   ec->y = oy;
   e_client_util_move_without_frame(ec, nx, ny);
}

static void
_e_xdg_popup_cb_reposition(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *positioner_resource, uint32_t token)
{
   E_Client *ec;
   Positioner *p;

   ec = wl_resource_get_user_data(resource);
   if ((!ec) || e_object_is_del(E_OBJECT(ec)))
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   p = wl_resource_get_user_data(positioner_resource);
   if ((!p) || (!p->size.w) || (p->anchor_rect.w < 0))
     {
        wl_resource_post_error(resource, XDG_WM_BASE_ERROR_INVALID_POSITIONER,
                               "invalid positioner");
        return;
     }
   if (!ec->parent) return;

   _xdg_popup_positioner_remember(ec, p);
   _xdg_popup_place(ec, p);

   xdg_popup_send_repositioned(resource, token);
   _e_xdg_shell_surface_configure_send(ec->comp_data->shell.surface, 0, 0, 0);
}

static const struct xdg_popup_interface _e_xdg_popup_interface = {
   _e_xdg_popup_cb_destroy,
   _e_xdg_popup_cb_grab,
   _e_xdg_popup_cb_reposition,
};

static void
_e_xdg_surface_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec = wl_resource_get_user_data(resource);
   E_Shell_Data *shd;

   /* The role object has to be destroyed first, and the error belongs to the
    * shell, not to the surface being destroyed. It is checked here rather
    * than in the resource destructor, which also runs when a client
    * disconnects and its objects go in no particular order. */
   if ((ec) && (!e_object_is_del(E_OBJECT(ec))) && (ec->comp_data) &&
       (ec->comp_data->shell.surface))
     {
        shd = ec->comp_data->shell.data;
        if ((shd) && (shd->shell))
          {
             wl_resource_post_error(((vF_Shell_Data *)shd->shell)->resource,
                                    XDG_WM_BASE_ERROR_DEFUNCT_SURFACES,
                                    "xdg_surface destroyed before its role object");
             return;
          }
     }
   wl_resource_destroy(resource);
}

static void
_e_xdg_surface_cb_ack_configure(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t serial)
{
   E_Client *ec;
   Pending_State *ps;
   E_Shell_Data *shd;
   Eina_List *l, *ll;

   ec = wl_resource_get_user_data(resource);
   if (!ec)
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                                "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   shd = ec->comp_data->shell.data;
   shd->acked_serial = serial;
   EINA_LIST_FOREACH_SAFE(shd->pending, l, ll, ps)
     {
        if (ps->serial > serial) break;
        if (ps->state & STATE_FULLSCREEN)
          {
             ec->comp_data->shell.set.fullscreen = 1;
             ec->comp_data->shell.set.unfullscreen = 0;
          }
        if (ps->state & STATE_UNFULLSCREEN)
          {
             ec->comp_data->shell.set.unfullscreen = 1;
             ec->comp_data->shell.set.fullscreen = 0;
          }
        if (ps->state & STATE_MAXIMIZED)
          {
             ec->comp_data->shell.set.maximize = 1;
             ec->comp_data->shell.set.unmaximize = 0;
             if (!ec->comp_data->max)
               ec->comp_data->max = (e_config->maximize_policy & E_MAXIMIZE_TYPE) | E_MAXIMIZE_BOTH;
          }
        if (ps->state & STATE_UNMAXIMIZED)
          {
             ec->comp_data->shell.set.unmaximize = 1;
             ec->comp_data->shell.set.maximize = 0;
             if (!ec->comp_data->unmax)
               ec->comp_data->unmax = (e_config->maximize_policy & E_MAXIMIZE_TYPE) | E_MAXIMIZE_BOTH;
          }
        shd->pending = eina_list_remove_list(shd->pending, l);
        free(ps);
     }
}

static void
_e_xdg_surface_cb_window_geometry_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t x, int32_t y, int32_t w, int32_t h)
{
   E_Client *ec;
   int scale;

   ec = wl_resource_get_user_data(resource);
   if (!ec)
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                                "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   /* Kept in canvas pixels, like the frame geometry it sets. */
   scale = e_comp_wl_client_scale_get(ec);
   EINA_RECTANGLE_SET(&ec->comp_data->shell.window,
                      x * scale, y * scale, w * scale, h * scale);
   //DBG("XDG_SHELL: Window Geom Set: %d \t%d %d, %d %d", wl_resource_get_id(resource), x, y, w, h);
}

static void
_e_xdg_toplevel_cb_maximized_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec;
   E_Shell_Data *shd;
   int w, h;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if (ec->lock_user_maximize) return;
   if (ec->fullscreen)
     {
        w = ec->w, h = ec->h;
        ec->saved.maximized = e_config->maximize_policy | E_MAXIMIZE_BOTH;
     }
   else
     {
        if (e_config->window_maximize_animate && (!ec->maximize_anims_disabled) && ec->comp_data->buffer_commit)
          w = ec->w, h = ec->h;
        else
          {
             switch (e_config->maximize_policy & E_MAXIMIZE_TYPE)
               {
                case E_MAXIMIZE_FULLSCREEN:
                  w = ec->zone->w, h = ec->zone->h;
                  break;
                default:
                  e_zone_useful_geometry_get(ec->zone, NULL, NULL, &w, &h);
               }
          }
     }
   shd = ec->comp_data->shell.data;
   if ((shd) && (ec->comp_data->shell.window.w > 0) &&
       (ec->comp_data->shell.window.h > 0))
     {
        shd->unmax_w = ec->comp_data->shell.window.w;
        shd->unmax_h = ec->comp_data->shell.window.h;
     }

   _xdg_shell_surface_send_configure(resource, ec->fullscreen, 1, 0, w, h);
}

static void
_e_xdg_toplevel_cb_maximized_unset(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec;
   int w, h;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if (ec->lock_user_maximize) return;
   if (ec->fullscreen)
     {
        w = ec->w, h = ec->h;
        ec->saved.maximized = 0;
     }
   else
     {
        E_Shell_Data *shd = ec->comp_data->shell.data;

        if (e_config->window_maximize_animate && (!ec->maximize_anims_disabled))
          w = ec->w, h = ec->h;
        else if ((shd) && (shd->unmax_w) && (shd->unmax_h))
          w = shd->unmax_w, h = shd->unmax_h;
        else
          w = ec->saved.w, h = ec->saved.h;
     }
   _xdg_shell_surface_send_configure(resource, ec->fullscreen, 0, 0, w, h);
}

static void
_e_xdg_toplevel_cb_fullscreen_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *output_resource)
{
   E_Client *ec;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }

   if (ec->lock_user_fullscreen) return;
   /* The wl_output of a removed output has no data, and names no zone. */
   if ((output_resource) && (wl_resource_get_user_data(output_resource)))
     {
        Eina_List *l;
        E_Zone *zone;
        E_Comp_Wl_Output *wlo = wl_resource_get_user_data(output_resource);
        EINA_LIST_FOREACH(e_comp->zones, l, zone)
          if (zone->output == wlo)
            ec->comp_data->shell.set.fs_zone = zone->id;
     }
   else
     ec->comp_data->shell.set.fs_zone = ec->zone->id;
   _xdg_shell_surface_send_configure(resource, 1, !!ec->maximized || ec->comp_data->max, 0, ec->zone->w, ec->zone->h);
}

static void
_e_xdg_toplevel_cb_fullscreen_unset(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if (ec->lock_user_fullscreen) return;
   /* As fullscreen_set: the ack and the commit apply it. */
   _xdg_shell_surface_send_configure(resource, 0, !!ec->maximized || ec->comp_data->max, 0,
                                     ec->saved.w, ec->saved.h);
}

static void
_e_xdg_toplevel_cb_minimized_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if (ec->lock_user_iconify) return;
   ec->comp_data->shell.set.minimize = 1;
}


#define CONSTRAINED(EC, X, Y) \
   !E_CONTAINS(zx, zy, zw, zh, (X), (Y), (EC)->w, (EC)->h)

static int
_apply_positioner_x(int x, Positioner *p, Eina_Bool invert)
{
   enum xdg_positioner_anchor an = XDG_POSITIONER_ANCHOR_NONE;
   enum xdg_positioner_gravity grav = XDG_POSITIONER_GRAVITY_NONE;

   if (invert)
     {
        an = _anchor_flip_x(p->anchor);
        grav = _gravity_flip_x(p->gravity);
     }
   else
     {
        an = p->anchor;
        grav = p->gravity;
     }

   switch (an)
     {
      case XDG_POSITIONER_ANCHOR_LEFT:
      case XDG_POSITIONER_ANCHOR_TOP_LEFT:
      case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
        x += p->anchor_rect.x;
        break;
      case XDG_POSITIONER_ANCHOR_RIGHT:
      case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
      case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
        x += p->anchor_rect.x + p->anchor_rect.w;
        break;
      default:
        x += p->anchor_rect.x + (p->anchor_rect.w / 2);
        break;
     }

   switch (grav)
     {
      case XDG_POSITIONER_GRAVITY_LEFT:
      case XDG_POSITIONER_GRAVITY_TOP_LEFT:
      case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
        x -= p->size.w;
        break;
      case XDG_POSITIONER_GRAVITY_RIGHT:
      case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
      case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
        x = x;
        break;
      default:
        x -= p->size.w / 2;
        break;
     }

   return x;
}

static int
_apply_positioner_y(int y, Positioner *p, Eina_Bool invert)
{
   enum xdg_positioner_anchor an = XDG_POSITIONER_ANCHOR_NONE;
   enum xdg_positioner_gravity grav = XDG_POSITIONER_GRAVITY_NONE;

   if (invert)
     {
        an = _anchor_flip_y(p->anchor);
        grav = _gravity_flip_y(p->gravity);
     }
   else
     {
        an = p->anchor;
        grav = p->gravity;
     }

   switch (an)
     {
      case XDG_POSITIONER_ANCHOR_TOP:
      case XDG_POSITIONER_ANCHOR_TOP_LEFT:
      case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
        y += p->anchor_rect.y;
        break;
      case XDG_POSITIONER_ANCHOR_BOTTOM:
      case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
      case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
        y += p->anchor_rect.y + p->anchor_rect.h;
        break;
      default:
        y += p->anchor_rect.y + (p->anchor_rect.h / 2);
        break;
     }

   switch (grav)
     {
      case XDG_POSITIONER_GRAVITY_TOP:
      case XDG_POSITIONER_GRAVITY_TOP_LEFT:
      case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
        y -= p->size.h;
        break;
      case XDG_POSITIONER_GRAVITY_BOTTOM:
      case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
      case XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT:
        y = y;
        break;
      default:
        y -= (p->size.h / 2);
     }

   return y;
}

static Eina_Bool
_apply_positioner_slide(E_Client *ec, Positioner *p, int zx, int zy, int zw, int zh)
{
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X) &&
       (!E_CONTAINS(zx, zy, zw, zh, ec->x, zy, ec->w, 1)))
     {
        int sx = ec->x;

        if (_gravity_is_left(p->gravity))
          {
             if (ec->x + ec->w > zx + zw)
               sx = MAX(zx + zw - ec->w, ec->parent->x + p->anchor_rect.x - ec->w);
             else if (ec->x < zx)
               sx = MIN(zx, ec->parent->x + p->anchor_rect.x + p->anchor_rect.w);
          }
        else if (_gravity_is_right(p->gravity))
          {
             if (ec->x < zx)
               sx = MIN(zx, ec->parent->x + p->anchor_rect.x + p->anchor_rect.w);
             else if (ec->x + ec->w > zx + zw)
               sx = MAX(zx + zw - ec->w, ec->parent->x + p->anchor_rect.x - ec->w);
          }
        if (E_CONTAINS(zx, zy, zw, zh, sx, zy, ec->w, 1))
          ec->x = sx;
     }
   if (!CONSTRAINED(ec, ec->x, ec->y)) return EINA_TRUE;
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y) &&
       (!E_CONTAINS(zx, zy, zw, zh, zx, ec->y, 1, ec->h)))
     {
        int sy = ec->y;

        if (_gravity_is_top(p->gravity))
          {
             if (ec->y + ec->h > zy + zh)
               sy = MAX(zy + zh - ec->h, ec->parent->y + p->anchor_rect.y - ec->h);
             else if (ec->y < zy)
               sy = MIN(zy, ec->parent->y + p->anchor_rect.y + p->anchor_rect.h);
          }
        else if (_gravity_is_bottom(p->gravity))
          {
             if (ec->y < zy)
               sy = MIN(zy, ec->parent->y + p->anchor_rect.y + p->anchor_rect.h);
             else if (ec->y + ec->h > zy + zh)
               sy = MAX(zy + zh - ec->h, ec->parent->y + p->anchor_rect.y - ec->h);
          }
        if (E_CONTAINS(zx, zy, zw, zh, zx, sy, 1, ec->h))
          ec->y = sy;
     }
   return !CONSTRAINED(ec, ec->x, ec->y);
}

static void
_apply_positioner(E_Client *ec, Positioner *p)
{
   int x, y;
   int zx, zy, zw, zh;
   Positioner scaled;
   int scale = e_comp_wl_client_scale_get(ec);

   /* A positioner can be shared by several popups, so it is scaled into a
    * copy. */
   scaled = *p;
   scaled.size.w *= scale;
   scaled.size.h *= scale;
   scaled.anchor_rect.x *= scale;
   scaled.anchor_rect.y *= scale;
   scaled.anchor_rect.w *= scale;
   scaled.anchor_rect.h *= scale;
   scaled.offset.x *= scale;
   scaled.offset.y *= scale;
   p = &scaled;

   /* apply base geometry:
    * coords are relative to parent
    */
   x = ec->x = ec->parent->x + p->offset.x;
   y = ec->y = ec->parent->y + p->offset.y;

   if (p->size.w && p->size.h)
     {
        ec->w = p->size.w;
        ec->h = p->size.h;
     }

   /* apply policies in order:
    - anchor (add anchor_rect using anchor point)
    - gravity (perform flips if gravity is not right|bottom)
    - constrain (adjust if popup does not fit)
    */
   ec->x = _apply_positioner_x(x, p, 0);
   ec->y = _apply_positioner_y(y, p, 0);

   e_zone_useful_geometry_get(ec->parent->zone, &zx, &zy, &zw, &zh);

   if (!CONSTRAINED(ec, ec->x, ec->y)) return;

   /* assume smart placement:
    - flip
    - slide
    - resize
    */
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X) &&
       (!E_CONTAINS(zx, zy, zw, zh, ec->x, zy, ec->w, 1)))
     {
        int fx;

        fx = _apply_positioner_x(x, p, 1);
        if (E_CONTAINS(zx, zy, zw, zh, fx, zy, ec->w, 1))
          ec->x = fx;
     }
   if (!CONSTRAINED(ec, ec->x, ec->y)) return;
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y) &&
       (!E_CONTAINS(zx, zy, zw, zh, zx, ec->y, 1, ec->h)))
     {
        int fy;

        fy = _apply_positioner_y(y, p, 1);
        if (E_CONTAINS(zx, zy, zw, zh, zx, fy, 1, ec->h))
          ec->y = fy;
     }
   if (!CONSTRAINED(ec, ec->x, ec->y)) return;
   if (_apply_positioner_slide(ec, p, zx, zy, zw, zh)) return;
   _apply_positioner_slide(ec, p, ec->zone->x, ec->zone->y, ec->zone->w, ec->zone->h);

   if (!CONSTRAINED(ec, ec->x, ec->y)) return;

   /* Resize shrinks the popup to the part that fits in the zone. */
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_X) &&
       (!E_CONTAINS(zx, zy, zw, zh, ec->x, zy, ec->w, 1)))
     {
        int r = ec->x + ec->w;

        if (ec->x < zx) ec->x = zx;
        ec->w = MIN(r, zx + zw) - ec->x;
        e_client_resize_limit(ec, &ec->w, &ec->h);
        ec->changes.size = 1;
        if (!CONSTRAINED(ec, ec->x, ec->y)) return;
     }
   if ((p->constrain & XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_RESIZE_Y) &&
       (!E_CONTAINS(zx, zy, zw, zh, zx, ec->y, 1, ec->h)))
     {
        int b = ec->y + ec->h;

        if (ec->y < zy) ec->y = zy;
        ec->h = MIN(b, zy + zh) - ec->y;
        e_client_resize_limit(ec, &ec->w, &ec->h);
        ec->changes.size = 1;
     }
}

static void
_e_xdg_surface_cb_popup_get(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *parent_resource, struct wl_resource *positioner_resource)
{
   E_Client *ec;
   E_Comp_Client_Data *cdata;
   Positioner *p;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Pixmap Set On Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   if (e_pixmap_usable_get(ec->pixmap))
     {
        wl_resource_post_error(resource,
                               XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,
                               "buffer attached/committed before configure");
        return;
     }
   p = wl_resource_get_user_data(positioner_resource);
   if (!p)
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "invalid positioner");
        return;
     }

   if ((!p->size.w) || (p->anchor_rect.w < 0))
     {
        wl_resource_post_error(resource,
                               XDG_WM_BASE_ERROR_INVALID_POSITIONER,
                               "invalid positioner");
        return;
     }

   cdata = ec->comp_data;

   if (cdata->shell.surface)
     {
        wl_resource_post_error(resource,
                               XDG_WM_BASE_ERROR_ROLE,
                               "surface already has assigned role");
        return;
     }

   /* try to create a shell surface */
   if (!(cdata->shell.surface =
         wl_resource_create(client, &xdg_popup_interface,
                            wl_resource_get_version(resource), id)))
     {
        ERR("Could not create xdg shell surface");
        wl_resource_post_no_memory(resource);
        return;
     }

   wl_resource_set_implementation(cdata->shell.surface,
                                  &_e_xdg_popup_interface, ec, e_shell_surface_destroy);

   e_object_ref(E_OBJECT(ec));

   cdata->shell.configure_send = _e_xdg_shell_surface_configure_send;
   cdata->shell.configure = _e_xdg_shell_surface_configure;
   cdata->shell.map = _e_xdg_shell_surface_map;
   cdata->shell.unmap = _e_xdg_shell_surface_unmap;
   cdata->need_xdg_configure = 1;

   if (!ec->internal)
     ec->borderless = !ec->internal_elm_win;
   ec->lock_border = EINA_TRUE;
   if (!ec->internal)
     ec->border.changed = ec->changes.border = !ec->borderless;
   ec->changes.icon = 1;
   EC_CHANGED(ec);
   ec->netwm.type = E_WINDOW_TYPE_POPUP_MENU;
   ec->placed = EINA_TRUE;

   /* set this client as a transient for parent */
   if (parent_resource) e_shell_surface_parent_set(ec, parent_resource);

   _xdg_popup_positioner_remember(ec, p);
   _apply_positioner(ec, p);
   ec->client.x = ec->x;
   ec->client.y = ec->y;

   if (ec->internal_elm_win && evas_object_visible_get(ec->internal_elm_win))
     _e_xdg_shell_surface_map(resource);
}

static void
_e_xdg_toplevel_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}
static void
_e_xdg_toplevel_cb_parent_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *parent_resource)
{
   E_Client *ec, *pc;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   /* The parent may be neither ec nor one of its descendants: walking up
    * from the parent must not reach ec. */
   for (pc = parent_resource ? wl_resource_get_user_data(parent_resource) : NULL;
        pc; pc = pc->parent)
     {
        if (pc != ec) continue;
        wl_resource_post_error(resource, XDG_TOPLEVEL_ERROR_INVALID_PARENT,
                               "xdg_toplevel@%u cannot be its own descendant",
                               wl_resource_get_id(resource));
        return;
     }

   /* set this client as a transient for parent */
   e_shell_surface_parent_set(ec, parent_resource);
}

static void
_e_xdg_toplevel_cb_title_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *title)
{
   E_Client *ec;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   /* set title */
   eina_stringshare_replace(&ec->icccm.title, title);
   if (ec->frame) e_comp_object_frame_title_set(ec->frame, title);
}

static void
_e_xdg_toplevel_cb_app_id_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *id)
{
   E_Client *ec;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   /* use the wl_client to get the pid * and set it in the netwm props */
   wl_client_get_credentials(client, &ec->netwm.pid, NULL, NULL);

   /* set class */
   eina_stringshare_replace(&ec->icccm.class, id);
   /* eina_stringshare_replace(&ec->netwm.name, id); */
   ec->changes.icon = !!ec->icccm.class;
   EC_CHANGED(ec);
}

static void
_e_xdg_toplevel_cb_window_menu_show(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *seat_resource EINA_UNUSED, uint32_t serial EINA_UNUSED, int32_t x, int32_t y)
{
   E_Client *ec;
   double timestamp;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   timestamp = ecore_loop_time_get();
   e_int_client_menu_show(ec, ec->x + x, ec->y + y, 0, timestamp);
}

static void
_e_xdg_toplevel_cb_move(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *seat_resource EINA_UNUSED, uint32_t serial EINA_UNUSED)
{
   E_Client *ec;
   E_Binding_Event_Mouse_Button ev;

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;

   if ((ec->maximized) || (ec->fullscreen)) return;
   if (serial != e_comp_wl->ptr.serial[0]) return;

   switch (e_comp_wl->ptr.button)
     {
      case BTN_LEFT:
        ev.button = 1;
        break;
      case BTN_MIDDLE:
        ev.button = 2;
        break;
      case BTN_RIGHT:
        ev.button = 3;
        break;
      default:
        ev.button = e_comp_wl->ptr.button;
        break;
     }

   e_comp_object_frame_xy_unadjust(ec->frame,
                                   e_comp_wl->ptr.x,
                                   e_comp_wl->ptr.y,
                                   &ev.canvas.x, &ev.canvas.y);

   e_shell_surface_mouse_down_helper(ec, &ev, EINA_TRUE);
}

static void
_e_xdg_toplevel_cb_resize(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *seat_resource EINA_UNUSED, uint32_t serial EINA_UNUSED, uint32_t edges)
{
   E_Client *ec;
   E_Binding_Event_Mouse_Button ev;

   /* DBG("XDG_SHELL: Surface Resize: %d\tEdges: %d",  */
   /*     wl_resource_get_id(resource), edges); */

   /* get the client for this resource */
   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   if (serial != e_comp_wl->ptr.serial[0]) return;

   if ((edges == 0) || (edges > 15) ||
       ((edges & 3) == 3) || ((edges & 12) == 12)) return;

   if ((ec->maximized) || (ec->fullscreen)) return;

   e_comp_wl->resize.resource = resource;
   e_comp_wl->resize.edges = edges;

   switch (e_comp_wl->ptr.button)
     {
      case BTN_LEFT:
        ev.button = 1;
        break;
      case BTN_MIDDLE:
        ev.button = 2;
        break;
      case BTN_RIGHT:
        ev.button = 3;
        break;
      default:
        ev.button = e_comp_wl->ptr.button;
        break;
     }

   e_comp_object_frame_xy_unadjust(ec->frame,
                                   e_comp_wl->ptr.x,
                                   e_comp_wl->ptr.y,
                                   &ev.canvas.x, &ev.canvas.y);

   e_shell_surface_mouse_down_helper(ec, &ev, EINA_FALSE);
}

static void
_e_xdg_toplevel_cb_max_size_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t width, int32_t height)
{
   E_Client *ec;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   ec->comp_data->shell.set.max_size.w = width;
   ec->comp_data->shell.set.max_size.h = height;
}

static void
_e_xdg_toplevel_cb_min_size_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t width, int32_t height)
{
   E_Client *ec;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Client For Shell Surface");
        return;
     }
   ec->comp_data->shell.set.min_size.w = width;
   ec->comp_data->shell.set.min_size.h = height;
}

static const struct xdg_toplevel_interface _e_xdg_toplevel_interface = {
   _e_xdg_toplevel_cb_destroy,
   _e_xdg_toplevel_cb_parent_set,
   _e_xdg_toplevel_cb_title_set,
   _e_xdg_toplevel_cb_app_id_set,
   _e_xdg_toplevel_cb_window_menu_show,
   _e_xdg_toplevel_cb_move,
   _e_xdg_toplevel_cb_resize,
   _e_xdg_toplevel_cb_max_size_set,
   _e_xdg_toplevel_cb_min_size_set,
   _e_xdg_toplevel_cb_maximized_set,
   _e_xdg_toplevel_cb_maximized_unset,
   _e_xdg_toplevel_cb_fullscreen_set,
   _e_xdg_toplevel_cb_fullscreen_unset,
   _e_xdg_toplevel_cb_minimized_set,
};

static void
_e_xdg_surface_cb_toplevel_get(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id)
{
   E_Client *ec;
   E_Comp_Client_Data *cdata;

   if (!(ec = wl_resource_get_user_data(resource)))
     {
        wl_resource_post_error(resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "resource does not have xdg_shell surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   if (e_pixmap_usable_get(ec->pixmap))
     {
        wl_resource_post_error(resource,
                               XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,
                               "buffer attached/committed before configure");
        return;
     }

   cdata = ec->comp_data;
   if (cdata->shell.surface)
     {
        wl_resource_post_error(resource,
                               XDG_WM_BASE_ERROR_ROLE,
                               "surface already has assigned role");
        return;
     }

   if (!(cdata->shell.surface =
         wl_resource_create(client, &xdg_toplevel_interface,
                            wl_resource_get_version(resource), id)))
     {
        ERR("Could not create xdg shell surface");
        wl_resource_post_no_memory(resource);
        return;
     }

   wl_resource_set_implementation(cdata->shell.surface,
                                  &_e_xdg_toplevel_interface, ec,
                                  e_shell_surface_cb_destroy);

   _e_xdg_toplevel_wm_capabilities_send(cdata->shell.surface);

   /* When the role is taken, not on map: a client may take as long as it
    * likes to answer the first configure, and the menu would keep the
    * keyboard all that time. */
   e_comp_wl_grab_clients_dismiss();

   e_object_ref(E_OBJECT(ec));

   cdata->shell.configure_send = _e_xdg_shell_surface_configure_send;
   cdata->shell.suspension_update = _e_xdg_toplevel_suspension_update;
   cdata->shell.configure = _e_xdg_shell_surface_configure;
   cdata->shell.map = _e_xdg_shell_surface_map;
   cdata->shell.unmap = _e_xdg_shell_surface_unmap;
   cdata->need_xdg_configure = 1;

   /* set toplevel client properties */
   ec->icccm.accepts_focus = 1;
   if (!ec->internal)
     ec->borderless = 1;
   /* E draws the frame of its own windows only: the user may change it */
   ec->lock_border = !ec->internal_elm_win;
   ec->changes.icon  = 1;
   EC_CHANGED(ec);
   if ((!ec->internal) || (!ec->borderless))
     ec->border.changed = ec->changes.border = !ec->borderless;
   ec->netwm.type = E_WINDOW_TYPE_NORMAL;

   if (ec->internal_elm_win && evas_object_visible_get(ec->internal_elm_win))
     _e_xdg_shell_surface_map(resource);
}

static const struct xdg_surface_interface _e_xdg_surface_interface =
{
   _e_xdg_surface_cb_destroy,
   _e_xdg_surface_cb_toplevel_get,
   _e_xdg_surface_cb_popup_get,
   _e_xdg_surface_cb_window_geometry_set,
   _e_xdg_surface_cb_ack_configure,
};

static void
_e_xdg_shell_surface_cb_destroy(struct wl_resource *resource)
{
   E_Shell_Data *shd;
   E_Client *ec = wl_resource_get_user_data(resource);

   if (e_object_is_del(E_OBJECT(ec))) return;

   if (ec->comp_data->shell.surface)
     e_shell_surface_cb_destroy(ec->comp_data->shell.surface);

   shd = ec->comp_data->shell.data;
   if (shd)
     ((vF_Shell_Data*)shd->shell)->surfaces = eina_list_remove(((vF_Shell_Data*)shd->shell)->surfaces, resource);
   e_shell_surface_cb_destroy(resource);
}

static void
_e_xdg_shell_surface_buffer_attach_error(E_Client *ec)
{
   E_Shell_Data *shd = ec->comp_data->shell.data;

   /* On the xdg_surface: the same code on wl_surface means invalid_offset. */
   if ((!shd) || (!shd->surface)) return;

   wl_resource_post_error(shd->surface,
                          XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER,
                          "buffer attached/committed before configure");
}

static void
_e_xdg_shell_cb_surface_get(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource)
{
   E_Client *ec;
   E_Comp_Client_Data *cdata;
   E_Shell_Data *shd;
   vF_Shell_Data *v;

   /* DBG("XDG_SHELL: Surface Get %d", wl_resource_get_id(surface_resource)); */

   /* get the pixmap from this surface so we can find the client */
   if (!(ec = wl_resource_get_user_data(surface_resource)))
     {
        wl_resource_post_error(surface_resource,
                               WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "No Pixmap Set On Surface");
        return;
     }
   if (e_object_is_del(E_OBJECT(ec))) return;
   cdata = ec->comp_data;

   /* Both errors belong to xdg_wm_base: the request is what is wrong. */
   if (cdata->sub.data || cdata->shell.data || cdata->shell.surface)
     {
        wl_resource_post_error(resource, XDG_WM_BASE_ERROR_ROLE,
                               "wl_surface already has a role");
        return;
     }
   /* An attached but uncommitted buffer is only in pending. */
   if (e_pixmap_usable_get(ec->pixmap) || cdata->pending.buffer)
     {
        wl_resource_post_error(resource,
                               XDG_WM_BASE_ERROR_INVALID_SURFACE_STATE,
                               "wl_surface has a buffer attached or committed");
        return;
     }

   ec->netwm.ping = 1;

   shd = cdata->shell.data = e_shell_data_new(6);
   shd->width = shd->height = -1;

   /* try to create a shell surface */
   if (!(shd->surface =
         wl_resource_create(client, &xdg_surface_interface,
                            wl_resource_get_version(resource), id)))
     {
        ERR("Could not create xdg shell surface");
        wl_resource_post_no_memory(surface_resource);
        return;
     }

   wl_resource_set_implementation(shd->surface,
                                  &_e_xdg_surface_interface, ec,
                                  _e_xdg_shell_surface_cb_destroy);
   v = wl_resource_get_user_data(resource);
   v->surfaces = eina_list_append(v->surfaces, shd->surface);
   shd->shell = v;

   e_object_ref(E_OBJECT(ec));

   cdata->shell.ping = _e_xdg_shell_surface_ping;
   cdata->shell.buffer_attach_error = _e_xdg_shell_surface_buffer_attach_error;
   cdata->is_xdg_surface = EINA_TRUE;
   /* A buffer before the first configure is an error from the moment the
    * xdg_surface exists, not from when it gets a role. */
   cdata->need_xdg_configure = 1;

   if (!ec->internal)
     e_client_ping(ec);
}

static void
_e_xdg_shell_cb_pong(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t serial EINA_UNUSED)
{
   vF_Shell_Data *v;
   Eina_List *l;
   struct wl_resource *res;

   v = wl_resource_get_user_data(resource);
   EINA_LIST_FOREACH(v->surfaces, l, res)
     {
        E_Client *ec = wl_resource_get_user_data(res);

        if (!ec) continue;
        ec->ping_ok = EINA_TRUE;
        ec->hung = EINA_FALSE;
     }
}

static const struct xdg_wm_base_interface _e_xdg_shell_interface =
{
   _e_xdg_shell_cb_destroy,
   _e_xdg_shell_cb_positioner_create,
   _e_xdg_shell_cb_surface_get,
   _e_xdg_shell_cb_pong
};

static void
_xdg_client_destroy(E_Client *ec, Eina_Bool do_list)
{
   E_Shell_Data *shd;

   /* make sure this is a wayland client */
   if (e_pixmap_type_get(ec->pixmap) != E_PIXMAP_TYPE_WL) return;

   shd = ec->comp_data->shell.data;
   if (shd && (shd->version != 6)) return;
   if (do_list && shd)
     {
        vF_Shell_Data *v;
        struct wl_client *client;
        struct wl_resource *res;

        client = wl_resource_get_client(ec->comp_data->surface);
        res = eina_hash_find(xdg_shell_resources, &client);
        v = wl_resource_get_user_data(res);
        v->surfaces = eina_list_remove(v->surfaces, shd->surface);
     }
   if (ec->comp_data->shell.surface)
     e_shell_surface_destroy(ec->comp_data->shell.surface);
   if (shd)
     e_shell_surface_destroy(shd->surface);
}

static void
_e_xdg_shell_cb_unbind(struct wl_resource *resource)
{
   vF_Shell_Data *v;
   Positioner *p;
   struct wl_resource *res;
   Eina_List *l, *ll;
   struct wl_client *client = wl_resource_get_client(resource);

   v = wl_resource_get_user_data(resource);
   eina_hash_set(xdg_shell_resources, &client, NULL);
   EINA_LIST_REVERSE_FOREACH_SAFE(v->surfaces, l, ll, res)
     {
        E_Client *ec = wl_resource_get_user_data(res);

        if (!e_object_is_del(E_OBJECT(ec)))
          _xdg_client_destroy(ec, 0);
        v->surfaces = eina_list_remove_list(v->surfaces, l);
     }

   EINA_LIST_FREE(v->positioners, p)
     {
        wl_resource_set_user_data(p->res, NULL);
        free(p);
     }
   free(v);
}

static void
_e_xdg_shell_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;
   vF_Shell_Data *v;

   if (!(res = wl_resource_create(client, &xdg_wm_base_interface, version, id)))
     {
        wl_client_post_no_memory(client);
        return;
     }

   v = E_NEW(vF_Shell_Data, 1);
   if (!v)
     {
        wl_resource_destroy(res);
        wl_client_post_no_memory(client);
        return;
     }
   eina_hash_set(xdg_shell_resources, &client, res);
   v->resource = res;
   wl_resource_set_user_data(res, v);
   wl_resource_set_implementation(res, &_e_xdg_shell_interface,
                                  v, _e_xdg_shell_cb_unbind);
}

static void
_xdg_client_hook_del(void *d EINA_UNUSED, E_Client *ec)
{
   _xdg_popup_positioner_forget(ec);
   _xdg_client_destroy(ec, 1);
}

/* Any move of the parent, not only an interactive one. No repositioned
 * event: that answers a reposition request. */
static Eina_Bool
_xdg_popup_reactive_parent_moved(void *d EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   E_Event_Client *ev = event;
   const Eina_List *l;
   E_Client *child;

   if (!xdg_popup_positioners) return ECORE_CALLBACK_RENEW;
   if (e_object_is_del(E_OBJECT(ev->ec))) return ECORE_CALLBACK_RENEW;
   EINA_LIST_FOREACH(ev->ec->transients, l, child)
     {
        Positioner *p;

        if (e_object_is_del(E_OBJECT(child))) continue;
        if (!e_client_util_is_popup(child)) continue;
        if (!child->comp_data->shell.surface) continue;
        p = eina_hash_find(xdg_popup_positioners, &child);
        if ((!p) || (!p->reactive)) continue;

        _xdg_popup_place(child, p);
        _e_xdg_shell_surface_configure_send(child->comp_data->shell.surface, 0, 0, 0);
     }
   return ECORE_CALLBACK_RENEW;
}

/* zxdg_decoration_manager_v1. It extends xdg_toplevel, so it lives where
 * that interface is linked. The mode is written into ec->borderless, E's
 * own switch for the same question. Errors are posted on the manager,
 * where wlcs looks for them. */

typedef struct _E_Xdg_Decoration
{
   struct wl_resource *resource; //zxdg_toplevel_decoration_v1
   /* Destroying a manager leaves its decorations, so this is watched and
    * may be NULL. */
   struct wl_resource *manager;
   struct wl_listener manager_destroy;
   struct wl_resource *toplevel; //xdg_toplevel, NULL once that has gone
   struct wl_listener toplevel_destroy;
} E_Xdg_Decoration;

static Eina_Hash *xdg_decorations; //xdg_toplevel resource -> E_Xdg_Decoration

static void
_e_xdg_toplevel_decoration_configure(E_Xdg_Decoration *deco, uint32_t mode)
{
   E_Client *ec;

   zxdg_toplevel_decoration_v1_send_configure(deco->resource, mode);

   if (!deco->toplevel) return;
   ec = wl_resource_get_user_data(deco->toplevel);
   if ((!ec) || e_object_is_del(E_OBJECT(ec))) return;

   ec->borderless = (mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
   ec->border.changed = 1;
   EC_CHANGED(ec);

   /* The client acks the mode with xdg_surface.ack_configure. */
   if (ec->comp_data->shell.surface)
     _e_xdg_shell_surface_configure_send(ec->comp_data->shell.surface, 0, 0, 0);
}

static void
_e_xdg_toplevel_decoration_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_xdg_toplevel_decoration_cb_mode_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t mode)
{
   E_Xdg_Decoration *deco;

   if (!(deco = wl_resource_get_user_data(resource))) return;
   if ((mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE) &&
       (mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE))
     mode = ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;

   _e_xdg_toplevel_decoration_configure(deco, mode);
}

static void
_e_xdg_toplevel_decoration_cb_mode_unset(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Xdg_Decoration *deco;

   if (!(deco = wl_resource_get_user_data(resource))) return;
   _e_xdg_toplevel_decoration_configure(deco,
     ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

static const struct zxdg_toplevel_decoration_v1_interface _e_xdg_toplevel_decoration_interface =
{
   _e_xdg_toplevel_decoration_cb_destroy,
   _e_xdg_toplevel_decoration_cb_mode_set,
   _e_xdg_toplevel_decoration_cb_mode_unset,
};

static void
_e_xdg_toplevel_decoration_cb_toplevel_destroy(struct wl_listener *listener, void *data EINA_UNUSED)
{
   E_Xdg_Decoration *deco;

   deco = container_of(listener, E_Xdg_Decoration, toplevel_destroy);

   eina_hash_del_by_key(xdg_decorations, &deco->toplevel);
   deco->toplevel = NULL;

   wl_resource_post_error(deco->manager ?: deco->resource,
                          ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ORPHANED,
                          "xdg_toplevel destroyed before its decoration");
}

static void
_e_xdg_toplevel_decoration_cb_manager_destroy(struct wl_listener *listener, void *data EINA_UNUSED)
{
   E_Xdg_Decoration *deco;

   deco = container_of(listener, E_Xdg_Decoration, manager_destroy);
   deco->manager = NULL;
}

/* called by wl_resource_destroy */
static void
_e_xdg_toplevel_decoration_cb_resource_destroy(struct wl_resource *resource)
{
   E_Xdg_Decoration *deco;

   if (!(deco = wl_resource_get_user_data(resource))) return;

   if (deco->toplevel)
     {
        wl_list_remove(&deco->toplevel_destroy.link);
        eina_hash_del_by_key(xdg_decorations, &deco->toplevel);
     }
   if (deco->manager) wl_list_remove(&deco->manager_destroy.link);

   free(deco);
}

static void
_e_xdg_decoration_manager_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_xdg_decoration_manager_cb_toplevel_decoration_get(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *toplevel_resource)
{
   E_Xdg_Decoration *deco;
   E_Client *ec;

   if (eina_hash_find(xdg_decorations, &toplevel_resource))
     {
        wl_resource_post_error(resource,
                               ZXDG_TOPLEVEL_DECORATION_V1_ERROR_ALREADY_CONSTRUCTED,
                               "xdg_toplevel already has a decoration");
        return;
     }

   ec = wl_resource_get_user_data(toplevel_resource);
   if ((ec) && (!e_object_is_del(E_OBJECT(ec))) && e_pixmap_usable_get(ec->pixmap))
     {
        wl_resource_post_error(resource,
                               ZXDG_TOPLEVEL_DECORATION_V1_ERROR_UNCONFIGURED_BUFFER,
                               "xdg_toplevel already has a buffer");
        return;
     }

   deco = E_NEW(E_Xdg_Decoration, 1);
   if (!deco)
     {
        wl_resource_post_no_memory(resource);
        return;
     }

   deco->resource =
     wl_resource_create(client, &zxdg_toplevel_decoration_v1_interface,
                        wl_resource_get_version(resource), id);
   if (!deco->resource)
     {
        free(deco);
        wl_resource_post_no_memory(resource);
        return;
     }

   deco->manager = resource;
   deco->manager_destroy.notify = _e_xdg_toplevel_decoration_cb_manager_destroy;
   wl_resource_add_destroy_listener(resource, &deco->manager_destroy);

   deco->toplevel = toplevel_resource;
   deco->toplevel_destroy.notify = _e_xdg_toplevel_decoration_cb_toplevel_destroy;
   wl_resource_add_destroy_listener(toplevel_resource, &deco->toplevel_destroy);
   eina_hash_add(xdg_decorations, &toplevel_resource, deco);

   wl_resource_set_implementation(deco->resource,
                                  &_e_xdg_toplevel_decoration_interface, deco,
                                  _e_xdg_toplevel_decoration_cb_resource_destroy);

   /* E has a theme to draw borders with, so unasked it draws them. */
   _e_xdg_toplevel_decoration_configure(deco,
     ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

static const struct zxdg_decoration_manager_v1_interface _e_xdg_decoration_manager_interface =
{
   _e_xdg_decoration_manager_cb_destroy,
   _e_xdg_decoration_manager_cb_toplevel_decoration_get,
};

static void
_e_xdg_decoration_manager_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *res;

   res = wl_resource_create(client, &zxdg_decoration_manager_v1_interface,
                            version, id);
   if (!res)
     {
        wl_client_post_no_memory(client);
        return;
     }

   wl_resource_set_implementation(res, &_e_xdg_decoration_manager_interface,
                                  NULL, NULL);
}

EINTERN Eina_Bool
e_xdg_shell_init(void)
{
   /* try to create global xdg_shell interface */
   if (!wl_global_create(e_comp_wl->wl.disp, &xdg_wm_base_interface,
                         XDG_WM_BASE_SERVER_VERSION,
                         NULL, _e_xdg_shell_cb_bind))
     {
        ERR("Could not create xdg_shell global");
        return EINA_FALSE;
     }
   if (!wl_global_create(e_comp_wl->wl.disp,
                         &zxdg_decoration_manager_v1_interface, 1,
                         NULL, _e_xdg_decoration_manager_cb_bind))
     {
        ERR("Could not create zxdg_decoration_manager_v1 global");
        return EINA_FALSE;
     }
   xdg_decorations = eina_hash_pointer_new(NULL);
   hooks = eina_list_append(hooks, e_client_hook_add(E_CLIENT_HOOK_DEL, _xdg_client_hook_del, NULL));
   xdg_popup_move_handler =
     ecore_event_handler_add(E_EVENT_CLIENT_MOVE,
                             _xdg_popup_reactive_parent_moved, NULL);
   return EINA_TRUE;
}

EINTERN void
e_xdg_shell_shutdown(void)
{
   E_FREE_FUNC(xdg_popup_move_handler, ecore_event_handler_del);
   E_FREE_FUNC(xdg_popup_positioners, eina_hash_free);
   E_FREE_FUNC(xdg_decorations, eina_hash_free);
}
