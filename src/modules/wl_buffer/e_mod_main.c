#include "e.h"

E_API E_Module_Api e_modapi = { E_MODULE_API_VERSION, "Wl_Buffer" };

#define E_WL_BUFFER_OUTPUT_ID "VIRTUAL-1"

/* The canvas size: E_COMP_SIZE=WxH as e_comp_canvas_init() reads it, so
 * that the canvas, the zone and the output agree, or 1024x768. */
static Eina_Bool
_e_wl_buffer_size_get(int *w, int *h)
{
   const char *size = getenv("E_COMP_SIZE");

   *w = 1024;
   *h = 768;
   if (!size) return EINA_TRUE;

   if ((sscanf(size, "%dx%d", w, h) != 2) || (*w <= 0) || (*h <= 0))
     {
        ERR("E_COMP_SIZE is \"%s\", expected WxH with both above 0", size);
        return EINA_FALSE;
     }
   return EINA_TRUE;
}

#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
/* The frames are linear: what takes them out of E, a client of the
 * compositor or a test, maps them and reads them row by row, which no other
 * layout allows. Drawing in a layout of the GPU's choice would be faster,
 * but nothing here imports the frames into a device that could use one. */
static Ecore_Evas *
_e_wl_buffer_gl_canvas_new(int w, int h)
{
   Eina_List *nodes = NULL, *l;
   Eina_Iterator *it;
   Ecore_Evas *ee = NULL;
   const char *name, *node;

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
}
#endif

/* The canvas E draws on: with GL on a render node when the engine asked for
 * is GL and EFL can, otherwise in memory. */
static Ecore_Evas *
_e_wl_buffer_canvas_new(int w, int h, Eina_Bool *gl)
{
   *gl = EINA_FALSE;
   if (e_comp_config_get()->engine == E_COMP_ENGINE_GL)
     {
#ifdef HAVE_ECORE_EVAS_GL_DRM_OFFSCREEN
        Ecore_Evas *ee = _e_wl_buffer_gl_canvas_new(w, h);

        if (ee)
          {
             *gl = EINA_TRUE;
             return ee;
          }
        WRN("No DRM render node can draw with GL, using the buffer engine");
#else
        WRN("EFL cannot draw with GL without a display, using the buffer engine");
#endif
     }
   return ecore_evas_buffer_new(w, h);
}

E_API void *
e_modapi_init(E_Module *m)
{
   Eina_Bool gl;
   int w, h;

   if (!_e_wl_buffer_size_get(&w, &h)) return NULL;

   L("LOAD Wl_Buffer MODULE");

   e_comp->ee = _e_wl_buffer_canvas_new(w, h, &gl);

   if (!e_comp->ee)
     {
        ERR("Could not create ecore_evas canvas");
        return NULL;
     }
   ecore_evas_data_set(e_comp->ee, "comp", e_comp);
   if (gl) ecore_evas_data_set(e_comp->ee, E_COMP_CANVAS_GL_OFFSCREEN, e_comp);
   EINA_SAFETY_ON_TRUE_RETURN_VAL(!e_comp_wl_init(), NULL);
   /* e_comp_wl_init() sets the GL flag for any EFL that can draw with GL and
    * binds the canvas's GL to the display, which sets e_comp->gl if it worked.
    * What clients can use, and what E must not offer them, follows from that
    * and not from the canvas: a GL canvas that cannot import buffers has no
    * use for dmabuf either. */
   e_comp_gl_set(!!e_comp->gl);
   if (gl && !e_comp->gl)
     WRN("The GL canvas cannot import clients' buffers");
   if (!e_comp->gl)
     {
        elm_config_accel_preference_set("none");
        elm_config_accel_preference_override_set(EINA_TRUE);
        e_comp_wl->dmabuf_disable = EINA_TRUE;
     }
   EINA_SAFETY_ON_TRUE_RETURN_VAL(!e_comp_canvas_init(w, h), NULL);

   /* The randr path that creates outputs on other backends never runs
    * behind an ecore_evas_buffer, so the output is made here, as wl_wl does.
    * e_comp_wl_output_init() finds the zone by its randr id, which a zone
    * made outside that path does not have. */
   e_comp_zone_number_get(0)->randr2_id = strdup(E_WL_BUFFER_OUTPUT_ID);
   e_comp_wl_output_init(E_WL_BUFFER_OUTPUT_ID, NULL, NULL, 0, 0, w, h, 0, 0,
                         0, 0, 0, 0);
   e_comp_wl->virtual_output = EINA_TRUE;

   ecore_event_evas_init();
   ecore_evas_input_event_register(e_comp->ee);

   e_comp_wl_input_pointer_enabled_set(EINA_TRUE);
   e_comp_wl_input_keyboard_enabled_set(EINA_TRUE);
   e_comp_wl_input_touch_enabled_set(EINA_TRUE);

   /* e_comp->pointer =  */
   /*   e_pointer_window_new(ecore_evas_window_get(e_comp->ee), EINA_TRUE); */
   e_comp->pointer = e_pointer_canvas_new(e_comp->ee, EINA_TRUE);
   e_comp->pointer->color = EINA_TRUE;

   ecore_evas_title_set(e_comp->ee, "Enlightenment: WL-Buffer");
   ecore_evas_pointer_warp(e_comp->ee, w / 2, h / 2);
   ecore_evas_pointer_xy_get(e_comp->ee, &e_comp_wl->ptr.x,
                             &e_comp_wl->ptr.y);
   evas_event_feed_mouse_in(e_comp->evas, 0, NULL);

   return m;
}
