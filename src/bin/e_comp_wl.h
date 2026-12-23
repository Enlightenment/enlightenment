#ifdef E_TYPEDEFS
typedef struct _E_Comp_Wl_Aux_Hint  E_Comp_Wl_Aux_Hint;
typedef struct _E_Comp_Wl_Buffer E_Comp_Wl_Buffer;
typedef struct _E_Comp_Wl_Subsurf_Data E_Comp_Wl_Subsurf_Data;
typedef struct _E_Comp_Wl_Surface_State E_Comp_Wl_Surface_State;
typedef struct _E_Comp_Wl_Client_Data E_Comp_Wl_Client_Data;
typedef struct _E_Comp_Wl_Output E_Comp_Wl_Output;
typedef struct _E_Comp_Wl_Pointer E_Comp_Wl_Pointer;
typedef struct E_Shell_Data E_Shell_Data;
typedef struct Tizen_Extensions Tizen_Extensions;
typedef void (*E_Comp_Wl_Grab_End_Cb)(E_Client*);
#else
# ifndef E_COMP_WL_H
#  define E_COMP_WL_H

/* NB: Turn off shadow warnings for Wayland includes */
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wshadow"
#  define WL_HIDE_DEPRECATED
#  include <wayland-server.h>
#  pragma GCC diagnostic pop

#  include <xkbcommon/xkbcommon.h>

#  ifndef HAVE_WAYLAND_ONLY
#   include "e_comp_x.h"
#  endif

/* #  ifdef HAVE_WAYLAND_EGL */
/* #   include <EGL/egl.h> */
/* #   define GL_GLEXT_PROTOTYPES */
/* #  endif */

#  ifdef __linux__
#   include <linux/input.h>
#  else
#   define BTN_LEFT 0x110
#   define BTN_RIGHT 0x111
#   define BTN_MIDDLE 0x112
#   define BTN_SIDE 0x113
#   define BTN_EXTRA 0x114
#   define BTN_FORWARD 0x115
#   define BTN_BACK 0x116
#  endif

#  define container_of(ptr, type, member) \
   ({ \
      const __typeof__( ((type *)0)->member ) *__mptr = (ptr); \
      (type *)(void *)( (char *)__mptr - offsetof(type,member) ); \
   })

struct _E_Comp_Wl_Aux_Hint
{
   int           id;
   const char   *hint;
   const char   *val;
   int32_t       fd;
   Eina_Bool     changed;
   Eina_Bool     deleted;
};

struct _E_Comp_Wl_Buffer
{
   struct wl_resource *resource;
   struct wl_signal destroy_signal;
   struct wl_listener destroy_listener;
   struct wl_listener deferred_destroy_listener;
   struct wl_shm_buffer *shm_buffer;
   struct wl_shm_pool *pool;
   struct linux_dmabuf_buffer *dmabuf_buffer;
   E_Pixmap *discarding_pixmap;
   int32_t w, h;
   uint32_t busy;
   Eina_Bool destroyed;
   /* A wp_single_pixel_buffer_v1, made by E: 1x1, its premultiplied
    * ARGB8888 pixel kept here for as long as E holds the buffer. */
   Eina_Bool single_pixel;
   uint32_t pixel;
};

/* A wp_viewport's source rectangle, in surface-local units before the
 * viewport, and its destination size. A width of 0 means unset: a set
 * source or destination is never empty. */
typedef struct _E_Comp_Wl_Viewport
{
   wl_fixed_t src_x, src_y, src_w, src_h;
   int dst_w, dst_h;
} E_Comp_Wl_Viewport;

struct _E_Comp_Wl_Surface_State
{
   int sx, sy;
   int bw, bh;
   E_Comp_Wl_Buffer *buffer;
   struct wl_listener buffer_destroy_listener;
   /* wl_surface.damage is surface-local and damage_buffer is in buffer
    * pixels: they only meet at commit, once the buffer scale is known. */
   Eina_List *damages, *buffer_damages, *frames;
   Eina_List *presentation_feedbacks;
   Eina_Tiler *input, *opaque;
   int buffer_scale;
   int buffer_transform;
   E_Comp_Wl_Viewport viewport;
   int content_type;
   /* efl_input_ack_v1.set_time, until a commit applies it. */
   unsigned int input_time;
   Eina_Bool has_input_time E_BITFIELD;
   Eina_Bool new_attach E_BITFIELD;
   Eina_Bool has_data E_BITFIELD;
};

struct _E_Comp_Wl_Subsurf_Data
{
   struct wl_resource *resource;

   E_Client *parent;

   /* In the parent's surface-local units, which its scale turns into
    * canvas pixels wherever the subsurface is placed. */
   struct
     {
        int x, y;
        Eina_Bool set;
     } position;

   E_Comp_Wl_Surface_State cached;

   Eina_Bool synchronized;

   /* set_position is parent state: requested here, latched into position
    * by the parent's commit, applied with the parent's state. */
   struct
     {
        int x, y;
        Eina_Bool set;
     } pending_position;
};

typedef struct E_Comp_Wl_Extension_Data
{
   struct
     {
        struct wl_global *global;
     } session_recovery;
   /* begin xdg-foreign */
   struct
     {
        struct wl_global *global;
        Eina_Hash *surfaces;
     } zxdg_exporter_v1;
   struct
     {
        struct wl_global *global;
     } zxdg_importer_v1;
   struct
     {
        struct wl_global *global;
     } zxdg_exporter_v2;
   struct
     {
        struct wl_global *global;
     } zxdg_importer_v2;
   /* end xdg-foreign */
   struct
     {
        struct wl_global *global;
        Eina_List *resources;
     } zwp_relative_pointer_manager_v1;
   struct
     {
        struct wl_global *global;
        Eina_Hash *constraints;
     } zwp_pointer_constraints_v1;
   struct
   {
     struct wl_global *global;
   } action_route;
   struct
     {
        struct wl_global *global;
     } efl_aux_hints;
   struct
     {
        struct wl_global *global;
     } zxdg_output_manager_v1;
   struct
     {
        struct wl_global *global;
     } xdg_activation_v1;
   struct
     {
        struct wl_global *global;
     } zwp_idle_inhibit_manager_v1;
   struct
     {
        struct wl_global *global;
     } wp_presentation;
   struct
     {
        struct wl_global *global;
     } wp_viewporter;
   struct
     {
        struct wl_global *global;
     } wp_content_type_manager_v1;
   struct
     {
        struct wl_global *global;
     } efl_input_ack_manager_v1;
   struct
     {
        struct wl_global *global;
     } wp_fractional_scale_manager_v1;
   struct
     {
        struct wl_global *global;
     } wp_single_pixel_buffer_manager_v1;
   struct
     {
        struct wl_global *global;
     } zwp_keyboard_shortcuts_inhibit_manager_v1;
} E_Comp_Wl_Extension_Data;

struct _E_Comp_Wl_Data
{
   Ecore_Wl2_Display *ewd;

   struct
     {
        struct wl_display *disp;
        Ecore_Wl2_Display *client_disp;
        E_Client *client_ec;
        struct wl_registry *registry; // only used for nested wl compositors
        /* struct wl_event_loop *loop; */
        Eina_Inlist *globals;  // only used for nested wl compositors
        struct wl_shm *shm;  // only used for nested wl compositors
        Evas_GL *gl;
        Evas_GL_Config *glcfg;
        Evas_GL_Context *glctx;
        Evas_GL_Surface *glsfc;
        Evas_GL_API *glapi;
     } wl;

   struct
     {
        struct
          {
             struct wl_signal create;
             struct wl_signal activate;
             struct wl_signal kill;
          } surface;
        /* NB: At the moment, we don't need these */
        /*      struct wl_signal destroy; */
        /*      struct wl_signal activate; */
        /*      struct wl_signal transform; */
        /*      struct wl_signal kill; */
        /*      struct wl_signal idle; */
        /*      struct wl_signal wake; */
        /*      struct wl_signal session; */
        /*      struct  */
        /*        { */
        /*           struct wl_signal created; */
        /*           struct wl_signal destroyed; */
        /*           struct wl_signal moved; */
        /*        } seat, output; */
     } signals;

   struct
     {
        Eina_List *resources;
        Eina_List *focused;
        Eina_Bool enabled E_BITFIELD;
        xkb_mod_mask_t mod_depressed, mod_latched, mod_locked;
        xkb_layout_index_t mod_group;
        xkb_layout_index_t choosen_group;
        struct wl_array keys;
        struct wl_resource *focus;
        int mod_changed;
     } kbd;

   struct
     {
        Eina_List *resources;
        Evas_Coord x, y;
        uint32_t button;
        uint32_t serial[2]; //down/up
        uint32_t button_mask;
        E_Client *ec;
        Eina_Bool enabled E_BITFIELD;
     } ptr;

   struct
     {
        Eina_List *resources;
        Eina_Bool enabled E_BITFIELD;
     } touch;

   struct
     {
        struct wl_global *global;
        Eina_List *resources;
        uint32_t version;
        char *name;

        struct
          {
             struct wl_global *global;
             struct wl_resource *resource;
          } im;
     } seat;

   struct
     {
        struct wl_global *global;
        struct wl_resource *resource;
        Eina_Hash *data_resources;
     } mgr;

   struct
     {
        void *data_source;
        uint32_t serial;
        struct wl_signal signal;
        struct wl_listener data_source_listener;
        E_Client *target;
     } selection;

   struct
     {
        void *source;
        struct wl_listener listener;
        Ecore_Window xwl_owner;
     } clipboard;

   struct
     {
        struct wl_global *global;
        Eina_List *devices;
        struct _E_Comp_Wl_Data_Source *source;
        struct wl_listener source_destroy_listener;
     } primary_selection;

   struct
     {
        struct wl_resource *resource;
        uint32_t edges;
     } resize;

   struct
     {
        struct xkb_keymap *keymap;
        struct xkb_context *context;
        struct xkb_state *state;
        char *map_string;
        int map_size;
     } xkb;

   E_Comp_Wl_Extension_Data *extensions;

   Eina_List *outputs;

   Ecore_Fd_Handler *fd_hdlr;
   Ecore_Idler *idler;

   struct wl_client *xwl_client;
   Eina_List *xwl_pending;

   E_Drag *drag;
   E_Client *drag_client;
   void *drag_source;

   Eina_List *efl_wls;

   Eina_Bool dmabuf_disable E_BITFIELD;
   Eina_Bool virtual_output E_BITFIELD;
};

struct _E_Comp_Wl_Client_Data
{
   Ecore_Timer *on_focus_timer;

   struct
     {
        E_Comp_Wl_Subsurf_Data *data;
        E_Client *restack_target;
        Eina_List *list;
     } sub;

   /* regular surface resource (wl_compositor_create_surface) */
   struct wl_resource *surface;
   struct wl_signal destroy_signal;

   struct
     {
        /* shell surface resource */
        struct wl_resource *surface;

        void (*suspension_update)(struct wl_resource *resource);
        void (*configure_send)(struct wl_resource *resource, uint32_t edges, int32_t width, int32_t height);
        void (*configure)(struct wl_resource *resource, Evas_Coord x, Evas_Coord y, Evas_Coord w, Evas_Coord h);
        void (*ping)(struct wl_resource *resource);
        void (*map)(struct wl_resource *resource);
        void (*unmap)(struct wl_resource *resource);
        void (*buffer_attach_error)(E_Client *ec);
        Eina_Rectangle window;
        E_Shell_Data *data;
        struct
        {
           Evas_Coord_Size min_size;
           Evas_Coord_Size max_size;
           Eina_Bool fullscreen E_BITFIELD;
           Eina_Bool unfullscreen E_BITFIELD;
           Eina_Bool maximize E_BITFIELD;
           Eina_Bool unmaximize E_BITFIELD;
           Eina_Bool minimize E_BITFIELD;
           int fs_zone;
        } set;
     } shell;

   E_Comp_Wl_Surface_State pending;
   /* The wl_surface.set_buffer_scale, set_buffer_transform and wp_viewport
    * in effect, and the surface size the last commit worked out, in canvas
    * pixels. */
   int buffer_scale;
   int buffer_transform;
   E_Comp_Wl_Viewport viewport;
   int surface_w, surface_h;
   /* The surface's wp_viewport and wp_fractional_scale_v1: there is at
    * most one of each. */
   struct wl_resource *viewport_resource;
   struct wl_resource *fractional_scale_resource;
   /* wp_content_type_v1, at most one, and the type in effect. Only a hint:
    * nothing in E acts on it yet. */
   struct wl_resource *content_type_resource;
   int content_type;
   /* efl_input_ack_v1, at most one. What it says is in the surface state. */
   struct wl_resource *input_ack_resource;
   /* What it acknowledged that E has not shown yet: the number of the input
    * event, from 1, and its stamp. See e_comp_wl_input.c. */
   uint64_t input_ack_number;
   uint64_t input_ack_stamp;
   /* The preferred_scale last sent on it, in 120ths. */
   int fractional_scale;

   Eina_List *frames;
   /* wp_presentation_feedback of the committed content, which is waiting
    * for a render. Set late when content was committed after a render
    * whose post_render has not run yet. */
   Eina_List *presentation_feedbacks;
   Eina_Bool presentation_late E_BITFIELD;
   Eina_List *constraints;
   /* The zwp_keyboard_shortcuts_inhibitor_v1 of this surface, and whether
    * the user turned it off with the shortcuts_inhibit_toggle action. */
   struct wl_resource *shortcuts_inhibitor;
   Eina_Bool shortcuts_inhibitor_off E_BITFIELD;

   struct
     {
        int32_t x, y;
     } popup;

   Tizen_Extensions *tizen;
   struct
     {
        Eina_Bool  changed E_BITFIELD;
        Eina_List *hints;
        Eina_Bool  use_msg E_BITFIELD;
     } aux_hint;

   int32_t on_outputs; /* Bitfield of the outputs this client is present on */

   E_Maximize max;
   E_Maximize unmax;
#ifndef HAVE_WAYLAND_ONLY
   E_Pixmap *xwayland_pixmap;
   E_Comp_X_Client_Data *xwayland_data;
#endif

   int early_frame;

   Eina_Bool mapped E_BITFIELD;
   Eina_Bool evas_init E_BITFIELD;
   Eina_Bool cursor E_BITFIELD;
   Eina_Bool moved E_BITFIELD;
   Eina_Bool maximizing E_BITFIELD;
   Eina_Bool in_commit E_BITFIELD;
   Eina_Bool is_xdg_surface E_BITFIELD;
   Eina_Bool grab E_BITFIELD;
   Eina_Bool buffer_commit E_BITFIELD;
   Eina_Bool need_xdg_configure E_BITFIELD;
   Eina_Bool maximize_anims_disabled E_BITFIELD;
   Eina_Bool ssd_mouse_in E_BITFIELD;
   Eina_Bool need_center E_BITFIELD;
   Eina_Bool geometry_placed E_BITFIELD;
   /* ec->w and ec->h before E maximized the window, zero until it has.
    * ec->saved is the surface, which for a client that draws its own
    * shadow is larger than the window, and the shadow is not there while
    * it is maximized to subtract back. */
   int unmax_w, unmax_h;
};

struct _E_Comp_Wl_Output
{
   struct wl_global *global;
   Eina_List *resources;
   Eina_List *xdg_outputs;
   const char *id, *make, *model;
   const char *name, *description;
   int x, y, w, h;
   int phys_width, phys_height;
   unsigned int refresh;
   unsigned int subpixel;
   unsigned int transform;
   double scale;

   /* added for screenshot ability */
   struct wl_output *wl_output;
   struct wl_buffer *buffer;
   void *data;
};

struct _E_Comp_Wl_Pointer
{
   E_Client *cursor;
   Evas_Point offset;
   Eina_Bool entered E_BITFIELD;
   Eina_Bool cursor_set E_BITFIELD;
   uint32_t enter_serial;
};

E_API Eina_Bool e_comp_wl_init(void);
EINTERN void e_comp_wl_shutdown(void);

EINTERN struct wl_resource *e_comp_wl_surface_create(struct wl_client *client, int version, uint32_t id);
EINTERN void e_comp_wl_surface_destroy(struct wl_resource *resource);
EINTERN Eina_Bool e_comp_wl_surface_commit(E_Client *ec);
EINTERN Eina_Bool e_comp_wl_subsurface_commit(E_Client *ec);
EINTERN void e_comp_wl_region_scale(Eina_Tiler **t, int scale);
EINTERN void e_comp_wl_surface_coord_from_canvas(const E_Client *ec, int x, int y, wl_fixed_t *sx, wl_fixed_t *sy);
E_API E_Comp_Wl_Buffer *e_comp_wl_buffer_get(struct wl_resource *resource);
EINTERN void e_comp_wl_shm_guard_add(struct wl_shm_pool *pool, E_Comp_Wl_Buffer *buffer);
EINTERN void e_comp_wl_shm_guard_del(struct wl_shm_pool *pool);
EINTERN void e_comp_wl_shm_guard_release(struct wl_shm_pool *pool, E_Comp_Wl_Buffer *buffer);
EINTERN void e_comp_wl_shm_faults_post(void);

E_API struct wl_signal e_comp_wl_surface_create_signal_get(void);
E_API double e_comp_wl_idle_time_get(void);
E_API Eina_Bool e_comp_wl_output_init(const char *id, const char *make, const char *model, int x, int y, int w, int h, int pw, int ph, unsigned int refresh, unsigned int subpixel, unsigned int transform, unsigned int num);
E_API void e_comp_wl_output_remove(const char *id);
E_API Eina_Bool e_comp_wl_virtual_output_set(const char *id, int w, int h, int scale);
E_API int e_comp_wl_client_scale_get(const E_Client *ec);

EINTERN Eina_Bool e_comp_wl_key_down(Ecore_Event_Key *ev, E_Client *ec);
EINTERN Eina_Bool e_comp_wl_key_up(Ecore_Event_Key *ev, E_Client *ec);
/* A key from a virtual keyboard, an evdev keycode, for the focused client:
 * neither key bindings nor the input method's grab see it. */
EINTERN void e_comp_wl_key_inject(uint32_t keycode, Eina_Bool pressed, uint32_t timestamp);
E_API Eina_Bool e_comp_wl_evas_handle_mouse_button(E_Client *ec, uint32_t timestamp, uint32_t button_id, uint32_t state);
EINTERN void e_comp_wl_pointer_frame_send(struct wl_resource *res);
E_API void e_comp_wl_pointer_focus_drop(E_Client *ec);

E_API extern int E_EVENT_WAYLAND_GLOBAL_ADD;
EINTERN void e_comp_wl_pointer_relative_motion_reset(void);
EINTERN Eina_Bool e_comp_wl_pointer_relative_motion_update(int x, int y, int *dx, int *dy);

E_API void e_comp_wl_grab_client_add(E_Client *ec, E_Comp_Wl_Grab_End_Cb cb);
E_API void e_comp_wl_grab_client_del(E_Client *ec, Eina_Bool dismiss);
E_API void e_comp_wl_grab_clients_dismiss(void);
E_API Eina_Bool e_comp_wl_client_is_grabbed(const E_Client *ec);
E_API Eina_Bool e_comp_wl_grab_client_mouse_move(const Ecore_Event_Mouse_Move *ev);
E_API Eina_Bool e_comp_wl_grab_client_mouse_button(const Ecore_Event_Mouse_Button *ev);

EINTERN void e_comp_wl_extension_xdg_output_update(E_Comp_Wl_Output *output);
EINTERN void e_comp_wl_extension_fractional_scale_update(E_Client *ec);
/* Each wp_presentation_feedback ends with exactly one of presented or
 * discarded. These take the list, leave it empty and destroy the
 * resources. */
EINTERN Eina_Bool e_comp_wl_shortcuts_inhibited(E_Binding_Context ctxt, Ecore_Event_Key *ev);
EINTERN void e_comp_wl_presentation_feedback_present(E_Client *ec);
EINTERN void e_comp_wl_presentation_feedback_discard(Eina_List **feedbacks);
EINTERN void e_comp_wl_presentation_feedback_commit(E_Client *ec, Eina_List **feedbacks);
EINTERN Eina_Bool e_comp_wl_extension_idle_inhibited(void);
EINTERN Eina_Bool e_comp_wl_single_pixel_buffer_get(struct wl_resource *resource, uint32_t *pixel);

EINTERN void e_comp_wl_privileges_init(void);
EINTERN Eina_Bool e_comp_wl_text_input_init(void);
/* Called with the client wl_keyboard enters or leaves, after the walk from
 * an xdg popup up to its toplevel. */
EINTERN void e_comp_wl_text_input_focus_set(E_Client *ec);
EINTERN void e_comp_wl_text_input_focus_unset(E_Client *ec);
/* Offers a key to the input method's keyboard grab, keycode an evdev one.
 * EINA_TRUE when the grab took it, and then the focused client must not get
 * it. */
EINTERN Eina_Bool e_comp_wl_text_input_key_grab(uint32_t keycode, Eina_Bool pressed, uint32_t timestamp);
EINTERN void e_comp_wl_text_input_keymap_send(void);
EINTERN void e_comp_wl_text_input_modifiers_send(void);

E_API void e_comp_wl_extension_relative_motion_event(uint64_t time_usec, double dx, double dy, double dx_unaccel, double dy_unaccel);
E_API void e_comp_wl_extension_pointer_constraints_commit(E_Client *ec);
E_API Eina_Bool e_comp_wl_extension_pointer_constraints_update(E_Client *ec, int x, int y);
E_API void e_comp_wl_extension_pointer_unconstrain(E_Client *ec);
E_API void e_comp_wl_extension_action_route_pid_allowed_set(uint32_t pid, Eina_Bool allow);
E_API const void *e_comp_wl_extension_action_route_interface_get(int *version);

E_API void e_comp_wl_notidle(void);
E_API void e_comp_wl_screensaver_activate(void);
E_API void e_comp_wl_screensaver_inhibit(Eina_Bool inhibit);

EINTERN Eina_Bool _e_comp_wl_screensaver_on();
EINTERN Eina_Bool _e_comp_wl_screensaver_off();

E_API void
e_policy_wl_aux_message_send(E_Client *ec,
                             const char *key,
                             const char *val,
                             Eina_List *options);

E_API void e_comp_wl_input_keymap_send(struct wl_resource *res);

# ifndef HAVE_WAYLAND_ONLY
EINTERN void e_comp_wl_xwayland_client_queue(E_Client *ec);
static inline E_Comp_X_Client_Data *
e_comp_wl_client_xwayland_data(const E_Client *ec)
{
   return ec->comp_data ? ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_data : NULL;
}

static inline E_Pixmap *
e_comp_wl_client_xwayland_pixmap(const E_Client *ec)
{
   return ec->comp_data ?  ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_pixmap : NULL;
}

static inline void
e_comp_wl_client_xwayland_setup(E_Client *ec, E_Comp_X_Client_Data *cd, E_Pixmap *ep)
{
   if (cd && ep)
     {
        ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_data = cd;
        ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_pixmap = ep;
     }
   if (e_comp_wl->xwl_pending)
     e_comp_wl->xwl_pending = eina_list_remove(e_comp_wl->xwl_pending, ec);
}

/* The X window of ec has moved to the client of a newer wl_surface: ec no
 * longer owns its E_Comp_X_Client_Data nor its X pixmap reference. */
static inline void
e_comp_wl_client_xwayland_release(E_Client *ec)
{
   ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_data = NULL;
   ((E_Comp_Wl_Client_Data*)ec->comp_data)->xwayland_pixmap = NULL;
   e_comp_wl_client_xwayland_setup(ec, NULL, NULL);
}
#  endif
# endif
#endif
