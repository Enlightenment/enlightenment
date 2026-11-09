#include "e.h"
#include "e_start_link.h"
#include <sys/socket.h>
#include <fcntl.h>
#include <errno.h>

#ifndef MSG_NOSIGNAL
# define MSG_NOSIGNAL 0
#endif

static int _link_fd = -1;
static Ecore_Timer *_ping_timer = NULL;

// only runs while the main loop does, so a hung loop stops the pings
static Eina_Bool
_e_start_link_cb_ping(void *data EINA_UNUSED)
{
   e_start_link_send(E_START_MSG_PING);
   return ECORE_CALLBACK_RENEW;
}

EINTERN void
e_start_link_init(void)
{
   const char *s = getenv(E_START_FD_ENV);
   int fd;

   if (!s) return;
   fd = atoi(s);
   // never leak it to anything we run
   e_util_env_set(E_START_FD_ENV, NULL);
   if ((fd <= 2) || (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0)) return;
   _link_fd = fd;
   _ping_timer = ecore_timer_add(E_START_PING_INTERVAL,
                                 _e_start_link_cb_ping, NULL);
}

EINTERN void
e_start_link_shutdown(void)
{
   E_FREE_FUNC(_ping_timer, ecore_timer_del);
   // the saves after the main loop are not watched
   e_start_link_send(E_START_MSG_STOPPING);
   if (_link_fd >= 0) close(_link_fd);
   _link_fd = -1;
}

EINTERN void
e_start_link_send(unsigned char msg)
{
   if (_link_fd < 0) return;
   // never block or die on enlightenment_start: if it is gone or not
   // reading there is nothing useful to do about it here
   if ((send(_link_fd, &msg, 1, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) &&
       (errno != EAGAIN) && (errno != EWOULDBLOCK))
     {
        close(_link_fd);
        _link_fd = -1;
     }
}
