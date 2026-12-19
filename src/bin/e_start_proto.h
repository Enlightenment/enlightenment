#ifndef E_START_PROTO_H
# define E_START_PROTO_H

/* enlightenment_start gives enlightenment one end of a
 * socketpair(AF_UNIX, SOCK_SEQPACKET), fd number in E_START_FD. each
 * message is a 1 byte id. unknown ids are ignored. never reuse an id. */
# define E_START_FD_ENV "E_START_FD"

# define E_START_MSG_DESKLOCK_ON  1 /* desklock is up */
# define E_START_MSG_DESKLOCK_OFF 2 /* desklock is gone */

# define E_START_MSG_PING         3 /* main loop heartbeat */
# define E_START_MSG_READY        4 /* main loop up, first frame rendered, idle */
# define E_START_MSG_STOPPING     5 /* main loop left: shutting down */

/* e pings every INTERVAL s from its main loop; silence for TIMEOUT s (at
 * least STARTUP s after the fork) means it hung, unless it was starved of
 * cpu or memory, which delays that up to STARVED s of silence */
# define E_START_PING_INTERVAL    5
# define E_START_PING_TIMEOUT     20
# define E_START_STARTUP_TIMEOUT  60
# define E_START_STARVED_TIMEOUT  120

#endif
