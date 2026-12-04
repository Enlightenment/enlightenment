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
static Ecore_Idler *_ready_idler = NULL;

// only runs while the main loop does, so a hung loop stops the pings
static Eina_Bool
_e_start_link_cb_ping(void *data EINA_UNUSED)
{
   e_start_link_send(E_START_MSG_PING, NULL, 0);
   return ECORE_CALLBACK_RENEW;
}

static Eina_Bool
_e_start_link_cb_ready_idle(void *data EINA_UNUSED)
{
   _ready_idler = NULL;
   e_start_link_send(E_START_MSG_READY, NULL, 0);
   return ECORE_CALLBACK_CANCEL;
}

// a frame got rendered: report ready once we then go idle
static void
_e_start_link_cb_render_post(void *data EINA_UNUSED, Evas *e, void *event_info EINA_UNUSED)
{
   evas_event_callback_del_full(e, EVAS_CALLBACK_RENDER_POST,
                                _e_start_link_cb_render_post, NULL);
   _ready_idler = ecore_idler_add(_e_start_link_cb_ready_idle, NULL);
}

E_API void
e_start_link_ready_arm(void)
{
   if (_link_fd < 0) return;
   evas_event_callback_add(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                           _e_start_link_cb_render_post, NULL);
   // make sure there is a frame to wait for
   e_comp_render_queue();
}

E_API void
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

E_API void
e_start_link_shutdown(void)
{
   E_FREE_FUNC(_ping_timer, ecore_timer_del);
   E_FREE_FUNC(_ready_idler, ecore_idler_del);
   evas_event_callback_del_full(e_comp->evas, EVAS_CALLBACK_RENDER_POST,
                                _e_start_link_cb_render_post, NULL);
   // the saves after the main loop are not watched
   e_start_link_send(E_START_MSG_STOPPING, NULL, 0);
   if (_link_fd >= 0) close(_link_fd);
   _link_fd = -1;
}

static int
_send(const void *data, int size)
{
   if (_link_fd < 0) return 1;
   if ((send(_link_fd, &data, size, MSG_DONTWAIT | MSG_NOSIGNAL) < 0) &&
       (errno != EAGAIN) && (errno != EWOULDBLOCK))
    {
      close(_link_fd);
      _link_fd = -1;
      return 1;
    }
  return 0;
}

E_API void
e_start_link_send(int msg, const void *data, int size)
{
   // never block or die on enlightenment_start: if it is gone or not
   // reading there is nothing useful to do about it here
   if (_send(&msg,  sizeof(msg)) != 0) return;
   if (_send(&size, sizeof(size)) != 0) return;
   if (size > 0) _send(data, size);
}
