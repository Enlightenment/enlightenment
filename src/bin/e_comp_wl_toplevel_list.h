#ifndef E_COMP_WL_TOPLEVEL_LIST_H
#define E_COMP_WL_TOPLEVEL_LIST_H

/* Creates the ext_foreign_toplevel_list_v1 global. */
EINTERN Eina_Bool e_comp_wl_toplevel_list_init(void);
EINTERN void e_comp_wl_toplevel_list_shutdown(void);

/* The client an ext_foreign_toplevel_handle_v1 stands for, or NULL once the
 * handle was sent closed. */
EINTERN E_Client *e_comp_wl_toplevel_list_handle_client_get(struct wl_resource *handle);

/* Called after a commit of ec has mapped or unmapped it, or may have changed
 * what the list shows of it. */
EINTERN void e_comp_wl_toplevel_list_client_update(E_Client *ec);

#endif
