#ifdef E_TYPEDEFS

#else
#ifndef E_CRUMBS_H
#define E_CRUMBS_H

EINTERN int e_crumbs_init(void);
EINTERN int e_crumbs_shutdown(void);

#define e_chrumbs_leave_printf(title, args...) \
   do { \
        char __tmpbuf[PATH_MAX + 256]; \
        \
        snprintf(__tmpbuf, sizeof(__tmpbuf), ##args); \
        e_crumbs_leave(title, __tmpbuf); \
   } while (0)

E_API void e_crumbs_leave(const char *title, const char *body);

#endif
#endif
