/* For the tests of the scope E moves each application it starts into: where
 * e_test_scope_child, started by E, says it runs, and in which cgroup.
 *
 * The scope is the systemd user manager's, named after
 * https://systemd.io/DESKTOP_ENVIRONMENTS/ as
 * app.slice/app-enlightenment-<app id>-<16 hex digits>.scope, the app id
 * escaped as in a unit name: "-" is "\x2d".
 */
#ifndef E_APP_SCOPE_CHECK_H
#define E_APP_SCOPE_CHECK_H

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* 1 when E has a systemd user manager to ask for a scope: the bus it is
 * given, with the manager running behind it. */
static int
e_app_scope_manager_present(void)
{
   char path[64];

   if (!getenv("DBUS_SESSION_BUS_ADDRESS")) return 0;
   snprintf(path, sizeof(path), "/run/user/%u/systemd/private", (unsigned int)getuid());
   return !access(path, F_OK);
}

/* The pid e_test_scope_child wrote to dir/name.pid, or 0 while there is
 * none. */
static int
e_app_scope_child_pid(const char *dir, const char *name)
{
   char path[4096];
   FILE *f;
   int pid = 0;

   snprintf(path, sizeof(path), "%s/%s.pid", dir, name);
   f = fopen(path, "r");
   if (!f) return 0;
   if (fscanf(f, "%i", &pid) != 1) pid = 0;
   fclose(f);
   return pid;
}

/* The cgroup v2 path of pid, or 0 if it has none. */
static int
e_app_scope_cgroup(int pid, char *buf, size_t size)
{
   char path[64], line[1024];
   FILE *f;
   int found = 0;

   snprintf(path, sizeof(path), "/proc/%i/cgroup", pid);
   f = fopen(path, "r");
   if (!f) return 0;
   while (fgets(line, sizeof(line), f))
     {
        if (strncmp(line, "0::", 3)) continue;
        line[strcspn(line, "\n")] = 0;
        snprintf(buf, size, "%s", line + 3);
        found = 1;
     }
   fclose(f);
   return found;
}

static int
e_app_scope_parent(int pid)
{
   char path[64], buf[4096], *p;
   FILE *f;
   int ppid = 0;
   size_t n;

   snprintf(path, sizeof(path), "/proc/%i/stat", pid);
   f = fopen(path, "r");
   if (!f) return 0;
   n = fread(buf, 1, sizeof(buf) - 1, f);
   fclose(f);
   buf[n] = 0;
   /* The name of the program is in parentheses and may hold any of them. */
   p = strrchr(buf, ')');
   if ((!p) || (sscanf(p + 1, " %*c %i", &ppid) != 1)) return 0;
   return ppid;
}

/* 1 if cgroup is a scope E asked for, for app_id, already escaped. */
static int
e_app_scope_is_app(const char *cgroup, const char *app_id)
{
   char prefix[512];
   const char *p;
   int i;

   snprintf(prefix, sizeof(prefix), "/user@%u.service/app.slice/app-enlightenment-%s-",
            (unsigned int)getuid(), app_id);
   p = strstr(cgroup, prefix);
   if (!p) return 0;
   p += strlen(prefix);
   for (i = 0; i < 16; i++)
     if (!isxdigit((unsigned char)p[i])) return 0;
   return !strcmp(p + 16, ".scope");
}

static double
e_app_scope_now(void)
{
   struct timespec ts;

   clock_gettime(CLOCK_MONOTONIC, &ts);
   return ts.tv_sec + (ts.tv_nsec / 1000000000.0);
}

/* start makes E start the child, by pressing its key binding. iterate is
 * one iteration of the test's own main loop, which keeps its connection to
 * E served while it waits. */
typedef void (*E_App_Scope_Cb)(void *data);

/* Has E start the child "e_test_scope_child name" and waits for it to be in
 * a scope of app_id, or, with app_id NULL, checks it stays in the cgroup of
 * E, which started it. start is called again each second until the child
 * is there: a binding does nothing until E has grabbed its key. Returns the pid
 * of the child, for the test to kill, or 0 with what went wrong in error. */
static int
e_app_scope_expect(const char *dir, const char *name, const char *app_id,
                   double seconds, E_App_Scope_Cb start, E_App_Scope_Cb iterate,
                   void *data, char *error, size_t size)
{
   char cgroup[1024], parent[1024];
   double end = e_app_scope_now() + seconds, again = 0;
   int pid;

   while (!(pid = e_app_scope_child_pid(dir, name)))
     {
        if (e_app_scope_now() > end)
          {
             snprintf(error, size, "E did not start the %s child", name);
             return 0;
          }
        if (e_app_scope_now() > again)
          {
             start(data);
             again = e_app_scope_now() + 1.0;
          }
        iterate(data);
        usleep(10 * 1000);
     }
   if (!app_id)
     {
        /* Nothing says when E gave up, which it does at once when it has
         * no bus to ask: a child that moves later than this is missed, not
         * taken for one that stayed. */
        end = e_app_scope_now() + 1.0;
        while (e_app_scope_now() < end)
          {
             iterate(data);
             usleep(10 * 1000);
          }
        if ((!e_app_scope_cgroup(pid, cgroup, sizeof(cgroup))) ||
            (!e_app_scope_cgroup(e_app_scope_parent(pid), parent, sizeof(parent))))
          snprintf(error, size, "no cgroup for the %s child", name);
        else if (strcmp(cgroup, parent))
          snprintf(error, size, "the %s child moved to %s from %s", name, cgroup, parent);
        else
          return pid;
        kill(pid, SIGKILL);
        return 0;
     }
   for (;;)
     {
        if (!e_app_scope_cgroup(pid, cgroup, sizeof(cgroup)))
          snprintf(cgroup, sizeof(cgroup), "(none)");
        else if (e_app_scope_is_app(cgroup, app_id))
          return pid;
        if (e_app_scope_now() > end)
          {
             snprintf(error, size, "the %s child is in %s, not in a scope of %s",
                      name, cgroup, app_id);
             kill(pid, SIGKILL);
             return 0;
          }
        iterate(data);
        usleep(10 * 1000);
     }
}

#endif
