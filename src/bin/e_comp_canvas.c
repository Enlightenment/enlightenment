#include "e.h"
#include <Evas_Engine_Buffer.h>

static Eina_List *handlers;
static Ecore_Timer *timer_post_screensaver_lock = NULL;
static Ecore_Timer *timer_post_screensaver_on = NULL;
static Ecore_Timer *timer_pointer_freeze = NULL;

static void
_e_comp_canvas_cb_del()
{
   E_FREE_LIST(handlers, ecore_event_handler_del);
   E_FREE_FUNC(timer_post_screensaver_lock, ecore_timer_del);
   E_FREE_FUNC(timer_post_screensaver_on, ecore_timer_del);
   E_FREE_FUNC(timer_pointer_freeze, ecore_timer_del);
}

static void
_e_comp_canvas_event_compositor_resize_free(void *data EINA_UNUSED, void *event EINA_UNUSED)
{
   e_object_unref(E_OBJECT(e_comp));
}

///////////////////////////////////

static void
_e_comp_canvas_cb_first_frame(void *data EINA_UNUSED, Evas *e, void *event_info EINA_UNUSED)
{
   double now = ecore_time_get();

   switch (e_first_frame[0])
     {
      case 'A': abort();
      case 'E':
      case 'D': exit(101);
      case 'T': L("Startup time: '%f' - '%f' = '%f'", now, e_first_frame_start_time, now - e_first_frame_start_time);
         break;
     }

   evas_event_callback_del_full(e, EVAS_CALLBACK_RENDER_POST, _e_comp_canvas_cb_first_frame, NULL);
}

static Ecore_Job *_e_comp_update_job = NULL;

static void
_e_comp_canvas_fps_update_job(void *data EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   _e_comp_update_job = NULL;
   if (conf->fps_show) e_comp_fps_update();
}

static Ecore_Job *_e_comp_post_render_job = NULL;

static void
_e_comp_canvas_render_post_job(void *data EINA_UNUSED)
{
   E_Client *ec;

   _e_comp_post_render_job = NULL;
   EINA_LIST_FREE(e_comp->post_updates, ec)
     {
        //INF("POST %p", ec);
        ec->on_post_updates = EINA_FALSE;
        if (!e_object_is_del(E_OBJECT(ec)))
          e_pixmap_image_clear(ec->pixmap, 1);
        evas_object_smart_callback_call(ec->frame, "post_render", NULL);
        UNREFD(ec, 111);
        e_object_unref(E_OBJECT(ec));
     }
}

static void
_e_comp_canvas_render_track_pre(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_RENDER_BEGIN, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }
}

static void
_e_comp_canvas_render_track_post(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_RENDER_END, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }
}

static void
_e_comp_canvas_render_track_flush_pre(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_RENDER2_BEGIN, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }
}

static void
_e_comp_canvas_render_track_flush_post(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_RENDER2_END, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }
}

static void
_e_comp_canvas_render_post(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();

   // NOTE: don't modify objects here as we may lose updates - defer...
   if (conf->fps_show)
     {
        if (_e_comp_update_job) ecore_job_del(_e_comp_update_job);
        ecore_job_add(_e_comp_canvas_fps_update_job, NULL);
     }

   e_comp->rendering = EINA_FALSE;
   e_pixmap_render_done();

   if (_e_comp_post_render_job) ecore_job_del(_e_comp_post_render_job);
   _e_comp_post_render_job = ecore_job_add(_e_comp_canvas_render_post_job, NULL);

   if (conf->grab && e_comp->grabbed)
     {
        if (e_comp->grab_cb) e_comp->grab_cb();
        e_comp->grabbed = 0;
     }
}

///////////////////////////////////

static void
_e_comp_canvas_cb_mouse_in(void *d EINA_UNUSED, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Client *ec;

   e_comp_canvas_notidle();
   if (e_client_action_get() || e_grabinput_mouse_win_get()) return;
   ec = e_client_focused_get();
   if (ec && (!ec->border_menu)) e_focus_event_mouse_out(ec);
}

static void
_e_comp_canvas_cb_mouse_down(void *d EINA_UNUSED, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED, void *event_info)
{
   e_comp_canvas_notidle();
   if (e_client_action_get() || e_grabinput_mouse_win_get()) return;
   e_bindings_mouse_down_evas_event_handle(E_BINDING_CONTEXT_COMPOSITOR, E_OBJECT(e_comp), event_info);
}

static void
_e_comp_canvas_cb_mouse_up(void *d EINA_UNUSED, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED, void *event_info)
{
   e_comp_canvas_notidle();
   if (e_client_action_get() || e_grabinput_mouse_win_get()) return;
   e_bindings_mouse_up_evas_event_handle(E_BINDING_CONTEXT_COMPOSITOR, E_OBJECT(e_comp), event_info);
}

static void
_e_comp_canvas_cb_mouse_wheel(void *d EINA_UNUSED, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED, void *event_info)
{
   e_comp_canvas_notidle();
   if (e_client_action_get() || e_grabinput_mouse_win_get()) return;
   e_bindings_wheel_evas_event_handle(E_BINDING_CONTEXT_COMPOSITOR, E_OBJECT(e_comp), event_info);
}

/* A Wayland client can ask for the keys E would take for its bindings. */
static Eina_Bool
_e_comp_canvas_shortcuts_inhibited(int ctx, Ecore_Event_Key *ev)
{
#ifdef HAVE_WAYLAND
   if (e_comp->comp_type == E_PIXMAP_TYPE_WL)
     return e_comp_wl_shortcuts_inhibited(ctx, ev);
#endif
   (void)ctx;
   (void)ev;
   return EINA_FALSE;
}

static Eina_Bool
_key_down(int ctx, Ecore_Event_Key *ev)
{
   e_comp_canvas_notidle();
   if (e_desklock_state_get() && (ctx == E_BINDING_CONTEXT_MANAGER))
     {
        E_Desklock_Interface *iface = e_desklock_interface_current_get();
        if (iface && iface->key_down)
          {
#ifdef HAVE_WAYLAND
             if (e_comp->comp_type == E_PIXMAP_TYPE_WL)
               e_comp_wl_key_down(ev, NULL);
#endif
             return iface->key_down(ev);
          }
     }
   if ((e_comp->comp_type == E_PIXMAP_TYPE_X) && (ev->event_window != e_comp->root))
     {
        E_Client *ec;

        ec = e_client_focused_get();
        if (!ec) ec = e_client_action_get();
        /* *block actions when no client is focused (probably something else did a grab here so we'll play nice)
         * *block actions when menu is up
         * *block actions when event (grab) window isn't comp window
         * *other cases?
         */
        if ((!ec) || (ev->event_window != e_comp->ee_win)) return ECORE_CALLBACK_RENEW;
     }
   return ((!e_comp->screen) ||
           (!e_comp->screen->key_down) || (!e_comp->screen->key_down(ev))) &&
     (_e_comp_canvas_shortcuts_inhibited(ctx, ev) ||
      !e_bindings_key_down_event_handle(ctx, E_OBJECT(e_comp), ev))
#ifdef HAVE_WAYLAND
       && !e_comp_wl_key_down(ev, NULL)
#endif
         ;
}

static Eina_Bool
_e_comp_canvas_cb_key_down(void *data EINA_UNUSED, int ev_type EINA_UNUSED, Ecore_Event_Key *ev)
{
   return _key_down(E_BINDING_CONTEXT_COMPOSITOR, ev);
}

static Eina_Bool
_e_comp_cb_key_down(void *data EINA_UNUSED, int ev_type EINA_UNUSED, Ecore_Event_Key *ev)
{
   return _key_down(E_BINDING_CONTEXT_MANAGER, ev);
}

static Eina_Bool
_key_up(int ctx, Ecore_Event_Key *ev)
{
   e_comp_canvas_notidle();
   if (e_desklock_state_get() && (ctx == E_BINDING_CONTEXT_MANAGER))
     {
        E_Desklock_Interface *iface = e_desklock_interface_current_get();
        if (iface && iface->key_up)
          {
#ifdef HAVE_WAYLAND
             if (e_comp->comp_type == E_PIXMAP_TYPE_WL)
               e_comp_wl_key_up(ev, NULL);
#endif
             return iface->key_up(ev);
          }
     }
   if ((e_comp->comp_type == E_PIXMAP_TYPE_X) && (ev->event_window != e_comp->root)) return ECORE_CALLBACK_PASS_ON;
   return ((!e_comp->screen) ||
           (!e_comp->screen->key_up) || (!e_comp->screen->key_up(ev))) &&
     (_e_comp_canvas_shortcuts_inhibited(ctx, ev) ||
      !e_bindings_key_up_event_handle(ctx, E_OBJECT(e_comp), ev))
#ifdef HAVE_WAYLAND
       && !e_comp_wl_key_up(ev, NULL)
#endif
         ;
}

static Eina_Bool
_e_comp_canvas_cb_key_up(void *data EINA_UNUSED, int ev_type EINA_UNUSED, Ecore_Event_Key *ev)
{
   return _key_up(E_BINDING_CONTEXT_COMPOSITOR, ev);
}

static Eina_Bool
_e_comp_cb_key_up(void *data EINA_UNUSED, int ev_type EINA_UNUSED, Ecore_Event_Key *ev)
{
   return _key_up(E_BINDING_CONTEXT_MANAGER, ev);
}

static Eina_Bool
_e_comp_cb_mouse_up(void *d EINA_UNUSED, int t EINA_UNUSED, Ecore_Event_Mouse_Button *ev)
{
   if ((e_comp->comp_type == E_PIXMAP_TYPE_X) && (ev->event_window != e_comp->root))
     return ECORE_CALLBACK_PASS_ON;
   if (e_bindings_mouse_down_ecore_event_handle(E_BINDING_CONTEXT_MANAGER, E_OBJECT(e_comp), ev))
     return ECORE_CALLBACK_DONE;

#ifdef HAVE_WAYLAND
   return e_comp_wl_grab_client_mouse_button(ev);
#else
   return ECORE_CALLBACK_RENEW;
#endif
}

static Eina_Bool
_e_comp_cb_mouse_down(void *d EINA_UNUSED, int t EINA_UNUSED, Ecore_Event_Mouse_Button *ev)
{
   if ((e_comp->comp_type == E_PIXMAP_TYPE_X) && (ev->event_window != e_comp->root))
     return ECORE_CALLBACK_PASS_ON;
   if (e_bindings_mouse_down_ecore_event_handle(E_BINDING_CONTEXT_MANAGER, E_OBJECT(e_comp), ev))
     return ECORE_CALLBACK_DONE;
#ifdef HAVE_WAYLAND
   return e_comp_wl_grab_client_mouse_button(ev);
#else
   return ECORE_CALLBACK_RENEW;
#endif
}

static Eina_Bool
_e_comp_cb_mouse_wheel(void *d EINA_UNUSED, int t EINA_UNUSED, Ecore_Event_Mouse_Wheel *ev)
{
   if ((e_comp->comp_type == E_PIXMAP_TYPE_X) && (ev->event_window != e_comp->root))
     return ECORE_CALLBACK_PASS_ON;
   return !e_bindings_wheel_ecore_event_handle(E_BINDING_CONTEXT_MANAGER, E_OBJECT(e_comp), ev);
}

#ifdef HAVE_WAYLAND
static Eina_Bool
_e_comp_cb_mouse_move(void *d EINA_UNUSED, int t EINA_UNUSED, Ecore_Event_Mouse_Move *ev)
{
   static int x = -9999, y = -9999;
   E_Client *ec;
   Eina_Bool inside, changed;
   int ev_x, ev_y;

   if (e_comp->comp_type != E_PIXMAP_TYPE_WL) return ECORE_CALLBACK_RENEW;
   /* Ecore_X events from E's own XWayland connection carry window-local x/y
    * and the canvas position in root. Use root everywhere so a motion has one
    * coordinate space, whichever handler delivered it. */
   ev_x = ev->root.x;
   ev_y = ev->root.y;
   changed = (x == -9999) || (x != ev_x) || (y != ev_y);
   if (!changed) return ECORE_CALLBACK_RENEW;
   if (x == -9999)
     x = ev_x, y = ev_y;
   ec = e_client_focused_get();
   if (ec && (!e_comp_util_mouse_grabbed()))
     {
        inside = e_comp_object_coords_inside_input_area(ec->frame, ev_x, ev_y);
        if (!inside)
          e_comp_wl_pointer_relative_motion_reset();
        else
          {
             int dx, dy;

             if (e_comp_wl_pointer_relative_motion_update(ev_x, ev_y, &dx, &dy) &&
                 (dx || dy) &&
                 (!e_comp->screen || !e_comp->screen->relative_motion))
               {
                  /* nothing on this path applies acceleration, so the
                   * unaccelerated delta is the same one */
                  e_comp_wl_extension_relative_motion_event(
                    ecore_time_unix_get() * 1000ULL, dx, dy, dx, dy);
               }
          }
        x = ev_x, y = ev_y;
        if (e_comp_wl_extension_pointer_constraints_update(ec, ev_x, ev_y))
          return ECORE_CALLBACK_CANCEL;
     }
   x = ev_x, y = ev_y;
   return e_comp_wl_grab_client_mouse_move(ev);
}
#endif

////////////////////////////////////

static Eina_Bool
_e_comp_cb_zone_change(void *d EINA_UNUSED, int type, void *event)
{
   if (type == E_EVENT_ZONE_ADD)
     {
        E_Event_Zone_Add *ev = event;
        E_Client *ec;

        E_CLIENT_FOREACH(ec)
          {
             if (ec->restore_zone_id)
               {
                  E_Zone *restore_zone =
                    e_zone_for_id_get(ec->restore_zone_id);
                  if ((restore_zone) && (ev->zone) &&
                      (restore_zone == ev->zone))
                    {
                       int dx, dy;
                       E_Desk *desk;

                       dx = dy = -1;
                       if (ec->desk)
                         {
                            dx = ec->desk->x;
                            dy = ec->desk->y;
                         }
                       e_client_zone_set(ec, restore_zone);
                       if ((dx >= 0) && (dy >= 0))
                         {
                            desk = e_desk_at_xy_get(restore_zone, dx, dy);
                            if (desk)
                              {
                                 e_client_desk_set(ec, desk);
                                 if (desk == e_desk_current_get(restore_zone))
                                   {
                                      if ((ec->visible) && (!ec->hidden) && (!ec->iconic))
                                        evas_object_show(ec->frame);
                                   }
                              }
                         }
                       e_client_res_change_geometry_restore(ec);
                    }
               }
          }
     }
   e_comp_canvas_update();
   return ECORE_CALLBACK_PASS_ON;
}

////////////////////////////////////

static Eina_Bool
_e_comp_cb_screensaver_active_delay(void *data EINA_UNUSED)
{
   if (!e_comp->nocomp)
     ecore_evas_manual_render_set(e_comp->ee, EINA_TRUE);
   timer_post_screensaver_on = NULL;
   return ECORE_CALLBACK_CANCEL;
}

static void
_e_comp_canvas_screensaver_active(void *d EINA_UNUSED, Evas_Object *obj EINA_UNUSED, const char *sig EINA_UNUSED, const char *src EINA_UNUSED)
{
   if (timer_post_screensaver_on) return;
   /* thawed in _e_comp_screensaver_off() */
   timer_post_screensaver_on = ecore_timer_loop_add
     (1.0, _e_comp_cb_screensaver_active_delay, NULL);
}

static Eina_Bool
_e_comp_cb_timer_post_screensaver_lock(void *data EINA_UNUSED)
{
   // XXX: the below should instantly show desklock and have no transition
   // or animation
   e_desklock_show_autolocked();
   timer_post_screensaver_lock = NULL;
   return ECORE_CALLBACK_CANCEL;
}

static Eina_Bool
_e_comp_cb_screensaver_ponter_freeze_cb(void *data EINA_UNUSED)
{
   e_pointers_freeze_set(EINA_TRUE);
   timer_pointer_freeze = NULL;
   return EINA_FALSE;
}

static Eina_Bool
_e_comp_cb_screensaver_on()
{
   // XXX: this is not quite right. this here should be called after e_comp.c
   // and freinds have emitted "e,state,screensaver,on" AND gotten a signal
   // reply from the theme to say it's done with this animation before
   // doing the below
   if (e_config->desklock_autolock_screensaver)
     {
        E_FREE_FUNC(timer_post_screensaver_lock, ecore_timer_del);
        if (e_config->desklock_post_screensaver_time <= 1.0)
          e_desklock_show_autolocked();
        else
          timer_post_screensaver_lock = ecore_timer_loop_add
              (e_config->desklock_post_screensaver_time,
              _e_comp_cb_timer_post_screensaver_lock, NULL);
     }
   if (timer_pointer_freeze) ecore_timer_del(timer_pointer_freeze);
   timer_pointer_freeze = ecore_timer_add
     (10.0, _e_comp_cb_screensaver_ponter_freeze_cb, NULL);
   return ECORE_CALLBACK_PASS_ON;
}

static Eina_Bool
_e_comp_cb_screensaver_off()
{
   E_FREE_FUNC(timer_post_screensaver_lock, ecore_timer_del);
   E_FREE_FUNC(timer_post_screensaver_on, ecore_timer_del);
   e_pointers_freeze_set(EINA_FALSE);
   if (timer_pointer_freeze)
     {
        ecore_timer_del(timer_pointer_freeze);
        timer_pointer_freeze = NULL;
     }
   return ECORE_CALLBACK_PASS_ON;
}
////////////////////////////////////

static int
_e_comp_canvas_cb_zone_sort(const void *data1, const void *data2)
{
   const E_Zone *z1 = data1, *z2 = data2;

   return z1->num - z2->num;
}

static void
_e_comp_canvas_prerender(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info EINA_UNUSED)
{
   E_Comp_Cb cb;
   Eina_List *l;
   E_Comp_Config *conf = e_comp_config_get();

   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_RENDER_BEGIN, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }

   e_comp->rendering = EINA_TRUE;

   if (conf->grab && (!e_comp->grabbed))
     {
        if (e_comp->grab_cb) e_comp->grab_cb();
        e_comp->grabbed = 1;
     }

   EINA_LIST_FOREACH(e_comp->pre_render_cbs, l, cb)
     cb();

   e_pixmap_pre_render();
}

static Eina_Bool
_e_comp_canvas_cb_idle_enterer(void *data EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
     {
        int info[4] = { E_COMP_FRAME_EVENT_IDLE_ENTER, 0, 0, 0 };
        e_comp_frame_event_add(info, ecore_time_get());
     }
   return EINA_TRUE;
}

static Eina_Bool
_e_comp_canvas_cb_idle_exiter(void *data EINA_UNUSED)
{
   E_Comp_Config *conf = e_comp_config_get();
   if (conf->fps_show)
   {
      int info[4] = { E_COMP_FRAME_EVENT_IDLE_EXIT, 0, 0, 0 };
      e_comp_frame_event_add(info, ecore_time_get());
   }
   return EINA_TRUE;
}

E_API Eina_Bool
e_comp_canvas_init(int w, int h)
{
   Evas_Object *o;
   Eina_List *screens;
   char *bsize;

   e_comp->w = w;
   e_comp->h = h;
   bsize = getenv("E_COMP_SIZE");
   if (bsize)
     {
        int ew = w, eh = h;

        if (sscanf(bsize, "%dx%d", &ew, &eh) == 2)
          {
             if ((w > 0) && (h > 0))
               e_comp->w = ew, e_comp->h = eh;
          }
     }

   e_comp->evas = ecore_evas_get(e_comp->ee);

   static int inited = 0;
   if (!inited)
     {
        inited = 1;
        ecore_idle_enterer_before_add(_e_comp_canvas_cb_idle_enterer, NULL);
        ecore_idle_exiter_add(_e_comp_canvas_cb_idle_exiter, NULL);
     }
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_PRE, _e_comp_canvas_render_track_pre, NULL);
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST, _e_comp_canvas_render_track_post, NULL);
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_FLUSH_PRE, _e_comp_canvas_render_track_flush_pre, NULL);
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_FLUSH_POST, _e_comp_canvas_render_track_flush_post, NULL);
   if (e_first_frame)
     evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST, _e_comp_canvas_cb_first_frame, NULL);
   o = evas_object_rectangle_add(e_comp->evas);
   e_comp->canvas->resize_object = o;
   evas_object_layer_set(o, E_LAYER_BOTTOM);
   evas_object_move(o, 0, 0);
   evas_object_resize(o, e_comp->w, e_comp->h);
   evas_object_color_set(o, 0, 0, 0, 255);
   evas_object_name_set(o, "comp->canvas->resize_object");
   evas_object_event_callback_add(o, EVAS_CALLBACK_MOUSE_DOWN, (Evas_Object_Event_Cb)_e_comp_canvas_cb_mouse_down, NULL);
   evas_object_event_callback_add(o, EVAS_CALLBACK_MOUSE_UP, (Evas_Object_Event_Cb)_e_comp_canvas_cb_mouse_up, NULL);
   evas_object_event_callback_add(o, EVAS_CALLBACK_MOUSE_IN, (Evas_Object_Event_Cb)_e_comp_canvas_cb_mouse_in, NULL);
   evas_object_event_callback_add(o, EVAS_CALLBACK_MOUSE_WHEEL, (Evas_Object_Event_Cb)_e_comp_canvas_cb_mouse_wheel, NULL);
   evas_object_event_callback_add(o, EVAS_CALLBACK_DEL, _e_comp_canvas_cb_del, NULL);
   evas_object_show(o);

   ecore_evas_name_class_set(e_comp->ee, "E", "Comp_EE");
   //   ecore_evas_manual_render_set(e_comp->ee, conf->lock_fps);
   ecore_evas_show(e_comp->ee);

   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_FLUSH_POST, _e_comp_canvas_render_post, NULL);

   e_comp->ee_win = ecore_evas_window_get(e_comp->ee);

   screens = (Eina_List *)e_xinerama_screens_get();
   if (screens)
     {
        E_Screen *scr;
        Eina_List *l;

        EINA_LIST_FOREACH(screens, l, scr)
          {
             E_Zone *zone = e_zone_new(scr->screen, scr->escreen,
                                       scr->x, scr->y, scr->w, scr->h);
             if (scr->id) zone->randr2_id = strdup(scr->id);
          }
     }
   else
     e_zone_new(0, 0, 0, 0, e_comp->w, e_comp->h);
   E_LIST_HANDLER_APPEND(handlers, E_EVENT_ZONE_MOVE_RESIZE, _e_comp_cb_zone_change, NULL);
   E_LIST_HANDLER_APPEND(handlers, E_EVENT_ZONE_ADD, _e_comp_cb_zone_change, NULL);
   E_LIST_HANDLER_APPEND(handlers, E_EVENT_ZONE_DEL, _e_comp_cb_zone_change, NULL);
   E_LIST_HANDLER_APPEND(handlers, ECORE_EVENT_KEY_DOWN, _e_comp_canvas_cb_key_down, NULL);
   E_LIST_HANDLER_APPEND(handlers, ECORE_EVENT_KEY_UP, _e_comp_canvas_cb_key_up, NULL);
   E_LIST_HANDLER_APPEND(handlers, E_EVENT_SCREENSAVER_ON, _e_comp_cb_screensaver_on, NULL);
   E_LIST_HANDLER_APPEND(handlers, E_EVENT_SCREENSAVER_OFF, _e_comp_cb_screensaver_off, NULL);

   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_PRE, _e_comp_canvas_prerender, NULL);
   ecore_evas_resize(e_comp->ee, w, h);
   if ((!after_restart) || (!e_comp_x))
     ecore_evas_pointer_warp(e_comp->ee, e_comp->w / 2, e_comp->h / 2);

#ifdef HAVE_WAYLAND
   if (e_comp->comp_type == E_PIXMAP_TYPE_WL)
     e_comp_wl_notidle();
#endif
   return EINA_TRUE;
}

EINTERN void
e_comp_canvas_clear(void)
{
   evas_event_freeze(e_comp->evas);
   edje_freeze();

   E_FREE_FUNC(e_comp->canvas->fps_fg, evas_object_del);
   E_FREE_FUNC(e_comp->canvas->fps_bg, evas_object_del);
   E_FREE_FUNC(e_comp->canvas->fps_gr, evas_object_del);
   E_FREE_FUNC(e_comp->autoclose.rect, evas_object_del);
   E_FREE_FUNC(e_comp->shape_job, ecore_job_del);
   E_FREE_FUNC(e_comp->pointer, e_object_del);
}

//////////////////////////////////////////////

E_API void
e_comp_canvas_resize(int w, int h)
{
   e_comp->w = w;
   e_comp->h = h;
   ecore_evas_resize(e_comp->ee, w, h);
}

E_API void
e_comp_all_freeze(void)
{
   evas_event_freeze(e_comp->evas);
}

E_API void
e_comp_all_thaw(void)
{
   evas_event_thaw(e_comp->evas);
}

E_API E_Zone *
e_comp_zone_xy_get(Evas_Coord x, Evas_Coord y)
{
   const Eina_List *l;
   E_Zone *zone;

   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     if (E_INSIDE(x, y, zone->x, zone->y, zone->w, zone->h)) return zone;
   return NULL;
}

E_API E_Zone *
e_comp_zone_number_get(int num)
{
   Eina_List *l = NULL;
   E_Zone *zone = NULL;

   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
        if ((int)zone->num == num) return zone;
     }
   return NULL;
}

E_API E_Zone *
e_comp_zone_id_get(int id)
{
   Eina_List *l = NULL;
   E_Zone *zone = NULL;

   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
        if (zone->id == id) return zone;
     }
   return NULL;
}

/* Set once E, started after a restart, has shown its zones. A zone made
 * after that is not covered: no one would show it. starting cannot tell,
 * since e_zone_desk_count_set() sets it while it shows a new zone's desk. */
static Eina_Bool _e_comp_canvas_restart_shown = EINA_FALSE;

E_API void
e_comp_canvas_zone_restarted(E_Zone *zone)
{
   _e_comp_canvas_restart_shown = EINA_TRUE;
   if (edje_object_data_get(zone->over, "restarted"))
     {
        edje_object_signal_emit(zone->over, "e,state,sys,restarted,show", "e");
     }
}

E_API void
e_comp_canvas_zone_update(E_Zone *zone)
{
   Evas_Object *o;

   if (zone->over && zone->base)
     {
        e_theme_edje_object_set(zone->base, "base/theme/comp",
                                "e/comp/screen/base/default");
        edje_object_part_swallow(zone->base, "e.swallow.background",
                                 zone->transition_object ?: zone->bg_object);
        e_theme_edje_object_set(zone->over, "base/theme/comp",
                                "e/comp/screen/overlay/default");
        return;
     }
   E_FREE_FUNC(zone->base, evas_object_del);
   E_FREE_FUNC(zone->over, evas_object_del);
   zone->base = o = edje_object_add(e_comp->evas);
   evas_object_repeat_events_set(o, 1);
   evas_object_name_set(zone->base, "zone->base");
   e_theme_edje_object_set(o, "base/theme/comp", "e/comp/screen/base/default");
   edje_object_part_swallow(zone->base, "e.swallow.background", zone->transition_object ?: zone->bg_object);
   evas_object_move(o, zone->x, zone->y);
   evas_object_resize(o, zone->w, zone->h);
   evas_object_layer_set(o, E_LAYER_BG);
   evas_object_show(o);

   zone->over = o = edje_object_add(e_comp->evas);
   edje_object_signal_callback_add(o, "e,state,screensaver,active", "e", _e_comp_canvas_screensaver_active, NULL);
   evas_object_layer_set(o, E_LAYER_MAX);
   evas_object_raise(o);
   evas_object_name_set(zone->over, "zone->over");
   evas_object_pass_events_set(o, 1);
   e_theme_edje_object_set(o, "base/theme/comp", "e/comp/screen/overlay/default");
   evas_object_move(o, zone->x, zone->y);
   evas_object_resize(o, zone->w, zone->h);
   evas_object_raise(o);
   evas_object_show(o);
   if (starting && after_restart && (!_e_comp_canvas_restart_shown) &&
       (edje_object_data_get(zone->over, "restarted")))
     {
        edje_object_signal_emit(zone->over, "e,state,sys,restarted", "e");
        edje_object_message_signal_process(zone->over);
     }
}

E_API void
e_comp_canvas_update(void)
{
   Eina_List *l, *screens, *zones = NULL, *ll;
   E_Zone *zone;
   E_Screen *scr;
   Eina_Bool changed = EINA_FALSE;

   screens = (Eina_List *)e_xinerama_screens_get();

   if (screens)
     {
        zones = e_comp->zones;
        e_comp->zones = NULL;
        L("@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@");
        EINA_LIST_FOREACH(screens, l, scr)
          {
             zone = NULL;

             L("@ match screens %p[%i] = %i %i %ix%i -- %i",
                    scr, scr->escreen, scr->x, scr->y, scr->w, scr->h, scr->escreen);
             EINA_LIST_FOREACH(zones, ll, zone)
               {
                  if (zone->id == scr->escreen) break;
                  zone = NULL;
               }
             L("@ matches existing zone %p", zone);
             if (zone)
               {
                  L("   move resize %i %i %ix%i -> %i %i %ix%i",
                         zone->x, zone->y, zone->w, zone->h,
                         scr->x, scr->y, scr->w, scr->h);
                  changed |= e_zone_move_resize(zone, scr->x, scr->y, scr->w, scr->h);
                  if (changed)
                    L("@@@ FOUND ZONE %i %i [%p]", zone->num, zone->id, zone);
                  zones = eina_list_remove(zones, zone);
                  e_comp->zones = eina_list_append(e_comp->zones, zone);
                  zone->num = scr->screen;
                  free(zone->randr2_id);
                  zone->randr2_id = NULL;
                  if (scr->id) zone->randr2_id = strdup(scr->id);
               }
             else
               {
                  zone = e_zone_new(scr->screen, scr->escreen,
                                    scr->x, scr->y, scr->w, scr->h);
                  if (scr->id) zone->randr2_id = strdup(scr->id);
                  L("@@@ NEW ZONE = %p", zone);
                  changed = EINA_TRUE;
               }
             if (changed)
               L("@@@ SCREENS: %i %i | %i %i %ix%i",
                      scr->screen, scr->escreen, scr->x, scr->y, scr->w, scr->h);
          }
        e_comp->zones = eina_list_sort(e_comp->zones, 0, _e_comp_canvas_cb_zone_sort);
        if (zones)
          {
             E_Zone *spare_zone;

             L("@zones have been deleted....");
             changed = EINA_TRUE;
             spare_zone = eina_list_data_get(e_comp->zones);

             EINA_LIST_FREE(zones, zone)
               {
                  E_Client *ec;

                  L("reassign all clients from deleted zone %p", zone);
                  E_CLIENT_FOREACH(ec)
                    {
                       if (ec->zone == zone)
                         {
                            const char *tmp;

                            if (ec->restore_zone_id)
                              tmp = eina_stringshare_add(ec->restore_zone_id);
                            else
                              tmp = NULL;
                            if (spare_zone)
                              {
                                 int dx, dy;
                                 E_Desk *desk;

                                 dx = dy = -1;
                                 if (ec->desk)
                                   {
                                      dx = ec->desk->x;
                                      dy = ec->desk->y;
                                   }
                                 e_client_res_change_geometry_save(ec);
                                 e_client_zone_set(ec, spare_zone);
                                 if ((dx >= 0) && (dy >= 0))
                                   {
                                      desk = e_desk_at_xy_get(spare_zone, dx, dy);
                                      if (desk) e_client_desk_set(ec, desk);
                                   }
                              }
                            else
                              L("EEEK! should not be here - but no\n"
                                     "spare zones exist to move this\n"
                                     "window to!!! help!");
                            eina_stringshare_replace(&(ec->restore_zone_id), tmp);
                            if (tmp) eina_stringshare_del(tmp);
                         }
                    }
                  e_object_del(E_OBJECT(zone));
               }
          }
        if (changed) e_shelf_config_update();
     }
   else
     {
        E_Zone *z;

        z = e_comp_zone_number_get(0);
        if (z)
          {
             changed |= e_zone_move_resize(z, 0, 0, e_comp->w, e_comp->h);
             if (changed) e_shelf_zone_move_resize_handle(z);
          }
     }

   e_comp_clients_rescale();
   if (!changed) return;
   if (!starting)
     {
        e_object_ref(E_OBJECT(e_comp));
        ecore_event_add(E_EVENT_COMPOSITOR_UPDATE, NULL, _e_comp_canvas_event_compositor_resize_free, NULL);
     }

   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
        E_FREE_FUNC(zone->base, evas_object_del);
        E_FREE_FUNC(zone->over, evas_object_del);
        if (zone->bloff)
          {
             if (!e_comp_config_get()->nofade)
               {
                  if (e_backlight_mode_get(zone) != E_BACKLIGHT_MODE_NORMAL)
                    e_backlight_mode_set(zone, E_BACKLIGHT_MODE_NORMAL);
                  e_backlight_level_set(zone, e_config->backlight.normal, -1.0);
               }
          }
        e_comp_canvas_zone_update(zone);
        if (!starting)
          e_bindings_edge_reset();
     }
   evas_object_resize(e_comp->canvas->resize_object, e_comp->w, e_comp->h);
}

E_API void
e_comp_canvas_fake_layers_init(void)
{
   unsigned int layer;

   /* init layers */
   for (layer = e_comp_canvas_layer_map(E_LAYER_CLIENT_DESKTOP); layer <= e_comp_canvas_layer_map(E_LAYER_CLIENT_PRIO); layer++)
     {
        Evas_Object *o2;

        o2 = e_comp->layers[layer].obj = evas_object_rectangle_add(e_comp->evas);
        evas_object_layer_set(o2, e_comp_canvas_layer_map_to(layer));
        evas_object_name_set(o2, "layer_obj");
     }
}

E_API void
e_comp_canvas_fps_toggle(void)
{
   E_Comp_Config *conf = e_comp_config_get();

   conf->fps_show = !conf->fps_show;
   e_comp_internal_save();
   e_comp_render_queue();
}

E_API E_Layer
e_comp_canvas_layer_map_to(unsigned int layer)
{
   switch (layer)
     {
      case 0: return E_LAYER_BOTTOM;
      case 1: return E_LAYER_BG;
      case 2: return E_LAYER_DESKTOP;
      case 3: return E_LAYER_DESKTOP_TOP;
      case 4: return E_LAYER_CLIENT_DESKTOP;
      case 5: return E_LAYER_CLIENT_BELOW;
      case 6: return E_LAYER_CLIENT_NORMAL;
      case 7: return E_LAYER_CLIENT_ABOVE;
      case 8: return E_LAYER_CLIENT_EDGE;
      case 9: return E_LAYER_CLIENT_FULLSCREEN;
      case 10: return E_LAYER_CLIENT_EDGE_FULLSCREEN;
      case 11: return E_LAYER_CLIENT_POPUP;
      case 12: return E_LAYER_CLIENT_TOP;
      case 13: return E_LAYER_CLIENT_DRAG;
      case 14: return E_LAYER_CLIENT_PRIO;
      case 15: return E_LAYER_POPUP;
      case 16: return E_LAYER_MENU;
      case 17: return E_LAYER_DESKLOCK;
      case 18: return E_LAYER_MAX;
      default: break;
     }
   return -INT_MAX;
}

E_API unsigned int
e_comp_canvas_layer_map(E_Layer layer)
{
   switch (layer)
     {
      case E_LAYER_BOTTOM: return 0;
      case E_LAYER_BG: return 1;
      case E_LAYER_DESKTOP: return 2;
      case E_LAYER_DESKTOP_TOP: return 3;
      case E_LAYER_CLIENT_DESKTOP: return 4;
      case E_LAYER_CLIENT_BELOW: return 5;
      case E_LAYER_CLIENT_NORMAL: return 6;
      case E_LAYER_CLIENT_ABOVE: return 7;
      case E_LAYER_CLIENT_EDGE: return 8;
      case E_LAYER_CLIENT_FULLSCREEN: return 9;
      case E_LAYER_CLIENT_EDGE_FULLSCREEN: return 10;
      case E_LAYER_CLIENT_POPUP: return 11;
      case E_LAYER_CLIENT_TOP: return 12;
      case E_LAYER_CLIENT_DRAG: return 13;
      case E_LAYER_CLIENT_PRIO: return 14;
      case E_LAYER_POPUP: return 15;
      case E_LAYER_MENU: return 16;
      case E_LAYER_DESKLOCK: return 17;
      case E_LAYER_MAX: return 18;
      default: break;
     }
   return 9999;
}

E_API unsigned int
e_comp_canvas_client_layer_map(E_Layer layer)
{
   switch (layer)
     {
      case E_LAYER_CLIENT_DESKTOP: return 0;
      case E_LAYER_CLIENT_BELOW: return 1;
      case E_LAYER_CLIENT_NORMAL: return 2;
      case E_LAYER_CLIENT_ABOVE: return 3;
      case E_LAYER_CLIENT_EDGE: return 4;
      case E_LAYER_CLIENT_FULLSCREEN: return 5;
      case E_LAYER_CLIENT_EDGE_FULLSCREEN: return 6;
      case E_LAYER_CLIENT_POPUP: return 7;
      case E_LAYER_CLIENT_TOP: return 8;
      case E_LAYER_CLIENT_DRAG: return 9;
      case E_LAYER_CLIENT_PRIO: return 10;
      default: break;
     }
   return 9999;
}

E_API E_Layer
e_comp_canvas_client_layer_map_nearest(int layer)
{
#define LAYER_MAP(X) \
   if (layer <= X) return X

   LAYER_MAP(E_LAYER_CLIENT_DESKTOP);
   LAYER_MAP(E_LAYER_CLIENT_BELOW);
   LAYER_MAP(E_LAYER_CLIENT_NORMAL);
   LAYER_MAP(E_LAYER_CLIENT_ABOVE);
   LAYER_MAP(E_LAYER_CLIENT_EDGE);
   LAYER_MAP(E_LAYER_CLIENT_FULLSCREEN);
   LAYER_MAP(E_LAYER_CLIENT_EDGE_FULLSCREEN);
   LAYER_MAP(E_LAYER_CLIENT_POPUP);
   LAYER_MAP(E_LAYER_CLIENT_TOP);
   LAYER_MAP(E_LAYER_CLIENT_DRAG);
   return E_LAYER_CLIENT_PRIO;
}

E_API void
e_comp_canvas_keys_grab(void)
{
   if (e_comp->comp_type == E_PIXMAP_TYPE_X)
     e_bindings_key_grab(E_BINDING_CONTEXT_ANY, e_comp->root);
}

E_API void
e_comp_canvas_keys_ungrab(void)
{
   if (e_comp->comp_type == E_PIXMAP_TYPE_X)
     e_bindings_key_ungrab(E_BINDING_CONTEXT_ANY, e_comp->root);
}

E_API void
e_comp_canvas_feed_mouse_up(unsigned int activate_time)
{
   int button_mask, i;

   button_mask = evas_pointer_button_down_mask_get(e_comp->evas);
   for (i = 0; i < 32; i++)
     {
       if ((button_mask & (1 << i)))
         evas_event_feed_mouse_up(e_comp->evas, i + 1, EVAS_BUTTON_NONE, activate_time, NULL);
     }
}

E_API void
e_comp_canvas_notidle(void)
{
#ifdef HAVE_WAYLAND
   if (e_comp->comp_type == E_PIXMAP_TYPE_WL) e_comp_wl_notidle();
#endif
}

E_API Evas_Object *
e_comp_canvas_event_grabber_add(void)
{
   E_Zone *zone;
   Eina_List *l;
   Evas_Object *o;

   o = evas_object_event_grabber_add(e_comp->evas);
   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
#define EDGE_ADD(E) \
        if (zone->E) \
          evas_object_smart_member_add(zone->E, o)

        EDGE_ADD(edge.top);
        EDGE_ADD(edge.right);
        EDGE_ADD(edge.bottom);
        EDGE_ADD(edge.left);

        EDGE_ADD(corner.left_top);
        EDGE_ADD(corner.right_top);
        EDGE_ADD(corner.top_left);
        EDGE_ADD(corner.top_right);
        EDGE_ADD(corner.left_bottom);
        EDGE_ADD(corner.right_bottom);
        EDGE_ADD(corner.bottom_left);
        EDGE_ADD(corner.bottom_right);
     }
   return o;
}

EINTERN void
e_comp_canvas_intercept(void)
{
   ecore_event_init();
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_MOUSE_BUTTON_DOWN, _e_comp_cb_mouse_down, NULL);
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_MOUSE_BUTTON_UP, _e_comp_cb_mouse_up, NULL);
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_MOUSE_WHEEL, _e_comp_cb_mouse_wheel, NULL);
#ifdef HAVE_WAYLAND
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_MOUSE_MOVE, _e_comp_cb_mouse_move, NULL);
#endif
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_KEY_DOWN, _e_comp_cb_key_down, NULL);
   E_LIST_HANDLER_APPEND_PRE(handlers, ECORE_EVENT_KEY_UP, _e_comp_cb_key_up, NULL);
}

struct _E_Comp_Canvas_Frame_Listener
{
   E_Comp_Canvas_Frame_Cb cb;
   const void *data;
   /* The zones, by number, this listener was told of already, as of the
    * generation of the zones. A zone it was not told of has no earlier frame
    * to be relative to: its first frame damages the whole zone. */
   uint64_t zones_told;
   unsigned int generation;
   Eina_Bool deleted : 1;
};

struct _E_Comp_Canvas_Frame
{
   E_Zone *zone;
   const Eina_Rectangle *damage;
   unsigned int count;
};

static Eina_List *_e_comp_canvas_frame_listeners = NULL;
static int _e_comp_canvas_frame_walking = 0;
/* Room for the canvas rectangles of a frame and, after them, the same
 * number clipped to a zone. Grown on demand, kept while a listener exists. */
static Eina_Rectangle *_e_comp_canvas_frame_rects = NULL;
static unsigned int _e_comp_canvas_frame_rects_size = 0;

#define E_COMP_CANVAS_FRAME_ZONES 64
/* The zones as the last frame found them. When any of them, or the set,
 * differs, the generation changes, and every listener is told of every zone
 * whole again: what it kept of a zone that moved, was resized or was
 * renumbered is not what its damage is relative to any more. */
static struct
{
   E_Zone *zone;
   int num;
   Eina_Rectangle rect;
} _e_comp_canvas_frame_zones[E_COMP_CANVAS_FRAME_ZONES];
static unsigned int _e_comp_canvas_frame_zones_count = 0;
static unsigned int _e_comp_canvas_frame_generation = 1;

static void
_e_comp_canvas_frame_render_post(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info);

#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
/* The frame the GL canvas gave and the render-post that follows has not
 * handed to the listeners yet. The canvas gives it from its flush, before
 * the canvas calls the render-post callbacks, and it goes back at the end of
 * that render-post. */
static Ecore_Evas_Gl_Drm_Frame *_e_comp_canvas_gl_frame = NULL;
/* The holds of listeners on a frame of the canvas: once E is done with the
 * frame it is theirs, and goes back to the canvas with the last of them. */
struct _E_Comp_Canvas_Frame_Hold
{
   Ecore_Evas_Gl_Drm_Frame *frame;
   unsigned int count;
};
/* That of _e_comp_canvas_gl_frame, NULL while no listener holds it. */
static E_Comp_Canvas_Frame_Hold *_e_comp_canvas_gl_hold = NULL;
/* The holds that are alive: each is a buffer the canvas cannot draw in. */
static unsigned int _e_comp_canvas_gl_holds = 0;
/* What changed since the frame given to this consumer before, as the canvas
 * says, which is not what Evas redrew in this render: the first frame after
 * the callbacks are set, and one after a render that was held back, cover
 * more. */
static Eina_Rectangle *_e_comp_canvas_gl_damage = NULL;
static unsigned int _e_comp_canvas_gl_damage_count = 0;
/* A frame the canvas drew was not told to the listeners, so what the next
 * one reports is relative to a frame they never saw: it is the whole canvas. */
static Eina_Bool _e_comp_canvas_gl_lost = EINA_FALSE;
/* The rotation of the canvas at the last render while listeners exist: it is
 * updated at every one of them, and a change of it makes the next frame whole,
 * as the listeners saw no frame at the new rotation. */
static int _e_comp_canvas_gl_rotation = 0;

static Eina_Bool
_e_comp_canvas_gl_offscreen_is(void)
{
   return !!ecore_evas_data_get(e_comp->ee, E_COMP_CANVAS_GL_OFFSCREEN);
}

/* A canvas of a DRM device gives no frames while it is rotated: what the
 * listeners are told then is what Evas redrew, with no frame to read. */
static Eina_Bool
_e_comp_canvas_gl_frames_are_given(void)
{
   return _e_comp_canvas_gl_offscreen_is() && (!ecore_evas_rotation_get(e_comp->ee));
}

static void
_e_comp_canvas_gl_frame_release(void)
{
   if (!_e_comp_canvas_gl_frame) return;
   if (!_e_comp_canvas_gl_hold)
     ecore_evas_gl_drm_frame_release(_e_comp_canvas_gl_frame);
   _e_comp_canvas_gl_hold = NULL;
   _e_comp_canvas_gl_frame = NULL;
}

static void
_e_comp_canvas_gl_frame_cb(void *data EINA_UNUSED, Ecore_Evas *ee EINA_UNUSED,
                           Ecore_Evas_Gl_Drm_Frame *frame,
                           const Eina_Rectangle *damage,
                           unsigned int damage_count)
{
   Eina_Rectangle whole = { 0, 0, 0, 0 };
   Eina_Rectangle *rects;

   if (_e_comp_canvas_gl_frame)
     {
        ERR("a frame of the GL canvas was not given back before the next");
        _e_comp_canvas_gl_frame_release();
        _e_comp_canvas_gl_lost = EINA_TRUE;
     }
   if (_e_comp_canvas_gl_lost || (!damage_count))
     {
        ecore_evas_gl_drm_frame_size_get(frame, &whole.w, &whole.h);
        damage = &whole;
        damage_count = 1;
     }
   rects = realloc(_e_comp_canvas_gl_damage, damage_count * sizeof(Eina_Rectangle));
   if (!rects)
     {
        ERR("out of memory keeping the damage of a frame");
        ecore_evas_gl_drm_frame_release(frame);
        _e_comp_canvas_gl_lost = EINA_TRUE;
        return;
     }
   _e_comp_canvas_gl_lost = EINA_FALSE;
   _e_comp_canvas_gl_damage = rects;
   memcpy(rects, damage, damage_count * sizeof(Eina_Rectangle));
   _e_comp_canvas_gl_damage_count = damage_count;
   _e_comp_canvas_gl_frame = frame;
}
#endif

static void
_e_comp_canvas_frame_listeners_purge(void)
{
   E_Comp_Canvas_Frame_Listener *listener;
   Eina_List *l, *ll;

   EINA_LIST_FOREACH_SAFE(_e_comp_canvas_frame_listeners, l, ll, listener)
     {
        if (!listener->deleted) continue;
        _e_comp_canvas_frame_listeners =
          eina_list_remove_list(_e_comp_canvas_frame_listeners, l);
        free(listener);
     }
   if (_e_comp_canvas_frame_listeners) return;

   E_FREE_FUNC(_e_comp_canvas_frame_rects, free);
   _e_comp_canvas_frame_rects_size = 0;
   if (e_comp && e_comp->evas)
     evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                  _e_comp_canvas_frame_render_post, NULL);
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   _e_comp_canvas_gl_frame_release();
   E_FREE_FUNC(_e_comp_canvas_gl_damage, free);
   _e_comp_canvas_gl_damage_count = 0;
   _e_comp_canvas_gl_lost = EINA_FALSE;
   if (e_comp && e_comp->ee && _e_comp_canvas_gl_offscreen_is())
     ecore_evas_gl_drm_frame_callbacks_set(e_comp->ee, NULL, NULL, NULL);
#endif
}

static void
_e_comp_canvas_frame_zones_check(void)
{
   E_Zone *zone;
   Eina_List *l;
   unsigned int i = 0, count = eina_list_count(e_comp->zones);
   Eina_Bool changed = (count != _e_comp_canvas_frame_zones_count);

   _e_comp_canvas_frame_zones_count = count;
   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
        if (i >= E_COMP_CANVAS_FRAME_ZONES) break;
        if ((_e_comp_canvas_frame_zones[i].zone != zone) ||
            (_e_comp_canvas_frame_zones[i].num != zone->num) ||
            (_e_comp_canvas_frame_zones[i].rect.x != zone->x) ||
            (_e_comp_canvas_frame_zones[i].rect.y != zone->y) ||
            (_e_comp_canvas_frame_zones[i].rect.w != zone->w) ||
            (_e_comp_canvas_frame_zones[i].rect.h != zone->h))
          {
             changed = EINA_TRUE;
             _e_comp_canvas_frame_zones[i].zone = zone;
             _e_comp_canvas_frame_zones[i].num = zone->num;
             EINA_RECTANGLE_SET(&_e_comp_canvas_frame_zones[i].rect, zone->x,
                                zone->y, zone->w, zone->h);
          }
        i++;
     }
   if (changed) _e_comp_canvas_frame_generation++;
}

/* canvas holds count rectangles in canvas coordinates; clipped is room for
 * as many more. */
static void
_e_comp_canvas_frame_zone_walk(E_Zone *zone, const Eina_Rectangle *canvas,
                               Eina_Rectangle *clipped, unsigned int count)
{
   E_Comp_Canvas_Frame frame = { zone, clipped, 0 };
   Eina_Rectangle zone_rect = { zone->x, zone->y, zone->w, zone->h };
   Eina_Rectangle canvas_rect = { 0, 0, e_comp->w, e_comp->h };
   Eina_Rectangle whole = zone_rect;
   E_Comp_Canvas_Frame whole_frame = { zone, &whole, 1 };
   E_Comp_Canvas_Frame_Listener *listener;
   /* A zone past the 64th is always told whole, which is only wasteful. */
   uint64_t told = (zone->num < 64) ? (1ULL << zone->num) : 0;
   Eina_List *l;
   unsigned int i;

   for (i = 0; i < count; i++)
     {
        clipped[frame.count] = canvas[i];
        if (!eina_rectangle_intersection(&clipped[frame.count], &zone_rect))
          continue;
        clipped[frame.count].x -= zone->x;
        clipped[frame.count].y -= zone->y;
        frame.count++;
     }
   if (!frame.count) return;

   /* The part of the zone that is on the canvas, as the damage always is. */
   eina_rectangle_intersection(&whole, &canvas_rect);
   whole.x -= zone->x;
   whole.y -= zone->y;

   _e_comp_canvas_frame_walking++;
   EINA_LIST_FOREACH(_e_comp_canvas_frame_listeners, l, listener)
     {
        if (listener->deleted) continue;
        if (listener->generation != _e_comp_canvas_frame_generation)
          {
             listener->generation = _e_comp_canvas_frame_generation;
             listener->zones_told = 0;
          }
        if (told && (listener->zones_told & told))
          {
             listener->cb((void *)listener->data, &frame);
             continue;
          }
        listener->zones_told |= told;
        listener->cb((void *)listener->data, &whole_frame);
     }
   _e_comp_canvas_frame_walking--;
}

static void
_e_comp_canvas_frame_render_post(void *data EINA_UNUSED, Evas *e EINA_UNUSED, void *event_info)
{
   Evas_Event_Render_Post *post = event_info;
   Eina_Rectangle *area;
   Eina_List *l;
   E_Zone *zone;
   unsigned int count = 0, wanted, n;

   n = post->updated_area ? eina_list_count(post->updated_area) : 0;
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   if (_e_comp_canvas_gl_offscreen_is())
     {
        /* What a frame reports is relative to the one before it, which is not
         * the one the listeners last saw across a rotation. */
        int rotation = ecore_evas_rotation_get(e_comp->ee);

        if (rotation != _e_comp_canvas_gl_rotation)
          {
             _e_comp_canvas_gl_rotation = rotation;
             _e_comp_canvas_gl_lost = EINA_TRUE;
          }
     }
   if (_e_comp_canvas_gl_frames_are_given())
     {
        /* A render that drew something and has no frame to read: the
         * listeners hear of nothing, and the next frame they hear of is
         * whole. One that drew nothing has no frame either, and loses
         * nothing. */
        if (!_e_comp_canvas_gl_frame)
          {
             if (post->updated_area) _e_comp_canvas_gl_lost = EINA_TRUE;
             return;
          }
        n = _e_comp_canvas_gl_damage_count;
     }
#endif
   if (!n)
     {
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
        _e_comp_canvas_gl_frame_release();
#endif
        return;
     }

   wanted = 2 * n;
   if (wanted > _e_comp_canvas_frame_rects_size)
     {
        Eina_Rectangle *rects = realloc(_e_comp_canvas_frame_rects,
                                        wanted * sizeof(Eina_Rectangle));

        if (!rects)
          {
             ERR("out of memory telling listeners about a frame");
             _e_comp_canvas_frame_generation++;
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
             _e_comp_canvas_gl_frame_release();
#endif
             return;
          }
        _e_comp_canvas_frame_rects = rects;
        _e_comp_canvas_frame_rects_size = wanted;
     }
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   if (_e_comp_canvas_gl_frame)
     {
        memcpy(_e_comp_canvas_frame_rects, _e_comp_canvas_gl_damage,
               n * sizeof(Eina_Rectangle));
        count = n;
     }
   else
#endif
   EINA_LIST_FOREACH(post->updated_area, l, area)
     _e_comp_canvas_frame_rects[count++] = *area;

   _e_comp_canvas_frame_zones_check();
   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     _e_comp_canvas_frame_zone_walk(zone, _e_comp_canvas_frame_rects,
                                    _e_comp_canvas_frame_rects + count, count);
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   _e_comp_canvas_gl_frame_release();
#endif
   if (!_e_comp_canvas_frame_walking) _e_comp_canvas_frame_listeners_purge();
}

E_API E_Comp_Canvas_Frame_Listener *
e_comp_canvas_frame_listener_add(E_Comp_Canvas_Frame_Cb cb, const void *data)
{
   E_Comp_Canvas_Frame_Listener *listener;

   EINA_SAFETY_ON_NULL_RETURN_VAL(cb, NULL);
   if (!e_comp || !e_comp->evas) return NULL;

   listener = calloc(1, sizeof(E_Comp_Canvas_Frame_Listener));
   if (!listener) return NULL;
   listener->cb = cb;
   listener->data = data;
   listener->generation = _e_comp_canvas_frame_generation;
   if (!_e_comp_canvas_frame_listeners)
     {
        evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                _e_comp_canvas_frame_render_post, NULL);
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
        if (_e_comp_canvas_gl_offscreen_is())
          ecore_evas_gl_drm_frame_callbacks_set(e_comp->ee,
                                                _e_comp_canvas_gl_frame_cb,
                                                NULL, NULL);
#endif
     }
   _e_comp_canvas_frame_listeners =
     eina_list_append(_e_comp_canvas_frame_listeners, listener);
   return listener;
}

E_API void
e_comp_canvas_frame_listener_del(E_Comp_Canvas_Frame_Listener *listener)
{
   EINA_SAFETY_ON_NULL_RETURN(listener);
   listener->deleted = EINA_TRUE;
   if (!_e_comp_canvas_frame_walking) _e_comp_canvas_frame_listeners_purge();
}

E_API E_Zone *
e_comp_canvas_frame_zone_get(const E_Comp_Canvas_Frame *frame)
{
   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, NULL);
   return frame->zone;
}

E_API const Eina_Rectangle *
e_comp_canvas_frame_damage_get(const E_Comp_Canvas_Frame *frame, unsigned int *count)
{
   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, NULL);
   if (count) *count = frame->count;
   return frame->damage;
}

E_API Eina_Bool
e_comp_canvas_frame_pixels_get(const E_Comp_Canvas_Frame *frame, const void **pixels,
                               int *w, int *h, int *stride)
{
   Evas_Engine_Info_Buffer *info;
   const E_Zone *zone;
   int cw, ch;

   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, EINA_FALSE);
   if (!eina_streq(ecore_evas_engine_name_get(e_comp->ee), "buffer")) return EINA_FALSE;

   /* ecore_evas_buffer_pixels_get() renders first, which cannot be done
    * from inside a render: read the destination buffer the engine draws
    * into instead. */
   info = (Evas_Engine_Info_Buffer *)evas_engine_info_get(e_comp->evas);
   if ((!info) || (!info->info.dest_buffer) ||
       ((info->info.depth_type != EVAS_ENGINE_BUFFER_DEPTH_ARGB32) &&
        (info->info.depth_type != EVAS_ENGINE_BUFFER_DEPTH_RGB32)))
     return EINA_FALSE;

   ecore_evas_geometry_get(e_comp->ee, NULL, NULL, &cw, &ch);
   zone = frame->zone;
   if ((zone->x < 0) || (zone->y < 0) || (zone->x + zone->w > cw) ||
       (zone->y + zone->h > ch) || (info->info.dest_buffer_row_bytes < cw * 4))
     return EINA_FALSE;

   if (pixels)
     *pixels = (const unsigned char *)info->info.dest_buffer +
       ((size_t)zone->y * info->info.dest_buffer_row_bytes) + (zone->x * 4);
   if (w) *w = zone->w;
   if (h) *h = zone->h;
   if (stride) *stride = info->info.dest_buffer_row_bytes;
   return EINA_TRUE;
}

/* The frames are linear: what takes them out of E, a client of the
 * compositor or a test, maps them and reads them row by row, which no other
 * layout allows. Drawing in a layout of the GPU's choice would be faster,
 * but nothing here imports the frames into a device that could use one. */
E_API Ecore_Evas *
e_comp_canvas_gl_offscreen_new(int w EINA_UNUSED, int h EINA_UNUSED)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   Eina_Iterator *it;
   Ecore_Evas *ee = NULL;
   Eina_List *nodes = NULL, *l;
   const char *name, *node;

#ifdef HAVE_ECORE_EVAS_GL_DRM_DEVICE_FRAMES
   /* Beside the canvas of a device the engine takes the render node of its GPU
    * and no other. */
   if (e_comp && e_comp->ee && ecore_evas_data_get(e_comp->ee, E_COMP_CANVAS_GL_DEVICE))
     {
        static Eina_Bool no_render_node_told = EINA_FALSE;
        char *device_node = NULL;

        if (!ecore_evas_gl_drm_render_node_get(e_comp->ee, &device_node))
          {
             /* Every capture asks for a canvas */
             if (!no_render_node_told)
               {
                  no_render_node_told = EINA_TRUE;
                  WRN("the GPU of the main canvas has no render node");
               }
             return NULL;
          }
        ee = ecore_evas_gl_drm_offscreen_new(device_node, w, h, NULL, 0);
        if (!ee) WRN("%s cannot be drawn on with GL", device_node);
        free(device_node);
        return ee;
     }
#endif
   it = eina_file_ls("/dev/dri");
   if (!it) return NULL;
   EINA_ITERATOR_FOREACH(it, name)
     {
        if (strncmp(strrchr(name, '/') + 1, "renderD", 7))
          eina_stringshare_del(name);
        else
          nodes = eina_list_sorted_insert(nodes, EINA_COMPARE_CB(strcmp), name);
     }
   eina_iterator_free(it);

   EINA_LIST_FOREACH(nodes, l, node)
     {
        if (access(node, R_OK | W_OK)) continue;

        ee = ecore_evas_gl_drm_offscreen_new(node, w, h, NULL, 0);
        if (!ee)
          {
             WRN("%s cannot be drawn on with GL", node);
             continue;
          }
        break;
     }
   EINA_LIST_FREE(nodes, node)
     eina_stringshare_del(node);
   return ee;
#else
   return NULL;
#endif
}

E_API Eina_Bool
e_comp_canvas_frame_dmabuf_get(const E_Comp_Canvas_Frame *frame, E_Comp_Canvas_Frame_Dmabuf *dmabuf)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   Ecore_Evas_Gl_Drm_Dmabuf out;
   const E_Zone *zone;
   unsigned int i;

   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, EINA_FALSE);
   EINA_SAFETY_ON_NULL_RETURN_VAL(dmabuf, EINA_FALSE);
   if (!_e_comp_canvas_gl_frame) return EINA_FALSE;
   if (!ecore_evas_gl_drm_frame_dmabuf_get(_e_comp_canvas_gl_frame, &out))
     return EINA_FALSE;

   zone = frame->zone;
   if ((zone->x < 0) || (zone->y < 0) || (zone->x + zone->w > out.w) ||
       (zone->y + zone->h > out.h))
     {
        for (i = 0; i < out.plane_count; i++) close(out.fd[i]);
        return EINA_FALSE;
     }

   dmabuf->modifier = out.modifier;
   for (i = 0; i < 4; i++)
     {
        dmabuf->fd[i] = out.fd[i];
        dmabuf->stride[i] = out.stride[i];
        dmabuf->offset[i] = out.offset[i];
     }
   dmabuf->buffer_id = ecore_evas_gl_drm_frame_buffer_id_get(_e_comp_canvas_gl_frame);
   dmabuf->format = out.format;
   dmabuf->w = out.w;
   dmabuf->h = out.h;
   EINA_RECTANGLE_SET(&dmabuf->zone, zone->x, zone->y, zone->w, zone->h);
   dmabuf->plane_count = out.plane_count;
   return EINA_TRUE;
#else
   (void)frame;
   (void)dmabuf;
   return EINA_FALSE;
#endif
}

EINTERN Eina_Bool
e_comp_canvas_frame_pixels_read(const E_Comp_Canvas_Frame *frame, int x, int y, int w, int h,
                                void *pixels, int stride)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   const E_Zone *zone;
   int cw, ch;

   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, EINA_FALSE);
   if (!_e_comp_canvas_gl_frame) return EINA_FALSE;

   zone = frame->zone;
   ecore_evas_gl_drm_frame_size_get(_e_comp_canvas_gl_frame, &cw, &ch);
   if ((zone->x < 0) || (zone->y < 0) || (zone->x + zone->w > cw) ||
       (zone->y + zone->h > ch) || (x < 0) || (y < 0) || (w < 1) || (h < 1) ||
       (w > (zone->w - x)) || (h > (zone->h - y)))
     return EINA_FALSE;

   return ecore_evas_gl_drm_frame_pixels_read(_e_comp_canvas_gl_frame, zone->x + x, zone->y + y,
                                              w, h, pixels, stride);
#else
   (void)frame;
   (void)x;
   (void)y;
   (void)w;
   (void)h;
   (void)pixels;
   (void)stride;
   return EINA_FALSE;
#endif
}

E_API E_Comp_Canvas_Frame_Hold *
e_comp_canvas_frame_hold(const E_Comp_Canvas_Frame *frame)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   EINA_SAFETY_ON_NULL_RETURN_VAL(frame, NULL);
   if (!_e_comp_canvas_gl_frame) return NULL;
   if (!_e_comp_canvas_gl_hold)
     {
        _e_comp_canvas_gl_hold = calloc(1, sizeof(E_Comp_Canvas_Frame_Hold));
        if (!_e_comp_canvas_gl_hold) return NULL;
        _e_comp_canvas_gl_hold->frame = _e_comp_canvas_gl_frame;
        _e_comp_canvas_gl_holds++;
     }
   _e_comp_canvas_gl_hold->count++;
   return _e_comp_canvas_gl_hold;
#else
   (void)frame;
   return NULL;
#endif
}

E_API unsigned int
e_comp_canvas_frame_holds_get(void)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   return _e_comp_canvas_gl_holds;
#else
   return 0;
#endif
}

E_API void
e_comp_canvas_frame_release(E_Comp_Canvas_Frame_Hold *hold)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
   EINA_SAFETY_ON_NULL_RETURN(hold);
   hold->count--;
   if (hold->count) return;
   /* Released inside the listeners' walk: the frame is still E's to read
    * for the listeners after this one, and to give back. */
   if (hold == _e_comp_canvas_gl_hold) _e_comp_canvas_gl_hold = NULL;
   else ecore_evas_gl_drm_frame_release(hold->frame);
   _e_comp_canvas_gl_holds--;
   free(hold);
#else
   (void)hold;
#endif
}
