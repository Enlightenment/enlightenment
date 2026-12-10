/* ext_foreign_toplevel_list_v1 is only advertised to a program granted
 * screen_capture, and lists the toplevels the compositor maps: not their
 * subsurfaces or popups. A toplevel that is unmapped is closed, and is a
 * new one if it is mapped again. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>

#include "e_wl_capturekit.h"

#define PROG "test-toplevel-list"

typedef struct
{
   Tk *tk;
   struct wl_surface *surface;
   int configured;
} Popup;

static void
_popup_surface_configure(void *data, struct xdg_surface *s, uint32_t serial)
{
   Popup *p = data;

   xdg_surface_ack_configure(s, serial);
   if (!p->configured) tk_surface_paint(p->tk, p->surface, 60, 40);
   p->configured++;
}

static const struct xdg_surface_listener _popup_surface_listener =
{
   _popup_surface_configure
};

static void
_popup_configure(void *d __attribute__((unused)), struct xdg_popup *x __attribute__((unused)),
                 int32_t px __attribute__((unused)), int32_t py __attribute__((unused)),
                 int32_t w __attribute__((unused)), int32_t h __attribute__((unused)))
{
}

static void
_popup_done(void *d __attribute__((unused)), struct xdg_popup *x __attribute__((unused)))
{
}

static void
_popup_repositioned(void *d __attribute__((unused)), struct xdg_popup *x __attribute__((unused)),
                    uint32_t token __attribute__((unused)))
{
}

static const struct xdg_popup_listener _popup_listener =
{
   _popup_configure, _popup_done, _popup_repositioned
};

static void
_wait_value(Ck_List *l, const int *value, int want, const char *what)
{
   double end = tk_now() + tk_wait_seconds();

   while (*value < want)
     {
        tk_sync(l->tk);
        if (tk_now() > end)
          tk_fail(l->tk, "%s: not seen after %d seconds", what, tk_wait_seconds());
     }
}

static void
_subsurface_and_popup_are_not_listed(Tk *tk, Ck_List *l, Tk_Toplevel *top)
{
   struct wl_subcompositor *subcomp;
   struct wl_surface *sub, *popup_surface;
   struct wl_subsurface *subsurface;
   struct xdg_positioner *pos;
   struct xdg_surface *xs;
   struct xdg_popup *popup;
   Popup p;
   int count = l->count;

   subcomp = tk_bind(tk, &wl_subcompositor_interface, 1);
   if (!subcomp) tk_fail(tk, "no-subsurface: no wl_subcompositor");
   sub = tk_surface_new(tk);
   subsurface = wl_subcompositor_get_subsurface(subcomp, sub, tk_toplevel_surface(top));
   tk_surface_paint(tk, sub, 40, 40);
   wl_surface_commit(tk_toplevel_surface(top));

   memset(&p, 0, sizeof(p));
   p.tk = tk;
   pos = xdg_wm_base_create_positioner(tk_wm_base(tk));
   xdg_positioner_set_size(pos, 60, 40);
   xdg_positioner_set_anchor_rect(pos, 10, 10, 1, 1);
   popup_surface = tk_surface_new(tk);
   p.surface = popup_surface;
   xs = xdg_wm_base_get_xdg_surface(tk_wm_base(tk), popup_surface);
   xdg_surface_add_listener(xs, &_popup_surface_listener, &p);
   popup = xdg_surface_get_popup(xs, tk_toplevel_xdg_surface(top), pos);
   xdg_popup_add_listener(popup, &_popup_listener, &p);
   wl_surface_commit(popup_surface);
   tk_settle(tk);
   if (!p.configured) tk_fail(tk, "no-subsurface: the popup was never configured");
   tk_settle(tk);
   if (!tk_surface_visible(tk, popup_surface))
     tk_fail(tk, "no-subsurface: the popup is not mapped");
   if (!tk_surface_visible(tk, sub))
     tk_fail(tk, "no-subsurface: the subsurface is not mapped");

   if (l->count != count)
     tk_fail(tk, "no-subsurface: %d toplevels announced for a subsurface and a popup",
             l->count - count);

   xdg_popup_destroy(popup);
   xdg_surface_destroy(xs);
   wl_surface_destroy(popup_surface);
   xdg_positioner_destroy(pos);
   wl_subsurface_destroy(subsurface);
   wl_surface_destroy(sub);
}

int
main(void)
{
   Tk *tk;
   Tk_Toplevel *first, *second, *third, *remapped;
   Ck_List l;
   Ck_Toplevel *ft, *st, *rt;
   int done, count;

   tk = tk_connect(PROG);
   if (tk_global_version(tk, "ext_foreign_toplevel_list_v1"))
     tk_fail(tk, "hidden: the list is advertised without screen_capture");
   tk_disconnect(tk);

   ck_privilege_grant(PROG);
   tk = tk_connect(PROG);
   if (tk_global_version(tk, "ext_foreign_toplevel_list_v1") != 1)
     tk_fail(tk, "shown: version %u with screen_capture, expected 1",
             tk_global_version(tk, "ext_foreign_toplevel_list_v1"));

   first = tk_toplevel_new(tk, "ck.first", "First", 200, 150);
   ck_list_init(&l, tk);
   ft = ck_list_wait(&l, "ck.first");
   if (strcmp(ft->app_id, "ck.first") || strcmp(ft->title, "First") || (!ft->identifier[0]))
     tk_fail(tk, "existing: app_id '%s', title '%s', identifier '%s'",
             ft->app_id, ft->title, ft->identifier);

   second = tk_toplevel_new(tk, "ck.second", "Second", 200, 150);
   st = ck_list_wait(&l, "ck.second");
   if ((!st->identifier[0]) || (!strcmp(st->identifier, ft->identifier)))
     tk_fail(tk, "added: identifier '%s' of the second toplevel, '%s' of the first",
             st->identifier, ft->identifier);

   done = st->done;
   xdg_toplevel_set_title(tk_toplevel_xdg(second), "Renamed");
   wl_surface_commit(tk_toplevel_surface(second));
   _wait_value(&l, &st->done, done + 1, "title");
   if (strcmp(st->title, "Renamed"))
     tk_fail(tk, "title: '%s' after done, expected Renamed", st->title);

   tk_toplevel_del(second);
   _wait_value(&l, &st->closed, 1, "closed");

   _subsurface_and_popup_are_not_listed(tk, &l, first);

   remapped = tk_toplevel_new(tk, "ck.remap", "Remap", 200, 150);
   rt = ck_list_wait(&l, "ck.remap");
   count = l.count;
   wl_surface_attach(tk_toplevel_surface(remapped), NULL, 0, 0);
   wl_surface_commit(tk_toplevel_surface(remapped));
   _wait_value(&l, &rt->closed, 1, "remap: closed by an unmap");
   tk_toplevel_remap(remapped);
   _wait_value(&l, &l.count, count + 1, "remap: announced again");
   _wait_value(&l, &l.tops[count].done, 1, "remap: done for the new handle");
   if (!strcmp(l.tops[count].identifier, rt->identifier))
     tk_fail(tk, "remap: the identifier '%s' was reused", rt->identifier);
   if (strcmp(l.tops[count].app_id, "ck.remap"))
     tk_fail(tk, "remap: app_id '%s' for the new handle", l.tops[count].app_id);
   tk_toplevel_del(remapped);

   ext_foreign_toplevel_list_v1_stop(l.list);
   _wait_value(&l, &l.finished, 1, "stop: finished");
   count = l.count;
   third = tk_toplevel_new(tk, "ck.third", "Third", 200, 150);
   tk_settle(tk);
   if (l.count != count)
     tk_fail(tk, "stop: a toplevel was announced after finished");
   tk_toplevel_del(third);

   tk_toplevel_del(first);
   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
