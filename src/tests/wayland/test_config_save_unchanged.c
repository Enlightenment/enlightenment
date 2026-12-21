/* Saving E's configuration writes a domain only when its encoded data
 * differs from what was last saved or loaded. A save with nothing changed
 * must not touch the files or rotate their backup revisions, while a change
 * to one domain must not rewrite the others.
 *
 * The initial save creates the user's e.cfg and e_bindings.cfg from the
 * staged profile. A second save must leave both alone. Loading the saved
 * bindings, as a startup does, must baseline them from the file so that a
 * save after it still leaves them alone. Changing the desktop count and
 * saving must rewrite e.cfg and leave e_bindings.cfg alone. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "e_wl_testkit.h"
#include "wl-test-client-protocol.h"

#define PROG "test-config-save-unchanged"

typedef struct
{
   int exists;
   dev_t dev;
   ino_t ino;
   off_t size;
   struct timespec mtime;
} File_Stat;

static void
_path_get(Tk *tk, char *buf, size_t size, const char *name)
{
   const char *rundir = getenv("XDG_RUNTIME_DIR");

   if (!rundir) tk_fail(tk, "no XDG_RUNTIME_DIR");
   snprintf(buf, size, "%s/.e/e/config/wltest/%s", rundir, name);
}

static void
_stat_get(const char *path, File_Stat *out)
{
   struct stat st;

   memset(out, 0, sizeof(*out));
   if (stat(path, &st)) return;
   out->exists = 1;
   out->dev = st.st_dev;
   out->ino = st.st_ino;
   out->size = st.st_size;
   out->mtime = st.st_mtim;
}

static int
_same(const File_Stat *a, const File_Stat *b)
{
   if (a->exists != b->exists) return 0;
   if (!a->exists) return 1;
   return (a->dev == b->dev) && (a->ino == b->ino) &&
          (a->size == b->size) &&
          (a->mtime.tv_sec == b->mtime.tv_sec) &&
          (a->mtime.tv_nsec == b->mtime.tv_nsec);
}

static void
_wait_exists(Tk *tk, const char *path, const char *what)
{
   const struct timespec step = { 0, 10 * 1000 * 1000 };
   double end = tk_now() + tk_wait_seconds();

   while (access(path, F_OK))
     {
        if (tk_now() > end) tk_fail(tk, "%s never appeared at %s", what, path);
        tk_sync(tk);
        nanosleep(&step, NULL);
     }
}

static void
_wait_changed(Tk *tk, const char *path, const File_Stat *before,
              const char *what)
{
   const struct timespec step = { 0, 10 * 1000 * 1000 };
   double end = tk_now() + tk_wait_seconds();
   File_Stat now;

   for (;;)
     {
        _stat_get(path, &now);
        if (now.exists && !_same(&now, before)) return;
        if (tk_now() > end) tk_fail(tk, "%s was not written after a change", what);
        tk_sync(tk);
        nanosleep(&step, NULL);
     }
}

int
main(void)
{
   struct wl_test *tester;
   char cfg[4096], bindings[4096], backup[4096];
   File_Stat cfg_stat, bindings_stat, before_cfg, before_bindings;
   Tk *tk;

   tk = tk_connect(PROG);
   if (tk_global_version(tk, "wl_test") < 30) tk_fail(tk, "no wl_test version 30");
   tester = tk_bind(tk, &wl_test_interface, 30);

   _path_get(tk, cfg, sizeof(cfg), "e.cfg");
   _path_get(tk, bindings, sizeof(bindings), "e_bindings.cfg");
   _path_get(tk, backup, sizeof(backup), "e_bindings.cfg.1");

   wl_test_config_save(tester);
   _wait_exists(tk, cfg, "e.cfg");
   _wait_exists(tk, bindings, "e_bindings.cfg");
   tk_sync(tk);

   _stat_get(cfg, &before_cfg);
   _stat_get(bindings, &before_bindings);
   if (access(backup, F_OK) == 0)
     tk_fail(tk, "e_bindings.cfg.1 exists after the first save");

   wl_test_config_save(tester);
   tk_sync(tk);
   _stat_get(cfg, &cfg_stat);
   _stat_get(bindings, &bindings_stat);
   if (!_same(&cfg_stat, &before_cfg))
     tk_fail(tk, "e.cfg was rewritten although nothing changed");
   if (!_same(&bindings_stat, &before_bindings))
     tk_fail(tk, "e_bindings.cfg was rewritten although nothing changed");
   if (access(backup, F_OK) == 0)
     tk_fail(tk, "e_bindings.cfg.1 was made although nothing changed");

   wl_test_config_load_bindings(tester);
   tk_sync(tk);
   wl_test_config_save(tester);
   tk_sync(tk);
   _stat_get(cfg, &cfg_stat);
   _stat_get(bindings, &bindings_stat);
   if (!_same(&cfg_stat, &before_cfg))
     tk_fail(tk, "e.cfg was rewritten although nothing changed after loading");
   if (!_same(&bindings_stat, &before_bindings))
     tk_fail(tk, "e_bindings.cfg was rewritten after loading its baseline");
   if (access(backup, F_OK) == 0)
     tk_fail(tk, "e_bindings.cfg.1 was made after loading its baseline");

   wl_test_desk_count_set(tester, 2, 1);
   tk_sync(tk);
   wl_test_config_save(tester);
   tk_sync(tk);
   _wait_changed(tk, cfg, &before_cfg, "e.cfg");
   _stat_get(bindings, &bindings_stat);
   if (!_same(&bindings_stat, &before_bindings))
     tk_fail(tk, "e_bindings.cfg was rewritten when only the desktop count changed");
   if (access(backup, F_OK) == 0)
     tk_fail(tk, "e_bindings.cfg.1 was made when only the desktop count changed");

   printf(PROG ": ok\n");
   return 0;
}
