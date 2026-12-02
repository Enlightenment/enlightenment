#ifdef E_TYPEDEFS

typedef struct _E_Comp_Canvas_Frame E_Comp_Canvas_Frame;
typedef struct _E_Comp_Canvas_Frame_Listener E_Comp_Canvas_Frame_Listener;
typedef void (*E_Comp_Canvas_Frame_Cb)(void *data, const E_Comp_Canvas_Frame *frame);

#else
#ifndef E_COMP_CANVAS_H
#define E_COMP_CANVAS_H

extern E_API int E_EVENT_COMPOSITOR_UPDATE;

E_API Eina_Bool e_comp_canvas_init(int w, int h);
EINTERN void e_comp_canvas_clear(void);
E_API void e_comp_canvas_resize(int w, int h);
E_API void e_comp_all_freeze(void);
E_API void e_comp_all_thaw(void);
E_API E_Zone * e_comp_zone_xy_get(Evas_Coord x, Evas_Coord y);
E_API E_Zone * e_comp_zone_number_get(int num);
E_API E_Zone * e_comp_zone_id_get(int id);
E_API void e_comp_canvas_zone_restarted(E_Zone *zone);
E_API void e_comp_canvas_zone_update(E_Zone *zone);
E_API void e_comp_canvas_update(void);
E_API void e_comp_canvas_fake_layers_init(void);
E_API void e_comp_canvas_fps_toggle(void);
E_API E_Layer e_comp_canvas_layer_map_to(unsigned int layer);
E_API unsigned int e_comp_canvas_layer_map(E_Layer layer);
E_API unsigned int e_comp_canvas_client_layer_map(E_Layer layer);
E_API E_Layer e_comp_canvas_client_layer_map_nearest(int layer);
E_API void e_comp_canvas_keys_grab(void);
E_API void e_comp_canvas_keys_ungrab(void);
E_API void e_comp_canvas_feed_mouse_up(unsigned int activate_time);
E_API void e_comp_canvas_notidle(void);
E_API Evas_Object *e_comp_canvas_event_grabber_add(void);
E_API void e_comp_fps_update(void);

EINTERN void e_comp_canvas_intercept(void);

/* Frames out: tell a module each time the compositor has rendered.
 *
 * cb runs once per zone per rendered frame, from the canvas render-post,
 * for every zone that has damage in that frame. Nothing is delivered while
 * the canvas is not rendered: a compositor with nothing to draw, X11
 * unredirected fullscreen (nocomp), blanking or manual rendering, suspend.
 * A session with no listener pays nothing per frame. Listeners are called
 * in the order they were added. A listener may add or delete listeners,
 * itself included, from inside cb; a listener deleted that way is not
 * called again, not even later in the same frame, and one added that way
 * may or may not be called for the frame in progress.
 *
 * The frame and everything reached through it belong to E and are valid
 * only inside cb. Do not draw, move or resize anything from cb: the canvas
 * is still in its render-post.
 *
 * Returns NULL if cb is NULL or there is no canvas. data is handed to cb
 * unchanged and never written through.
 */
E_API E_Comp_Canvas_Frame_Listener *e_comp_canvas_frame_listener_add(E_Comp_Canvas_Frame_Cb cb, const void *data);
E_API void e_comp_canvas_frame_listener_del(E_Comp_Canvas_Frame_Listener *listener);

/* The zone this frame is of. */
E_API E_Zone *e_comp_canvas_frame_zone_get(const E_Comp_Canvas_Frame *frame);

/* The rectangles the render touched in this zone, clipped to it and
 * relative to its top-left corner: an array of *count entries, never empty,
 * owned by E and reused by the next frame. count may be NULL.
 *
 * What a frame reports is what the engine says it redrew. The buffer
 * engine redraws its whole canvas every frame, so on the headless backend
 * the damage is currently the whole zone each time; do not rely on that,
 * or on its being tighter elsewhere. */
E_API const Eina_Rectangle *e_comp_canvas_frame_damage_get(const E_Comp_Canvas_Frame *frame, unsigned int *count);

/* The pixels of the zone, for a canvas the CPU renders into memory E can
 * read: today only the buffer engine of the headless wl_buffer backend.
 * Returns EINA_FALSE, and writes nothing, on every other engine (X11
 * software and GL, wl_drm, ...), when the buffer is not one of the
 * engine's 32-bit ARGB and RGB depths, and when the zone is not inside the
 * canvas. It does not render.
 *
 * On success *pixels points at the zone's top-left pixel, *w and *h are
 * the zone's size in pixels and *stride is the distance between two rows
 * in bytes, which is the canvas's, not the zone's. Pixels are 32 bits,
 * 0xAARRGGBB in native byte order, premultiplied. The canvas is opaque
 * (the engine's RGB32 depth), so the alpha byte carries no information:
 * ignore it. The memory is E's and is rewritten by the next render: read
 * it inside cb. Any argument may be NULL.
 */
E_API Eina_Bool e_comp_canvas_frame_pixels_get(const E_Comp_Canvas_Frame *frame, const void **pixels,
                                               int *w, int *h, int *stride);

/* the following functions are used for adjusting root window coordinates
 * to/from canvas coordinates.
 * this ensures correct positioning when running E as a nested compositor
 *
 * - use the "adjust" functions to go root->canvas
 * - use the "unadjust" functions to go canvas->root
 */
static inline int
e_comp_canvas_x_root_unadjust(int x)
{
   int cx;

   ecore_evas_geometry_get(e_comp->ee, &cx, NULL, NULL, NULL);
   return x + cx;
}

static inline int
e_comp_canvas_y_root_unadjust(int y)
{
   int cy;

   ecore_evas_geometry_get(e_comp->ee, NULL, &cy, NULL, NULL);
   return y + cy;
}

static inline int
e_comp_canvas_x_root_adjust(int x)
{
   int cx;

   ecore_evas_geometry_get(e_comp->ee, &cx, NULL, NULL, NULL);
   return x - cx;
}

static inline int
e_comp_canvas_y_root_adjust(int y)
{
   int cy;

   ecore_evas_geometry_get(e_comp->ee, NULL, &cy, NULL, NULL);
   return y - cy;
}

#endif
#endif
