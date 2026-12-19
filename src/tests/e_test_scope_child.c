/* An application for E to start: it writes its pid to $HOME/<argv[1]>.pid,
 * so that a test can look at the cgroup it runs in, and then waits to be
 * killed. It does not outlive a test that fails to kill it by long. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int
main(int argc, char **argv)
{
   const char *home = getenv("HOME");
   char path[4096], tmp[4096 + 4];
   FILE *f;

   if ((argc < 2) || (!home)) return 1;
   snprintf(path, sizeof(path), "%s/%s.pid", home, argv[1]);
   snprintf(tmp, sizeof(tmp), "%s.tmp", path);
   f = fopen(tmp, "w");
   if (!f) return 1;
   fprintf(f, "%i\n", (int)getpid());
   if (fclose(f)) return 1;
   if (rename(tmp, path)) return 1;
   alarm(120);
   for (;;) pause();
   return 0;
}
