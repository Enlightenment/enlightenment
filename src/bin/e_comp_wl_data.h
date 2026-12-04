/*
 * Copyright © 2011 Kristian Høgsberg
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial
 * portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT.  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifdef E_TYPEDEFS
#else
# ifndef E_COMP_WL_DATA_H
#  define E_COMP_WL_DATA_H

#  include "e_comp_wl.h"

#  define CLIPBOARD_CHUNK 1024

typedef struct _E_Comp_Wl_Data_Source E_Comp_Wl_Data_Source;
typedef struct _E_Comp_Wl_Data_Offer E_Comp_Wl_Data_Offer;
typedef struct _E_Comp_Wl_Clipboard_Source E_Comp_Wl_Clipboard_Source;
typedef struct _E_Comp_Wl_Clipboard_Offer E_Comp_Wl_Clipboard_Offer;
typedef struct _E_Comp_Wl_Selection_Offer E_Comp_Wl_Selection_Offer;
typedef struct _E_Comp_Wl_Selection_Watch E_Comp_Wl_Selection_Watch;

/* A client asked for mime_type, one of the types offered. The callback owns
 * fd and must close it, even if it has nothing to write. Do not assume what
 * the fd is: it may be blocking, and a socket as well as a pipe. Make it
 * non-blocking before writing, and treat a short write or EAGAIN as "later". */
typedef void (*E_Comp_Wl_Selection_Send_Cb)(void *data, const char *mime_type, int fd);
/* The offer was replaced, or the clipboard cleared, by someone else. */
typedef void (*E_Comp_Wl_Selection_Cancelled_Cb)(void *data);
/* The clipboard changed owner. mime_types is NULL when there is no
 * selection, else an array of strings, valid during the call. offer is the
 * offer of a module that owns it, NULL for any other owner: compare it with
 * what e_comp_wl_data_selection_offer_add() returned, and do not use it. */
typedef void (*E_Comp_Wl_Selection_Changed_Cb)(void *data, const Eina_Array *mime_types, const E_Comp_Wl_Selection_Offer *offer);

struct _E_Comp_Wl_Data_Source
{
   struct wl_resource *resource; //resource of wl_data_source

   Eina_Array *mime_types; //mime_type list to offer from source
   struct wl_signal destroy_signal; //signal to emit when wl_data_source resource is destroyed

   void (*target) (E_Comp_Wl_Data_Source *source, uint32_t serial, const char* mime_type);
   void (*send) (E_Comp_Wl_Data_Source *source, const char* mime_type, int32_t fd);
   void (*cancelled) (E_Comp_Wl_Data_Source *source);
   E_Comp_Wl_Data_Offer *offer;
   uint32_t dnd_actions;
   enum wl_data_device_manager_dnd_action current_dnd_action;
   enum wl_data_device_manager_dnd_action compositor_action;
   uint32_t serial;
   /* xdg_toplevel_drag_v1: the window carried with this drag, holding a
    * reference, and where it sits relative to the pointer. */
   E_Client *toplevel;
   int toplevel_x, toplevel_y;

   Eina_Bool accepted E_BITFIELD;
   Eina_Bool actions_set E_BITFIELD;
   /* An xdg_toplevel_drag_v1 was made from it: never a selection. */
   Eina_Bool dnd_only E_BITFIELD;
};

struct _E_Comp_Wl_Data_Offer
{
   struct wl_resource *resource; //resource of wl_data_offer

   E_Comp_Wl_Data_Source *source; //indicates source client data
   struct wl_listener source_destroy_listener; //listener for destroy of source
   uint32_t dnd_actions;
   enum wl_data_device_manager_dnd_action preferred_dnd_action;
   Eina_Bool in_ask E_BITFIELD;
};

struct _E_Comp_Wl_Clipboard_Source
{
   E_Comp_Wl_Data_Source data_source;
   Ecore_Fd_Handler *fd_handler;
   uint32_t serial;

   struct wl_array contents; //for extendable buffer
   int ref;
   int fd;
};

struct _E_Comp_Wl_Clipboard_Offer
{
   E_Comp_Wl_Clipboard_Source *source;
   Ecore_Fd_Handler *fd_handler;
   size_t offset;
};

E_API void e_comp_wl_data_device_send_enter(E_Client *ec);
E_API void e_comp_wl_data_device_send_leave(E_Client *ec);
EINTERN void *e_comp_wl_data_device_send_offer(E_Client *ec);
E_API void e_comp_wl_data_device_keyboard_focus_set(void);
EINTERN void e_comp_wl_data_primary_selection_update(void);
EINTERN Eina_Bool e_comp_wl_data_manager_init(void);
EINTERN void e_comp_wl_data_manager_shutdown(void);
E_API struct wl_resource *e_comp_wl_data_find_for_client(struct wl_client *client);
/* For wl_desktop_shell, which implements xdg_toplevel_drag_v1 because it
 * owns xdg_toplevel. A NULL ec detaches. */
E_API void e_comp_wl_data_source_toplevel_set(E_Comp_Wl_Data_Source *source, E_Client *ec, int x, int y);
E_API E_Comp_Wl_Data_Source *e_comp_wl_data_manager_source_create(struct wl_client *client, struct wl_resource *resource, uint32_t id);
/* Offer the clipboard to the session's clients, as a client calling
 * wl_data_device.set_selection would: mime_types, an Eina_Array of strings
 * that E copies, must not be empty. The offer takes the clipboard from
 * whoever has it and is kept as E's selection, so that every client given
 * the keyboard focus later is offered it too, and an X11 client with the
 * focus is offered it as well. It carries a serial of the moment it is
 * made: a client copies over it with the serial of an input event that came
 * after, as it does over any other selection.
 *
 * send is called, from E's main loop, each time a client asks for one of the
 * types; see E_Comp_Wl_Selection_Send_Cb for the fd, which it is given for
 * every request, also the ones it answers with nothing. It may write later,
 * from a fd handler, and it may delete the offer. A request for a type that
 * is not offered, or for an offer that has been replaced, never reaches it:
 * the client gets an empty pipe.
 *
 * When another client, or another offer, takes the clipboard, or a client
 * clears it, E calls cancelled once, from a job and never from inside the
 * call that replaced the offer, so it may offer again there. The offer is
 * already freed when cancelled runs: do not delete it, drop the pointer.
 * An fd that send was given stays the callback's to finish writing and
 * close: the client reading it gets what was written up to there.
 *
 * Returns NULL on failure. cancelled and send must not be NULL. */
E_API E_Comp_Wl_Selection_Offer *e_comp_wl_data_selection_offer_add(const Eina_Array *mime_types, E_Comp_Wl_Selection_Send_Cb send, E_Comp_Wl_Selection_Cancelled_Cb cancelled, void *data);
/* Withdraw an offer that cancelled has not been called for. If it is still
 * the clipboard, the clipboard is cleared and clients are told so; cancelled
 * is not called. No callback is called for the offer afterwards, but fds that
 * send was given are still the module's. Call it before the module goes
 * away. */
E_API void e_comp_wl_data_selection_offer_del(E_Comp_Wl_Selection_Offer *offer);
/* Call changed after the clipboard changes owner, whoever the new owner is:
 * a client or an offer of any module copying, a client or an offer clearing
 * it, an X11 client taking it or letting go, or the owner going away, when E
 * offers its last copy of the contents as a new selection.
 *
 * changed is called from a job, never from inside the change, and tells
 * what the clipboard is by then: changes made in one pass of the main loop
 * are told once, and a change that has been undone may be told all the
 * same. A watch added before a change that has not been told yet is told of
 * it. In changed, a module may do anything: offer, withdraw, read, add a
 * watch, delete any watch, itself included. A watch added in changed is
 * told of what comes after it. */
E_API E_Comp_Wl_Selection_Watch *e_comp_wl_data_selection_watch_add(E_Comp_Wl_Selection_Changed_Cb changed, void *data);
E_API void e_comp_wl_data_selection_watch_del(E_Comp_Wl_Selection_Watch *watch);
/* Ask the owner of the clipboard to send mime_type, and return the read end
 * of a pipe the owner writes it to, or -1 if there is no selection or it
 * does not offer that type. The caller owns the fd and must close it. It is
 * non-blocking: read it from a fd handler, to the end of file. The end comes
 * when the owner closes its end, or goes away; an owner that never writes
 * nor closes leaves the fd open, so give up on it when it suits you. The
 * data is not affected by the clipboard changing meanwhile. An owner
 * that cannot send the type, such as E's own copy of a clipboard whose
 * owner exited, only ends the data without writing.
 *
 * An X11 client owning the clipboard is read through xwayland, which has one
 * transfer at a time: do not read it again before the end of the data of
 * the last read. */
E_API int e_comp_wl_data_selection_read(const char *mime_type);
E_API void e_comp_wl_clipboard_source_unref(E_Comp_Wl_Clipboard_Source *source);
/* For an owner of the clipboard that is not a Wayland client, as xwayland's
 * X11 clients are. The clipboard role (e_comp_wl->clipboard.source) holds
 * one reference on its source, and E drops it when the source stops being
 * the clipboard.
 *
 * release empties the clipboard: the owner is cancelled, E's saved copy of
 * a Wayland owner is dropped, selection.signal is emitted and the client
 * that has the keyboard focus is told there is no selection. The serial
 * clients must beat to copy is left as it was. adopt releases whatever is
 * there, then makes source the selection and the clipboard role, emits the
 * signal, and offers it to the client that has the keyboard focus. source
 * comes from e_comp_wl_clipboard_source_create(), with the send and
 * cancelled of its owner, and is not the source that already is the
 * clipboard: adopt takes the caller's reference, and cancelled is told the
 * source is no longer the selection, which does not end it. owner is the
 * X11 window that owns the clipboard, and stays
 * e_comp_wl->clipboard.xwl_owner for as long as source is the selection. */
E_API void e_comp_wl_data_selection_release(void);
E_API void e_comp_wl_data_selection_adopt(E_Comp_Wl_Clipboard_Source *source, Ecore_Window owner);
E_API E_Comp_Wl_Clipboard_Source *e_comp_wl_clipboard_source_create(const char *mime_type, uint32_t serial, int fd);
# endif
#endif
