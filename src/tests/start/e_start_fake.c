/* A stand-in for enlightenment, run by the real enlightenment_start, that
 * does to its watchdog what E_TEST_FAKE_MODE asks:
 *
 * hang:    stops its main loop in a blocking read, as a real hang does.
 *          Its SIGSEGV handler returns, as E's does on Wayland, so that a
 *          signal brings it back to its main loop, where it then idles for
 *          ever.
 * busy:    spins for ever with no ping, on a machine it does not share.
 * starved: pings through the watchdog's startup time, then is denied a
 *          cpu: it goes SCHED_IDLE on one cpu beside two programs that spin
 *          there, and spins for 2.5 watchdog timeouts before it pings and
 *          exits.
 * starved-forever: is denied a cpu for ever.
 * swapped: pings through the watchdog's startup time, then blocks on page
 *          faults that read its memory back in, for 2.5 watchdog timeouts,
 *          before it pings and exits. It drops the
 *          pages of its own binary for that, which writes "no faults" to
 *          $HOME/fake.txt where the file system does not page them in.
 *
 * starved and swapped write "done" to $HOME/fake.txt when they exit.
 *
 * Run as enlightenment_alert, it writes the signal it is given to
 * $HOME/alert.txt and asks enlightenment_start not to restart. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>

#include "e_start_proto.h"

static int link_fd = -1;
static volatile unsigned long spins = 0;

static void
_fake_send(int msg)
{
   int size = 0;

   send(link_fd, &msg, sizeof(msg), MSG_NOSIGNAL);
   send(link_fd, &size, sizeof(size), MSG_NOSIGNAL);
}

static void
_fake_sigsegv(int sig)
{
   signal(sig, SIG_DFL);
}

static __attribute__((noinline)) void
_fake_e_main_loop_idle(void)
{
   for (;;) pause();
}

static __attribute__((noinline)) void
_fake_e_hang_here(void)
{
   int fds[2];
   char c;

   if (pipe(fds) < 0) return;
   // nothing ever writes: only a signal gets it out
   read(fds[0], &c, 1);
}

static double
_fake_now(void)
{
   struct timespec t;

   clock_gettime(CLOCK_MONOTONIC, &t);
   return (double)t.tv_sec + ((double)t.tv_nsec / 1000000000.0);
}

static double
_fake_timeout(void)
{
   const char *s = getenv("E_TEST_WATCHDOG_TIMEOUT");

   return s ? atof(s) : E_START_PING_TIMEOUT;
}

// past the startup time, after which the watchdog waits a timeout for a ping
static void
_fake_ping_through_startup(void)
{
   double end = _fake_now() +
     (_fake_timeout() * (E_START_STARTUP_TIMEOUT + 1) / E_START_PING_TIMEOUT);

   while (_fake_now() < end)
     {
        _fake_send(E_START_MSG_PING);
        usleep(_fake_timeout() * 250000);
     }
}

static void
_fake_note(const char *what)
{
   const char *home = getenv("HOME");
   char path[4096];
   FILE *f;

   snprintf(path, sizeof(path), "%s/fake.txt", home ? home : ".");
   f = fopen(path, "w");
   if (!f) return;
   fprintf(f, "%s\n", what);
   fclose(f);
}

static void
_fake_spin_until(double end)
{
   while ((end <= 0.0) || (_fake_now() < end)) spins++;
}

static void
_fake_starve(double end)
{
   cpu_set_t cpus;
   struct sched_param param = { 0 };
   int i;

   CPU_ZERO(&cpus);
   CPU_SET(sched_getcpu(), &cpus);
   sched_setaffinity(0, sizeof(cpus), &cpus);
   for (i = 0; i < 2; i++)
     {
        if (fork() != 0) continue;
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        _fake_spin_until(0.0);
     }
   if (sched_setscheduler(0, SCHED_IDLE, &param) < 0)
     perror("e_start_fake: SCHED_IDLE");
   _fake_spin_until(end);
}

static unsigned long
_fake_majflt(void)
{
   char buf[1024], *p;
   unsigned long n = 0;
   FILE *f = fopen("/proc/thread-self/stat", "r");

   if (!f) return 0;
   p = fgets(buf, sizeof(buf), f);
   fclose(f);
   if ((p) && ((p = strrchr(buf, ')'))))
     sscanf(p + 1, " %*c %*d %*d %*d %*d %*d %*u %*u %*u %lu", &n);
   return n;
}

// 0 when no page had to be read back in
static int
_fake_swapped(double end)
{
   struct stat st;
   unsigned long before = _fake_majflt();
   volatile const char *pages;
   size_t i, page = sysconf(_SC_PAGESIZE);
   int fd = open("/proc/self/exe", O_RDONLY);

   if ((fd < 0) || (fstat(fd, &st) < 0)) return 0;
   pages = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
   if (pages == MAP_FAILED) return 0;
   while (_fake_now() < end)
     {
        madvise((void *)pages, st.st_size, MADV_DONTNEED);
        posix_fadvise(fd, 0, st.st_size, POSIX_FADV_DONTNEED);
        for (i = 0; i < (size_t)st.st_size; i += page) (void)pages[i];
        usleep(100000);
     }
   return _fake_majflt() != before;
}

static int
_fake_alert(int argc, char **argv)
{
   const char *home = getenv("HOME");
   char path[4096];
   FILE *f;

   snprintf(path, sizeof(path), "%s/alert.txt", home ? home : ".");
   f = fopen(path, "w");
   if (!f) return 1;
   fprintf(f, "%s\n", (argc > 1) ? argv[1] : "");
   fclose(f);
   return 101;
}

int
main(int argc, char **argv)
{
   const char *mode = getenv("E_TEST_FAKE_MODE");
   const char *fd = getenv(E_START_FD_ENV);
   const char *base = strrchr(argv[0], '/');
   struct sigaction action;

   base = base ? base + 1 : argv[0];
   if (!strcmp(base, "enlightenment_alert")) return _fake_alert(argc, argv);
   if ((!fd) || (!mode))
     {
        fprintf(stderr, "e_start_fake: no %s or E_TEST_FAKE_MODE\n",
                E_START_FD_ENV);
        return 1;
     }
   link_fd = atoi(fd);

   memset(&action, 0, sizeof(action));
   action.sa_handler = _fake_sigsegv;
   sigaction(SIGSEGV, &action, NULL);

   _fake_send(E_START_MSG_PING);
   _fake_send(E_START_MSG_READY);
   if (!strcmp(mode, "hang"))
     {
        _fake_e_hang_here();
        _fake_e_main_loop_idle();
     }
   else if (!strcmp(mode, "busy"))
     _fake_spin_until(0.0);
   else if (!strcmp(mode, "starved-forever"))
     {
        _fake_ping_through_startup();
        _fake_starve(0.0);
     }
   else if ((!strcmp(mode, "starved")) || (!strcmp(mode, "swapped")))
     {
        double end;

        _fake_ping_through_startup();
        end = _fake_now() + (2.5 * _fake_timeout());

        if (!strcmp(mode, "starved")) _fake_starve(end);
        else if (!_fake_swapped(end))
          {
             _fake_note("no faults");
             return 0;
          }
        _fake_send(E_START_MSG_PING);
        _fake_send(E_START_MSG_STOPPING);
        _fake_note("done");
        return 0;
     }
   fprintf(stderr, "e_start_fake: unknown mode %s\n", mode);
   return 1;
}
