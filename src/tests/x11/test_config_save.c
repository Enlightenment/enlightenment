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
#include <sys/stat.h>

#include "x11_testkit.h"

#define WAIT_SECONDS 10.0

typedef struct
{
   Eina_Bool exists;
   dev_t dev;
   ino_t ino;
   off_t size;
   struct timespec mtime;
} File_Stat;

static void
_path_get(char *buf, size_t size, const char *name)
{
   const char *home = getenv("HOME");

   if (!home) xtk_fail("no HOME");
   snprintf(buf, size, "%s/.e/e/config/wltest/%s", home, name);
}

static void
_stat_get(const char *path, File_Stat *out)
{
   struct stat st;

   memset(out, 0, sizeof(*out));
   if (stat(path, &st)) return;
   out->exists = EINA_TRUE;
   out->dev = st.st_dev;
   out->ino = st.st_ino;
   out->size = st.st_size;
   out->mtime = st.st_mtim;
}

static Eina_Bool
_same(const File_Stat *a, const File_Stat *b)
{
   if (a->exists != b->exists) return EINA_FALSE;
   if (!a->exists) return EINA_TRUE;
   return (a->dev == b->dev) && (a->ino == b->ino) &&
          (a->size == b->size) &&
          (a->mtime.tv_sec == b->mtime.tv_sec) &&
          (a->mtime.tv_nsec == b->mtime.tv_nsec);
}

static Ecore_X_Window
_probe_find(void)
{
   unsigned int window = 0;
   double end = ecore_time_get() + WAIT_SECONDS;

   while (ecore_time_get() < end)
     {
        if ((ecore_x_window_prop_card32_get(ecore_x_window_root_first_get(),
                                            ecore_x_atom_get("_E_TEST_CONFIG_WINDOW"),
                                            &window, 1) == 1) && window)
          return window;
        xtk_settle(0.05);
     }
   xtk_fail("E has no config_test window: is the module loaded?");
   return 0;
}

static void
_prop_wait(Ecore_X_Window probe, const char *name, unsigned int want)
{
   unsigned int value = 0;
   double end = ecore_time_get() + WAIT_SECONDS;

   while (ecore_time_get() < end)
     {
        if ((ecore_x_window_prop_card32_get(probe, ecore_x_atom_get(name),
                                            &value, 1) == 1) &&
            (value >= want))
          return;
        xtk_settle(0.05);
     }
   xtk_fail("E never reported %s %u", name, want);
}

static void
_save(Ecore_X_Window probe, unsigned int *seq)
{
   (*seq)++;
   ecore_x_window_prop_card32_set(probe, ecore_x_atom_get("_E_TEST_CONFIG_SAVE"),
                                  seq, 1);
   _prop_wait(probe, "_E_TEST_CONFIG_SAVED", *seq);
}

static void
_desk_count_set(Ecore_X_Window probe, unsigned int *seq,
                unsigned int x, unsigned int y)
{
   unsigned int count[2] = { x, y };

   (*seq)++;
   ecore_x_window_prop_card32_set(probe, ecore_x_atom_get("_E_TEST_CONFIG_DESK_COUNT"),
                                  count, 2);
   _prop_wait(probe, "_E_TEST_CONFIG_DESK_COUNTED", *seq);
}

static void
_load_bindings(Ecore_X_Window probe, unsigned int *seq)
{
   (*seq)++;
   ecore_x_window_prop_card32_set(probe,
                                  ecore_x_atom_get("_E_TEST_CONFIG_LOAD_BINDINGS"),
                                  seq, 1);
   _prop_wait(probe, "_E_TEST_CONFIG_LOADED", *seq);
}

static void
_wait_exists(const char *path, const char *what)
{
   double end = ecore_time_get() + WAIT_SECONDS;

   while (access(path, F_OK))
     {
        if (ecore_time_get() > end)
          xtk_fail("%s never appeared at %s", what, path);
        xtk_settle(0.05);
     }
}

static void
_wait_changed(const char *path, const File_Stat *before, const char *what)
{
   double end = ecore_time_get() + WAIT_SECONDS;
   File_Stat now;

   for (;;)
     {
        _stat_get(path, &now);
        if (now.exists && !_same(&now, before)) return;
        if (ecore_time_get() > end)
          xtk_fail("%s was not written after a change", what);
        xtk_settle(0.05);
     }
}

int
main(int argc, char **argv)
{
   Ecore_X_Window probe;
   unsigned int saves = 0, desk_counts = 0, loads = 0;
   char cfg[4096], bindings[4096], backup[4096];
   File_Stat cfg_stat, bindings_stat, before_cfg, before_bindings;

   xtk_init(argc, argv, "test-x11-config-save");
   probe = _probe_find();

   _path_get(cfg, sizeof(cfg), "e.cfg");
   _path_get(bindings, sizeof(bindings), "e_bindings.cfg");
   _path_get(backup, sizeof(backup), "e_bindings.cfg.1");

   _save(probe, &saves);
   _wait_exists(cfg, "e.cfg");
   _wait_exists(bindings, "e_bindings.cfg");

   _stat_get(cfg, &before_cfg);
   _stat_get(bindings, &before_bindings);
   if (access(backup, F_OK) == 0)
     xtk_fail("e_bindings.cfg.1 exists after the first save");

   _save(probe, &saves);
   _stat_get(cfg, &cfg_stat);
   _stat_get(bindings, &bindings_stat);
   if (!_same(&cfg_stat, &before_cfg))
     xtk_fail("e.cfg was rewritten although nothing changed");
   if (!_same(&bindings_stat, &before_bindings))
     xtk_fail("e_bindings.cfg was rewritten although nothing changed");
   if (access(backup, F_OK) == 0)
     xtk_fail("e_bindings.cfg.1 was made although nothing changed");

   _load_bindings(probe, &loads);
   _save(probe, &saves);
   _stat_get(cfg, &cfg_stat);
   _stat_get(bindings, &bindings_stat);
   if (!_same(&cfg_stat, &before_cfg))
     xtk_fail("e.cfg was rewritten although nothing changed after loading");
   if (!_same(&bindings_stat, &before_bindings))
     xtk_fail("e_bindings.cfg was rewritten after loading its baseline");
   if (access(backup, F_OK) == 0)
     xtk_fail("e_bindings.cfg.1 was made after loading its baseline");

   _desk_count_set(probe, &desk_counts, 2, 1);
   _save(probe, &saves);
   _wait_changed(cfg, &before_cfg, "e.cfg");
   _stat_get(bindings, &bindings_stat);
   if (!_same(&bindings_stat, &before_bindings))
     xtk_fail("e_bindings.cfg was rewritten when only the desktop count changed");
   if (access(backup, F_OK) == 0)
     xtk_fail("e_bindings.cfg.1 was made when only the desktop count changed");

   printf("test-x11-config-save: ok\n");
   ecore_x_shutdown();
   elm_shutdown();
   return 0;
}
