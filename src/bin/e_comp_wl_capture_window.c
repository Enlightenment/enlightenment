/* ext_foreign_toplevel_image_capture_source_manager_v1: a toplevel as a
 * source of ext_image_copy_capture_v1, drawn from the buffers its client
 * committed, whatever the main canvas shows of it: below another window,
 * minimized or on a desktop that is not shown. The client area alone, with
 * no border E draws around it, in the size of the surface in buffer pixels.
 *
 * The source draws on a canvas of its own (e_comp_wl_capture_canvas.h), on
 * which a mirror object of each surface of the window shows what its pixmap
 * holds: the toplevel's and, in E_Client.comp_data->sub.list order, those of
 * its subsurfaces, placed, stacked and sized in the units of the toplevel's
 * buffer pixels. The frame is as big as the toplevel's surface and cuts
 * what lies beyond it. Popups are windows of their own and are not in it.
 * The source does not hold the client: the toplevel list closes the handle
 * of a toplevel when it unmaps or is deleted, and tells
 * e_comp_wl_capture_window_closed() before the E_Client goes, which stops
 * the source. Until then the client is valid. A subsurface can go while the
 * source lives: E_CLIENT_HOOK_DEL drops its surface from the tree.
 *
 * A commit is told to the sessions once the update job of the compositor
 * has run for it: the pixmap then holds the buffer, and the mirror is
 * flagged to be drawn from it. That is the "dirty" of the window. What the
 * commit damaged is kept until then, so that a frame never shows the buffer
 * before, and a frame asked for in between waits for it. The update job is
 * queued by the damage whatever the visibility of the window, so a window
 * that is under another, minimized or on a desktop that is not shown is
 * told of as one that is shown. Until a frame is wanted the source only keeps
 * the box of what the commits damaged and notes that the tree is stale: both
 * are dealt with when a frame is wanted, once no commit waits for the update
 * job. */
#define E_COMP_WL
#include "e.h"
#include "e_comp_wl_capture.h"
#include "e_comp_wl_capture_canvas.h"
#include "e_comp_wl_toplevel_list.h"
#include "ext-image-capture-source-v1-server-protocol.h"

typedef struct _Window_Source Window_Source;

/* A surface of the tree: the toplevel's or a subsurface's. Nodes follow the
 * tree whether or not a frame is wanted, as what changes while none is
 * must be told of. */
typedef struct
{
   Window_Source *ws;
   E_Client *ec;
   /* Made when a frame is wanted and the surface has a buffer to show. */
   Evas_Object *mirror;
   /* Where the surface is, in pixels of the toplevel's buffer, as last
    * worked out. */
   Eina_Rectangle rect;
} Surface_Node;

struct _Window_Source
{
   E_Comp_Wl_Capture_Source *source;
   /* The toplevel. NULL once it is closed. */
   E_Client *ec;
   /* The surfaces of the tree, the lowest first, the toplevel's the first. */
   Eina_List *nodes;
   /* Brings the nodes to the tree once the commit that changed it has been
    * applied to all of it. */
   Ecore_Job *job;
   /* Made when a frame is first wanted. */
   E_Comp_Wl_Capture_Canvas *canvas;
   /* The size of the toplevel's surface in buffer pixels, as last told to the
    * sessions. */
   int w, h;
   /* What the commits made since the sessions were last told changed, in
    * those pixels, as a bounding box, and when the last of them was. While
    * no frame is wanted this is all that a commit costs. */
   Eina_Rectangle damage;
   double damage_time;
   Eina_Bool damaged;
   /* A canvas was tried for and could not be made: said once. */
   Eina_Bool canvas_failed;
   /* A frame is wanted: the mirrors are shown, and drawn from every commit,
    * only then. */
   Eina_Bool wanted;
};

static struct wl_global *_global = NULL;
static E_Client_Hook *_hook_del = NULL;
static Eina_List *_handlers = NULL;
static Eina_List *_window_sources = NULL;

static void _e_comp_wl_capture_window_area_watch(Window_Source *ws, Eina_Bool watch);
static void _e_comp_wl_capture_window_canvas_told(Window_Source *ws);
static void _e_comp_wl_capture_window_damage_add(Window_Source *ws, int x, int y, int w, int h);
static void _e_comp_wl_capture_window_cb_damage(void *data, Evas_Object *obj, void *event);
static void _e_comp_wl_capture_window_cb_dirty(void *data, Evas_Object *obj, void *event);
static void _e_comp_wl_capture_window_cb_surface_changed(void *data, Evas *evas, Evas_Object *obj,
                                                         void *event);

/* The size of the surface of ec in the pixels of the toplevel's buffer: the
 * toplevel's buffer scale is the unit, whatever the scale of the surface's
 * own buffer, its viewport or its transform. */
static void
_e_comp_wl_capture_window_size_of(const Window_Source *ws, const E_Client *ec, int *w, int *h)
{
   int scale = ws->ec->comp_data->buffer_scale;
   int client_scale = e_comp_wl_client_scale_get(ec);

   *w = (ec->comp_data->surface_w / client_scale) * scale;
   *h = (ec->comp_data->surface_h / client_scale) * scale;
}

static void
_e_comp_wl_capture_window_rect_get(const Window_Source *ws, const E_Client *ec,
                                   Eina_Rectangle *rect)
{
   int scale = ws->ec->comp_data->buffer_scale;
   const E_Client *c;
   int x = 0, y = 0;

   for (c = ec; c != ws->ec; c = c->comp_data->sub.data->parent)
     {
        x += c->comp_data->sub.data->position.x;
        y += c->comp_data->sub.data->position.y;
     }
   rect->x = x * scale;
   rect->y = y * scale;
   _e_comp_wl_capture_window_size_of(ws, ec, &rect->w, &rect->h);
}

/* The subsurfaces of ec, the lowest first as the screen stacks them: E
 * changes sub.list when place_above or place_below is requested and the
 * frames only when the parent commits, and a frame shows the commit. Any
 * the frames do not tell of (another layer) follow in sub.list order. */
static Eina_List *
_e_comp_wl_capture_window_children_get(E_Client *ec)
{
   Eina_List *children = NULL, *stacked = NULL, *l;
   Evas_Object *o;
   E_Client *sec;

   EINA_LIST_FOREACH(ec->comp_data->sub.list, l, sec)
     if (!e_object_is_del(E_OBJECT(sec))) children = eina_list_append(children, sec);
   for (o = evas_object_above_get(ec->frame); o && children; o = evas_object_above_get(o))
     {
        EINA_LIST_FOREACH(children, l, sec)
          {
             if (sec->frame != o) continue;
             stacked = eina_list_append(stacked, sec);
             children = eina_list_remove_list(children, l);
             break;
          }
     }
   return eina_list_merge(stacked, children);
}

/* The surfaces of ec and of what hangs on it, the lowest first. */
static Eina_List *
_e_comp_wl_capture_window_tree_collect(Eina_List *tree, E_Client *ec)
{
   Eina_List *children, *l;
   E_Client *sec;

   tree = eina_list_append(tree, ec);
   children = _e_comp_wl_capture_window_children_get(ec);
   EINA_LIST_FOREACH(children, l, sec)
     tree = _e_comp_wl_capture_window_tree_collect(tree, sec);
   eina_list_free(children);
   return tree;
}

static Surface_Node *
_e_comp_wl_capture_window_node_add(Window_Source *ws, E_Client *ec)
{
   Surface_Node *node = E_NEW(Surface_Node, 1);

   if (!node) return NULL;
   node->ws = ws;
   node->ec = ec;
   evas_object_smart_callback_add(ec->frame, "damage", _e_comp_wl_capture_window_cb_damage, node);
   evas_object_smart_callback_add(ec->frame, "dirty", _e_comp_wl_capture_window_cb_dirty, node);
   if (ec != ws->ec)
     {
        evas_object_event_callback_add(ec->frame, EVAS_CALLBACK_MOVE,
                                       _e_comp_wl_capture_window_cb_surface_changed, node);
        evas_object_event_callback_add(ec->frame, EVAS_CALLBACK_RESIZE,
                                       _e_comp_wl_capture_window_cb_surface_changed, node);
        evas_object_event_callback_add(ec->frame, EVAS_CALLBACK_RESTACK,
                                       _e_comp_wl_capture_window_cb_surface_changed, node);
     }
   /* A surface that unmapped and mapped again was left unredirected by the
    * update job that found no buffer for it, and no commit makes the update
    * job run for it: its pixmap would never hold a buffer the mirror can
    * draw. Redirecting puts it back on the list of updates when it has some
    * pending, and damages all of it when it has none. */
   if (ec->redirected) e_comp_object_redirected_set(ec->frame, EINA_TRUE);
   return node;
}

static void
_e_comp_wl_capture_window_mirror_free(Surface_Node *node)
{
   E_FREE_FUNC(node->mirror, evas_object_del);
}

static void
_e_comp_wl_capture_window_node_del(Surface_Node *node)
{
   evas_object_smart_callback_del_full(node->ec->frame, "damage",
                                       _e_comp_wl_capture_window_cb_damage, node);
   evas_object_smart_callback_del_full(node->ec->frame, "dirty",
                                       _e_comp_wl_capture_window_cb_dirty, node);
   if (node->ec != node->ws->ec)
     {
        evas_object_event_callback_del_full(node->ec->frame, EVAS_CALLBACK_MOVE,
                                            _e_comp_wl_capture_window_cb_surface_changed, node);
        evas_object_event_callback_del_full(node->ec->frame, EVAS_CALLBACK_RESIZE,
                                            _e_comp_wl_capture_window_cb_surface_changed, node);
        evas_object_event_callback_del_full(node->ec->frame, EVAS_CALLBACK_RESTACK,
                                            _e_comp_wl_capture_window_cb_surface_changed, node);
     }
   _e_comp_wl_capture_window_mirror_free(node);
   free(node);
}

static void
_e_comp_wl_capture_window_damage_rect_add(Window_Source *ws, const Eina_Rectangle *rect)
{
   if ((rect->w <= 0) || (rect->h <= 0)) return;
   _e_comp_wl_capture_window_damage_add(ws, rect->x, rect->y, rect->w, rect->h);
}

/* Makes the mirror of a surface that has a buffer to show: NULL while it has
 * none. */
static Evas_Object *
_e_comp_wl_capture_window_mirror_make(Surface_Node *node)
{
   Evas *evas = e_comp_wl_capture_canvas_evas_get(node->ws->canvas);
   Evas_Object *mirror = e_comp_object_util_mirror_add_on(node->ec->frame, evas);

   if (!mirror) return NULL;
   evas_object_pass_events_set(mirror, EINA_TRUE);
   return mirror;
}

static Surface_Node *
_e_comp_wl_capture_window_node_find(const Eina_List *nodes, const E_Client *ec)
{
   Surface_Node *node;
   const Eina_List *l;

   EINA_LIST_FOREACH(nodes, l, node)
     if (node->ec == ec) return node;
   return NULL;
}

/* Makes the nodes, and the objects of the canvas, match the tree of the
 * toplevel: where each surface is, what covers what, and the mirrors shown
 * while a frame is wanted. What changed on the way is added to the damage,
 * and is not told to the sessions here. EINA_FALSE when the mirror of the
 * toplevel cannot be made. */
static Eina_Bool
_e_comp_wl_capture_window_tree_sync(Window_Source *ws)
{
   Eina_List *tree, *old = ws->nodes, *nodes = NULL, *l;
   Surface_Node *node, *below = NULL;
   Eina_Rectangle rect;
   E_Client *ec;
   int index = 0;

   tree = _e_comp_wl_capture_window_tree_collect(NULL, ws->ec);
   EINA_LIST_FOREACH(tree, l, ec)
     {
        Eina_Bool known;

        node = _e_comp_wl_capture_window_node_find(old, ec);
        known = !!node;
        if (!node) node = _e_comp_wl_capture_window_node_add(ws, ec);
        if (!node) continue;
        _e_comp_wl_capture_window_rect_get(ws, ec, &rect);
        if ((!known) || (rect.x != node->rect.x) || (rect.y != node->rect.y) ||
            (rect.w != node->rect.w) || (rect.h != node->rect.h) ||
            (eina_list_data_get(eina_list_nth_list(old, index)) != node))
          {
             _e_comp_wl_capture_window_damage_rect_add(ws, &node->rect);
             _e_comp_wl_capture_window_damage_rect_add(ws, &rect);
          }
        node->rect = rect;
        nodes = eina_list_append(nodes, node);
        index++;
     }
   eina_list_free(tree);
   EINA_LIST_FOREACH(old, l, node)
     {
        if (eina_list_data_find(nodes, node)) continue;
        _e_comp_wl_capture_window_damage_rect_add(ws, &node->rect);
        _e_comp_wl_capture_window_node_del(node);
     }
   eina_list_free(old);
   ws->nodes = nodes;

   if (!ws->canvas) return EINA_TRUE;
   EINA_LIST_FOREACH(nodes, l, node)
     {
        if (!ws->wanted)
          {
             if (node->mirror) evas_object_hide(node->mirror);
             continue;
          }
        if ((!node->mirror) && (!(node->mirror = _e_comp_wl_capture_window_mirror_make(node))))
          {
             if (node->ec == ws->ec) return EINA_FALSE;
             continue;
          }
        evas_object_geometry_set(node->mirror, node->rect.x, node->rect.y, node->rect.w,
                                 node->rect.h);
        if (below) evas_object_stack_above(node->mirror, below->mirror);
        else evas_object_lower(node->mirror);
        evas_object_show(node->mirror);
        below = node;
     }
   return EINA_TRUE;
}

static void
_e_comp_wl_capture_window_damage_add(Window_Source *ws, int x, int y, int w, int h)
{
   ws->damage_time = ecore_loop_time_get();
   if (!ws->damaged)
     {
        EINA_RECTANGLE_SET(&ws->damage, x, y, w, h);
        ws->damaged = EINA_TRUE;
        return;
     }
   eina_rectangle_union(&ws->damage, &(Eina_Rectangle){ x, y, w, h });
}

/* Whether a surface of the tree has a commit that the update job of the
 * compositor has not applied to its pixmap yet: its "dirty" follows. */
static Eina_Bool
_e_comp_wl_capture_window_update_pending(const Window_Source *ws)
{
   const Surface_Node *node;
   const Eina_List *l;

   EINA_LIST_FOREACH(ws->nodes, l, node)
     if (e_comp_object_damage_exists(node->ec->frame)) return EINA_TRUE;
   return EINA_FALSE;
}

/* Tells the sessions of what was damaged, when a frame is wanted and what
 * the frame would show is applied: the "dirty" of a commit that is not
 * comes here again, and the frame must not show the buffer before. */
static void
_e_comp_wl_capture_window_damage_flush(Window_Source *ws)
{
   Eina_Rectangle box, source;

   if ((!ws->damaged) || (!ws->wanted) || _e_comp_wl_capture_window_update_pending(ws)) return;
   ws->damaged = EINA_FALSE;
   EINA_RECTANGLE_SET(&source, 0, 0, ws->w, ws->h);
   box = ws->damage;
   if (!eina_rectangle_intersection(&box, &source)) return;
   e_comp_wl_capture_source_damage(ws->source, &box, ws->damage_time);
}

static void
_e_comp_wl_capture_window_canvas_drop(Window_Source *ws)
{
   E_Comp_Wl_Capture_Canvas *canvas;
   Surface_Node *node;
   Eina_List *l;

   EINA_LIST_FOREACH(ws->nodes, l, node)
     _e_comp_wl_capture_window_mirror_free(node);
   if (!ws->canvas) return;
   canvas = ws->canvas;
   ws->canvas = NULL;
   _e_comp_wl_capture_window_canvas_told(ws);
   e_comp_wl_capture_canvas_free(canvas);
}

/* Has the sessions offered dmabuf buffers, when the main canvas is a GL
 * offscreen one (the headless backends): its device and modifiers are those of
 * the capture canvas, which is another GL offscreen canvas of the same
 * process on the same node, and does not exist until a frame is wanted, which
 * is after the sessions have their constraints. Any other main canvas (wl_drm,
 * wl_wl, wl_x11, software) cannot be asked, EFL logs an error if it is, and
 * offers none. */
static void
_e_comp_wl_capture_window_dmabuf_offer(Window_Source *ws)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   uint64_t *modifiers = NULL;
   unsigned int count = 0;
   dev_t device;

   if ((!e_comp->gl) || (!ecore_evas_data_get(e_comp->ee, E_COMP_CANVAS_GL_OFFSCREEN)) ||
       (!ecore_evas_gl_drm_node_get(e_comp->ee, &device)) ||
       (!ecore_evas_gl_drm_target_modifiers_get(e_comp->ee, DMABUF_FORMAT_XRGB8888, &modifiers,
                                                &count)))
     return;
   e_comp_wl_capture_source_dmabuf_set(ws->source, device, modifiers, count);
   free(modifiers);
#endif
}

/* The core draws dmabuf frames with the canvas: it is told of every change. */
static void
_e_comp_wl_capture_window_canvas_told(Window_Source *ws)
{
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   if (ws->source)
     e_comp_wl_capture_source_canvas_set(ws->source, ws->canvas ?
                                         e_comp_wl_capture_canvas_ee_get(ws->canvas) : NULL);
#else
   (void)ws;
#endif
}

/* The tree changed, or a surface of it did: brings the canvas to it, when a
 * frame is wanted. Otherwise nothing is done: wanting a frame brings the
 * canvas to the tree. */
static void
_e_comp_wl_capture_window_tree_update(Window_Source *ws)
{
   if (!ws->wanted) return;
   if (_e_comp_wl_capture_window_tree_sync(ws)) return;
   _e_comp_wl_capture_window_canvas_drop(ws);
   ws->canvas_failed = EINA_TRUE;
}

static void
_e_comp_wl_capture_window_cb_job(void *data)
{
   Window_Source *ws = data;

   ws->job = NULL;
   _e_comp_wl_capture_window_tree_update(ws);
   _e_comp_wl_capture_window_damage_flush(ws);
}

/* Moves, restacks and the coming and going of subsurfaces are applied by E
 * one surface at a time while it applies a commit, and a frame must not show
 * half of that: the tree is looked at once the loop has come back. */
static void
_e_comp_wl_capture_window_tree_changed(Window_Source *ws)
{
   if (!ws->wanted) return;
   if (!ws->job) ws->job = ecore_job_add(_e_comp_wl_capture_window_cb_job, ws);
}

static Eina_Bool
_e_comp_wl_capture_window_reshaped(const E_Client *ec)
{
   return (ec->comp_data->buffer_transform != WL_OUTPUT_TRANSFORM_NORMAL) ||
          ec->comp_data->viewport.src_w || ec->comp_data->viewport.dst_w;
}

/* The damage of a commit is in the pixels of its buffer, which are those of
 * the frame only for the toplevel when its buffer is not reshaped; for the
 * rest the dirty that follows tells of the whole surface. */
static void
_e_comp_wl_capture_window_cb_damage(void *data, Evas_Object *obj EINA_UNUSED, void *event)
{
   Surface_Node *node = data;
   const Eina_Rectangle *r = event;

   if (node->ec != node->ws->ec) return;
   if (_e_comp_wl_capture_window_reshaped(node->ec))
     _e_comp_wl_capture_window_damage_add(node->ws, 0, 0, node->ws->w, node->ws->h);
   else
     _e_comp_wl_capture_window_damage_add(node->ws, r->x, r->y, r->w, r->h);
}

static void
_e_comp_wl_capture_window_cb_dirty(void *data, Evas_Object *obj EINA_UNUSED,
                                   void *event EINA_UNUSED)
{
   Surface_Node *node = data;
   Window_Source *ws = node->ws;
   E_Client *ec = node->ec;
   int w, h;

   _e_comp_wl_capture_window_size_of(ws, ws->ec, &w, &h);
   if ((w != ws->w) || (h != ws->h))
     {
        ws->w = w;
        ws->h = h;
        e_comp_wl_capture_source_area_changed(ws->source);
        if (ws->canvas)
          {
             e_comp_wl_capture_canvas_resize(ws->canvas, w, h);
             _e_comp_wl_capture_window_canvas_told(ws);
             _e_comp_wl_capture_window_tree_update(ws);
          }
        e_comp_wl_capture_source_resized(ws->source);
        ws->damaged = EINA_FALSE;
        e_comp_wl_capture_source_damage(ws->source, NULL, ecore_loop_time_get());
        return;
     }
   /* E has applied the commit that made the update job run, to all of the
    * tree: what the tree changed by it is shown with the buffers. The
    * update may free the node, of a surface whose parent went. */
   E_FREE_FUNC(ws->job, ecore_job_del);
   _e_comp_wl_capture_window_tree_update(ws);
   if (ec != ws->ec)
     {
        node = _e_comp_wl_capture_window_node_find(ws->nodes, ec);
        if (node) _e_comp_wl_capture_window_damage_rect_add(ws, &node->rect);
     }
   _e_comp_wl_capture_window_damage_flush(ws);
}

/* A subsurface moved, was resized or was restacked, as shown. */
static void
_e_comp_wl_capture_window_cb_surface_changed(void *data, Evas *evas EINA_UNUSED,
                                             Evas_Object *obj EINA_UNUSED,
                                             void *event EINA_UNUSED)
{
   Surface_Node *node = data;

   _e_comp_wl_capture_window_tree_changed(node->ws);
}

/* A subsurface's client is deleted: its surface is not in the tree any
 * more, whatever the list of its parent says until its resource goes, and
 * the surfaces hanging on it are not either: E_Client's own hook frees its
 * sub.list. */
static void
_e_comp_wl_capture_window_hook_del(void *data EINA_UNUSED, E_Client *ec)
{
   Window_Source *ws;
   Surface_Node *node;
   Eina_List *l;

   EINA_LIST_FOREACH(_window_sources, l, ws)
     {
        if ((!ws->ec) || (ec == ws->ec)) continue;
        node = _e_comp_wl_capture_window_node_find(ws->nodes, ec);
        if (!node) continue;
        ws->nodes = eina_list_remove(ws->nodes, node);
        _e_comp_wl_capture_window_damage_rect_add(ws, &node->rect);
        _e_comp_wl_capture_window_node_del(node);
        _e_comp_wl_capture_window_tree_changed(ws);
     }
}

static void
_e_comp_wl_capture_window_stop(Window_Source *ws)
{
   Surface_Node *node;

   E_FREE_FUNC(ws->job, ecore_job_del);
   EINA_LIST_FREE(ws->nodes, node)
     _e_comp_wl_capture_window_node_del(node);
   if (ws->ec) _e_comp_wl_capture_window_area_watch(ws, EINA_FALSE);
   ws->ec = NULL;
   _e_comp_wl_capture_window_canvas_drop(ws);
   if (ws->source) e_comp_wl_capture_source_stopped(ws->source);
}

static void
_e_comp_wl_capture_window_cb_area(void *data, Evas *evas EINA_UNUSED, Evas_Object *obj EINA_UNUSED,
                                  void *event EINA_UNUSED)
{
   Window_Source *ws = data;

   if (ws->source) e_comp_wl_capture_source_area_changed(ws->source);
}

/* The window moves, resizes, is shown or hidden under a pointer that does not
 * move: the cursors over it follow. */
static void
_e_comp_wl_capture_window_area_watch(Window_Source *ws, Eina_Bool watch)
{
   static const Evas_Callback_Type types[] =
   {
      EVAS_CALLBACK_MOVE, EVAS_CALLBACK_RESIZE, EVAS_CALLBACK_SHOW, EVAS_CALLBACK_HIDE
   };
   unsigned int i;

   for (i = 0; i < EINA_C_ARRAY_LENGTH(types); i++)
     {
        if (watch)
          evas_object_event_callback_add(ws->ec->frame, types[i],
                                         _e_comp_wl_capture_window_cb_area, ws);
        else
          evas_object_event_callback_del_full(ws->ec->frame, types[i],
                                              _e_comp_wl_capture_window_cb_area, ws);
     }
}

/* Whether the main canvas shows the window: it can be asked to hide an
 * object that stays visible until an effect is over, and a subsurface is
 * hidden with its toplevel without being hidden itself. */
static Eina_Bool
_e_comp_wl_capture_window_shown(const Window_Source *ws)
{
   const E_Client *ec = ws->ec;

   if (ec->iconic || (!evas_object_visible_get(ec->frame))) return EINA_FALSE;
   return ec->sticky || (ec->desk == e_desk_current_get(ec->zone));
}

/* A client that paces its drawing on wl_surface.frame draws again when the
 * callback of its last commit comes, and E sends it when the main canvas has
 * rendered the surface: one that is not on it (minimized, on another
 * desktop) is never rendered, and its client would stop. A frame delivered
 * to a session sends the callbacks of the surfaces of the tree when the
 * window is not shown, so the window goes on as fast as the sessions ask for
 * frames: with no commit there is no frame to deliver and no callback to
 * send. The main canvas may also send one between two frames, when a render
 * of it finds the client left on the post update list by a capture render.
 * The callbacks of a shown window are left to the canvas that serves them. */
static void
_e_comp_wl_capture_window_callbacks_send(Window_Source *ws)
{
   Surface_Node *node;
   Eina_List *l;

   if (_e_comp_wl_capture_window_shown(ws)) return;
   EINA_LIST_FOREACH(ws->nodes, l, node)
     e_pixmap_image_clear(node->ec->pixmap, EINA_TRUE);
}

static void
_e_comp_wl_capture_window_size_get(void *impl, int *w, int *h)
{
   Window_Source *ws = impl;

   *w = ws->w;
   *h = ws->h;
}

static E_Comp_Wl_Capture_Render
_e_comp_wl_capture_window_render(void *impl, void *pixels, int stride,
                                 const Eina_Rectangle *damage, unsigned int count)
{
   Window_Source *ws = impl;
   E_Comp_Wl_Capture_Render render;

   if (!ws->canvas) return E_COMP_WL_CAPTURE_RENDER_FAILED;
   /* A commit that the update job has not seen yet: the pixmap does not
    * hold its buffer, and the "dirty" that follows tells of it. */
   if (_e_comp_wl_capture_window_update_pending(ws)) return E_COMP_WL_CAPTURE_RENDER_LATER;
   render = e_comp_wl_capture_canvas_render(ws->canvas, pixels, stride, damage, count);
   if (render == E_COMP_WL_CAPTURE_RENDER_DONE) _e_comp_wl_capture_window_callbacks_send(ws);
   return render;
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
static E_Comp_Wl_Capture_Render
_e_comp_wl_capture_window_render_dmabuf(void *impl, E_Comp_Wl_Capture_Target *target,
                                        const Eina_Rectangle *damage, unsigned int count)
{
   Window_Source *ws = impl;
   E_Comp_Wl_Capture_Render render;

   if (!ws->canvas) return E_COMP_WL_CAPTURE_RENDER_FAILED;
   if (_e_comp_wl_capture_window_update_pending(ws)) return E_COMP_WL_CAPTURE_RENDER_LATER;
   render = e_comp_wl_capture_canvas_render_dmabuf(ws->canvas, e_comp_wl_capture_target_get(target),
                                                   damage, count);
   if (render == E_COMP_WL_CAPTURE_RENDER_DONE) _e_comp_wl_capture_window_callbacks_send(ws);
   return render;
}
#endif

static void
_e_comp_wl_capture_window_wanted_set(void *impl, Eina_Bool wanted)
{
   Window_Source *ws = impl;

   ws->wanted = wanted;
   if (!wanted)
     {
        Surface_Node *node;
        Eina_List *l;

        EINA_LIST_FOREACH(ws->nodes, l, node)
          if (node->mirror) evas_object_hide(node->mirror);
        return;
     }
   if (ws->canvas)
     _e_comp_wl_capture_window_tree_update(ws);
   else if (!ws->canvas_failed)
     {
        ws->canvas = e_comp_wl_capture_canvas_new(ws->w, ws->h);
        if (ws->canvas) _e_comp_wl_capture_window_canvas_told(ws);
        if ((ws->canvas) && (!_e_comp_wl_capture_window_tree_sync(ws)))
          _e_comp_wl_capture_window_canvas_drop(ws);
        if (!ws->canvas)
          {
             WRN("no canvas to draw window %p for a capture: its frames fail", ws->ec);
             ws->canvas_failed = EINA_TRUE;
          }
     }
   _e_comp_wl_capture_window_damage_flush(ws);
}

static void
_e_comp_wl_capture_window_free(void *impl)
{
   Window_Source *ws = impl;

   ws->source = NULL;
   _e_comp_wl_capture_window_stop(ws);
   _window_sources = eina_list_remove(_window_sources, ws);
   free(ws);
}

/* The toplevel's surface, which is where the pointer is placed in the frame
 * of the window, and not the frame E draws around it. A window that is
 * minimized or on a desktop that is not shown is not on the screen, so the
 * pointer is not over it. */
static Eina_Bool
_e_comp_wl_capture_window_area_get(void *impl, Eina_Rectangle *area)
{
   Window_Source *ws = impl;

   if ((!ws->ec) || (!_e_comp_wl_capture_window_shown(ws))) return EINA_FALSE;
   EINA_RECTANGLE_SET(area, ws->ec->client.x, ws->ec->client.y, ws->ec->comp_data->surface_w,
                      ws->ec->comp_data->surface_h);
   return EINA_TRUE;
}

/* The desktop shown or the iconic state of a window changed. */
static Eina_Bool
_e_comp_wl_capture_window_cb_shown(void *data EINA_UNUSED, int type EINA_UNUSED,
                                   void *event EINA_UNUSED)
{
   Window_Source *ws;
   Eina_List *l;

   EINA_LIST_FOREACH(_window_sources, l, ws)
     if (ws->source) e_comp_wl_capture_source_area_changed(ws->source);
   return ECORE_CALLBACK_PASS_ON;
}

static const E_Comp_Wl_Capture_Source_Funcs _window_source_funcs =
{
   _e_comp_wl_capture_window_size_get,
   _e_comp_wl_capture_window_render,
   _e_comp_wl_capture_window_area_get,
   _e_comp_wl_capture_window_wanted_set,
   _e_comp_wl_capture_window_free,
#ifdef HAVE_ECORE_EVAS_GL_DRM_TARGET
   _e_comp_wl_capture_window_render_dmabuf
#endif
};

static void
_e_comp_wl_capture_window_cb_create_source(struct wl_client *client,
                                           struct wl_resource *resource EINA_UNUSED,
                                           uint32_t id, struct wl_resource *handle)
{
   static const uint32_t formats[] = { WL_SHM_FORMAT_ARGB8888, WL_SHM_FORMAT_XRGB8888 };
   E_Comp_Wl_Capture_Source *source;
   Window_Source *ws;
   E_Client *ec;

   ws = E_NEW(Window_Source, 1);
   if (!ws)
     {
        wl_client_post_no_memory(client);
        return;
     }
   _window_sources = eina_list_append(_window_sources, ws);
   ec = e_comp_wl_toplevel_list_handle_client_get(handle);
   if (ec)
     {
        ws->ec = ec;
        _e_comp_wl_capture_window_area_watch(ws, EINA_TRUE);
        _e_comp_wl_capture_window_size_of(ws, ec, &ws->w, &ws->h);
        _e_comp_wl_capture_window_tree_sync(ws);
        ws->damaged = EINA_FALSE;
        /* A commit from before this source listened: the "dirty" of it is the
         * first that this source hears, and says all of the window changed. */
        if (_e_comp_wl_capture_window_update_pending(ws))
          _e_comp_wl_capture_window_damage_add(ws, 0, 0, ws->w, ws->h);
     }
   /* ws is freed by the call when it fails. */
   source = e_comp_wl_capture_source_add(client, id, &_window_source_funcs, ws, formats,
                                         EINA_C_ARRAY_LENGTH(formats));
   if (!source) return;
   ws->source = source;
   if (!ec) e_comp_wl_capture_source_stopped(source);
   else _e_comp_wl_capture_window_dmabuf_offer(ws);
}

static void
_e_comp_wl_capture_window_cb_destroy(struct wl_client *client EINA_UNUSED,
                                     struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct ext_foreign_toplevel_image_capture_source_manager_v1_interface
_window_interface =
{
   _e_comp_wl_capture_window_cb_create_source,
   _e_comp_wl_capture_window_cb_destroy
};

static void
_e_comp_wl_capture_window_bind(struct wl_client *client, void *data EINA_UNUSED,
                               uint32_t version, uint32_t id)
{
   struct wl_resource *resource;

   resource = wl_resource_create(client,
                                 &ext_foreign_toplevel_image_capture_source_manager_v1_interface,
                                 version, id);
   if (!resource)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(resource, &_window_interface, NULL, NULL);
}

EINTERN void
e_comp_wl_capture_window_closed(E_Client *ec)
{
   Window_Source *ws;
   Eina_List *l;

   EINA_LIST_FOREACH(_window_sources, l, ws)
     if (ws->ec == ec) _e_comp_wl_capture_window_stop(ws);
}

EINTERN void
e_comp_wl_capture_window_subsurfaces_changed(E_Client *parent)
{
   E_Comp_Wl_Subsurf_Data *sdata;
   Window_Source *ws;
   Eina_List *l;

   if (!_window_sources) return;
   while ((sdata = parent->comp_data->sub.data) && sdata->parent) parent = sdata->parent;
   EINA_LIST_FOREACH(_window_sources, l, ws)
     if (ws->ec == parent) _e_comp_wl_capture_window_tree_changed(ws);
}

EINTERN Eina_Bool
e_comp_wl_capture_window_init(void)
{
   _global = wl_global_create(e_comp_wl->wl.disp,
                              &ext_foreign_toplevel_image_capture_source_manager_v1_interface, 1,
                              NULL, _e_comp_wl_capture_window_bind);
   if (!_global)
     {
        ERR("Could not add ext_foreign_toplevel_image_capture_source_manager_v1 to "
            "wayland globals");
        return EINA_FALSE;
     }
   _hook_del = e_client_hook_add(E_CLIENT_HOOK_DEL, _e_comp_wl_capture_window_hook_del, NULL);
   E_LIST_HANDLER_APPEND(_handlers, E_EVENT_DESK_SHOW, _e_comp_wl_capture_window_cb_shown, NULL);
   E_LIST_HANDLER_APPEND(_handlers, E_EVENT_CLIENT_ICONIFY, _e_comp_wl_capture_window_cb_shown,
                         NULL);
   E_LIST_HANDLER_APPEND(_handlers, E_EVENT_CLIENT_UNICONIFY, _e_comp_wl_capture_window_cb_shown,
                         NULL);
   return EINA_TRUE;
}

EINTERN void
e_comp_wl_capture_window_shutdown(void)
{
   Window_Source *ws;
   Eina_List *l, *ll;

   if (!_global) return;
   EINA_LIST_FOREACH_SAFE(_window_sources, l, ll, ws)
     _e_comp_wl_capture_window_stop(ws);
   E_FREE_FUNC(_hook_del, e_client_hook_del);
   E_FREE_LIST(_handlers, ecore_event_handler_del);
   wl_global_destroy(_global);
   _global = NULL;
}
