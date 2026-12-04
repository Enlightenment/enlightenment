/* The engine that draws the canvas is the one the run asked for: the buffer
 * engine, and no dmabuf for clients, unless run-gl.sh says E_TEST_GL, in
 * which case E draws with GL on the GPU and offers dmabuf. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "e_wl_testkit.h"
#include "wl-test-client-protocol.h"

#define PROG "test-engine"

typedef struct
{
   int answered;
   char name[32];
   unsigned int gl, dmabuf;
} Engine;

static void
_engine(void *data, struct wl_test *tester __attribute__((unused)),
        const char *name, uint32_t gl, uint32_t dmabuf)
{
   Engine *engine = data;

   snprintf(engine->name, sizeof(engine->name), "%s", name);
   engine->gl = gl;
   engine->dmabuf = dmabuf;
   engine->answered = 1;
}

static const struct wl_test_listener _tester_listener =
{
   .engine = _engine
};

/* E sets dmabuf up only once it is running, which can be after we connect: a
 * global that is absent proves nothing until E says it never will offer it. */
static int
_dmabuf_offered(Tk *tk)
{
   struct timespec step = { 0, 50000000 };
   int i;

   for (i = 0; i < tk_wait_seconds() * 20; i++)
     {
        if (tk_global_version(tk, "zwp_linux_dmabuf_v1") >= 3) return 1;
        nanosleep(&step, NULL);
        tk_sync(tk);
     }
   return 0;
}

int
main(void)
{
   const int want_gl = !!getenv("E_TEST_GL");
   struct wl_test *tester;
   Engine engine = { 0 };
   Tk *tk;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 20);
   if (!tester) tk_fail(tk, "no wl_test version 20");
   wl_test_add_listener(tester, &_tester_listener, &engine);

   wl_test_get_engine(tester);
   tk_sync(tk);
   if (!engine.answered) tk_fail(tk, "no answer to get_engine");

   if (want_gl)
     {
        if (!strcmp(engine.name, "buffer"))
          tk_fail(tk, "E_TEST_GL is set and E draws with the buffer engine");
        if (!engine.gl) tk_fail(tk, "E draws with %s but not with GL", engine.name);
        if (!engine.dmabuf)
          tk_fail(tk, "E draws with %s and will not offer zwp_linux_dmabuf_v1",
                  engine.name);
        if (!_dmabuf_offered(tk))
          tk_fail(tk, "E draws with %s and does not offer zwp_linux_dmabuf_v1",
                  engine.name);
     }
   else
     {
        if (strcmp(engine.name, "buffer"))
          tk_fail(tk, "E draws with %s, wanted the buffer engine", engine.name);
        if (engine.gl) tk_fail(tk, "the buffer engine reports GL");
        if (engine.dmabuf)
          tk_fail(tk, "E means to offer zwp_linux_dmabuf_v1 on the buffer engine");
        if (tk_global_version(tk, "zwp_linux_dmabuf_v1"))
          tk_fail(tk, "the buffer engine offers zwp_linux_dmabuf_v1");
     }

   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
