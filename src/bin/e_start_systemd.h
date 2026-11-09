#ifndef E_START_SYSTEMD_H
#define E_START_SYSTEMD_H

/* enlightenment-session.target in the systemd user manager (linux only).
 * init returns 1 when this is the user's display session, so we own the
 * target, after stopping one left behind by a killed session. ready (on
 * every READY) and shutdown (when leaving for good) do nothing otherwise. */
int  e_start_systemd_init(void);
void e_start_systemd_ready(void);
void e_start_systemd_shutdown(void);

#endif
