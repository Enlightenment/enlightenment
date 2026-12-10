/* ext_image_copy_capture_cursor_session_v1: where the pointer is over a
 * source, and what it looks like.
 *
 * The pointer is over a source when it is in the area the source has on the
 * canvas (e_comp_wl_capture.h), and is placed on it in the pixels of the
 * source. It is looked at when the pointer moves, and when the source moves
 * or is shown or hidden under it, and with no cursor session a motion costs
 * one test.
 *
 * The image is the cursor surface of the client the pointer is in. When E
 * shows its own pointer, an edje object, there are no pixels to read without
 * drawing it on a canvas of its own, so the source of the image is 0x0: its
 * session has no buffer constraints and no frames, and the position still
 * is told. The same goes for a cursor that is not a shm buffer.
 *
 * What the capture session of a cursor session shows is the seat's cursor,
 * the same for all of them, so the surface the images last showed is kept
 * once, and the size each session was last told once for each. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "ext-image-copy-capture-v1-server-protocol.h"

typedef struct
{
   struct wl_resource *resource;
   /* The source the pointer is over, which the cursor session keeps. */
   E_Comp_Wl_Capture_Source *source;
   Eina_Bool session_made;
   Eina_Bool inside;
   /* The position and hotspot last told. */
   int x, y;
   int hot_x, hot_y;
} Cursor;

/* The impl of the source of the images. */
typedef struct
{
   E_Comp_Wl_Capture_Source *source;
   /* The size its session was last told, which is the size of the buffers
    * the session accepts. */
   int w, h;
} Cursor_Image;

static Eina_List *_cursors = NULL;
static Eina_List *_images = NULL;
/* The cursor surface the images last showed. */
static E_Client *_image_ec = NULL;

/* The cursor of the seat as a shm buffer, NULL when there is none to read.
 * *ec is its surface and *hot_x, *hot_y its hotspot in pixels of the buffer;
 * they are NULL and 0, 0 when E shows its own pointer or the client hides
 * the cursor. */
static E_Comp_Wl_Buffer *
_e_comp_wl_capture_cursor_seat_cursor_get(E_Client **ec, int *hot_x, int *hot_y)
{
   E_Comp_Wl_Buffer *buffer;
   int x, y;

   *ec = NULL;
   *hot_x = *hot_y = 0;
   if ((!e_comp_wl_input_pointer_cursor_get(ec, &x, &y)) || (!*ec)) return NULL;
   *hot_x = (x / e_comp_wl_client_scale_get(*ec)) * (*ec)->comp_data->buffer_scale;
   *hot_y = (y / e_comp_wl_client_scale_get(*ec)) * (*ec)->comp_data->buffer_scale;
   buffer = e_pixmap_resource_get((*ec)->pixmap);
   if ((!buffer) || (!buffer->shm_buffer) || buffer->destroyed) return NULL;
   return buffer;
}

/* Also keeps what it answers as what the session of the image was told. */
static void
_e_comp_wl_capture_cursor_image_size_get(void *impl, int *w, int *h)
{
   Cursor_Image *image = impl;
   E_Comp_Wl_Buffer *buffer;
   E_Client *ec;
   int hot_x, hot_y;

   buffer = _e_comp_wl_capture_cursor_seat_cursor_get(&ec, &hot_x, &hot_y);
   *w = buffer ? buffer->w : 0;
   *h = buffer ? buffer->h : 0;
   image->w = *w;
   image->h = *h;
   _image_ec = ec;
}

/* The shm memory of a client is read under the guard of e_comp_wl_shm.c, as
 * a frame's is written, so that a pool truncated by its client ends the
 * client with an error and not E with a SIGBUS. The frame is only as large as
 * the size its session was told: a cursor of another size, which the
 * session has not been told of yet, is not written. */
static E_Comp_Wl_Capture_Render
_e_comp_wl_capture_cursor_image_render(void *impl, void *pixels, int stride,
                                       const Eina_Rectangle *damage EINA_UNUSED,
                                       unsigned int count EINA_UNUSED)
{
   E_Comp_Wl_Buffer *buffer;
   struct wl_shm_pool *pool;
   Cursor_Image *image = impl;
   Eina_Rectangle all;
   uint32_t alpha;
   E_Client *ec;
   int hot_x, hot_y;

   buffer = _e_comp_wl_capture_cursor_seat_cursor_get(&ec, &hot_x, &hot_y);
   if ((!buffer) || (buffer->w != image->w) || (buffer->h != image->h))
     return E_COMP_WL_CAPTURE_RENDER_FAILED;
   pool = wl_shm_buffer_ref_pool(buffer->shm_buffer);
   if (!pool) return E_COMP_WL_CAPTURE_RENDER_FAILED;
   e_comp_wl_shm_guard_add(pool, buffer);
   /* An XRGB pixel has no alpha of its own, and is shown opaque. */
   alpha = (wl_shm_buffer_get_format(buffer->shm_buffer) == WL_SHM_FORMAT_XRGB8888) ?
     0xff000000 : 0;
   EINA_RECTANGLE_SET(&all, 0, 0, buffer->w, buffer->h);
   e_comp_wl_capture_rows_copy(pixels, stride, wl_shm_buffer_get_data(buffer->shm_buffer),
                               wl_shm_buffer_get_stride(buffer->shm_buffer), alpha, buffer->w,
                               buffer->h, &all, 1);
   e_comp_wl_shm_guard_release(pool, buffer);
   wl_shm_pool_unref(pool);
   return E_COMP_WL_CAPTURE_RENDER_DONE;
}

static Eina_Bool
_e_comp_wl_capture_cursor_image_area_get(void *impl EINA_UNUSED, Eina_Rectangle *area EINA_UNUSED)
{
   return EINA_FALSE;
}

static void
_e_comp_wl_capture_cursor_image_wanted_set(void *impl EINA_UNUSED, Eina_Bool wanted EINA_UNUSED)
{
}

static void
_e_comp_wl_capture_cursor_image_free(void *impl)
{
   _images = eina_list_remove(_images, impl);
   free(impl);
}

static const E_Comp_Wl_Capture_Source_Funcs _image_funcs =
{
   _e_comp_wl_capture_cursor_image_size_get,
   _e_comp_wl_capture_cursor_image_render,
   _e_comp_wl_capture_cursor_image_area_get,
   _e_comp_wl_capture_cursor_image_wanted_set,
   _e_comp_wl_capture_cursor_image_free
};

static int
_e_comp_wl_capture_cursor_floor_div(int a, int b)
{
   int q = a / b;

   return ((a % b) && ((a < 0) != (b < 0))) ? q - 1 : q;
}

/* Where the pointer is on the source of c in its pixels, which may be outside
 * of it: the cursor is in the source when its image reaches into it, as the
 * protocol has it, and the image is the hotspot alone while it has no size.
 * EINA_FALSE if it is not in. A window that is not on the screen is not under
 * the pointer, wherever the pointer is. The reach is worked out in canvas
 * pixels, where the image is size / buffer scale of its surface, since the
 * pixels of the cursor buffer and those of the source are not the same
 * unless both scales are. */
static Eina_Bool
_e_comp_wl_capture_cursor_place_get(Cursor *c, int mx, int my, int *x, int *y)
{
   E_Comp_Wl_Buffer *buffer;
   Eina_Rectangle area;
   E_Client *ec;
   int w, h, iw = 1, ih = 1, hot_x, hot_y, scale = 1;

   if (!e_comp_wl_capture_source_area_get(c->source, &area, &w, &h)) return EINA_FALSE;
   if ((area.w <= 0) || (area.h <= 0)) return EINA_FALSE;
   *x = _e_comp_wl_capture_cursor_floor_div((mx - area.x) * w, area.w);
   *y = _e_comp_wl_capture_cursor_floor_div((my - area.y) * h, area.h);
   buffer = _e_comp_wl_capture_cursor_seat_cursor_get(&ec, &hot_x, &hot_y);
   if (buffer)
     {
        if (ec->comp_data->buffer_scale > 1) scale = ec->comp_data->buffer_scale;
        iw = buffer->w / scale;
        ih = buffer->h / scale;
     }
   else hot_x = hot_y = 0;
   hot_x /= scale;
   hot_y /= scale;
   return ((mx - hot_x) < (area.x + area.w)) && ((mx - hot_x + iw) > area.x) &&
          ((my - hot_y) < (area.y + area.h)) && ((my - hot_y + ih) > area.y);
}

/* Tells the hotspot, when it is not what the cursor was told last or force. */
static void
_e_comp_wl_capture_cursor_hotspot_send(Cursor *c, Eina_Bool force)
{
   E_Client *ec;
   int hot_x, hot_y;

   _e_comp_wl_capture_cursor_seat_cursor_get(&ec, &hot_x, &hot_y);
   if ((!force) && (hot_x == c->hot_x) && (hot_y == c->hot_y)) return;
   c->hot_x = hot_x;
   c->hot_y = hot_y;
   ext_image_copy_capture_cursor_session_v1_send_hotspot(c->resource, hot_x, hot_y);
}

static void
_e_comp_wl_capture_cursor_update(Cursor *c, int mx, int my)
{
   int x = 0, y = 0;

   if (!_e_comp_wl_capture_cursor_place_get(c, mx, my, &x, &y))
     {
        if (!c->inside) return;
        c->inside = EINA_FALSE;
        ext_image_copy_capture_cursor_session_v1_send_leave(c->resource);
        return;
     }
   if (!c->inside)
     {
        c->inside = EINA_TRUE;
        ext_image_copy_capture_cursor_session_v1_send_enter(c->resource);
        ext_image_copy_capture_cursor_session_v1_send_position(c->resource, x, y);
        _e_comp_wl_capture_cursor_hotspot_send(c, EINA_TRUE);
     }
   else if ((x != c->x) || (y != c->y))
     ext_image_copy_capture_cursor_session_v1_send_position(c->resource, x, y);
   c->x = x;
   c->y = y;
}

EINTERN void
e_comp_wl_capture_cursor_source_moved(E_Comp_Wl_Capture_Source *source)
{
   Cursor *c;
   Eina_List *l;
   int mx, my;

   if (!_cursors) return;
   e_comp_wl_input_pointer_xy_get(&mx, &my);
   EINA_LIST_FOREACH(_cursors, l, c)
     if (c->source == source) _e_comp_wl_capture_cursor_update(c, mx, my);
}

/* The sessions of the images are told that the image is not what it was: its
 * size is other than their session was told, or it is of another surface, or
 * the surface was committed. */
static void
_e_comp_wl_capture_cursor_image_refresh(Eina_Bool committed)
{
   Cursor_Image *image;
   E_Comp_Wl_Buffer *buffer;
   E_Client *ec;
   Eina_List *l;
   int hot_x, hot_y, w, h;

   buffer = _e_comp_wl_capture_cursor_seat_cursor_get(&ec, &hot_x, &hot_y);
   w = buffer ? buffer->w : 0;
   h = buffer ? buffer->h : 0;
   EINA_LIST_FOREACH(_images, l, image)
     {
        if ((w != image->w) || (h != image->h))
          e_comp_wl_capture_source_resized(image->source);
        else if (w && h && (committed || (ec != _image_ec)))
          e_comp_wl_capture_source_damage(image->source, NULL, ecore_loop_time_get());
     }
   _image_ec = ec;
}

/* The image is not what it was, so the cursor may reach into the source
 * where it did not, or the other way, and its hotspot may be another. */
static void
_e_comp_wl_capture_cursor_cursors_refresh(void)
{
   Cursor *c;
   Eina_List *l;
   int mx, my;

   e_comp_wl_input_pointer_xy_get(&mx, &my);
   EINA_LIST_FOREACH(_cursors, l, c)
     {
        _e_comp_wl_capture_cursor_update(c, mx, my);
        if (c->inside) _e_comp_wl_capture_cursor_hotspot_send(c, EINA_FALSE);
     }
}

/* E has no signal for the grab of the pointer that hides the cursor of a
 * client (a menu, a move or a drag) beginning or ending, so the motion that
 * follows it is where the images are looked at again. */
EINTERN void
e_comp_wl_capture_cursor_moved(int x, int y)
{
   Cursor *c;
   Eina_List *l;

   EINA_LIST_FOREACH(_cursors, l, c)
     _e_comp_wl_capture_cursor_update(c, x, y);
   if (_images) _e_comp_wl_capture_cursor_image_refresh(EINA_FALSE);
}

EINTERN void
e_comp_wl_capture_cursor_changed(void)
{
   if ((!_cursors) && (!_images)) return;
   _e_comp_wl_capture_cursor_cursors_refresh();
   _e_comp_wl_capture_cursor_image_refresh(EINA_FALSE);
}

EINTERN void
e_comp_wl_capture_cursor_committed(E_Client *ec)
{
   if (((!_cursors) && (!_images)) || (ec != _image_ec)) return;
   _e_comp_wl_capture_cursor_cursors_refresh();
   _e_comp_wl_capture_cursor_image_refresh(EINA_TRUE);
}

EINTERN void
e_comp_wl_capture_cursor_source_stopped(E_Comp_Wl_Capture_Source *source)
{
   Cursor *c;
   Eina_List *l;

   EINA_LIST_FOREACH(_cursors, l, c)
     {
        if ((c->source != source) || (!c->inside)) continue;
        c->inside = EINA_FALSE;
        ext_image_copy_capture_cursor_session_v1_send_leave(c->resource);
     }
}

static void
_e_comp_wl_capture_cursor_cb_destroy(struct wl_client *client EINA_UNUSED,
                                     struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
_e_comp_wl_capture_cursor_cb_get_capture_session(struct wl_client *client,
                                                 struct wl_resource *resource, uint32_t id)
{
   static const uint32_t formats[] = { WL_SHM_FORMAT_ARGB8888, WL_SHM_FORMAT_XRGB8888 };
   Cursor *c = wl_resource_get_user_data(resource);
   E_Comp_Wl_Capture_Source *source;
   Cursor_Image *image;

   if (c->session_made)
     {
        wl_resource_post_error(resource,
                               EXT_IMAGE_COPY_CAPTURE_CURSOR_SESSION_V1_ERROR_DUPLICATE_SESSION,
                               "get_capture_session twice");
        return;
     }
   c->session_made = EINA_TRUE;
   image = E_NEW(Cursor_Image, 1);
   if (!image)
     {
        wl_client_post_no_memory(client);
        return;
     }
   _images = eina_list_append(_images, image);
   /* image is freed by the call when it fails. */
   source = e_comp_wl_capture_source_new(&_image_funcs, image, formats,
                                         EINA_C_ARRAY_LENGTH(formats));
   if (!source)
     {
        wl_client_post_no_memory(client);
        return;
     }
   image->source = source;
   e_comp_wl_capture_session_add(client, wl_resource_get_version(resource), id, source);
   e_comp_wl_capture_source_unref(source);
}

static const struct ext_image_copy_capture_cursor_session_v1_interface _cursor_interface =
{
   _e_comp_wl_capture_cursor_cb_destroy,
   _e_comp_wl_capture_cursor_cb_get_capture_session
};

static void
_e_comp_wl_capture_cursor_destroy_cb(struct wl_resource *resource)
{
   Cursor *c = wl_resource_get_user_data(resource);

   _cursors = eina_list_remove(_cursors, c);
   e_comp_wl_capture_source_unref(c->source);
   free(c);
}

EINTERN void
e_comp_wl_capture_cursor_session_add(struct wl_client *client, uint32_t version, uint32_t id,
                                     E_Comp_Wl_Capture_Source *source)
{
   Cursor *c = E_NEW(Cursor, 1);
   int mx, my, hot_x, hot_y;

   if (!c)
     {
        wl_client_post_no_memory(client);
        return;
     }
   c->resource = wl_resource_create(client, &ext_image_copy_capture_cursor_session_v1_interface,
                                    version, id);
   if (!c->resource)
     {
        free(c);
        wl_client_post_no_memory(client);
        return;
     }
   c->source = source;
   e_comp_wl_capture_source_ref(source);
   _cursors = eina_list_append(_cursors, c);
   /* The commits of the cursor surface are followed from now on, whichever
    * surface it was before. */
   _e_comp_wl_capture_cursor_seat_cursor_get(&_image_ec, &hot_x, &hot_y);
   wl_resource_set_implementation(c->resource, &_cursor_interface, c,
                                  _e_comp_wl_capture_cursor_destroy_cb);
   e_comp_wl_input_pointer_xy_get(&mx, &my);
   _e_comp_wl_capture_cursor_update(c, mx, my);
}
