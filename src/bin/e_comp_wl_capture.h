#ifndef E_COMP_WL_CAPTURE_H
#define E_COMP_WL_CAPTURE_H

/* What the sessions of ext_image_copy_capture_v1 capture: a source is made by
 * a factory (the output one is e_comp_wl_capture_output.c) and implements
 * these functions for a session to call. All of them run in the main loop.
 * The source of a cursor session's images is made by e_comp_wl_capture_cursor.c
 * without a resource: it is a source of its own, not something a client
 * names. */
typedef struct _E_Comp_Wl_Capture_Source E_Comp_Wl_Capture_Source;

typedef enum
{
   E_COMP_WL_CAPTURE_RENDER_FAILED,
   E_COMP_WL_CAPTURE_RENDER_DONE,
   /* The source has no content to write now, and has started to make some:
    * it tells of it with e_comp_wl_capture_source_damage(), which then
    * sends the frame. */
   E_COMP_WL_CAPTURE_RENDER_LATER
} E_Comp_Wl_Capture_Render;

typedef struct
{
   /* The size of a frame, in pixels. 0x0 while there is nothing to show. */
   void      (*size_get)(void *impl, int *w, int *h);
   /* Write the current content, rows of w * 4 bytes at stride, premultiplied
    * ARGB8888 in native order. Only the rectangles of damage need writing.
    * FAILED: the frame fails with reason unknown. It runs with the memory
    * of a client in reach, and must not make a frame of another session
    * go through here: a change it makes is reported to
    * e_comp_wl_capture_source_damage() and sent once it returns. */
   E_Comp_Wl_Capture_Render (*render)(void *impl, void *pixels, int stride,
                                      const Eina_Rectangle *damage, unsigned int count);
   /* Where the source is on the canvas, in canvas pixels, for a cursor session
    * to tell where the pointer is on it. size_get() is what that area is in
    * pixels of the source. EINA_FALSE while the source is nowhere (a window
    * that is not shown), and for what is not a place at all. */
   Eina_Bool (*area_get)(void *impl, Eina_Rectangle *area);
   /* A frame is wanted (EINA_TRUE) or no frame is pending any more. While
    * none is wanted the output and window sources draw nothing and allocate
    * nothing for a change: they keep where things changed in a box of their
    * own and tell the sessions of it when a frame is wanted again. The
    * cursor image source reports each new cursor image as it comes. */
   void      (*wanted_set)(void *impl, Eina_Bool wanted);
   void      (*free)(void *impl);
} E_Comp_Wl_Capture_Source_Funcs;

/* Makes the ext_image_capture_source_v1 of id on client; impl is freed with
 * funcs->free when the resource and every session made from it have gone.
 * formats lists wl_shm formats, the preferred first. Returns NULL, after
 * freeing impl, when the resource cannot be made. */
EINTERN E_Comp_Wl_Capture_Source *
e_comp_wl_capture_source_add(struct wl_client *client, uint32_t id,
                             const E_Comp_Wl_Capture_Source_Funcs *funcs, void *impl,
                             const uint32_t *formats, unsigned int format_count);
/* The same, for a source no client names: it is the creator's, with one
 * reference, which it drops with e_comp_wl_capture_source_unref() once it has
 * made its sessions. Returns NULL, after freeing impl, when it cannot be
 * made. */
EINTERN E_Comp_Wl_Capture_Source *
e_comp_wl_capture_source_new(const E_Comp_Wl_Capture_Source_Funcs *funcs, void *impl,
                             const uint32_t *formats, unsigned int format_count);
/* What keeps the source, and so impl, for as long as it is taken. */
EINTERN void e_comp_wl_capture_source_ref(E_Comp_Wl_Capture_Source *source);
EINTERN void e_comp_wl_capture_source_unref(E_Comp_Wl_Capture_Source *source);
/* Makes the ext_image_copy_capture_session_v1 of id on client, of version, as
 * create_session does. */
EINTERN void e_comp_wl_capture_session_add(struct wl_client *client, uint32_t version,
                                           uint32_t id, E_Comp_Wl_Capture_Source *source);
/* Where source is on the canvas and its size in its own pixels, for the
 * pointer to be placed on it. EINA_FALSE when it is not anywhere, which a
 * stopped source never is. */
EINTERN Eina_Bool e_comp_wl_capture_source_area_get(E_Comp_Wl_Capture_Source *source,
                                                    Eina_Rectangle *area, int *w, int *h);
/* The area of source changed, or it came to be shown or hidden. */
EINTERN void e_comp_wl_capture_source_area_changed(E_Comp_Wl_Capture_Source *source);
/* The content changed in rect (NULL: everywhere) at time, in seconds of
 * ecore_time_get(). A frame that waits for a change is rendered, and sent,
 * before this returns, with this rectangle as its damage: a source with
 * several rectangles to tell of gives their bounding box. Called from
 * render(), it only keeps the damage for the frame that follows. */
EINTERN void e_comp_wl_capture_source_damage(E_Comp_Wl_Capture_Source *source,
                                             const Eina_Rectangle *rect, double time);
/* size_get() answers something new: sessions get new constraints. */
EINTERN void e_comp_wl_capture_source_resized(E_Comp_Wl_Capture_Source *source);
/* The thing captured is gone: sessions are sent stopped, for good. */
EINTERN void e_comp_wl_capture_source_stopped(E_Comp_Wl_Capture_Source *source);

/* DRM_FORMAT_XRGB8888, DRM_FORMAT_ARGB8888 and DRM_FORMAT_MOD_LINEAR, of
 * drm_fourcc.h, which the build does not need otherwise. */
#define E_COMP_WL_CAPTURE_DRM_XRGB8888 0x34325258
#define E_COMP_WL_CAPTURE_DRM_ARGB8888 0x34325241
#define E_COMP_WL_CAPTURE_DRM_MOD_LINEAR 0

/* What render() of a source does to write a frame from pixels it has. Copies
 * the rows of damage, clipped to w x h, from rows of 32 bits pixels at
 * src_stride to pixels at stride, with alpha or-ed in each: 0xff000000 for
 * a source that has none of its own (XRGB), 0 for one that has. */
EINTERN void e_comp_wl_capture_rows_copy(void *pixels, int stride, const unsigned char *src,
                                         int src_stride, uint32_t alpha, int w, int h,
                                         const Eina_Rectangle *damage, unsigned int count);

/* A linear plane of a dmabuf of 32 bits pixels: its file descriptor, where
 * its first row is, its stride and how many rows the buffer has. */
typedef struct
{
   int fd;
   unsigned int offset, stride;
   int h;
} E_Comp_Wl_Capture_Plane;

/* The same, from the pixels of plane that start at x, y in it, read as the
 * GPU is done with them. EINA_FALSE when they cannot be read. */
EINTERN Eina_Bool e_comp_wl_capture_dmabuf_rows_copy(const E_Comp_Wl_Capture_Plane *plane,
                                                     int x, int y, void *pixels, int stride,
                                                     uint32_t alpha, int w, int h,
                                                     const Eina_Rectangle *damage,
                                                     unsigned int count);

/* Creates ext_image_copy_capture_manager_v1 and the source factories. */
EINTERN Eina_Bool e_comp_wl_capture_init(void);
EINTERN void      e_comp_wl_capture_shutdown(void);

/* Cursor sessions, and the source of their images. The pointer moved to x, y
 * in canvas pixels. */
EINTERN void e_comp_wl_capture_cursor_moved(int x, int y);
/* What the seat shows as a cursor may have changed: another surface, or none,
 * or another hotspot. */
EINTERN void e_comp_wl_capture_cursor_changed(void);
/* The surface of ec, a client's cursor, was committed with new content. */
EINTERN void e_comp_wl_capture_cursor_committed(E_Client *ec);
/* Makes the cursor session of id on client, of version, for the pointer over
 * source. */
EINTERN void e_comp_wl_capture_cursor_session_add(struct wl_client *client, uint32_t version,
                                                  uint32_t id, E_Comp_Wl_Capture_Source *source);
/* source moved, or was shown or hidden, under the pointer: the cursors over
 * it are placed again. */
EINTERN void e_comp_wl_capture_cursor_source_moved(E_Comp_Wl_Capture_Source *source);
/* source was stopped: the cursors over it leave it. */
EINTERN void e_comp_wl_capture_cursor_source_stopped(E_Comp_Wl_Capture_Source *source);

/* The factory of the sources that are an output, and what ends them. */
EINTERN Eina_Bool e_comp_wl_capture_output_init(void);
EINTERN void e_comp_wl_capture_output_shutdown(void);
/* output was taken out of the outputs of E: the sources of it are stopped. */
EINTERN void e_comp_wl_capture_output_removed(E_Comp_Wl_Output *output);

/* The factory of the sources that are a toplevel. */
EINTERN Eina_Bool e_comp_wl_capture_window_init(void);
EINTERN void e_comp_wl_capture_window_shutdown(void);
/* The toplevel list closed the handle of ec, which is about to unmap or go:
 * the sources of it are stopped. */
EINTERN void e_comp_wl_capture_window_closed(E_Client *ec);
/* A subsurface was made, or went, under parent, which is a toplevel or a
 * subsurface itself: the sources of the toplevel that holds it follow. */
EINTERN void e_comp_wl_capture_window_subsurfaces_changed(E_Client *parent);

#endif
