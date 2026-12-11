#include "e.h"

E_API void
e_crumbs_leave(const char *title, const char *body)
{
  char buf[PATH_MAX];
  Eet_File *ef;

  e_user_dir_snprintf(buf, sizeof(buf), "start-crumb.eet");
  ef = eet_open(buf, EET_FILE_MODE_WRITE);
  if (!ef) return;
  eet_write(ef, "/e/crumb/title", title, strlen(title), 0);
  eet_write(ef, "/e/crumb/body", body, strlen(body), 0);
  eet_close(ef);
}

static char *
_str_nul_term_dup(char *instr, int len)
{
  char *s;

  if (!instr) return NULL;
  s = malloc(len + 1);
  if (!s)
    {
      free(instr);
      return NULL;
    }
  memcpy(s, instr, len);
  s[len] = 0;
  free(instr);
  return s;
}

static Eina_Bool
_cb_crumbs_find_timer(void *data EINA_UNUSED)
{
  char buf[PATH_MAX];
  Eet_File *ef;

  e_user_dir_snprintf(buf, sizeof(buf), "start-crumb.eet");
  ef = eet_open(buf, EET_FILE_MODE_READ);
  if (ef)
    {
      int title_len = 0, body_len = 0;
      char *title = NULL, *body = NULL;

      title = eet_read(ef, "/e/crumb/title", &title_len);
      body = eet_read(ef, "/e/crumb/body", &body_len);
      title = _str_nul_term_dup(title, title_len);
      body = _str_nul_term_dup(body, body_len);
      eet_close(ef);
      if ((title) && (body)) e_util_dialog_internal(title, body);
      free(title);
      free(body);
      ecore_file_unlink(buf);
    }
  return EINA_FALSE;
}

EINTERN int
e_crumbs_init(void)
{
  ecore_timer_add(1.0, _cb_crumbs_find_timer, NULL);
  return 1;
}

EINTERN int
e_crumbs_shutdown(void)
{
  return 0;
}

