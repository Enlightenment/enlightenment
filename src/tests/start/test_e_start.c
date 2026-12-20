/* Runs the real enlightenment_start on e_start_fake, as enlightenment and
 * as enlightenment_alert, in a prefix and a HOME of its own, and checks what
 * its watchdog does to the E_TEST_FAKE_MODE it is given:
 *
 * hang:    the watchdog fires, and the backtrace in ~/.e-crashdump.txt is
 *          that of the hang, not of the main loop the hung E went back to on
 *          the watchdog's SIGSEGV. What the watchdog says lands in
 *          ~/.e-log.log, with what the hung E logged.
 * busy:    the watchdog fires, and does not take it for starved.
 * starved, swapped: the watchdog waits for the starved E, which pings again
 *          and exits.
 * starved-forever: the watchdog waits, but not for ever.
 *
 * E_TEST_START_DISPLAY gives enlightenment_start a DISPLAY, as on X11. No
 * X server is needed: the stand-in never opens it.
 *
 * usage: test_e_start <enlightenment_start> <e_start_fake> */
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>

#define PROG "test-e-start"
// the watchdog timeout the test runs enlightenment_start with, in seconds
#define TIMEOUT "2"
// all a run may take: the watchdog, gdb on a slow machine and the alert
#define RUN_SECONDS 90

static char dir[] = "/tmp/e-start-test.XXXXXX";
static char home[1024];

static void
_cleanup(void)
{
   char cmd[4200];

   if (getenv("E_TEST_KEEP"))
     {
        fprintf(stderr, PROG ": kept %s\n", dir);
        return;
     }
   snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
   if (system(cmd) != 0) fprintf(stderr, PROG ": cannot remove %s\n", dir);
}

static int __attribute__((format(printf, 1, 2)))
_fail(const char *fmt, ...)
{
   va_list args;

   va_start(args, fmt);
   fprintf(stderr, PROG ": FAIL: ");
   vfprintf(stderr, fmt, args);
   fprintf(stderr, "\n");
   va_end(args);
   return 1;
}

static int
_mkdirs(const char *path)
{
   char buf[4096];
   char *p;

   snprintf(buf, sizeof(buf), "%s", path);
   for (p = buf + 1; *p; p++)
     {
        if (*p != '/') continue;
        *p = 0;
        if ((mkdir(buf, 0700) < 0) && (errno != EEXIST)) return -1;
        *p = '/';
     }
   if ((mkdir(buf, 0700) < 0) && (errno != EEXIST)) return -1;
   return 0;
}

static int
_touch(const char *path)
{
   FILE *f = fopen(path, "w");

   if (!f) return -1;
   fclose(f);
   return 0;
}

// the whole file as a string, or NULL. the caller frees it
static char *
_slurp(const char *path)
{
   FILE *f = fopen(path, "r");
   char *buf;
   long size;

   if (!f) return NULL;
   fseek(f, 0, SEEK_END);
   size = ftell(f);
   fseek(f, 0, SEEK_SET);
   buf = calloc(1, size + 1);
   if ((buf) && (fread(buf, 1, size, f) != (size_t)size))
     {
        free(buf);
        buf = NULL;
     }
   fclose(f);
   return buf;
}

static int
_prefix_make(const char *fake)
{
   char path[4096], target[4096];

   snprintf(path, sizeof(path), "%s/prefix/bin", dir);
   if (_mkdirs(path) < 0) return -1;
   snprintf(path, sizeof(path), "%s/prefix/lib/enlightenment/utils", dir);
   if (_mkdirs(path) < 0) return -1;
   snprintf(path, sizeof(path), "%s/prefix/share/enlightenment", dir);
   if (_mkdirs(path) < 0) return -1;
   snprintf(path, sizeof(path), "%s/prefix/share/enlightenment/AUTHORS", dir);
   if (_touch(path) < 0) return -1;
   if (!realpath(fake, target)) return -1;
   snprintf(path, sizeof(path), "%s/prefix/bin/enlightenment", dir);
   if (symlink(target, path) < 0) return -1;
   snprintf(path, sizeof(path),
            "%s/prefix/lib/enlightenment/utils/enlightenment_alert", dir);
   if (symlink(target, path) < 0) return -1;
   snprintf(home, sizeof(home), "%s/home/.e/e", dir);
   if (_mkdirs(home) < 0) return -1;
   // a crash dump rather than a restart when the watchdog fires
   snprintf(path, sizeof(path), "%s/home/.e/e/watchdog-crash", dir);
   if (_touch(path) < 0) return -1;
   snprintf(home, sizeof(home), "%s/home", dir);
   return 0;
}

static void
_env_set(const char *var, const char *sub)
{
   char buf[4096];

   snprintf(buf, sizeof(buf), "%s%s", dir, sub);
   setenv(var, buf, 1);
}

// runs enlightenment_start to its end. returns its wait status, or -1
static int
_e_start_run(const char *e_start, const char *mode)
{
   char log[4096];
   pid_t pid;
   int status, i;

   snprintf(log, sizeof(log), "%s/e_start.log", dir);
   pid = fork();
   if (pid < 0) return -1;
   if (pid == 0)
     {
        FILE *f = freopen(log, "w", stderr);

        if (!f) _exit(1);
        dup2(2, 1);
        setenv("HOME", home, 1);
        _env_set("E_PREFIX", "/prefix");
        _env_set("E_BIN_DIR", "/prefix/bin");
        _env_set("E_LIB_DIR", "/prefix/lib");
        _env_set("E_DATA_DIR", "/prefix/share/enlightenment");
        unsetenv("E_HOME");
        // on X11, the alert comes up before e is killed, not after
        if (getenv("E_TEST_START_DISPLAY"))
          setenv("DISPLAY", getenv("E_TEST_START_DISPLAY"), 1);
        else
          unsetenv("DISPLAY");
        unsetenv("WAYLAND_DISPLAY");
        unsetenv("E_NO_WATCHDOG");
        // no dbus-launch, no systemd and no warning to sleep on
        setenv("DBUS_SESSION_BUS_ADDRESS", "disabled:", 1);
        setenv("E_WL_FORCE", "buffer", 1);
        setenv("E_TEST_WATCHDOG_TIMEOUT", TIMEOUT, 1);
        setenv("E_TEST_FAKE_MODE", mode, 1);
        execl(e_start, "enlightenment_start", (char *)NULL);
        _exit(1);
     }
   for (i = 0; i < (RUN_SECONDS * 10); i++)
     {
        if (waitpid(pid, &status, WNOHANG) == pid) return status;
        usleep(100000);
     }
   fprintf(stderr, PROG ": enlightenment_start still runs after %i s\n",
           RUN_SECONDS);
   kill(pid, SIGKILL);
   waitpid(pid, &status, 0);
   return -1;
}

static void
_log_dump(const char *name)
{
   char path[4096];
   char *s;

   snprintf(path, sizeof(path), "%s/%s", dir, name);
   s = _slurp(path);
   if (!s) return;
   fprintf(stderr, "---- %s\n%s---- end of %s\n", name, s, name);
   free(s);
}

// 1 when the log of e holds what
static int
_e_log_says(const char *what)
{
   char path[4096];
   char *log;
   int said;

   snprintf(path, sizeof(path), "%s/.e-log.log", home);
   log = _slurp(path);
   said = (log) && (strstr(log, what));
   free(log);
   return said;
}

// 1 when the watchdog said it found e starved
static int
_starved_said(void)
{
   return _e_log_says("starved, not hung");
}

static int
_alert_given(void)
{
   char path[4096];

   snprintf(path, sizeof(path), "%s/alert.txt", home);
   return !access(path, F_OK);
}

static int
_check_busy(void)
{
   if (!_alert_given()) return _fail("the watchdog did not fire on a spin");
   if (_starved_said()) return _fail("the watchdog took a spin for starved");
   return 0;
}

static int
_check_starved(void)
{
   char path[4096];
   char *note;
   int ret = 0;

   snprintf(path, sizeof(path), "%s/fake.txt", home);
   note = _slurp(path);
   if ((note) && (!strcmp(note, "no faults\n")))
     {
        printf(PROG ": SKIP: dropped pages are not read back in here\n");
        ret = 77;
     }
   else if (_alert_given())
     ret = _fail("the watchdog fired on a starved e");
   else if (!_starved_said())
     ret = _fail("the watchdog did not say e was starved");
   else if ((!note) || (strcmp(note, "done\n")))
     ret = _fail("e did not get to its end");
   free(note);
   return ret;
}

static int
_check_starved_forever(void)
{
   if (!_alert_given())
     return _fail("the watchdog waited for ever on a starved e");
   if (!_starved_said()) return _fail("the watchdog did not say e was starved");
   return 0;
}

static int
_check_hang(void)
{
   char path[4096];
   char *alert, *dump;
   int ret = 0;

   if (system("gdb --version > /dev/null 2>&1") != 0)
     {
        printf(PROG ": SKIP: no gdb to take a backtrace\n");
        return 77;
     }
   snprintf(path, sizeof(path), "%s/alert.txt", home);
   alert = _slurp(path);
   snprintf(path, sizeof(path), "%s/.e-crashdump.txt", home);
   dump = _slurp(path);
   if (!alert)
     ret = _fail("the watchdog did not fire on a hang");
   else if (strcmp(alert, "11\n"))
     ret = _fail("the alert was given signal %s, not SIGSEGV", alert);
   else if (!dump)
     ret = _fail("no backtrace in %s", path);
   else if (!strstr(dump, "This is a hang, not a crash"))
     ret = _fail("the backtrace does not say it is of a hang");
   else if (!strstr(dump, "_fake_e_hang_here"))
     ret = _fail("the backtrace is not that of the hang:\n%s", dump);
   else if (!_e_log_says("WD: Enlightenment main loop hung"))
     ret = _fail("the watchdog did not say it fired in ~/.e-log.log");
   free(alert);
   free(dump);
   return ret;
}

int
main(int argc, char **argv)
{
   const char *mode = getenv("E_TEST_FAKE_MODE");
   int ret, status;

   if ((argc != 3) || (!mode))
     {
        fprintf(stderr, "usage: E_TEST_FAKE_MODE=<mode> " PROG
                " <enlightenment_start> <e_start_fake>\n");
        return 1;
     }
   if (!mkdtemp(dir)) return _fail("cannot make %s", dir);
   atexit(_cleanup);
   if (_prefix_make(argv[2]) < 0) return _fail("cannot set up %s", dir);

   status = _e_start_run(argv[1], mode);
   if (status == -1) ret = 1;
   else if (!strcmp(mode, "hang")) ret = _check_hang();
   else if (!strcmp(mode, "busy")) ret = _check_busy();
   else if ((!strcmp(mode, "starved")) || (!strcmp(mode, "swapped")))
     ret = _check_starved();
   else if (!strcmp(mode, "starved-forever")) ret = _check_starved_forever();
   else ret = _fail("unknown mode %s", mode);

   if (ret == 1)
     {
        _log_dump("e_start.log");
        _log_dump("home/.e-log.log");
     }
   else if (ret == 0)
     printf(PROG ": ok, %s\n", mode);
   return ret;
}
