#ifndef E_START_LINK_H
#define E_START_LINK_H

#include "e_start_proto.h"

/* the link to our parent enlightenment_start, if any. all calls are
 * no-ops when enlightenment was not started by enlightenment_start. */
E_API void e_start_link_init(void);
E_API void e_start_link_shutdown(void);
E_API void e_start_link_send(int msg, const void *data, int size);
E_API void e_start_link_ready_arm(void);

#endif
