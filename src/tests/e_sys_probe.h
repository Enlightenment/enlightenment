/* For the test modules: what e_sys_action_possible_get() answers, read once
 * it can no longer change.
 *
 * e_sys asks logind what the machine can do when E starts, and takes every
 * action as possible when there is no logind to ask. A test that reads the
 * answer earlier sees none of them possible, whatever E was started with.
 * So the same questions are asked again here, on the same connection: the
 * bus and logind answer in the order they were asked, and the reply to the
 * last one comes after the replies e_sys was waiting for.
 *
 * The mask has bit (1 << a) set for each E_Sys_Action a that is possible.
 */
#ifndef E_SYS_PROBE_H
#define E_SYS_PROBE_H

typedef void (*E_Sys_Probe_Cb)(void *data, unsigned int possible);

typedef struct
{
   E_Sys_Probe_Cb cb;
   void          *data;
} E_Sys_Probe;

static void
_e_sys_probe_answer(E_Sys_Probe *probe)
{
   unsigned int possible = 0;
   int a;

   for (a = E_SYS_EXIT; a <= E_SYS_SUSPEND_MODE; a++)
     if (e_sys_action_possible_get(a)) possible |= 1 << a;
   probe->cb(probe->data, possible);
   free(probe);
}

static void
_e_sys_probe_cb_logind(void *data, const Eldbus_Message *m EINA_UNUSED, Eldbus_Pending *p EINA_UNUSED)
{
   _e_sys_probe_answer(data);
}

static void
_e_sys_probe_cb_owner(void *data, const Eldbus_Message *m, Eldbus_Pending *p EINA_UNUSED)
{
   Eldbus_Connection *conn;
   Eldbus_Message *call;
   const char *id = NULL;

   if ((eldbus_message_error_get(m, NULL, NULL)) ||
       (!eldbus_message_arguments_get(m, "s", &id)) || (!id) || (id[0] != ':'))
     {
        _e_sys_probe_answer(data);
        return;
     }
   conn = eldbus_connection_get(ELDBUS_CONNECTION_TYPE_SYSTEM);
   call = eldbus_message_method_call_new("org.freedesktop.login1",
                                         "/org/freedesktop/login1",
                                         "org.freedesktop.login1.Manager",
                                         "CanSuspendThenHibernate");
   eldbus_connection_send(conn, call, _e_sys_probe_cb_logind, data, -1);
   eldbus_connection_unref(conn);
}

/* Calls cb once, from the main loop, and never from inside this call. */
static void
e_sys_probe(E_Sys_Probe_Cb cb, void *data)
{
   Eldbus_Connection *conn;
   E_Sys_Probe *probe;

   probe = E_NEW(E_Sys_Probe, 1);
   probe->cb = cb;
   probe->data = data;
   conn = eldbus_connection_get(ELDBUS_CONNECTION_TYPE_SYSTEM);
   eldbus_name_owner_get(conn, "org.freedesktop.login1",
                         _e_sys_probe_cb_owner, probe);
   eldbus_connection_unref(conn);
}

#endif
