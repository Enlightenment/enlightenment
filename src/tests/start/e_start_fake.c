/* A stand-in for enlightenment, run by the real enlightenment_start, that
 * does to its watchdog what E_TEST_FAKE_MODE asks:
 *
 * hang:  stops its main loop in a blocking read, as a real hang does. Its
 *        SIGSEGV handler returns, as E's does on Wayland, so that a signal
 *        brings it back to its main loop, where it then idles for ever.
 *
 * Run as enlightenment_alert, it writes the signal it is given to
 * $HOME/alert.txt and asks enlightenment_start not to restart. */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>

#include "e_start_proto.h"

static int link_fd = -1;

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
   fprintf(stderr, "e_start_fake: unknown mode %s\n", mode);
   return 1;
}
