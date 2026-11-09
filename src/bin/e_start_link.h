#ifndef E_START_LINK_H
#define E_START_LINK_H

#include "e_start_proto.h"

/* the link to our parent enlightenment_start, if any. all calls are
 * no-ops when enlightenment was not started by enlightenment_start. */
EINTERN void e_start_link_init(void);
EINTERN void e_start_link_shutdown(void);
EINTERN void e_start_link_send(unsigned char msg);
EINTERN void e_start_link_ready_arm(void);

#endif
