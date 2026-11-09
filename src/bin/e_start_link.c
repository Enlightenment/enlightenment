#include "e.h"
#include "e_start_link.h"
#include <sys/socket.h>
#include <fcntl.h>
#include <errno.h>

#ifndef MSG_NOSIGNAL
# define MSG_NOSIGNAL 0
#endif

static int _link_fd = -1;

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
}

EINTERN void
e_start_link_shutdown(void)
{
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
