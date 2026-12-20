#include "config.h"
#include <stdio.h>
#include <unistd.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <dlfcn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <poll.h>
#include <sys/socket.h>
#ifdef HAVE_PRCTL
# include <sys/prctl.h>
#elif defined(HAVE_PROCCTL)
# include <sys/procctl.h>
#endif

/* the ptrace interface used here is really linux specific -
 * FreeBSD, NetBSD and Mac OS X use slightly different ptrace API that should
 * still be feasible to use (but not compatible), OpenBSD uses a really old
 * version of the FreeBSD API that lacks required functionality we need, and
 * Solaris doesn't have ptrace at all
 */
#ifdef HAVE_SYS_PTRACE_H
# ifdef __linux__
#  include <sys/ptrace.h>
# else
#  undef HAVE_SYS_PTRACE_H
# endif
#endif

#include <fcntl.h>
#ifdef HAVE_ALLOCA_H
# include <alloca.h>
#endif
#include <signal.h>
#include <errno.h>

# if !defined (__FreeBSD__) && !defined (__OpenBSD__)
#  ifdef HAVE_MALLOC_H
#   include <malloc.h>
#  endif
# endif

#include <Eina.h>

#include "e_start_proto.h"
#include "e_start_systemd.h"

#ifdef HAVE_CLOCK_GETTIME
# include <time.h>
#endif

static double
_tim(void)
{
#ifdef HAVE_CLOCK_GETTIME
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + (((double)t.tv_nsec) / 1000000000.0);
#else
  struct timeval timev;

  gettimeofday(&timev, NULL);
  return (double)timev.tv_sec + (((double)timev.tv_usec) / 1000000.0);
#endif
}

#define L(fmt, args...) \
   do { \
     fprintf(stderr, "[%1.5f] " fmt "\n", _tim(), ##args); \
   } while (0)
#define LF(f, fmt, args...) \
   do { \
     fprintf(f, "[%1.5f] " fmt "\n", _tim(), ##args); \
   } while (0)
#define LB(buf, size, fmt, args...) \
   do { \
     snprintf(buf, size, "[%1.5f] " fmt "\n", _tim(), ##args); \
   } while (0)


#define myasprintf(__b, __fmt, args...) do { \
   char __bb[sizeof(__fmt) + 1]; \
   int __cnt = snprintf(__bb, sizeof(__bb), __fmt, ##args); \
   if (__cnt >= 0) { \
      *(__b) = alloca(__cnt + 1); \
      snprintf(*(__b), __cnt + 1, __fmt, ##args); \
   } \
} while (0)

#ifdef E_API
# undef E_API
#endif
#ifdef WIN32
# ifdef BUILDING_DLL
#  define E_API __declspec(dllexport)
# else
#  define E_API __declspec(dllimport)
# endif
#else
# ifdef __GNUC__
#  if __GNUC__ >= 4
/* BROKEN in gcc 4 on amd64 */
#   if 0
#    pragma GCC visibility push(hidden)
#   endif
#   define E_API __attribute__ ((visibility("default")))
#  else
#   define E_API
#  endif
# else
#  define E_API
# endif
#endif

static Eina_Bool stop_ptrace = EINA_FALSE;
// our end of the socketpair to the running enlightenment, -1 if none
static int _link_fd = -1;
// self-pipe: signal handlers write a byte so poll() wakes up
static int _wake_pipe[2] = { -1, -1 };
// set by SIGUSR1: tell the wait loop to return EINTR once so we detach
static volatile sig_atomic_t _detach_pending = 0;
// set by SIGTERM/SIGINT when we own the session target: leave and stop it
static volatile sig_atomic_t _term_sig = 0;
// when enlightenment counts as hung (_tim() time), 0.0 when not watching
static double _wd_deadline = 0.0;
// _tim() of the last message from enlightenment, or of its fork
static double _wd_last_heard = 0.0;
// E_START_PING_TIMEOUT, or E_TEST_WATCHDOG_TIMEOUT for the tests. the other
// timeouts of the watchdog keep their ratio to it
static double _wd_timeout = E_START_PING_TIMEOUT;

// what the kernel counts for the main thread of enlightenment, which runs
// its main loop
typedef struct
{
   unsigned long long run_ns;  // on a cpu
   unsigned long long wait_ns; // runnable, waiting for a cpu
   unsigned long      majflt;  // page faults that read memory back in
   char               state;   // R when on a cpu or waiting for one
} E_Start_Thread_Times;

// the counters when enlightenment was last heard, or last found starved
static E_Start_Thread_Times _wd_seen;
static double _wd_seen_time = 0.0;
static Eina_Bool _wd_seen_ok = EINA_FALSE;

static void  env_set(const char *var, const char *val);
E_API int    prefix_determine(char *argv0);

static void
env_set(const char *var, const char *val)
{
   if (val)
     {
#ifdef HAVE_SETENV
        setenv(var, val, 1);
#else
        char *buf;
        size_t size = strlen(var) + 1 + strlen(val) + 1;

        // yes - this does leak. we know. intentional if we set the same
        // env multiple times because we likely won't and alloca is wrong
        // as we lose the env content on the stack. but becomes part of
        // the environment so it has to stay around after putenv is called
        buf = malloc(size);
        sprintf(buf, "%s=%s", var, val);
        putenv(buf);
#endif
     }
   else
     {
#ifdef HAVE_UNSETENV
        unsetenv(var);
#else
        if (getenv(var)) putenv(var);
#endif
     }
}

/* local subsystem globals */
static Eina_Prefix *pfx = NULL;

/* externally accessible functions */
E_API int
prefix_determine(char *argv0)
{
   pfx = eina_prefix_new(argv0, prefix_determine,
                         "E", "enlightenment", "AUTHORS",
                         PACKAGE_BIN_DIR, PACKAGE_LIB_DIR,
                         PACKAGE_DATA_DIR, LOCALE_DIR);
   if (!pfx) return 0;
   return 1;
}

static void
copy_args(char **dst, char **src, size_t count)
{
   for (; count > 0; count--, dst++, src++) *dst = *src;
}

static void
_env_path_prepend(const char *env, const char *path)
{
   char *p, *s;
   const char *p2;
   int len = 0, len2 = 0;

   if (!path) return;

   p = getenv(env);
   p2 = path;
   len2 = strlen(p2);
   if (p)
     {
        len = strlen(p);
        // path already there at the start. don't prepend. :)
        if ((!strcmp(p, p2)) ||
            ((len > len2) &&
             (!strncmp(p, p2, len2)) &&
             (p[len2] == ':')))
          return;
     }
   s = malloc(len + 1 + len2 + 1);
   if (s)
     {
        s[0] = 0;
        strcat(s, p2);
        if (p)
          {
             if (p[0] != ':') strcat(s, ":");
             strcat(s, p);
          }
        env_set(env, s);
        free(s);
     }
}

static void
_env_path_append(const char *env, const char *path)
{
   char *p, *s;
   const char *p2;
   int len = 0, len2 = 0;

   if (!path) return;

   p = getenv(env);
   p2 = path;
   len2 = strlen(p2);
   if (p)
     {
        len = strlen(p);
        // path already there at the end. don't append. :)
        if ((!strcmp(p, p2)) ||
            ((len > len2) &&
             (!strcmp((p + len - len2), p2)) &&
             (p[len - len2 - 1] == ':')))
          return;
     }
   s = malloc(len + 1 + len2 + 1);
   if (s)
     {
        s[0] = 0;
        if (p)
          {
             strcat(s, p);
             if (len > 0)
               {
                  if (s[len - 1] != ':') strcat(s, ":");
               }
          }
        strcat(s, p2);
        env_set(env, s);
        free(s);
     }
}

// wake poll() from a signal handler. a full pipe is fine: already awake
static void
_e_start_wake(void)
{
   int err = errno;
   char c = 0;

   if (write(_wake_pipe[1], &c, 1) < 0) { /* full is fine */ }
   errno = err;
}

static void
_sigusr1(int x EINA_UNUSED, siginfo_t *info EINA_UNUSED, void *data EINA_UNUSED)
{
   struct sigaction action;

   // release ptrace
   stop_ptrace = EINA_TRUE;
   _detach_pending = 1;
   // wake poll() even if we were not blocked in it yet
   _e_start_wake();

   action.sa_sigaction = _sigusr1;
   action.sa_flags = SA_RESETHAND;
   sigemptyset(&action.sa_mask);
   sigaction(SIGUSR1, &action, NULL);
}

// SIGUSR2/SIGHUP used to carry the desklock state from enlightenment. they
// now come over the socketpair, but keep surviving them as we always did.
// a handler (not SIG_IGN) so execve resets it for enlightenment.
static void
_sig_nop(int x EINA_UNUSED)
{
}

static void
_sigchld(int x EINA_UNUSED)
{
   _e_start_wake();
}

static void
_sigterm(int sig)
{
   _term_sig = sig;
   _e_start_wake();
}

static void
_e_start_wd_fire(pid_t child)
{
   const char *eh = getenv("E_HOME"), *h = getenv("HOME");
   char path[PATH_MAX];

   _wd_deadline = 0.0;
   L("WD: Enlightenment main loop hung. No message for too long");
   // same rules as e_user_dir_get()
   if (eh) snprintf(path, sizeof(path), "%s/e/watchdog-crash", eh);
   else snprintf(path, sizeof(path), "%s/.e/e/watchdog-crash", h ? h : "");
   if (!access(path, F_OK))
     {
        L("WD: Forcing a SEGV crash to get a backtrace - see ~/.e-crashdump.txt");
        kill(child, SIGSEGV);
     }
   else
     {
        L("WD: Killing Enlightenment allowing it to be restarted to un-block");
        // restart like the old in-process watchdog's exit 121
        putenv("E_RESTART_OK=1");
        kill(child, SIGKILL);
     }
}

// EINA_FALSE when the kernel does not tell. without CONFIG_SCHED_INFO the
// schedstat times read 0. the kernel adds a wait to wait_ns when the thread
// gets a cpu again: the wait of a thread still waiting is not in it yet
static Eina_Bool
_e_start_thread_times_get(pid_t child, E_Start_Thread_Times *t)
{
   char path[64], buf[1024], *p;
   FILE *f;
   int n;

   snprintf(path, sizeof(path), "/proc/%i/task/%i/schedstat", child, child);
   if (!(f = fopen(path, "r"))) return EINA_FALSE;
   n = fscanf(f, "%llu %llu", &t->run_ns, &t->wait_ns);
   fclose(f);
   if (n != 2) return EINA_FALSE;
   snprintf(path, sizeof(path), "/proc/%i/task/%i/stat", child, child);
   if (!(f = fopen(path, "r"))) return EINA_FALSE;
   p = fgets(buf, sizeof(buf), f);
   fclose(f);
   // the name in () may hold anything: the fields follow the last )
   if ((!p) || (!(p = strrchr(buf, ')')))) return EINA_FALSE;
   return sscanf(p + 1, " %c %*d %*d %*d %*d %*d %*u %*u %*u %lu",
                 &t->state, &t->majflt) == 2;
}

static void
_e_start_wd_seen(pid_t child)
{
   _wd_seen_time = _tim();
   _wd_seen_ok = _e_start_thread_times_get(child, &_wd_seen);
}

// at the deadline: EINA_TRUE, with a later deadline, when e did not hang but
// was starved, by programs taking the cpus or by its memory being swapped
// out. it then read memory back in, or it ran for less than a quarter of
// its silence while it waits for a cpu now, or waited for one for a quarter
// of it. a hung e does neither: it sleeps in a call that does not return,
// or it spins on the cpus it gets. never past E_START_STARVED_TIMEOUT of
// silence: e can hang under load too
static Eina_Bool
_e_start_wd_starved(pid_t child)
{
   E_Start_Thread_Times now;
   double t = _tim(), window = t - _wd_seen_time;
   double cap = _wd_last_heard +
     (_wd_timeout * E_START_STARVED_TIMEOUT / E_START_PING_TIMEOUT);
   double ran, waited;
   unsigned long faults;

   if ((!_wd_seen_ok) || (t >= cap)) return EINA_FALSE;
   if (!_e_start_thread_times_get(child, &now)) return EINA_FALSE;
   ran = (double)(now.run_ns - _wd_seen.run_ns) / 1000000000.0;
   waited = (double)(now.wait_ns - _wd_seen.wait_ns) / 1000000000.0;
   faults = now.majflt - _wd_seen.majflt;
   if ((!faults) &&
       (((ran * 4.0) >= window) ||
        ((now.state != 'R') && ((waited * 4.0) < window))))
     return EINA_FALSE;
   L("WD: Enlightenment silent for %1.1fs, starved, not hung: in the last "
     "%1.1fs it ran %1.1fs, waited %1.1fs for a cpu%s and read memory back "
     "in %lu times", t - _wd_last_heard, window, ran, waited,
     (now.state == 'R') ? " and waits for one now" : "", faults);
   // the next delay takes new proof
   _wd_seen = now;
   _wd_seen_time = t;
   _wd_deadline = t + _wd_timeout;
   if (_wd_deadline > cap) _wd_deadline = cap;
   return EINA_TRUE;
}

// the tests watch a stand-in enlightenment, and cannot wait minutes on it
static void
_e_start_wd_timeout_init(void)
{
   const char *s = getenv("E_TEST_WATCHDOG_TIMEOUT");

   if ((s) && (atof(s) > 0.0)) _wd_timeout = atof(s);
}

static void
_e_start_link_msg(pid_t child, int msg, int size)
{
   double d = _tim() + _wd_timeout;
   void *data = NULL;
   ssize_t r;

   if (size > 0)
     {
       // let's limit payload max to 64k - can change in future if needed
       if (size > (1024 * 64))
         {
           L("LNK: sanity check. payload size > 64k");
           return;
         }
       data = malloc(size);
       if (data)
         {
           r = recv(_link_fd, data, size, MSG_DONTWAIT);
           free(data);
           if (r != size) return;
         }
     }
   else if (size < 0)
     L("LNK: error. data payload size is negative (%i)", size);
   // any message proves the main loop runs. never shorten: a message during
   // init muest not cut the startup budget
   _wd_last_heard = _tim();
   if (_wd_deadline > 0.0) _e_start_wd_seen(child);
   if ((_wd_deadline > 0.0) && (d > _wd_deadline)) _wd_deadline = d;
   switch (msg)
     {
      case E_START_MSG_STOPPING:
        _wd_deadline = 0.0;
        break;
      case E_START_MSG_DESKLOCK_ON:
        putenv("E_DESKLOCK_LOCKED=locked");
        break;
      case E_START_MSG_DESKLOCK_OFF:
        putenv("E_DESKLOCK_LOCKED=no");
        break;
      case E_START_MSG_READY:
        if (!_term_sig) e_start_systemd_ready();
        break;
      default: // PING, or from a newer enlightenment
        break;
     }
}

static void
_e_start_link_close(void)
{
   if (_link_fd < 0) return;
   close(_link_fd);
   _link_fd = -1;
   // no link means no pings: nothing left to watch
   _wd_deadline = 0.0;
}

static void
_e_start_link_read(pid_t child)
{
   int msg = 0, size = 0;
   ssize_t r;

   while ((r = recv(_link_fd, &msg, sizeof(msg), MSG_DONTWAIT))
          == sizeof(msg))
     {
       size = 0;
       r = recv(_link_fd, &size, sizeof(size), MSG_DONTWAIT);
       if (r == sizeof(size)) _e_start_link_msg(child, msg, size);
       msg = 0;
     }
   // 0: enlightenment closed its end
   if ((r == 0) ||
       ((errno != EAGAIN) && (errno != EWOULDBLOCK) && (errno != EINTR)))
     _e_start_link_close();
}

// a fresh link for each enlightenment we fork, so nothing a previous one
// queued can be mistaken for the new one. returns the fd for the child or
// -1 (enlightenment then just runs without a link)
static int
_e_start_link_new(void)
{
   int sv[2];

   _e_start_link_close();
   if (socketpair(AF_UNIX, SOCK_SEQPACKET, 0, sv) < 0)
     {
        L("Enlightenment: no link to enlightenment: %s", strerror(errno));
        return -1;
     }
   fcntl(sv[0], F_SETFD, FD_CLOEXEC);
   fcntl(sv[0], F_SETFL, O_NONBLOCK);
   _link_fd = sv[0];
   return sv[1];
}

// wait for a child to change state while serving the link. returns like
// waitpid(), or -1/EINTR once per SIGUSR1 (to detach) and on SIGTERM
static pid_t
_e_start_wait(pid_t child, int *status)
{
   struct pollfd pfd[2];
   char buf[64];

   for (;;)
     {
        int timeout = -1;
        pid_t pid = waitpid(-1, status, WNOHANG);

        // e queued anything it sent before it stopped/died: take it first
        if ((pid > 0) && (_link_fd >= 0)) _e_start_link_read(child);
        if (pid) return pid;
        if ((_detach_pending) || (_term_sig))
          { // _term_sig stays set: the caller leaves its loop on it
             _detach_pending = 0;
             errno = EINTR;
             return -1;
          }
        // every iteration, so SIGCHLD noise from a hung e cannot starve it.
        // not while a developer has e (SIGUSR1)
        if ((_wd_deadline > 0.0) && (!stop_ptrace))
          {
             double left = _wd_deadline - _tim();

             if ((left <= 0.0) && (_e_start_wd_starved(child))) continue;
             if (left <= 0.0)
               {
                  _e_start_wd_fire(child);
                  continue; // its death shows up in waitpid()
               }
             timeout = (int)(left * 1000.0) + 1;
          }
        pfd[0].fd = _wake_pipe[0];
        pfd[1].fd = _link_fd; // -1 is ignored by poll()
        pfd[0].events = pfd[1].events = POLLIN;
        pfd[0].revents = pfd[1].revents = 0;
        if ((poll(pfd, 2, timeout) < 0) && (errno != EINTR)) return -1;
        if (pfd[0].revents)
          while (read(_wake_pipe[0], buf, sizeof(buf)) > 0);
        if (pfd[1].revents) _e_start_link_read(child);
     }
}

static void
_print_usage(const char *hstr)
{
   printf("Please run:\n"
          "\tenlightenment %s\n"
          "\tfor more options.\n",
          hstr);
   exit(0);
}

// the SIGSEGV _e_start_wd_fire() sent, not a fault of enlightenment's own
static Eina_Bool
_e_start_wd_sent(siginfo_t sig)
{
   return ((sig.si_signo == SIGSEGV) && (sig.si_code == SI_USER) &&
           (sig.si_pid == getpid()));
}

static Eina_Bool
_sig_continue(siginfo_t sig)
{
   return ((sig.si_signo != SIGSEGV) &&
           (sig.si_signo != SIGFPE) &&
//         (sig.si_signo != SIGBUS) &&
           (sig.si_signo != SIGABRT));
}

static void
_sig_remember(siginfo_t sig, Eina_Bool *susr1, Eina_Bool *sill)
{
   if (sig.si_signo == SIGUSR1)
     {
        if (*sill) *susr1 = EINA_TRUE;
     }
   else *sill = (sig.si_signo == SIGILL);
}

static int
_e_ptrace_attach(int child, int *status, Eina_Bool really_know)
{
   int result = 0;

#ifdef HAVE_SYS_PTRACE_H
   // not tracing: the main wait loop reaps it, as with -valgrind
   if (really_know) return 0;

   ptrace(PT_ATTACH, child, NULL, 0);
   result = waitpid(child, status, 0);

   if (!stop_ptrace && WIFSTOPPED(*status)) ptrace(PT_CONTINUE, child, NULL, 0);
#else
   (void)child;
   (void)really_know;
   (void)status;
#endif

   return result;
}

static void
_e_ptrace_detach(int child, int back, Eina_Bool really_know)
{
#ifdef HAVE_SYS_PTRACE_H
   if (!really_know) ptrace(PT_DETACH, child, NULL, back);
#else
   (void)child;
   (void)back;
   (void)really_know;
#endif
}

static void
_e_ptrace_traceme(Eina_Bool really_know)
{
#ifdef HAVE_SYS_PTRACE_H
   if (!really_know) ptrace(PT_TRACE_ME, 0, NULL, 0);
#else
   (void)really_know;
#endif
}

static int
_e_ptrace_getsiginfo(int child, siginfo_t *sig, Eina_Bool really_know)
{
   memset(sig, 0, sizeof(siginfo_t));
#ifdef HAVE_SYS_PTRACE_H
   if (!really_know) return ptrace(PT_GETSIGINFO, child, NULL, sig);
#else
   (void)child;
   (void)sig;
   (void)really_know;
#endif
   return 0;
}

static void
_e_ptrace_continue(int child, int back, Eina_Bool really_know)
{
#ifdef HAVE_SYS_PTRACE_H
   if (!really_know) ptrace(PT_CONTINUE, child, NULL, back);
#else
   (void)child;
   (void)back;
   (void)really_know;
#endif
}

// a new log for each enlightenment we fork, for its stdout/err and ours: what
// the watchdog says about an enlightenment goes in with what it logged
static void
_e_start_stdout_err_redir(const char *home)
{
   int logfd;
   char *logf = NULL, *logf_old = NULL;
   char buf[1024];

   // rename old olg file
   myasprintf(&logf, "%s/.e-log.log", home);
   myasprintf(&logf_old, "%s/.e-log.log.old", home);
   rename(logf, logf_old);
   // open new log file and move stdout/err to it
   logfd = open(logf, O_WRONLY | O_CREAT | O_TRUNC, 0600);
   L("Enlightenment: See logs in: %s", logf);
   if (logfd < 0) return;
   LB(buf, sizeof(buf), "====== LOG START =====");
   write(logfd, buf, strlen(buf));
   // what we printf()ed about the previous enlightenment stays in its log
   fflush(stdout);
   dup2(logfd, 1); // stdout to file
   dup2(logfd, 2); // stderr to file
   close(logfd);
}

static int
_e_start_child(char **args, Eina_Bool really_know, Eina_Bool trace)
{
   // have e process die with parent enlightenment_start
#ifdef HAVE_PRCTL
   prctl(PR_SET_PDEATHSIG, SIGTERM);
#elif defined(HAVE_PROCCTL)
   int sig = SIGTERM;
   procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &sig);
#endif
   if (trace) _e_ptrace_traceme(really_know);
//   LB(buf, sizeof(buf), "====== EXEC ENLIGHTENMENT =====");
//   write(1, logfd, buf, strlen(buf));
   L("====== EXEC ENLIGHTENMENT =====");
   execv(args[0], args);
   // We failed, 0 means normal exit from E with no restart or crash so
   // let's exit
   return 0;
}

static Eina_Bool
_e_ptrace_kernel_check(const char *home)
{
#ifdef __linux__
   // Check if patch to prevent ptrace to another process is present
   // in the kernel
   Eina_Bool ret = EINA_FALSE;
   int fd = open("/proc/sys/kernel/yama/ptrace_scope", O_RDONLY);
   if (fd != -1)
     {
        char c;
        ret = read(fd, &c, (sizeof(c)) == sizeof(c)) && (c != '0');
        close(fd);
     }
   if (ret)
     {
        char *buf = NULL;
        FILE *f;

        myasprintf(&buf, "%s/.e-crashdump.txt", home);
        f = fopen(buf, "a");
        if (f)
          {
             fprintf(f,
                     "ERROR: /proc/sys/kernel/yama/ptrace_scope is 1 disallowing remote\n"
                     "attachment to a process. This means a gdb backtrace cannot be logged.\n"
                     "To fix this, as root please do:\n"
                     "  echo 0 > /proc/sys/kernel/yama/ptrace_scope\n");
             fclose(f);
          }
     }
   return ret;
#else
   return EINA_FALSE;
#endif
}

// why: a line to put above the backtrace, or NULL. gdb appends to the file
static int
_e_call_gdb(int child, const char *home, const char *why, char **backtrace_str)
{
   int r = 0;
   char *buf = NULL;
   FILE *f;

   myasprintf(&buf, "%s/.e-crashdump.txt", home);
   *backtrace_str = strdup(buf);
   /* delete old crashdump */
   unlink(buf);
   if ((why) && ((f = fopen(buf, "w"))))
     {
        fprintf(f, "%s\n\n", why);
        fclose(f);
     }
   /* call e_sys gdb */
   myasprintf(&buf,
              "gdb "
              "--pid=%i "
              "-batch "
              "-ex 'set logging file %s/.e-crashdump.txt' "
              "-ex 'set logging on' "
              "-ex 'thread apply all backtrace full' "
              "-ex detach > /dev/null 2>&1 < /dev/zero",
              child,
              home);
   r = system(buf);

   L("called gdb with '%s' = %i", buf, WEXITSTATUS(r));
   return WEXITSTATUS(r);
}

static int
_e_call_alert(int child, siginfo_t sig, int exit_gdb, const char *backtrace_str,
              Eina_Bool susr1)
{
   char *buf = NULL;

   myasprintf(&buf,
              backtrace_str ?
              "%s/enlightenment/utils/enlightenment_alert %i %i %i '%s'" :
              "%s/enlightenment/utils/enlightenment_alert %i %i %i",
              eina_prefix_lib_get(pfx),
              (sig.si_signo == SIGSEGV && susr1) ? SIGILL : sig.si_signo,
              child,
              exit_gdb,
              backtrace_str);
   return system(buf);
}

static int
path_contains(const char *path)
{
   char *realp, *realp2, *env2 = NULL, *p, *p2;
   char buf[PATH_MAX], buf2[PATH_MAX];
   const char *env;
   ssize_t p_len;
   int ret = 0;

   if (!path) return ret;
   realp = realpath(path, buf);
   if (!realp) realp = (char *)path;

   env = getenv("PATH");
   if (!env) goto done;
   env2 = strdup(env);
   if (!env2) goto done;

   p = env2;
   while (p)
     {
        p2 = strchr(p, ':');

        if (p2) p_len = p2 - p;
        else p_len = strlen(p);

        if (p_len <= 0) goto next;
        if (p2) *p2 = 0;
        realp2 = realpath(p, buf2);
        if (realp2)
          {
             if (!strcmp(realp, realp2)) goto ok;
          }
        else
          {
             if (!strcmp(realp, p)) goto ok;
          }
next:
        if (p2) p = p2 + 1;
        else break;
     }
   // failed to find
   goto done;
ok:
   ret = 1;
done:
   free(env2);
   return ret;
}

int
main(int argc, char **argv)
{
   int i, ret = -1;
   char *buf = NULL, *buf2 = NULL, *buf3 = NULL, *buf4 = NULL, **args, *home;
   const char *bindir;
   Eina_Bool really_know = EINA_FALSE;
   struct sigaction action;
   pid_t child = -1;
   Eina_Bool restart = EINA_TRUE;
   Eina_Bool vgd = EINA_FALSE;
   unsigned int provided_eina_version, required_eina_version;
   int sd;

   // a display manager may start us with stdio closed: keep 0-2 taken so
   // our pipes and sockets never land there (stderr is our log)
   do
     {
        i = open("/dev/null", O_RDWR);
     }
   while ((i >= 0) && (i <= 2));
   if (i > 2) close(i);

   L("=========== Enlightenment_start ===============");
   unsetenv("NOTIFY_SOCKET");

   if (pipe(_wake_pipe) < 0)
     {
        L("Enlightenment: cannot create wake pipe");
        exit(1);
     }
   for (i = 0; i < 2; i++)
     {
        fcntl(_wake_pipe[i], F_SETFD, FD_CLOEXEC);
        fcntl(_wake_pipe[i], F_SETFL, O_NONBLOCK);
     }

   /* Setup USR1 to detach from the child process and let it get gdb by advanced users */
   action.sa_sigaction = _sigusr1;
   action.sa_flags = SA_RESETHAND;
   sigemptyset(&action.sa_mask);
   sigaction(SIGUSR1, &action, NULL);

   action.sa_handler = _sig_nop;
   action.sa_flags = 0;
   sigemptyset(&action.sa_mask);
   sigaction(SIGUSR2, &action, NULL);
   sigaction(SIGHUP, &action, NULL);

   action.sa_handler = _sigchld;
   // no SA_NOCLDSTOP: ptrace stops must wake us too. SA_RESTART so the
   // blocking waitpid() in _e_ptrace_attach() is not cut short by SIGCHLD
   action.sa_flags = SA_RESTART;
   sigemptyset(&action.sa_mask);
   sigaction(SIGCHLD, &action, NULL);

   eina_init();

   /* check eina version ... this should be the whole efl version */
   /* check for sanity here in case someone has done something very silly */
   provided_eina_version =
     (eina_version->major * 1000 * 1000) +
     (eina_version->minor * 1000       ) +
     (eina_version->micro);
   required_eina_version =
     (MIN_EFL_VERSION_MAJ * 1000 * 1000) +
     (MIN_EFL_VERSION_MIN * 1000) +
     (MIN_EFL_VERSION_MIC);
   L("Enlightenment: EFL Version Check: %u >= %u",
     provided_eina_version, required_eina_version);
   if (provided_eina_version < required_eina_version)
     {
        char *logf = NULL, *logf_old = NULL;
        FILE *fps[2];
        FILE *outf;

        home = getenv("HOME");
        // rename old olg file
        if (!home)
          {
             myasprintf(&logf, ".e-log.log");
             myasprintf(&logf_old, ".e-log.log.old");
          }
        else
          {
             myasprintf(&logf, "%s/.e-log.log", home);
             myasprintf(&logf_old, "%s/.e-log.log.old", home);
          }
        rename(logf, logf_old);
        outf = fopen(logf, "w");
        fps[0] = stderr;
        fps[1] = outf;
        for (i = 0; i < 2; i++)
          {
             if (fps[i])
               LF(fps[i],
                  "ERROR: EFL version provided is %i.%i.%i\n"
                  "Enlightenment requires a minimum of %i.%i.%i\n"
                  "Abort",
                  eina_version->major,
                  eina_version->minor,
                  eina_version->micro,
                  MIN_EFL_VERSION_MAJ,
                  MIN_EFL_VERSION_MIN,
                  MIN_EFL_VERSION_MIC);
          }
        if (outf) fclose(outf);
        exit(42); // exit 42 for this as life the universe and everything...
     }

   /* reexcute myself with dbus-launch if dbus-launch is not running yet */
   if ((!getenv("DBUS_SESSION_BUS_ADDRESS")) &&
       (!getenv("DBUS_LAUNCHD_SESSION_BUS_SOCKET")))
     {
        char **dbus_argv;

        dbus_argv = alloca((argc + 3) * sizeof (char *));
        dbus_argv[0] = "dbus-launch";
        dbus_argv[1] = "--exit-with-session";
        copy_args(dbus_argv + 2, argv, argc);
        dbus_argv[2 + argc] = NULL;
        execvp("dbus-launch", dbus_argv);
     }

   prefix_determine(argv[0]);

   env_set("E_START", argv[0]);
   putenv("E_START_MANAGER=1");

   if ((!getenv("DISPLAY")) && (!getenv("E_WL_FORCE")))
     {
        printf("***************************************************************\n");
        printf("*  You are probably starting Enlightenment in wayland DRM/KMS *\n");
        printf("***************************************************************\n");
        printf("                                                               \n");
        printf("  Wayland support is experimental. It may work for you.        \n");
        printf("  It may not. If you wish you help out then please do, but     \n");
        printf("  for a proper experience use Enlightenment in X11.            \n");
        printf("                                                               \n");
        printf("  If you do not want this pause and message, please set        \n");
        printf("  the following environment variable:                          \n");
        printf("                                                               \n");
        printf("    E_WL_FORCE=drm                                             \n");
        printf("                                                               \n");
        printf("  Example:                                                     \n");
        printf("                                                               \n");
        printf("    E_WL_FORCE=drm enlightenment_start                         \n");
        printf("                                                               \n");
        printf("  If you wish to set software or GL rendering too then also:   \n");
        printf("                                                               \n");
        printf("    E_WL_FORCE=drm E_COMP_ENGINE=gl enlightenment_start        \n");
        printf("    E_WL_FORCE=drm E_COMP_ENGINE=sw enlightenment_start        \n");
        printf("                                                               \n");
        sleep(10);
     }
   for (i = 1; i < argc; i++)
     {
        if ((!strcmp(argv[i], "-h")) || (!strcmp(argv[i], "-help")) ||
            (!strcmp(argv[i], "--help")))
          {
             _print_usage(argv[i]);
          }
        else if (!strcmp(argv[i], "-display"))
          {
             i++;
             env_set("DISPLAY", argv[i]);
          }
        else if (!strcmp(argv[i], "-i-really-know-what-i-am-doing-and-accept"
                                  "-full-responsibility-for-it"))
          {
             really_know = EINA_TRUE;
          }
        else if (!strcmp(argv[i], "-valgrind"))
          {
             vgd = EINA_TRUE;
             putenv("E_NO_WATCHDOG=1");
          }
     }

   bindir = eina_prefix_bin_get(pfx);
   if (!path_contains(bindir))
     {
        if (really_know) _env_path_append("PATH", bindir);
        else _env_path_prepend("PATH", bindir);
     }
   myasprintf(&buf2,
              "E_ALERT_FONT_DIR=%s/data/fonts",
              eina_prefix_data_get(pfx));
   putenv(buf2);
   myasprintf(&buf3,
              "E_ALERT_SYSTEM_BIN=%s/enlightenment/utils/enlightenment_system",
              eina_prefix_lib_get(pfx));
   putenv(buf3);

   home = getenv("HOME");
   if (home)
     {
        const char *tmps = getenv("XDG_DATA_HOME");

        if (tmps)        myasprintf(&buf, "%s/Applications/.bin", tmps);
        else             myasprintf(&buf, "%s/Applications/.bin", home);
        if (really_know) _env_path_append("PATH", buf);
        else             _env_path_prepend("PATH", buf);
     }

   /* run e directly now */
  myasprintf(&buf, "%s/enlightenment", eina_prefix_bin_get(pfx));
   if (vgd)
     {
       myasprintf(&buf4, "--suppressions=%s/data/valgrind/enlightenment.supp",
                  eina_prefix_data_get(pfx));
       args = alloca((argc + 12) * sizeof(char *));
       args[0] = "/usr/bin/valgrind";
       args[1] = "--tool=memcheck";
       args[2] = "--num-callers=256";
       args[3] = "--show-reachable=no";
       args[4] = "--read-var-info=yes";
       args[5] = "--leak-check=no";
       args[6] = "--undef-value-errors=yes";
       args[7] = "--track-origins=yes";
       args[8] = "--redzone-size=512";
       args[9] = "--freelist-vol=100000000";
       args[10] = buf4;
       args[11] = buf;
       copy_args(&args[12], argv + 1, argc - 1);
       argc += 11;
       args[argc] = NULL;
     }
   else
     {
       args = alloca((argc + 1) * sizeof(char *));
       args[0] = buf;
       copy_args(&args[1], argv + 1, argc - 1);
       args[argc] = NULL;
     }


   _e_start_wd_timeout_init();
   sd = e_start_systemd_init();
   L("Enlightenment: systemd session target: %s",
     sd ? "managed" : "not managed");
   if (sd)
     { // a killed enlightenment_start must still stop the session target
        action.sa_handler = _sigterm;
        action.sa_flags = SA_RESTART;
        sigemptyset(&action.sa_mask);
        sigaction(SIGTERM, &action, NULL);
        sigaction(SIGINT, &action, NULL);
     }

   /* Now looping until */
   while ((restart) && (!_term_sig))
     {
        pid_t result;
        int status, back, link_child_fd;
        Eina_Bool done = EINA_FALSE;
        Eina_Bool remember_sigill = EINA_FALSE;
        Eina_Bool remember_sigusr1 = EINA_FALSE;

        stop_ptrace = EINA_FALSE;
        _detach_pending = 0;

        _e_start_stdout_err_redir(home);
        link_child_fd = _e_start_link_new();
        child = fork();

        if (child == 0)
          { // we are in the child fork - so exec
             if (link_child_fd >= 0)
               {
                  char fdbuf[16];

                  snprintf(fdbuf, sizeof(fdbuf), "%i", link_child_fd);
                  env_set(E_START_FD_ENV, fdbuf);
               }
             if (sd)
               { // only if we installed handlers: an inherited SIG_IGN stays
                  signal(SIGTERM, SIG_DFL);
                  signal(SIGINT, SIG_DFL);
               }
             return _e_start_child(args, really_know, !vgd);
          }
        if (link_child_fd >= 0) close(link_child_fd);
        if (child < 0)
          {
             ret = -1;
             break;
          }
        if ((link_child_fd >= 0) && (!getenv("E_NO_WATCHDOG")))
          {
             _wd_last_heard = _tim();
             _wd_deadline = _wd_last_heard +
               (_wd_timeout * E_START_STARTUP_TIMEOUT / E_START_PING_TIMEOUT);
             _e_start_wd_seen(child);
          }

        putenv("E_RESTART_OK=");
        /* in the parent - ptrace attach and continue */
        putenv("E_RESTART=1");
        if (!vgd) _e_ptrace_attach(child, &status, really_know);

        /* now loop until done */
not_done:
#ifdef HAVE_MALLOC_TRIM
        malloc_trim(0);
#endif
        /* Wait for E */
        result = _e_start_wait(child, &status);

        if (result == child)
          {
             if (WIFSTOPPED(status) && (!stop_ptrace))
               {
                  char *backtrace_str = NULL;
                  char why[256];
                  Eina_Bool hung;

                  siginfo_t sig;
                  int r = _e_ptrace_getsiginfo(child, &sig,
                                               really_know);

                  back = ((r == 0) && (sig.si_signo != SIGTRAP))
                          ? sig.si_signo : 0;

                  _sig_remember(sig, &remember_sigusr1, &remember_sigill);

                  if ((r != 0) || (_sig_continue(sig)))
                    {
                       _e_ptrace_continue(child, back, really_know);
                       goto not_done;
                    }
                  hung = _e_start_wd_sent(sig);
                  // a hung e stays stopped where it hung for gdb. given
                  // its SIGSEGV, e on wayland returns from the handler to
                  // its main loop, and gdb would only find it idle there
                  _e_ptrace_detach(child, hung ? SIGSTOP : back,
                                   really_know);
                  usleep(200000);

                  /* And call gdb if available */
                  if (hung)
                    snprintf(why, sizeof(why),
                             "Enlightenment's main loop did not run for %1.0f "
                             "seconds. This is a hang, not a crash: "
                             "enlightenment_start stopped it where it hung "
                             "for this backtrace.", _tim() - _wd_last_heard);
                  if (home && !_e_ptrace_kernel_check(home))
                    r = _e_call_gdb(child, home, hung ? why : NULL,
                                    &backtrace_str);
                  else
                    r = 0;
                  // then what it was sent, as a crash goes on from here
                  if (hung)
                    {
                       kill(child, SIGSEGV);
                       kill(child, SIGCONT);
                    }

                  /* kill e */
                  if (!getenv("DISPLAY"))
                    {
                       kill(child, SIGKILL);
                       usleep(500000);
                    }

                  /* call e_alert */
                  r = _e_call_alert(child, sig, r, backtrace_str,
                                    remember_sigusr1);
                  free(backtrace_str);

                  if (getenv("DISPLAY")) kill(child, SIGKILL);
                  if (WEXITSTATUS(r) == 101) restart = EINA_FALSE;
                  done = EINA_TRUE;
               }
             else if (!WIFEXITED(status) || (stop_ptrace))
               {
                  restart = EINA_TRUE;
                  done = EINA_TRUE;
               }
             else if (WEXITSTATUS(status) == 122)
               {
                  putenv("E_RESTART_OK=1");
                  restart = EINA_TRUE;
                  done = EINA_TRUE;
               }
             else if (WEXITSTATUS(status) == 121)
               {
                  putenv("E_RESTART_OK=1");
                  restart = EINA_TRUE;
                  done = EINA_TRUE;
               }
             else if (WEXITSTATUS(status) == 111)
               {
                  putenv("E_RESTART_OK=1");
                  restart = EINA_TRUE;
                  done = EINA_TRUE;
               }
             else if (WEXITSTATUS(status) == 101)
               {
                  printf("Explicit error exit from enlightenment\n");
                  restart = EINA_FALSE;
                  done = EINA_TRUE;
               }
             else if (WEXITSTATUS(status) == 0)
               {
                  restart = EINA_FALSE;
                  done = EINA_TRUE;
               }
             else
               {
                  printf("Invalid exit from enlightenment: code=%i\n", WEXITSTATUS(status));
                  restart = EINA_TRUE;
                  done = EINA_TRUE;
               }
          }
        else if (result == -1)
          {
             if (errno != EINTR)
               {
                  done = EINA_TRUE;
                  restart = EINA_FALSE;
               }
             else if (stop_ptrace)
               {
                  kill(child, SIGSTOP);
                  usleep(200000);
                  _e_ptrace_detach(child, 0, really_know);
               }
          }
        if ((!done) && (!_term_sig)) goto not_done;
     }
   e_start_systemd_shutdown();
   if (_term_sig)
     { // die of it as we would have without the handler
        signal(_term_sig, SIG_DFL);
        raise(_term_sig);
     }
   return ret;
}

