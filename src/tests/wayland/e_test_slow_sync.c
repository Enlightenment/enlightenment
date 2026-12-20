/* Preloaded in E by the config-save-slow-disk test: the first fdatasync() of
 * a configuration file E saves (a *.cfg.tmp) takes E_TEST_SLOW_SYNC
 * seconds, as on a disk that is busy writing back, and creates
 * $XDG_RUNTIME_DIR/slow-sync-started when it starts, for the test to wait
 * on. Any other fdatasync() is left alone. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SUFFIX ".cfg.tmp"

static int slowed = 0;

static int
_config_file_is(int fd)
{
   char link[64], path[4096];
   ssize_t len;

   snprintf(link, sizeof(link), "/proc/self/fd/%i", fd);
   len = readlink(link, path, sizeof(path) - 1);
   if (len < (ssize_t)strlen(SUFFIX)) return 0;
   path[len] = 0;
   return !strcmp(path + len - strlen(SUFFIX), SUFFIX);
}

static void
_started_mark(void)
{
   const char *dir = getenv("XDG_RUNTIME_DIR");
   char path[4096];
   int fd;

   if (!dir) return;
   snprintf(path, sizeof(path), "%s/slow-sync-started", dir);
   fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
   if (fd >= 0) close(fd);
}

int
fdatasync(int fd)
{
   int (*real)(int) = (int (*)(int))dlsym(RTLD_NEXT, "fdatasync");
   const char *s = getenv("E_TEST_SLOW_SYNC");

   if ((s) && (_config_file_is(fd)) &&
       (!__atomic_exchange_n(&slowed, 1, __ATOMIC_SEQ_CST)))
     {
        _started_mark();
        sleep(atoi(s));
     }
   return real(fd);
}
