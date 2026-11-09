#ifndef E_START_PROTO_H
#define E_START_PROTO_H

/* enlightenment_start gives enlightenment one end of a
 * socketpair(AF_UNIX, SOCK_SEQPACKET), fd number in E_START_FD. each
 * message is a 1 byte id. unknown ids are ignored. never reuse an id. */
#define E_START_FD_ENV "E_START_FD"

#define E_START_MSG_DESKLOCK_ON  1 /* desklock is up */
#define E_START_MSG_DESKLOCK_OFF 2 /* desklock is gone */

#endif
