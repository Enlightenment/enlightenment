#ifdef E_TYPEDEFS

typedef struct _E_Comp_Canvas_Frame E_Comp_Canvas_Frame;
typedef struct _E_Comp_Canvas_Frame_Dmabuf E_Comp_Canvas_Frame_Dmabuf;
typedef struct _E_Comp_Canvas_Frame_Hold E_Comp_Canvas_Frame_Hold;
typedef struct _E_Comp_Canvas_Frame_Listener E_Comp_Canvas_Frame_Listener;
typedef void (*E_Comp_Canvas_Frame_Cb)(void *data, const E_Comp_Canvas_Frame *frame);

#else
#ifndef E_COMP_CANVAS_H
#define E_COMP_CANVAS_H

extern E_API int E_EVENT_COMPOSITOR_UPDATE;

/* The ecore_evas data key under which a backend says, with any non-NULL value,
 * that its canvas is a GL one that gives its frames (ecore_evas_gl_drm_frame_*),
 * so that frame listeners can be given them: the offscreen canvas of the
 * headless wl_buffer backend, made with ecore_evas_gl_drm_offscreen_new(), and
 * the canvas of a DRM device of wl_drm, made with ecore_evas_gl_drm_new(),
 * which gives them while it is not rotated. */
#define E_COMP_CANVAS_GL_OFFSCREEN "e_comp_canvas_gl_offscreen"
/* Set, with any non-NULL value, by the backend whose canvas is that of a DRM
 * device (ecore_evas_gl_drm_new()), which the engine asks for its render node
 * and logs an error if it is any other canvas. */
#define E_COMP_CANVAS_GL_DEVICE "e_comp_canvas_gl_device"

E_API Eina_Bool e_comp_canvas_init(int w, int h);
/* A canvas of w x h pixels that draws with GL with no display
 * (ecore_evas_gl_drm_offscreen_new(), linear frames): on the render node of
 * the GPU of the main canvas when that is a DRM device, which is the only node
 * the engine accepts beside it, and otherwise on the first DRM render node that
 * can. NULL when no node can, and when E is built against an EFL without it.
 * The frame callbacks are the caller's to set. */
E_API Ecore_Evas *e_comp_canvas_gl_offscreen_new(int w, int h);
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
 * only inside cb, on every engine: a consumer that needs the pixels later
 * copies them out. That is what lets E give a GL frame back to the GPU
 * canvas, exactly once, as soon as the last listener has seen it, whichever
 * the listeners do. Do not draw, move or resize anything from cb: the
 * canvas is still in its render-post.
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
 * The damage is relative to the frame the listener was told of before for
 * this zone, so that a consumer that keeps a copy of the zone and updates
 * only the damaged rectangles keeps it right: for the first frame a
 * listener is told of in a zone it covers all of the zone that is on the
 * canvas, whenever the listener was added, and so does the frame that
 * follows a zone being added, removed, moved, resized or renumbered, in
 * every zone, and the one that follows a GL canvas that could not render or
 * was resized. It may cover more than changed, up to the whole zone each
 * time, as the buffer engine of an EFL before 1.30 does: do not rely on its
 * being tighter. */
E_API const Eina_Rectangle *e_comp_canvas_frame_damage_get(const E_Comp_Canvas_Frame *frame, unsigned int *count);

/* The pixels of the zone, for a canvas the CPU renders into memory E can
 * read: today only the buffer engine of the headless wl_buffer backend.
 * Returns EINA_FALSE, and writes nothing, on every other engine (X11
 * software and GL, wl_drm, and the GL canvas of the headless backend, which
 * e_comp_canvas_frame_dmabuf_get() reads), when the buffer is not one of the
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

/* How a frame of a GL canvas is laid out as a dmabuf, as
 * ecore_evas_gl_drm_frame_dmabuf_get() gives it for the whole canvas, and
 * where the zone of the frame is in it. */
struct _E_Comp_Canvas_Frame_Dmabuf
{
   uint64_t modifier; /* the DRM format modifier of every plane, as the buffer has it:
                       * not always linear, and DRM_FORMAT_MOD_INVALID when the
                       * driver does not say */
   uint64_t buffer_id; /* names the buffer, never zero: see below */
   int fd[4]; /* the descriptor of each plane, -1 for those past plane_count */
   unsigned int stride[4]; /* the bytes between two rows of each plane */
   unsigned int offset[4]; /* the bytes from the start of the dmabuf to each plane */
   unsigned int format; /* a DRM fourcc, XRGB8888 */
   int w, h; /* the canvas, in pixels */
   Eina_Rectangle zone; /* the zone of the frame inside the canvas, in pixels */
   unsigned int plane_count;
};

/* The frame of a canvas the GPU draws, as a dmabuf: the GL canvas that the
 * headless wl_buffer backend makes when the compositor engine is GL, and the
 * canvas of the DRM device of wl_drm while it is not rotated, when EFL has
 * ecore_evas_gl_drm_offscreen_new() and, for the device, a canvas that gives
 * frames (EFL 1.30, not released yet; configure detects both). Returns
 * EINA_FALSE, and writes nothing, on every other engine (including the buffer
 * engine, which e_comp_canvas_frame_pixels_get() reads), on a rotated device
 * canvas, when E is built against an EFL without it, when the zone is not
 * inside the canvas, and when the buffer cannot be exported.
 *
 * The buffer holds the whole canvas; zone says where the zone of the frame
 * is in it. Pixels are XRGB8888, so the alpha byte carries no information.
 *
 * The frames of the headless canvas are linear, a single plane, so that they
 * can be mapped and read row by row. Those of a device are in the layout the
 * scanout buffer has: modifier says which, it may be tiled or compressed, may
 * be DRM_FORMAT_MOD_INVALID, and may have several planes. A consumer that
 * maps the frames checks for linear and a single plane and refuses the rest;
 * one that imports them gives the modifier to the importer, or none when it is
 * DRM_FORMAT_MOD_INVALID.
 *
 * Each call makes new descriptors, which the caller closes, plane_count of
 * them. They stay valid after cb returns, but the buffer is only the frame
 * inside cb: E gives it back to the canvas then, which draws in it again.
 * Read it inside cb, or copy it, or keep the frame with
 * e_comp_canvas_frame_hold(). The GPU may still be drawing when cb runs
 * and no fence goes with the frame: a consumer that maps the dmabuf brackets
 * each read with DMA_BUF_IOCTL_SYNC of <linux/dma-buf.h>, start and end,
 * which waits for it. Exporting is not free: ask once per frame and zone.
 *
 * The canvas draws in a few buffers in turn (four with Mesa). buffer_id is
 * the same for the same buffer and is never used for another one, so a
 * consumer that imports the frames keeps each import under it and reuses it,
 * instead of importing every frame. It stops meaning anything when the
 * buffer is destroyed, which happens when the canvas is resized or freed.
 * EFL tells its consumer then; E does not hand that on, as no module keeps
 * imports yet. One that does needs that notification to drop an import whose
 * buffer is gone, and it is what is missing here; until then an import left
 * behind is only wasted memory, since an id never comes back. */
E_API Eina_Bool e_comp_canvas_frame_dmabuf_get(const E_Comp_Canvas_Frame *frame, E_Comp_Canvas_Frame_Dmabuf *dmabuf);

/* Reads w x h pixels at x, y of the zone of a frame of the GL canvas that
 * e_comp_canvas_frame_dmabuf_get() serves, with the GPU, into pixels: rows
 * stride bytes apart (at least w * 4), each pixel 0xAARRGGBB with an alpha
 * of 0xff, as ecore_evas_gl_drm_frame_pixels_read() says. x and y are
 * relative to the zone. Returns EINA_FALSE, and writes nothing, where there
 * is no such frame, when E is built against an EFL without it, and when the
 * rectangle is not inside the zone or the zone not inside the canvas. Unlike
 * a mapping of the dmabuf it is fast, whatever the GPU. */
EINTERN Eina_Bool e_comp_canvas_frame_pixels_read(const E_Comp_Canvas_Frame *frame, int x, int y,
                                                  int w, int h, void *pixels, int stride);

/* Keeps the buffer of a frame of a GL canvas as that frame after cb returns,
 * for a consumer that hands the dmabuf of e_comp_canvas_frame_dmabuf_get()
 * to something that reads it later, as an import into another device does.
 * The canvas does not draw in a buffer that is held.
 *
 * Call it inside cb. It returns NULL where the frame has no buffer to keep:
 * on every canvas but the one e_comp_canvas_frame_dmabuf_get() serves. Each
 * hold is ended once with e_comp_canvas_frame_release(), from the main
 * loop, inside cb or at any time after, also after the listener was deleted
 * and after the canvas was resized. The zones of a canvas share its buffer:
 * the frames of one render hold the same one, and it goes back to the canvas
 * when the last hold on it ends.
 *
 * The canvas has few buffers (four with Mesa) and stops rendering while all
 * of them are held, with nothing to tell its holders: what changes meanwhile
 * is drawn, in one frame, when one comes back. Hold a frame for as long as it
 * is being read. A consumer that keeps a frame for what it shows of it, the
 * output sources of capture, which show the last render on a canvas of their
 * own, is safe only because all of them hold the one buffer, the newest: each
 * moves to the buffer of every render the listener is told of, whatever its
 * zone, since a buffer holds the whole canvas, and lets go of the one before.
 * A consumer that held the buffer of the last frame of its own zone would hold
 * one buffer for each zone that stays idle. */
E_API E_Comp_Canvas_Frame_Hold *e_comp_canvas_frame_hold(const E_Comp_Canvas_Frame *frame);
E_API void e_comp_canvas_frame_release(E_Comp_Canvas_Frame_Hold *hold);
/* How many buffers of the canvas are held, for the tests of the contract above:
 * one hold covers the frames of a render. */
E_API unsigned int e_comp_canvas_frame_holds_get(void);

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
