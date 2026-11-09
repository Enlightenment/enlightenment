#include "e_start_systemd.h"

#ifdef __linux__
# include <dlfcn.h>
# include <limits.h>
# include <stdint.h>
# include <stdio.h>
# include <stdlib.h>
# include <string.h>
# include <unistd.h>

/* graphical-session.target is RefuseManualStart: we start our target that
 * BindsTo= it. libsystemd is dlopen()ed, so no build dependency. */
# define TARGET  "enlightenment-session.target"
# define SD_DEST "org.freedesktop.systemd1"
# define SD_PATH "/org/freedesktop/systemd1"
# define SD_MGR  "org.freedesktop.systemd1.Manager"
// '-' is _2d and '.' is _2e in systemd's bus escaping
# define SD_TARGET_PATH SD_PATH "/unit/enlightenment_2dsession_2etarget"

typedef struct _sd_bus sd_bus;

static struct
{
   int (*session_get_display)(const char *session, char **display);
   int (*uid_get_display)(uid_t uid, char **session);
   int (*bus_open_user)(sd_bus **bus);
   int (*bus_set_method_call_timeout)(sd_bus *bus, uint64_t usec);
   int (*bus_call_method)(sd_bus *bus, const char *dest, const char *path,
                          const char *iface, const char *member, void *err,
                          void **reply, const char *types, ...);
   int (*bus_get_property_string)(sd_bus *bus, const char *dest,
                                  const char *path, const char *iface,
                                  const char *member, void *err, char **ret);
   sd_bus *(*bus_flush_close_unref)(sd_bus *bus);
} _sd;
static int _owned = 0;

static int
_load(void)
{
   void *lib = dlopen("libsystemd.so.0", RTLD_NOW | RTLD_LOCAL);

   if (!lib) return 0;
# define SYM(f) if (!(*(void **)(&_sd.f) = dlsym(lib, "sd_" #f))) goto fail
   SYM(session_get_display);
   SYM(uid_get_display);
   SYM(bus_open_user);
   SYM(bus_set_method_call_timeout); // libsystemd >= 240
   SYM(bus_call_method);
   SYM(bus_get_property_string);
   SYM(bus_flush_close_unref);
# undef SYM
   return 1;
fail:
   dlclose(lib);
   return 0;
}

// failures only: a working session stays quiet
static int
_log(const char *what, int r)
{
   if (r < 0)
     fprintf(stderr, "Enlightenment: systemd %s: %s\n", what, strerror(-r));
   return r;
}

static sd_bus *
_bus(void)
{
   sd_bus *bus = NULL;

   if ((!_owned) || (_log("sd_bus_open_user", _sd.bus_open_user(&bus)) < 0))
     return NULL;
   // bound every call: a hung user manager must not stall login or logout
   _sd.bus_set_method_call_timeout(bus, 3000000);
   return bus;
}

static int
_unit(sd_bus *bus, const char *method)
{
   return _log(method, _sd.bus_call_method(bus, SD_DEST, SD_PATH, SD_MGR,
                                           method, NULL, NULL, "ss",
                                           TARGET, "replace"));
}

// "inactive", "failed" or unknown
static int
_stopped(sd_bus *bus)
{
   char *s = NULL;
   int ret = 1;

   if (_sd.bus_get_property_string(bus, SD_DEST, SD_TARGET_PATH,
                                   "org.freedesktop.systemd1.Unit",
                                   "ActiveState", NULL, &s) >= 0)
     ret = (!strcmp(s, "inactive")) || (!strcmp(s, "failed"));
   free(s);
   return ret;
}

// ":0.0" and ":0" are the same display
static int
_display_same(const char *a, const char *b)
{
   const char *ca = strrchr(a, ':'), *cb = strrchr(b, ':'), *p;
   size_t la = strlen(a), lb = strlen(b);

   if ((ca) && ((p = strchr(ca, '.')))) la = p - a;
   if ((cb) && ((p = strchr(cb, '.')))) lb = p - b;
   return (la == lb) && (!strncmp(a, b, la));
}

int
e_start_systemd_init(void)
{
   const char *id = getenv("XDG_SESSION_ID"), *disp = getenv("DISPLAY");
   char *sdisp = NULL, *ssess = NULL;
   sd_bus *bus;
   int i;

   // X11 only for now: a wayland E has no DISPLAY to give services yet
   if ((getenv("E_WL_FORCE")) || (!id) || (!id[0]) || (!disp) || (!disp[0]) ||
       (!_load()))
     return 0;
   // a nested E (Xephyr, -display) is not on the session's display, and the
   // target is per user: only the user's display session owns it
   _owned = (_sd.session_get_display(id, &sdisp) >= 0) &&
            (_display_same(sdisp, disp)) &&
            (_sd.uid_get_display(getuid(), &ssess) >= 0) &&
            (!strcmp(ssess, id));
   free(sdisp);
   free(ssess);
   if (!(bus = _bus())) return _owned;
   // stop a target left by a killed session so its services restart with
   // the new DISPLAY, and wait: the start on READY must come after it
   if ((!_stopped(bus)) && (_unit(bus, "StopUnit") >= 0))
     for (i = 0; (i < 150) && (!_stopped(bus)); i++) usleep(20000);
   _sd.bus_flush_close_unref(bus);
   return _owned;
}

// every READY, also after an E restart: the target may have been stopped
// meanwhile, and starting an active unit is a no-op
void
e_start_systemd_ready(void)
{
   const char *xa = getenv("XAUTHORITY"), *st = getenv("XDG_SESSION_TYPE");
   char d[256], t[64], x[PATH_MAX + 16];
   sd_bus *bus = _bus();

   if (!bus) return;
   snprintf(d, sizeof(d), "DISPLAY=%s", getenv("DISPLAY"));
   // pam_systemd sets it in the session, not in the user manager
   snprintf(t, sizeof(t), "XDG_SESSION_TYPE=%s", ((st) && (st[0])) ? st : "x11");
   snprintf(x, sizeof(x), "XAUTHORITY=%s", (xa) ? xa : "");
   // only what session services need. keep in sync with shutdown
   _log("SetEnvironment",
        _sd.bus_call_method(bus, SD_DEST, SD_PATH, SD_MGR, "SetEnvironment",
                            NULL, NULL, "as", ((xa) && (xa[0])) ? 4 : 3,
                            d, t, "XDG_CURRENT_DESKTOP=Enlightenment", x));
   _unit(bus, "StartUnit");
   _sd.bus_flush_close_unref(bus);
}

void
e_start_systemd_shutdown(void)
{
   sd_bus *bus = _bus();

   if (!bus) return;
   _unit(bus, "StopUnit");
   _log("UnsetEnvironment",
        _sd.bus_call_method(bus, SD_DEST, SD_PATH, SD_MGR, "UnsetEnvironment",
                            NULL, NULL, "as", 4, "DISPLAY", "XAUTHORITY",
                            "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE"));
   _sd.bus_flush_close_unref(bus);
}
#else
int
e_start_systemd_init(void)
{
   return 0;
}

void
e_start_systemd_ready(void)
{
}

void
e_start_systemd_shutdown(void)
{
}
#endif
