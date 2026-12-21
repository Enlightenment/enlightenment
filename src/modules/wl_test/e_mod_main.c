/* Test-only back door into the compositor.
 *
 * Built only with -Dtests=true. See src/protocol/wl-test.xml for what it
 * exposes and why.
 *
 * Everything here runs inside E's process, which is the whole point: it can
 * answer what E *believes* about a surface, not merely what E put on the
 * wire. It is also, for the same reason, coupled to E's internals and will
 * need updating when they move. Keep the surface area small.
 */
#include "e.h"
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/sysmacros.h>
#include "wl-test-server-protocol.h"
#include "../../tests/e_sys_probe.h"

E_API E_Module_Api e_modapi = { E_MODULE_API_VERSION, "Wl_Test" };

typedef struct _Wl_Test_Client Wl_Test_Client;

struct _Wl_Test_Client
{
   struct wl_listener destroy;
   unsigned int serial;
};

static struct wl_global *_wl_test_global = NULL;
static struct wl_listener _client_created_listener;
static Eina_List *_clients = NULL;
static unsigned int _next_serial = 0;

/* Window ids are assigned on first mention, as the module may be loaded
 * after windows exist. They are never reused, and 0 means no window. */
static Eina_Hash *_client_ids = NULL;
static unsigned int _next_client_id = 0;
static E_Client_Hook *_client_del_hook = NULL;

/* The windows of E that internal_window_show made, by name. */
static Eina_Hash *_internal_windows = NULL;

/* Pending sync requests, drained from an ecore job so that one main loop
 * iteration has run before sync_done goes out. */
static Eina_List *_pending_syncs = NULL;
/* Wl_Test_Sys_Query: one per get_sys_actions that has no answer yet. */
static Eina_List *_sys_queries = NULL;
static Ecore_Job *_sync_job = NULL;

#define FRAME_ZONES_MAX 4

/* What a frame listener saw of one zone. */
typedef struct _Wl_Test_Frame_Zone
{
   unsigned int count;
   Eina_Rectangle damage; /* w == 0: none since the last get_frames */
   Eina_Bool pixels_ok;
   int pixels_w, pixels_h, pixels_stride;
   unsigned int argb;
} Wl_Test_Frame_Zone;

typedef struct _Wl_Test_Frame_Listener
{
   struct wl_resource *resource;
   unsigned int id;
   unsigned int remove_id;
   int x, y;
   E_Comp_Canvas_Frame_Listener *listener; /* NULL once deleted from a callback */
   Eina_Bool stamps_watch;
   /* frame_keep: what to do with the next frame, and what was kept. */
   Eina_Bool keep_next, keep_hold, kept;
   E_Comp_Canvas_Frame_Dmabuf kept_dmabuf;
   E_Comp_Canvas_Frame_Hold *hold;
   Wl_Test_Frame_Zone zones[FRAME_ZONES_MAX];
} Wl_Test_Frame_Listener;

typedef struct _Wl_Test_Sys_Query
{
   struct wl_resource *resource; /* NULL once the client that asked is gone */
} Wl_Test_Sys_Query;

static Eina_List *_frame_listeners = NULL;

static void
_wl_test_cb_client_destroy(struct wl_listener *listener, void *data EINA_UNUSED)
{
   Wl_Test_Client *tc = wl_container_of(listener, tc, destroy);

   _clients = eina_list_remove(_clients, tc);
   free(tc);
}

static void
_wl_test_cb_client_created(struct wl_listener *listener EINA_UNUSED, void *data)
{
   struct wl_client *client = data;
   Wl_Test_Client *tc;

   tc = calloc(1, sizeof(*tc));
   if (!tc)
     {
        ERR("wl_test: out of memory numbering a client");
        return;
     }

   tc->serial = ++_next_serial;
   tc->destroy.notify = _wl_test_cb_client_destroy;
   wl_client_add_destroy_listener(client, &tc->destroy);
   _clients = eina_list_append(_clients, tc);
}

static unsigned int
_wl_test_client_serial_get(struct wl_client *client)
{
   struct wl_listener *listener;
   Wl_Test_Client *tc;

   listener = wl_client_get_destroy_listener(client, _wl_test_cb_client_destroy);
   if (!listener) return 0;
   tc = wl_container_of(listener, tc, destroy);
   return tc->serial;
}

static E_Client *
_wl_test_ec_get(struct wl_resource *surface)
{
   E_Client *ec;

   if (!surface) return NULL;
   ec = wl_resource_get_user_data(surface);
   if (!ec) return NULL;
   if (e_object_is_del(E_OBJECT(ec))) return NULL;
   return ec;
}

static unsigned int
_wl_test_client_id(E_Client *ec)
{
   unsigned int id;

   if (!ec) return 0;
   id = (unsigned int)(uintptr_t)eina_hash_find(_client_ids, &ec);
   if (id) return id;

   id = ++_next_client_id;
   eina_hash_add(_client_ids, &ec, (void *)(uintptr_t)id);
   return id;
}

static void
_wl_test_cb_client_del(void *data EINA_UNUSED, E_Client *ec)
{
   eina_hash_del_by_key(_client_ids, &ec);
}

static unsigned int
_wl_test_client_states(E_Client *ec)
{
   unsigned int states = 0;

   if (ec->focused) states |= WL_TEST_CLIENT_STATE_FOCUSED;
   /* Not ec->visible: an internal window whose canvas could not be created
    * keeps it set with nothing on screen. */
   if (ec->frame && evas_object_visible_get(ec->frame))
     states |= WL_TEST_CLIENT_STATE_VISIBLE;
   if (ec->iconic) states |= WL_TEST_CLIENT_STATE_ICONIFIED;
   if (ec->maximized & E_MAXIMIZE_HORIZONTAL)
     states |= WL_TEST_CLIENT_STATE_MAXIMIZED_H;
   if (ec->maximized & E_MAXIMIZE_VERTICAL)
     states |= WL_TEST_CLIENT_STATE_MAXIMIZED_V;
   if (ec->fullscreen) states |= WL_TEST_CLIENT_STATE_FULLSCREEN;
   if (ec->sticky) states |= WL_TEST_CLIENT_STATE_STICKY;
   if (ec->shaded) states |= WL_TEST_CLIENT_STATE_SHADED;
   if (ec->internal) states |= WL_TEST_CLIENT_STATE_INTERNAL;
   if (ec->urgent) states |= WL_TEST_CLIENT_STATE_URGENT;
   if (ec->frame && e_comp_object_frame_exists(ec->frame))
     states |= WL_TEST_CLIENT_STATE_DECORATED;

   return states;
}

static void
_wl_test_send_client_info(struct wl_resource *resource, E_Client *ec)
{
   unsigned int output = 0;
   Eina_List *l;
   E_Zone *zone;
   int i = 0;

   EINA_LIST_FOREACH(e_comp->zones, l, zone)
     {
        if (zone == ec->zone) { output = i; break; }
        i++;
     }

   wl_test_send_client_info(resource,
                            _wl_test_client_id(ec),
                            ec->netwm.pid,
                            ec->icccm.title ?: "",
                            ec->icccm.class ?: "",
                            _wl_test_client_id(ec->parent),
                            ec->x, ec->y, ec->w, ec->h,
                            _wl_test_client_states(ec),
                            output);
}

static void
_wl_test_cb_get_clients(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   E_Client *ec;

   E_CLIENT_FOREACH(ec)
     {
        if (e_object_is_del(E_OBJECT(ec))) continue;
        _wl_test_send_client_info(resource, ec);
     }

   wl_test_send_clients_done(resource);
}

static E_Client *
_wl_test_client_by_id(struct wl_resource *resource, uint32_t id)
{
   E_Client *ec;

   if (id)
     {
        E_CLIENT_FOREACH(ec)
          {
             if (e_object_is_del(E_OBJECT(ec))) continue;
             if (_wl_test_client_id(ec) == id) return ec;
          }
     }

   wl_resource_post_error(resource, WL_TEST_ERROR_UNKNOWN_CLIENT,
                          "no window with id %u", id);
   return NULL;
}

static void
_wl_test_cb_client_action(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, const char *name, const char *params)
{
   E_Client *ec;
   E_Action *act;

   ec = _wl_test_client_by_id(resource, id);
   if (!ec) return;

   act = e_action_find(name);
   if ((!act) || (!act->func.go))
     {
        wl_resource_post_error(resource, WL_TEST_ERROR_UNKNOWN_ACTION,
                               "no action named '%s'", name ?: "");
        return;
     }

   /* Actions tell NULL params, which selects their default, from "". */
   act->func.go(E_OBJECT(ec), (params && params[0]) ? params : NULL);
}

static void
_wl_test_cb_client_action_end(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, const char *name, const char *params)
{
   E_Client *ec;
   E_Action *act;

   ec = _wl_test_client_by_id(resource, id);
   if (!ec) return;

   act = e_action_find(name);
   if ((!act) || (!act->func.end))
     {
        wl_resource_post_error(resource, WL_TEST_ERROR_UNKNOWN_ACTION,
                               "no action named '%s' with a second half",
                               name ?: "");
        return;
     }

   act->func.end(E_OBJECT(ec), (params && params[0]) ? params : NULL);
}

static void
_wl_test_cb_destroy(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_wl_test_cb_get_client_serial(struct wl_client *client, struct wl_resource *resource)
{
   wl_test_send_client_serial(resource, _wl_test_client_serial_get(client));
}

static void
_wl_test_cb_get_surface_info(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, struct wl_resource *surface)
{
   E_Client *ec;

   ec = _wl_test_ec_get(surface);
   if (!ec)
     {
        wl_test_send_surface_unknown(resource, surface);
        return;
     }

   wl_test_send_surface_info(resource, surface,
                            ec->x, ec->y, ec->w, ec->h,
                            evas_object_visible_get(ec->frame) ? 1 : 0,
                            (e_client_focused_get() == ec) ? 1 : 0);
}

static void
_wl_test_cb_move_surface(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, struct wl_resource *surface, int32_t x, int32_t y)
{
   E_Client *ec;

   ec = _wl_test_ec_get(surface);
   if (!ec) return;

   evas_object_move(ec->frame, x, y);
}

static void
_wl_test_cb_zone_add(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, int32_t x, int32_t y, int32_t w, int32_t h)
{
   E_Zone *zone;
   int num = eina_list_count(e_comp->zones);
   char id[32];

   snprintf(id, sizeof(id), "e-test-%d", num);

   zone = e_zone_new(num, num, x, y, w, h);
   if (!zone)
     {
        ERR("wl_test: could not create zone");
        return;
     }

   /* e_comp_wl_output_init() finds the zone with e_zone_for_id_get(), which
    * matches on randr2_id. A zone made outside the randr path has none, so
    * set one or the output is silently dropped. */
   zone->randr2_id = strdup(id);

   if (!e_comp_wl_output_init(id, NULL, NULL, x, y, w, h, 0, 0, 0, 0, 0, num))
     ERR("wl_test: could not create wl_output for zone %d", num);
}

static void
_wl_test_cb_output_configure(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t zone, int32_t x, int32_t y, int32_t w, int32_t h)
{
   char id[32];

   snprintf(id, sizeof(id), "e-test-%u", zone);
   if (!e_comp_wl_output_init(id, NULL, NULL, x, y, w, h, 0, 0, 0, 0, 0, zone))
     ERR("wl_test: could not configure wl_output of zone %u", zone);
}

static void
_wl_test_cb_screensaver_configure(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t timeout)
{
   e_config->screensaver_enable = !!timeout;
   e_config->screensaver_timeout = timeout;
   e_config->backlight.idle_dim = 0;
   e_comp_wl_notidle();
}

/* The modifier enum has the values of ECORE_EVENT_MODIFIER_*. */
static void
_wl_test_cb_key_modified(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, const char *keyname, uint32_t modifiers, uint32_t pressed)
{
   e_comp_wl_input_keyboard_event_generate(keyname, modifiers, !pressed);
}

/* DRM_FORMAT_XRGB8888 and DRM_FORMAT_MOD_LINEAR, of drm_fourcc.h, which the
 * build does not need otherwise. */
#define WL_TEST_DRM_XRGB8888 0x34325258
#define WL_TEST_DRM_MOD_LINEAR 0

static void
_wl_test_dmabuf_close(E_Comp_Canvas_Frame_Dmabuf *dmabuf)
{
   unsigned int i;

   for (i = 0; i < dmabuf->plane_count; i++) close(dmabuf->fd[i]);
}

/* The pixel at x,y of the canvas, as 0xAARRGGBB with an opaque alpha, of a
 * linear XRGB8888 dmabuf. EINA_FALSE if it is not one, or cannot be mapped. */
static Eina_Bool
_wl_test_dmabuf_pixel(const E_Comp_Canvas_Frame_Dmabuf *dmabuf, int x, int y,
                      unsigned int *argb)
{
   struct dma_buf_sync sync = { 0 };
   const unsigned char *map, *pixel;
   size_t size;

   if ((dmabuf->format != WL_TEST_DRM_XRGB8888) ||
       (dmabuf->modifier != WL_TEST_DRM_MOD_LINEAR) ||
       (dmabuf->plane_count != 1) || (x < 0) || (y < 0) ||
       (x >= dmabuf->w) || (y >= dmabuf->h))
     return EINA_FALSE;

   size = dmabuf->offset[0] + ((size_t)dmabuf->stride[0] * dmabuf->h);
   map = mmap(NULL, size, PROT_READ, MAP_SHARED, dmabuf->fd[0], 0);
   if (map == MAP_FAILED) return EINA_FALSE;

   sync.flags = DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ;
   if (ioctl(dmabuf->fd[0], DMA_BUF_IOCTL_SYNC, &sync))
     {
        ERR("wl_test: cannot wait for the GPU to finish a frame");
        munmap((void *)map, size);
        return EINA_FALSE;
     }
   /* The bytes of XRGB8888 in memory are blue, green, red, unused. */
   pixel = map + dmabuf->offset[0] + ((size_t)y * dmabuf->stride[0]) + ((size_t)x * 4);
   *argb = 0xff000000 | (pixel[2] << 16) | (pixel[1] << 8) | pixel[0];
   sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ;
   if (ioctl(dmabuf->fd[0], DMA_BUF_IOCTL_SYNC, &sync))
     ERR("wl_test: cannot end the read of a frame");
   munmap((void *)map, size);
   return EINA_TRUE;
}

typedef struct
{
   Evas_Object *snapshot;
   unsigned int argb;
} Wl_Test_Pixel;

static void
_wl_test_cb_render_post(void *data, Evas *e EINA_UNUSED, void *event EINA_UNUSED)
{
   Wl_Test_Pixel *pixel = data;
   const unsigned int *pixels;

   pixels = evas_object_image_data_get(pixel->snapshot, 0);
   if (pixels) pixel->argb = pixels[0];
}

/* A GL canvas with no frames to read: render once with a snapshot of the
 * pixel on top, as the shot module does. */
static unsigned int
_wl_test_pixel_snapshot(int x, int y)
{
   Wl_Test_Pixel pixel = { 0 };

   pixel.snapshot = evas_object_image_filled_add(e_comp->evas);
   evas_object_pass_events_set(pixel.snapshot, 1);
   evas_object_layer_set(pixel.snapshot, EVAS_LAYER_MAX);
   evas_object_image_snapshot_set(pixel.snapshot, 1);
   evas_object_geometry_set(pixel.snapshot, x, y, 1, 1);
   evas_object_show(pixel.snapshot);
   evas_object_image_data_update_add(pixel.snapshot, 0, 0, 1, 1);
   evas_object_image_pixels_dirty_set(pixel.snapshot, 1);
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                           _wl_test_cb_render_post, &pixel);
   ecore_evas_manual_render(e_comp->ee);
   evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                _wl_test_cb_render_post, &pixel);
   evas_object_del(pixel.snapshot);

   return pixel.argb;
}

typedef struct
{
   int x, y;
   unsigned int argb;
   Eina_Bool ok;
} Wl_Test_Pixel_Frame;

static void
_wl_test_cb_pixel_frame(void *data, const E_Comp_Canvas_Frame *frame)
{
   Wl_Test_Pixel_Frame *pf = data;
   E_Comp_Canvas_Frame_Dmabuf dmabuf;

   if (pf->ok) return;
   if (!e_comp_canvas_frame_dmabuf_get(frame, &dmabuf)) return;
   pf->ok = _wl_test_dmabuf_pixel(&dmabuf, pf->x, pf->y, &pf->argb);
   _wl_test_dmabuf_close(&dmabuf);
}

/* A GL canvas the frames of which are dmabufs: render it whole once and read
 * the pixel from the frame. EINA_FALSE when the canvas gives none. */
static Eina_Bool
_wl_test_pixel_frame(int x, int y, unsigned int *argb)
{
   Wl_Test_Pixel_Frame pf = { x, y, 0, EINA_FALSE };
   E_Comp_Canvas_Frame_Listener *listener;
   int w, h;

   listener = e_comp_canvas_frame_listener_add(_wl_test_cb_pixel_frame, &pf);
   if (!listener) return EINA_FALSE;
   ecore_evas_geometry_get(e_comp->ee, NULL, NULL, &w, &h);
   evas_damage_rectangle_add(e_comp->evas, 0, 0, w, h);
   ecore_evas_manual_render(e_comp->ee);
   e_comp_canvas_frame_listener_del(listener);
   *argb = pf.argb;
   return pf.ok;
}

static void
_wl_test_cb_get_pixel(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t x, int32_t y)
{
   const unsigned int *pixels;
   unsigned int argb = 0;
   int w, h;

   ecore_evas_geometry_get(e_comp->ee, NULL, NULL, &w, &h);
   if ((x >= 0) && (y >= 0) && (x < w) && (y < h))
     {
        if (!strcmp(ecore_evas_engine_name_get(e_comp->ee), "buffer"))
          {
             pixels = ecore_evas_buffer_pixels_get(e_comp->ee);
             if (pixels) argb = pixels[(y * w) + x];
          }
        else if ((!ecore_evas_data_get(e_comp->ee, E_COMP_CANVAS_GL_OFFSCREEN)) ||
                 (!_wl_test_pixel_frame(x, y, &argb)))
          argb = _wl_test_pixel_snapshot(x, y);
     }
   wl_test_send_pixel(resource, x, y, argb);
}

static void
_wl_test_cb_output_scale_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t zone, int32_t scale)
{
   E_Comp_Wl_Output *output;
   E_Zone *z = e_comp_zone_number_get(zone);
   Eina_List *l;

   if (!z) return;
   EINA_LIST_FOREACH(e_comp_wl->outputs, l, output)
     {
        if (output != z->output) continue;
        output->scale = scale;
        /* Sends the new state to every client bound to the output. */
        e_comp_wl_output_init(output->id, output->make, output->model,
                              output->x, output->y, output->w, output->h,
                              output->phys_width, output->phys_height,
                              output->refresh / 1000, output->subpixel,
                              output->transform, zone);
        return;
     }
   ERR("wl_test: zone %u has no wl_output", zone);
}

static void
_wl_test_cb_output_remove(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t zone)
{
   char id[32];

   snprintf(id, sizeof(id), "e-test-%u", zone);
   e_comp_wl_output_remove(id);
}

static void
_wl_test_cb_get_screensaver(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_test_send_screensaver(resource, e_screensaver_on_get());
}

/* The input requests go through the injectors a module would use, which
 * post it as a backend delivers it. */
static unsigned int
_input_timestamp(void)
{
   return (unsigned int)(ecore_time_get() * 1000.0);
}

/* The canvas drops the pointer and touch events of a pointer that is not in
 * it, but keeps where they were. The headless backend puts the pointer in
 * when it starts; the wl_wl one has it only when the host says so, which the
 * tests that inject theirs do not wait for: it is taken as in, at x,y, for
 * the request that injects. At x,y, where it is about to go, and not where
 * the canvas last had it, or the windows there are entered before the
 * pointer gets where it is going; and for the requests that inject pointer
 * or touch events only: a key must not give a window under the pointer an
 * enter.
 *
 * That mouse in is not balanced by an out, and goes round the in and out
 * state that ecore_evas keeps for the canvas. That is acceptable here: it
 * is a module of the tests, whose pointer is not a host's, and a host that
 * does send an enter or a leave sets the state as it does everywhere. */
static void
_wl_test_pointer_in(int x, int y)
{
   if (evas_pointer_inside_get(e_comp->evas)) return;
   evas_event_feed_mouse_move(e_comp->evas, x, y, _input_timestamp(), NULL);
   evas_event_feed_mouse_in(e_comp->evas, _input_timestamp(), NULL);
}

/* Where the pointer is. */
static void
_wl_test_pointer_here(void)
{
   int x, y;

   e_comp_wl_input_pointer_xy_get(&x, &y);
   _wl_test_pointer_in(x, y);
}

static void
_wl_test_cb_pointer_warp(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, int32_t x, int32_t y)
{
   _wl_test_pointer_in(x, y);
   e_comp_wl_input_inject_pointer_motion(x, y, _input_timestamp(), 0);
}

static void
_wl_test_cb_pointer_move(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, int32_t dx, int32_t dy)
{
   int px, py;

   e_comp_wl_input_pointer_xy_get(&px, &py);
   _wl_test_pointer_in(px + dx, py + dy);
   e_comp_wl_input_inject_pointer_motion(px + dx, py + dy, _input_timestamp(), 0);
}

static void
_wl_test_cb_pointer_button(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t button, uint32_t pressed)
{
   _wl_test_pointer_here();
   e_comp_wl_input_inject_pointer_button(button, !!pressed, _input_timestamp(), 0);
}

static void
_wl_test_cb_pointer_axis(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t direction, int32_t steps)
{
   _wl_test_pointer_here();
   e_comp_wl_input_inject_pointer_axis(!!direction, steps, _input_timestamp(), 0);
}

/* The device number of a touch point is the wl_touch id E sends, and 0 is
 * the pointer's, which is why the protocol rejects touch id 0. */
static Eina_Bool
_wl_test_touch_id_check(struct wl_resource *resource, int32_t id)
{
   if (id > 0) return EINA_TRUE;
   wl_resource_post_error(resource, WL_TEST_ERROR_INVALID_TOUCH_ID,
                          "touch id %d is not positive", id);
   return EINA_FALSE;
}

static void
_wl_test_cb_touch_down(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t id, int32_t x, int32_t y)
{
   if (!_wl_test_touch_id_check(resource, id)) return;
   _wl_test_pointer_in(x, y);
   e_comp_wl_input_inject_touch(id, x, y, E_COMP_WL_TOUCH_DOWN, _input_timestamp(), 0);
}

static void
_wl_test_cb_touch_move(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t id, int32_t x, int32_t y)
{
   if (!_wl_test_touch_id_check(resource, id)) return;
   _wl_test_pointer_in(x, y);
   e_comp_wl_input_inject_touch(id, x, y, E_COMP_WL_TOUCH_MOVE, _input_timestamp(), 0);
}

static void
_wl_test_cb_touch_up(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, int32_t id)
{
   if (!_wl_test_touch_id_check(resource, id)) return;
   _wl_test_pointer_here();
   e_comp_wl_input_inject_touch(id, 0, 0, E_COMP_WL_TOUCH_UP, _input_timestamp(), 0);
}

/* E's own generator, the one behind the keyboard_send action: it maps the
 * name through the active keymap and posts an ecore key event. */
static void
_wl_test_cb_key(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, const char *keyname, uint32_t pressed)
{
   e_comp_wl_input_keyboard_event_generate(keyname, 0, !pressed);
}

static void
_wl_test_cb_sync_job(void *data EINA_UNUSED)
{
   struct wl_resource *resource;

   _sync_job = NULL;
   EINA_LIST_FREE(_pending_syncs, resource)
     wl_test_send_sync_done(resource);
}

static void
_wl_test_cb_sync(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   /* Answer from a job rather than inline. wl_display.sync only proves the
    * requests were read; most of what E does in response happens in a job or
    * an idler, and posted input is only dispatched on the next main loop
    * iteration. */
   _pending_syncs = eina_list_append(_pending_syncs, resource);
   if (!_sync_job) _sync_job = ecore_job_add(_wl_test_cb_sync_job, NULL);
}

static void
_wl_test_cb_get_format_alpha(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t format)
{
   wl_test_send_format_alpha(resource, format,
                             e_pixmap_format_has_alpha(format));
}

static void
_wl_test_preview_del(void *data, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED,
                     void *event EINA_UNUSED)
{
   E_Client *ec = data;

   if (ec->frame) e_comp_object_iconic_preview_del(ec->frame);
   e_object_unref(E_OBJECT(ec));
}

static void
_wl_test_cb_client_preview(struct wl_client *client EINA_UNUSED, struct wl_resource *resource,
                           uint32_t id, uint32_t live, int32_t x, int32_t y)
{
   Evas_Object *preview;
   E_Client *ec;

   preview = wl_resource_get_user_data(resource);
   if (preview) evas_object_del(preview);
   wl_resource_set_user_data(resource, NULL);
   if (!id) return;
   ec = _wl_test_client_by_id(resource, id);
   if (!ec) return;

   if (live) e_comp_object_iconic_preview_add(ec->frame);
   preview = e_comp_object_util_frame_mirror_add(ec->frame);
   if (!preview)
     {
        if (live) e_comp_object_iconic_preview_del(ec->frame);
        return;
     }
   if (live)
     {
        e_object_ref(E_OBJECT(ec));
        evas_object_event_callback_add(preview, EVAS_CALLBACK_DEL, _wl_test_preview_del, ec);
     }

   evas_object_geometry_set(preview, x, y, ec->w, ec->h);
   evas_object_layer_set(preview, E_LAYER_MAX - 1);
   evas_object_show(preview);
   wl_resource_set_user_data(resource, preview);
}

static void
_wl_test_cb_virtual_output_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *id, int32_t w, int32_t h, int32_t scale)
{
   wl_test_send_virtual_output_result(resource,
                                      e_comp_wl_virtual_output_set(id, w, h, scale));
}

static void
_wl_test_cb_key_code(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t keycode, uint32_t pressed)
{
   e_comp_wl_input_inject_key(keycode, !!pressed, _input_timestamp(), 0);
}

static Wl_Test_Frame_Listener *
_wl_test_frame_listener_find(struct wl_resource *resource, unsigned int id)
{
   Wl_Test_Frame_Listener *fl;
   Eina_List *l;

   EINA_LIST_FOREACH(_frame_listeners, l, fl)
     if ((fl->resource == resource) && (fl->id == id)) return fl;
   return NULL;
}

static void
_wl_test_frame_kept_drop(Wl_Test_Frame_Listener *fl)
{
   unsigned int i;

   if (fl->kept)
     {
        for (i = 0; i < fl->kept_dmabuf.plane_count; i++)
          close(fl->kept_dmabuf.fd[i]);
     }
   fl->kept = EINA_FALSE;
   E_FREE_FUNC(fl->hold, e_comp_canvas_frame_release);
}

static void
_wl_test_frame_listener_free(Wl_Test_Frame_Listener *fl)
{
   _wl_test_frame_kept_drop(fl);
   _frame_listeners = eina_list_remove(_frame_listeners, fl);
   if (fl->listener) e_comp_canvas_frame_listener_del(fl->listener);
   free(fl);
}

/* What e_comp_canvas_frame_pixels_get() says of the frame, or, where it
 * cannot, the dmabuf of a GL frame mapped: whether the pixels could be read,
 * the size of the zone, the stride of the canvas and the pixel x,y of the
 * zone, 0 outside it. */
static Eina_Bool
_wl_test_frame_pixel(const E_Comp_Canvas_Frame *frame, int x, int y,
                     int *w, int *h, int *stride, unsigned int *argb)
{
   E_Comp_Canvas_Frame_Dmabuf dmabuf;
   const void *pixels;
   Eina_Bool ok, inside;

   *argb = 0;
   if (e_comp_canvas_frame_pixels_get(frame, &pixels, w, h, stride))
     {
        if ((x >= 0) && (y >= 0) && (x < *w) && (y < *h))
          *argb = *(const unsigned int *)((const unsigned char *)pixels +
                                          (y * *stride) + (x * 4));
        return EINA_TRUE;
     }

   if (!e_comp_canvas_frame_dmabuf_get(frame, &dmabuf)) return EINA_FALSE;
   *w = dmabuf.zone.w;
   *h = dmabuf.zone.h;
   *stride = dmabuf.stride[0];
   inside = (x >= 0) && (y >= 0) && (x < *w) && (y < *h);
   /* Outside the zone the pixel is not read, but the dmabuf must still be
    * readable for the caller to be told so. */
   ok = _wl_test_dmabuf_pixel(&dmabuf, dmabuf.zone.x + (inside ? x : 0),
                              dmabuf.zone.y + (inside ? y : 0), argb);
   if (!inside) *argb = 0;
   _wl_test_dmabuf_close(&dmabuf);
   return ok;
}

static void
_wl_test_cb_frame(void *data, const E_Comp_Canvas_Frame *frame)
{
   Wl_Test_Frame_Listener *fl = data, *other;
   Wl_Test_Frame_Zone *fz;
   const Eina_Rectangle *damage;
   unsigned int i, count;
   E_Zone *zone = e_comp_canvas_frame_zone_get(frame);

   if ((!zone) || (zone->num >= FRAME_ZONES_MAX)) return;

   fz = &fl->zones[zone->num];
   fz->count++;
   damage = e_comp_canvas_frame_damage_get(frame, &count);
   for (i = 0; i < count; i++)
     {
        if (fz->damage.w) eina_rectangle_union(&fz->damage, &damage[i]);
        else fz->damage = damage[i];
     }

   fz->pixels_w = fz->pixels_h = fz->pixels_stride = 0;
   fz->pixels_ok = _wl_test_frame_pixel(frame, fl->x, fl->y, &fz->pixels_w,
                                        &fz->pixels_h, &fz->pixels_stride,
                                        &fz->argb);

   if ((fl->keep_next) && (!zone->num) &&
       (e_comp_canvas_frame_dmabuf_get(frame, &fl->kept_dmabuf)))
     {
        fl->keep_next = EINA_FALSE;
        fl->kept = EINA_TRUE;
        if (fl->keep_hold) fl->hold = e_comp_canvas_frame_hold(frame);
     }

   if (fl->stamps_watch)
     {
        uint64_t processed, acknowledged;

        e_comp_wl_input_stamps_get(&processed, &acknowledged);
        wl_test_send_frame_stamps(fl->resource, fl->id, zone->num, fz->count,
                                  processed >> 32, processed & 0xffffffff,
                                  fz->argb);
        wl_test_send_frame_stamps_acknowledged(fl->resource, fl->id, zone->num,
                                               acknowledged >> 32,
                                               acknowledged & 0xffffffff);
     }

   if (!fl->remove_id) return;
   other = _wl_test_frame_listener_find(fl->resource, fl->remove_id);
   if ((other) && (other->listener))
     {
        e_comp_canvas_frame_listener_del(other->listener);
        other->listener = NULL;
     }
}

static void
_wl_test_cb_frame_listen(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, uint32_t remove_id, int32_t x, int32_t y)
{
   Wl_Test_Frame_Listener *fl;

   if (_wl_test_frame_listener_find(resource, id))
     {
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                               "frame listener %u already exists", id);
        return;
     }

   fl = calloc(1, sizeof(*fl));
   if (!fl)
     {
        wl_resource_post_no_memory(resource);
        return;
     }
   fl->resource = resource;
   fl->id = id;
   fl->remove_id = remove_id;
   fl->x = x;
   fl->y = y;
   fl->listener = e_comp_canvas_frame_listener_add(_wl_test_cb_frame, fl);
   if (!fl->listener)
     {
        ERR("wl_test: could not add a frame listener");
        free(fl);
        return;
     }
   _frame_listeners = eina_list_append(_frame_listeners, fl);
}

static void
_wl_test_cb_frame_unlisten(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);

   if ((!fl) || (!fl->listener)) return;
   e_comp_canvas_frame_listener_del(fl->listener);
   fl->listener = NULL;
}

static void
_wl_test_cb_get_frames(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, uint32_t zone)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);
   Wl_Test_Frame_Zone none = { 0 }, *fz = &none;

   if (fl && (zone < FRAME_ZONES_MAX)) fz = &fl->zones[zone];
   wl_test_send_frames(resource, id, zone, fz->count,
                       fz->damage.x, fz->damage.y, fz->damage.w, fz->damage.h,
                       fz->pixels_ok, fz->pixels_w, fz->pixels_h,
                       fz->pixels_stride, fz->argb);
   memset(&fz->damage, 0, sizeof(fz->damage));
}

/* What one connection does with the clipboard seam. */
typedef struct _Wl_Test_Selection Wl_Test_Selection;
typedef struct _Wl_Test_Offer Wl_Test_Offer;
typedef struct _Wl_Test_Writer Wl_Test_Writer;
typedef struct _Wl_Test_Reader Wl_Test_Reader;

struct _Wl_Test_Selection
{
   struct wl_resource *resource;
   Eina_List *offers; /* every Wl_Test_Offer not yet cancelled */
   Wl_Test_Offer *offer; /* the last one, NULL once cancelled or withdrawn */
   E_Comp_Wl_Selection_Watch *watch;
   unsigned int watch_action; /* what the next callback does besides telling */
   Eina_List *writers;
   Eina_List *readers;
};

struct _Wl_Test_Offer
{
   Wl_Test_Selection *selection;
   E_Comp_Wl_Selection_Offer *offer;
   char *data;
   unsigned int repeat;
   Eina_Bool withdraw_on_send;
};

/* Data on its way to a client, written as the pipe takes it. */
struct _Wl_Test_Writer
{
   Wl_Test_Selection *selection;
   Ecore_Fd_Handler *handler;
   char *data;
   size_t length;
   size_t size; /* length times the repeat count */
   size_t written;
};

/* Data on its way from a client. */
struct _Wl_Test_Reader
{
   Wl_Test_Selection *selection;
   Ecore_Fd_Handler *handler;
   char *mime_type;
   Eina_Strbuf *data;
};

static Eina_List *_selections = NULL;

static Wl_Test_Selection *
_wl_test_selection_find(struct wl_resource *resource)
{
   Wl_Test_Selection *sel;
   Eina_List *l;

   EINA_LIST_FOREACH(_selections, l, sel)
     if (sel->resource == resource) return sel;
   return NULL;
}

static Wl_Test_Selection *
_wl_test_selection_get(struct wl_resource *resource)
{
   Wl_Test_Selection *sel = _wl_test_selection_find(resource);

   if (sel) return sel;
   sel = calloc(1, sizeof(*sel));
   if (!sel)
     {
        wl_resource_post_no_memory(resource);
        return NULL;
     }
   sel->resource = resource;
   _selections = eina_list_append(_selections, sel);
   return sel;
}

static void
_wl_test_writer_free(Wl_Test_Writer *writer)
{
   int fd = ecore_main_fd_handler_fd_get(writer->handler);

   ecore_main_fd_handler_del(writer->handler);
   close(fd);
   writer->selection->writers = eina_list_remove(writer->selection->writers, writer);
   free(writer->data);
   free(writer);
}

static Eina_Bool
_wl_test_writer_cb(void *data, Ecore_Fd_Handler *handler)
{
   Wl_Test_Writer *writer = data;
   size_t chunk = writer->length - (writer->written % writer->length);
   ssize_t n;

   if (chunk > 4096) chunk = 4096;
   n = write(ecore_main_fd_handler_fd_get(handler),
             writer->data + (writer->written % writer->length), chunk);
   if (n > 0) writer->written += n;
   if ((n < 0) && ((errno == EINTR) || (errno == EAGAIN))) return ECORE_CALLBACK_RENEW;
   if ((n <= 0) || (writer->written == writer->size))
     {
        _wl_test_writer_free(writer);
        return ECORE_CALLBACK_RENEW;
     }
   return ECORE_CALLBACK_RENEW;
}

static void
_wl_test_offer_free(Wl_Test_Offer *offer)
{
   offer->selection->offers = eina_list_remove(offer->selection->offers, offer);
   if (offer->selection->offer == offer) offer->selection->offer = NULL;
   free(offer->data);
   free(offer);
}

static void
_wl_test_offer_cb_send(void *data, const char *mime_type, int fd)
{
   Wl_Test_Offer *offer = data;
   Wl_Test_Selection *sel = offer->selection;
   Wl_Test_Writer *writer;

   wl_test_send_selection_served(sel->resource, mime_type);

   writer = calloc(1, sizeof(*writer));
   if (writer) writer->data = strdup(offer->data);
   if ((!writer) || (!writer->data) || (!writer->data[0]))
     {
        if (writer) free(writer->data);
        free(writer);
        close(fd);
        return;
     }
   /* It may be a pipe or a socket, and the client's own end. */
   fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
   writer->selection = sel;
   writer->length = strlen(writer->data);
   writer->size = writer->length * offer->repeat;
   writer->handler = ecore_main_fd_handler_add(fd, ECORE_FD_WRITE,
                                               _wl_test_writer_cb, writer,
                                               NULL, NULL);
   sel->writers = eina_list_append(sel->writers, writer);

   if (!offer->withdraw_on_send) return;
   e_comp_wl_data_selection_offer_del(offer->offer);
   _wl_test_offer_free(offer);
}

static void
_wl_test_offer_cb_cancelled(void *data)
{
   Wl_Test_Offer *offer = data;
   struct wl_resource *resource = offer->selection->resource;

   _wl_test_offer_free(offer);
   wl_test_send_selection_offer_cancelled(resource);
}

static void
_wl_test_cb_selection_offer(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *mime_types, const char *data, uint32_t repeat, uint32_t withdraw_on_send)
{
   Wl_Test_Selection *sel = _wl_test_selection_get(resource);
   Wl_Test_Offer *offer;
   Eina_Array *types;
   char *copy, *type, *end;

   if (!sel) return;
   offer = calloc(1, sizeof(*offer));
   copy = strdup(mime_types);
   types = eina_array_new(2);
   if ((!offer) || (!copy) || (!types))
     {
        free(offer);
        free(copy);
        if (types) eina_array_free(types);
        wl_resource_post_no_memory(resource);
        return;
     }
   for (type = strtok_r(copy, " ", &end); type; type = strtok_r(NULL, " ", &end))
     eina_array_push(types, type);

   offer->selection = sel;
   offer->data = strdup(data);
   offer->repeat = repeat ? repeat : 1;
   offer->withdraw_on_send = !!withdraw_on_send;
   if (offer->data)
     offer->offer = e_comp_wl_data_selection_offer_add(types, _wl_test_offer_cb_send,
                                                       _wl_test_offer_cb_cancelled, offer);
   eina_array_free(types);
   free(copy);
   if (!offer->offer)
     {
        ERR("wl_test: could not offer the selection");
        free(offer->data);
        free(offer);
        return;
     }
   sel->offers = eina_list_append(sel->offers, offer);
   sel->offer = offer;
}

static void
_wl_test_cb_selection_withdraw(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Wl_Test_Selection *sel = _wl_test_selection_find(resource);

   if ((!sel) || (!sel->offer)) return;
   e_comp_wl_data_selection_offer_del(sel->offer->offer);
   _wl_test_offer_free(sel->offer);
}

static void
_wl_test_watch_cb_changed(void *data, const Eina_Array *mime_types, const E_Comp_Wl_Selection_Offer *offer)
{
   Wl_Test_Selection *sel = data;
   Wl_Test_Offer *own;
   Eina_Strbuf *types = eina_strbuf_new();
   Eina_Array_Iterator it;
   Eina_List *l;
   unsigned int i, owner = 0, action = sel->watch_action;
   const char *type;

   if (mime_types)
     {
        EINA_ARRAY_ITER_NEXT(mime_types, i, type, it)
          {
             if (i) eina_strbuf_append_char(types, ' ');
             eina_strbuf_append(types, type);
          }
     }
   if (offer)
     {
        owner = 2;
        EINA_LIST_FOREACH(sel->offers, l, own)
          if (own->offer == offer) owner = 1;
     }
   wl_test_send_selection_changed(sel->resource, eina_strbuf_string_get(types), owner);
   eina_strbuf_free(types);

   sel->watch_action = 0;
   if (action == 1)
     _wl_test_cb_selection_offer(NULL, sel->resource, "text/x-from-watch",
                                 "offered from a watch", 1, 0);
   else if (action == 2)
     _wl_test_cb_selection_withdraw(NULL, sel->resource);
   else if (action == 3)
     {
        e_comp_wl_data_selection_watch_del(sel->watch);
        sel->watch = NULL;
     }
}

static void
_wl_test_cb_selection_watch(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t action)
{
   Wl_Test_Selection *sel = _wl_test_selection_get(resource);

   if (!sel) return;
   sel->watch_action = action;
   if (sel->watch) return;
   sel->watch = e_comp_wl_data_selection_watch_add(_wl_test_watch_cb_changed, sel);
}

static void
_wl_test_reader_free(Wl_Test_Reader *reader)
{
   int fd = ecore_main_fd_handler_fd_get(reader->handler);

   ecore_main_fd_handler_del(reader->handler);
   close(fd);
   reader->selection->readers = eina_list_remove(reader->selection->readers, reader);
   eina_strbuf_free(reader->data);
   free(reader->mime_type);
   free(reader);
}

static unsigned int
_wl_test_fnv1a(const char *data, size_t length)
{
   unsigned int hash = 2166136261u;
   size_t i;

   for (i = 0; i < length; i++)
     hash = (hash ^ (unsigned char)data[i]) * 16777619u;
   return hash;
}

static void
_wl_test_reader_answer(Wl_Test_Reader *reader, Eina_Bool ok)
{
   size_t length = eina_strbuf_length_get(reader->data);
   const char *data = eina_strbuf_string_get(reader->data);

   wl_test_send_selection_data(reader->selection->resource, reader->mime_type,
                               ok, length, _wl_test_fnv1a(data, length),
                               (length <= 1024) ? data : "");
   _wl_test_reader_free(reader);
}

static Eina_Bool
_wl_test_reader_cb(void *data, Ecore_Fd_Handler *handler)
{
   Wl_Test_Reader *reader = data;
   char buf[4096];
   ssize_t n;

   n = read(ecore_main_fd_handler_fd_get(handler), buf, sizeof(buf));
   if (n > 0)
     {
        eina_strbuf_append_length(reader->data, buf, n);
        return ECORE_CALLBACK_RENEW;
     }
   if ((n < 0) && ((errno == EAGAIN) || (errno == EINTR)))
     return ECORE_CALLBACK_RENEW;
   _wl_test_reader_answer(reader, !n);
   return ECORE_CALLBACK_RENEW;
}

static void
_wl_test_cb_selection_read(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, const char *mime_type)
{
   Wl_Test_Selection *sel = _wl_test_selection_get(resource);
   Wl_Test_Reader *reader;
   int fd;

   if (!sel) return;
   fd = e_comp_wl_data_selection_read(mime_type);
   if (fd < 0)
     {
        wl_test_send_selection_data(resource, mime_type, 0, 0, 0, "");
        return;
     }
   reader = calloc(1, sizeof(*reader));
   if (reader)
     {
        reader->selection = sel;
        reader->mime_type = strdup(mime_type);
        reader->data = eina_strbuf_new();
        reader->handler = ecore_main_fd_handler_add(fd, ECORE_FD_READ,
                                                    _wl_test_reader_cb, reader,
                                                    NULL, NULL);
     }
   if ((!reader) || (!reader->mime_type) || (!reader->data) || (!reader->handler))
     {
        if (reader)
          {
             free(reader->mime_type);
             if (reader->data) eina_strbuf_free(reader->data);
          }
        free(reader);
        close(fd);
        wl_resource_post_no_memory(resource);
        return;
     }
   sel->readers = eina_list_append(sel->readers, reader);
}

static void
_wl_test_selection_free(Wl_Test_Selection *sel)
{
   Wl_Test_Offer *offer;

   if (sel->watch) e_comp_wl_data_selection_watch_del(sel->watch);
   EINA_LIST_FREE(sel->offers, offer)
     {
        e_comp_wl_data_selection_offer_del(offer->offer);
        free(offer->data);
        free(offer);
     }
   while (sel->writers) _wl_test_writer_free(eina_list_data_get(sel->writers));
   while (sel->readers) _wl_test_reader_free(eina_list_data_get(sel->readers));
   _selections = eina_list_remove(_selections, sel);
   free(sel);
}

static void
_wl_test_cb_input_inject(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t kind, int32_t a, int32_t b, int32_t c, uint32_t time, uint32_t stamp_hi, uint32_t stamp_lo)
{
   uint64_t stamp = ((uint64_t)stamp_hi << 32) | stamp_lo;

   switch (kind)
     {
      case WL_TEST_INJECT_KIND_POINTER_MOTION:
        _wl_test_pointer_in(a, b);
        e_comp_wl_input_inject_pointer_motion(a, b, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_POINTER_BUTTON:
        _wl_test_pointer_here();
        e_comp_wl_input_inject_pointer_button(a, !!b, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_POINTER_AXIS:
        _wl_test_pointer_here();
        e_comp_wl_input_inject_pointer_axis(!!a, b, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_KEY:
        e_comp_wl_input_inject_key(a, !!b, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_TOUCH_DOWN:
        if (!_wl_test_touch_id_check(resource, a)) return;
        _wl_test_pointer_in(b, c);
        e_comp_wl_input_inject_touch(a, b, c, E_COMP_WL_TOUCH_DOWN, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_TOUCH_MOVE:
        if (!_wl_test_touch_id_check(resource, a)) return;
        _wl_test_pointer_in(b, c);
        e_comp_wl_input_inject_touch(a, b, c, E_COMP_WL_TOUCH_MOVE, time, stamp);
        break;
      case WL_TEST_INJECT_KIND_TOUCH_UP:
        if (!_wl_test_touch_id_check(resource, a)) return;
        _wl_test_pointer_here();
        e_comp_wl_input_inject_touch(a, 0, 0, E_COMP_WL_TOUCH_UP, time, stamp);
        break;
      default:
        wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_METHOD,
                               "input kind %u is not an inject_kind", kind);
     }
}

static void
_wl_test_cb_get_stamps(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   uint64_t processed, acknowledged;
   Eina_Bool ok = e_comp_wl_input_stamps_get(&processed, &acknowledged);

   wl_test_send_stamps(resource, ok, processed >> 32, processed & 0xffffffff);
   wl_test_send_stamps_acknowledged(resource, acknowledged >> 32,
                                    acknowledged & 0xffffffff);
}

static void
_wl_test_cb_frame_stamps_watch(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);

   if (fl) fl->stamps_watch = EINA_TRUE;
}

static void
_wl_test_cb_input_burst(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED, uint32_t count, int32_t x, int32_t y, uint32_t time, uint32_t step, uint32_t stamp_hi, uint32_t stamp_lo)
{
   uint64_t stamp = ((uint64_t)stamp_hi << 32) | stamp_lo;
   uint32_t i;

   _wl_test_pointer_in(x, y);
   for (i = 0; i < count; i++)
     e_comp_wl_input_inject_pointer_motion(x, y, time + (i * step), stamp + i);
}

/* The trap of event_trap: the times it acts on, and what it installed. */
static struct
{
   struct wl_resource *resource;
   unsigned int reject_time, probe_time;
   Ecore_Event_Filter *filter;
   Ecore_Event_Handler *handler;
} _trap;

static void
_wl_test_trap_clear(void)
{
   if (_trap.filter) ecore_event_filter_del(_trap.filter);
   if (_trap.handler) ecore_event_handler_del(_trap.handler);
   memset(&_trap, 0, sizeof(_trap));
}

static Eina_Bool
_wl_test_trap_cb_filter(void *data EINA_UNUSED, void *loop_data EINA_UNUSED, int type, void *event)
{
   Ecore_Event_Mouse_Move *ev = event;

   if (type != ECORE_EVENT_MOUSE_MOVE) return EINA_TRUE;
   return ev->timestamp != _trap.reject_time;
}

static Eina_Bool
_wl_test_trap_cb_move(void *data EINA_UNUSED, int type EINA_UNUSED, void *event)
{
   Ecore_Event_Mouse_Move *ev = event;
   struct wl_resource *resource = _trap.resource;
   uint64_t processed;

   if (ev->timestamp != _trap.probe_time) return ECORE_CALLBACK_PASS_ON;
   e_comp_wl_input_stamps_get(&processed, NULL);
   wl_test_send_trap_stamps(resource, processed >> 32, processed & 0xffffffff);
   return ECORE_CALLBACK_PASS_ON;
}

static void
_wl_test_cb_event_trap(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t reject_time, uint32_t probe_time)
{
   _wl_test_trap_clear();
   _trap.resource = resource;
   _trap.reject_time = reject_time;
   _trap.probe_time = probe_time;
   _trap.filter = ecore_event_filter_add(NULL, _wl_test_trap_cb_filter, NULL, NULL);
   _trap.handler = ecore_event_handler_prepend(ECORE_EVENT_MOUSE_MOVE,
                                               _wl_test_trap_cb_move, NULL);
}

static void
_wl_test_cb_render_now(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED)
{
   int w, h;

   ecore_evas_geometry_get(e_comp->ee, NULL, NULL, &w, &h);
   evas_damage_rectangle_add(e_comp->evas, 0, 0, w, h);
   ecore_evas_manual_render(e_comp->ee);
}

static void
_wl_test_cb_get_engine(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_test_send_engine(resource, ecore_evas_engine_name_get(e_comp->ee),
                       !!e_comp->gl, !e_comp_wl->dmabuf_disable);
}

static void
_wl_test_cb_get_pointer(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   int x, y;

   e_comp_wl_input_pointer_xy_get(&x, &y);
   wl_test_send_pointer(resource, x, y);
}

static struct sigaction _wl_test_crash_next;
static volatile sig_atomic_t _wl_test_crash_forwards;

static void
_wl_test_crash_forward(int sig, siginfo_t *info, void *context)
{
   if (++_wl_test_crash_forwards > 2)
     {
        for (;;)
          pause();
     }
   if ((_wl_test_crash_next.sa_handler == SIG_DFL) || (_wl_test_crash_next.sa_handler == SIG_IGN))
     signal(sig, SIG_DFL);
   else if (_wl_test_crash_next.sa_flags & SA_SIGINFO)
     _wl_test_crash_next.sa_sigaction(sig, info, context);
   else
     _wl_test_crash_next.sa_handler(sig);
}

static void
_wl_test_cb_crash(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED,
                  uint32_t chained)
{
   struct sigaction front;
   struct rlimit no_core = { 0, 0 };

   setrlimit(RLIMIT_CORE, &no_core);
   prctl(PR_SET_DUMPABLE, 0);
   if (chained)
     {
        memset(&front, 0, sizeof(front));
        front.sa_sigaction = _wl_test_crash_forward;
        front.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigemptyset(&front.sa_mask);
        sigaction(SIGSEGV, &front, &_wl_test_crash_next);
     }
   *(volatile int *)8 = 1;
}

static void
_wl_test_cb_frame_keep(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, uint32_t hold)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);

   if (!fl) return;
   _wl_test_frame_kept_drop(fl);
   fl->keep_next = EINA_TRUE;
   fl->keep_hold = !!hold;
}

static void
_wl_test_cb_get_kept(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id, int32_t x, int32_t y)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);
   unsigned int argb = 0;

   if ((!fl) || (!fl->kept))
     {
        wl_test_send_kept(resource, id, 0, 0);
        return;
     }
   if ((x >= 0) && (y >= 0) && (x < fl->kept_dmabuf.zone.w) && (y < fl->kept_dmabuf.zone.h))
     _wl_test_dmabuf_pixel(&fl->kept_dmabuf, fl->kept_dmabuf.zone.x + x,
                           fl->kept_dmabuf.zone.y + y, &argb);
   wl_test_send_kept(resource, id, fl->hold ? 3 : 1, argb);
}

static void
_wl_test_cb_pointer_hide(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED)
{
   e_config->show_cursor = 0;
   e_pointer_hide(e_comp->pointer);
}

static void
_wl_test_cb_frame_drop(struct wl_client *client EINA_UNUSED, struct wl_resource *resource, uint32_t id)
{
   Wl_Test_Frame_Listener *fl = _wl_test_frame_listener_find(resource, id);

   if (fl) _wl_test_frame_kept_drop(fl);
}

static void
_wl_test_cb_sys_possible(void *data, unsigned int possible)
{
   Wl_Test_Sys_Query *query = data;

   _sys_queries = eina_list_remove(_sys_queries, query);
   if (query->resource) wl_test_send_sys_actions(query->resource, possible);
   free(query);
}

static void
_wl_test_cb_get_sys_actions(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   Wl_Test_Sys_Query *query;

   query = E_NEW(Wl_Test_Sys_Query, 1);
   query->resource = resource;
   _sys_queries = eina_list_append(_sys_queries, query);
   e_sys_probe(_wl_test_cb_sys_possible, query);
}

static void
_wl_test_cb_desk_count_set(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED,
                           int32_t x, int32_t y)
{
   e_zone_desk_count_set(e_zone_current_get(), x, y);
}

static void
_wl_test_cb_get_held_frames(struct wl_client *client EINA_UNUSED, struct wl_resource *resource)
{
   wl_test_send_held_frames(resource, e_comp_canvas_frame_holds_get());
}

static void
_wl_test_cb_internal_window_del(void *data, Evas *e EINA_UNUSED, Evas_Object *obj EINA_UNUSED, void *event_info EINA_UNUSED)
{
   Eina_Stringshare *name = data;

   eina_hash_del_by_key(_internal_windows, name);
   eina_stringshare_del(name);
}

static void
_wl_test_cb_internal_window_show(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED,
                                 const char *name)
{
   Evas_Object *win, *bg;
   Ecore_Evas *ee;

   win = eina_hash_find(_internal_windows, name);
   if (!win)
     {
        win = elm_win_add(NULL, name, ELM_WIN_BASIC);
        ee = ecore_evas_ecore_evas_get(evas_object_evas_get(win));
        ecore_evas_name_class_set(ee, name, name);
        elm_win_title_set(win, name);
        bg = elm_bg_add(win);
        evas_object_size_hint_weight_set(bg, EVAS_HINT_EXPAND, EVAS_HINT_EXPAND);
        elm_win_resize_object_add(win, bg);
        evas_object_show(bg);
        evas_object_resize(win, 240, 160);
        eina_hash_add(_internal_windows, name, win);
        evas_object_event_callback_add(win, EVAS_CALLBACK_DEL,
                                       _wl_test_cb_internal_window_del,
                                       eina_stringshare_add(name));
     }
   evas_object_show(win);
}

static void
_wl_test_cb_internal_window_hide(struct wl_client *client EINA_UNUSED, struct wl_resource *resource,
                                 const char *name)
{
   Evas_Object *win = eina_hash_find(_internal_windows, name);

   if (!win)
     {
        wl_resource_post_error(resource, WL_TEST_ERROR_UNKNOWN_INTERNAL_WINDOW,
                               "no internal window named '%s'", name);
        return;
     }
   evas_object_hide(win);
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
/* The node and the modifiers of XRGB8888 of a canvas made as a capture makes
 * its own. EINA_FALSE, with modifiers left empty, when none can be made. */
static Eina_Bool
_wl_test_capture_dmabuf_probe(dev_t *device, struct wl_array *modifiers)
{
   Ecore_Evas *ee = e_comp_canvas_gl_offscreen_new(1, 1);
   uint64_t *list = NULL, *out;
   unsigned int count = 0;
   Eina_Bool ok = EINA_FALSE;

   if (!ee) return EINA_FALSE;
   if (ecore_evas_gl_drm_node_get(ee, device) &&
       ecore_evas_gl_drm_target_modifiers_get(ee, WL_TEST_DRM_XRGB8888, &list, &count))
     {
        out = wl_array_add(modifiers, count * sizeof(uint64_t));
        if (out)
          {
             memcpy(out, list, count * sizeof(uint64_t));
             ok = EINA_TRUE;
          }
        free(list);
     }
   ecore_evas_free(ee);
   return ok;
}
#endif

/* What a capture canvas draws on, and not the main canvas, which on a device is
 * not asked. */
static void
_wl_test_cb_get_capture_dmabuf_probe(struct wl_client *client EINA_UNUSED,
                                     struct wl_resource *resource)
{
   struct wl_array modifiers;
   dev_t device = 0;

   wl_array_init(&modifiers);
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (!_wl_test_capture_dmabuf_probe(&device, &modifiers)) device = 0;
#endif
   wl_test_send_capture_dmabuf_probe(resource, major(device), minor(device), &modifiers);
   wl_array_release(&modifiers);
}

static void
_wl_test_cb_config_save(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED)
{
   e_config_save();
}

static void
_wl_test_cb_config_load_bindings(struct wl_client *client EINA_UNUSED, struct wl_resource *resource EINA_UNUSED)
{
   E_Config_Bindings *ecb;

   ecb = e_config_domain_load("e_bindings",
                              e_config_descriptor_find("E_Config_Bindings"));
   e_config_bindings_free(ecb);
}

static const struct wl_test_interface _wl_test_implementation =
{
   _wl_test_cb_destroy,
   _wl_test_cb_get_client_serial,
   _wl_test_cb_get_surface_info,
   _wl_test_cb_move_surface,
   _wl_test_cb_zone_add,
   _wl_test_cb_pointer_warp,
   _wl_test_cb_pointer_button,
   _wl_test_cb_pointer_axis,
   _wl_test_cb_touch_down,
   _wl_test_cb_touch_move,
   _wl_test_cb_touch_up,
   _wl_test_cb_key,
   _wl_test_cb_sync,
   _wl_test_cb_pointer_move,
   _wl_test_cb_get_clients,
   _wl_test_cb_client_action,
   _wl_test_cb_client_action_end,
   _wl_test_cb_output_configure,
   _wl_test_cb_screensaver_configure,
   _wl_test_cb_get_screensaver,
   _wl_test_cb_key_modified,
   _wl_test_cb_get_pixel,
   _wl_test_cb_output_scale_set,
   _wl_test_cb_output_remove,
   _wl_test_cb_get_format_alpha,
   _wl_test_cb_client_preview,
   _wl_test_cb_virtual_output_set,
   _wl_test_cb_key_code,
   _wl_test_cb_frame_listen,
   _wl_test_cb_frame_unlisten,
   _wl_test_cb_get_frames,
   _wl_test_cb_selection_offer,
   _wl_test_cb_selection_withdraw,
   _wl_test_cb_selection_watch,
   _wl_test_cb_selection_read,
   _wl_test_cb_input_inject,
   _wl_test_cb_get_stamps,
   _wl_test_cb_frame_stamps_watch,
   _wl_test_cb_input_burst,
   _wl_test_cb_event_trap,
   _wl_test_cb_render_now,
   _wl_test_cb_get_engine,
   _wl_test_cb_get_pointer,
   _wl_test_cb_crash,
   _wl_test_cb_get_sys_actions,
   _wl_test_cb_frame_keep,
   _wl_test_cb_get_kept,
   _wl_test_cb_frame_drop,
   _wl_test_cb_pointer_hide,
   _wl_test_cb_desk_count_set,
   _wl_test_cb_get_held_frames,
   _wl_test_cb_get_capture_dmabuf_probe,
   _wl_test_cb_internal_window_show,
   _wl_test_cb_internal_window_hide,
   _wl_test_cb_config_save,
   _wl_test_cb_config_load_bindings,
};

static void
_wl_test_cb_unbind(struct wl_resource *resource)
{
   Wl_Test_Frame_Listener *fl;
   Wl_Test_Sys_Query *query;
   Evas_Object *preview = wl_resource_get_user_data(resource);
   Wl_Test_Selection *sel = _wl_test_selection_find(resource);
   Eina_List *l, *ll;

   if (preview) evas_object_del(preview);
   if (sel) _wl_test_selection_free(sel);
   if (_trap.resource == resource) _wl_test_trap_clear();
   _pending_syncs = eina_list_remove(_pending_syncs, resource);
   EINA_LIST_FOREACH(_sys_queries, l, query)
     if (query->resource == resource) query->resource = NULL;
   EINA_LIST_FOREACH_SAFE(_frame_listeners, l, ll, fl)
     if (fl->resource == resource) _wl_test_frame_listener_free(fl);
}

static void
_wl_test_cb_bind(struct wl_client *client, void *data EINA_UNUSED, uint32_t version, uint32_t id)
{
   struct wl_resource *resource;

   resource = wl_resource_create(client, &wl_test_interface, version, id);
   if (!resource)
     {
        wl_client_post_no_memory(client);
        return;
     }

   wl_resource_set_implementation(resource, &_wl_test_implementation, NULL,
                                  _wl_test_cb_unbind);
}

E_API void *
e_modapi_init(E_Module *m)
{
   if (!e_comp_wl)
     {
        ERR("wl_test: no wayland compositor data - wayland-only module");
        return NULL;
     }

   _wl_test_global = wl_global_create(e_comp_wl->wl.disp, &wl_test_interface, 30,
                                     NULL, _wl_test_cb_bind);
   if (!_wl_test_global)
     {
        ERR("wl_test: could not create global");
        return NULL;
     }

   _client_ids = eina_hash_pointer_new(NULL);
   _internal_windows = eina_hash_string_superfast_new(NULL);
   _client_del_hook = e_client_hook_add(E_CLIENT_HOOK_DEL,
                                        _wl_test_cb_client_del, NULL);

   _client_created_listener.notify = _wl_test_cb_client_created;
   wl_display_add_client_created_listener(e_comp_wl->wl.disp,
                                          &_client_created_listener);

   INF("wl_test: test interface active - this build is not for production");

   return m;
}

E_API int
e_modapi_shutdown(E_Module *m EINA_UNUSED)
{
   Wl_Test_Client *tc;
   Wl_Test_Frame_Listener *fl;

   while (_selections) _wl_test_selection_free(eina_list_data_get(_selections));

   EINA_LIST_FREE(_frame_listeners, fl)
     {
        if (fl->listener) e_comp_canvas_frame_listener_del(fl->listener);
        free(fl);
     }

   if (_sync_job)
     {
        ecore_job_del(_sync_job);
        _sync_job = NULL;
     }
   _pending_syncs = eina_list_free(_pending_syncs);

   wl_global_destroy(_wl_test_global);
   _wl_test_global = NULL;

   wl_list_remove(&_client_created_listener.link);

   EINA_LIST_FREE(_clients, tc)
     {
        wl_list_remove(&tc->destroy.link);
        free(tc);
     }
   E_FREE_FUNC(_client_del_hook, e_client_hook_del);
   E_FREE_FUNC(_client_ids, eina_hash_free);
   while (eina_hash_population(_internal_windows))
     {
        Eina_Iterator *it = eina_hash_iterator_data_new(_internal_windows);
        Evas_Object *win = NULL;
        Eina_Bool found = eina_iterator_next(it, (void **)&win);

        eina_iterator_free(it);
        if (!found) break;
        evas_object_del(win);
     }
   E_FREE_FUNC(_internal_windows, eina_hash_free);

   return 1;
}

E_API int
e_modapi_save(E_Module *m EINA_UNUSED)
{
   return 1;
}
