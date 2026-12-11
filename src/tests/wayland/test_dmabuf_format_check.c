/* A client is held to the formats and modifiers E advertises: a buffer with
 * anything else is refused with INVALID_FORMAT, rather than imported into a
 * texture E cannot sample. A buffer made as advertised still goes through.
 *
 * A protocol error ends the connection, so each refusal has its own. */
#include <string.h>

#include "e_wl_dmabufkit.h"

#define PROG "test-dmabuf-format-check"

#define MODIFIER_LINEAR 0ULL
#define FORMAT_NOWHERE 0x5a5a5a5a
/* Vendor 0x0f is not one drm_fourcc.h knows. */
#define MODIFIER_NOWHERE ((0x0fULL << 56) | 0x123)

typedef struct
{
   Ctx ctx;
   struct zwp_linux_dmabuf_v1 *dmabuf;
   struct gbm_device *gbm;
   unsigned int pairs;
   int xrgb;
} Check;

static void
_format(void *data __attribute__((unused)), struct zwp_linux_dmabuf_v1 *d __attribute__((unused)),
        uint32_t format __attribute__((unused)))
{
}

static void
_modifier(void *data, struct zwp_linux_dmabuf_v1 *d __attribute__((unused)),
          uint32_t format, uint32_t hi __attribute__((unused)),
          uint32_t lo __attribute__((unused)))
{
   Check *c = data;

   c->pairs++;
   if (format == GBM_FORMAT_XRGB8888) c->xrgb = 1;
}

static const struct zwp_linux_dmabuf_v1_listener _dmabuf_listener =
{
   _format, _modifier
};

static void
_connect(Check *c)
{
   memset(c, 0, sizeof(*c));
   c->ctx.tk = tk_connect(PROG);
   c->ctx.tester = tk_bind(c->ctx.tk, &wl_test_interface, 20);
   if (!c->ctx.tester) tk_fail(c->ctx.tk, "no wl_test version 20");
   wl_test_add_listener(c->ctx.tester, &_tester_listener, &c->ctx);
   _dmabuf_require(&c->ctx, PROG);
   c->gbm = _gbm_open();
   if (!c->gbm)
     {
        printf(PROG ": skipped, no gbm device\n");
        exit(77);
     }
   c->dmabuf = tk_bind(c->ctx.tk, &zwp_linux_dmabuf_v1_interface, 3);
   zwp_linux_dmabuf_v1_add_listener(c->dmabuf, &_dmabuf_listener, c);
   tk_sync(c->ctx.tk);
   if (!c->xrgb)
     tk_fail(c->ctx.tk, "XRGB8888 is not advertised, out of %u pairs",
             c->pairs);
}

/* A linear XRGB8888 buffer, declared as format with modifier. */
static void
_create(Check *c, uint32_t format, uint64_t modifier)
{
   struct zwp_linux_buffer_params_v1 *params;
   struct gbm_bo *bo;
   int fd;

   bo = gbm_bo_create(c->gbm, BUFFER_W, BUFFER_H, GBM_FORMAT_XRGB8888,
                      GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!bo) tk_fail(c->ctx.tk, "cannot allocate a buffer");
   fd = gbm_bo_get_fd(bo);
   params = zwp_linux_dmabuf_v1_create_params(c->dmabuf);
   zwp_linux_buffer_params_v1_add_listener(params, &_params_listener, &c->ctx);
   zwp_linux_buffer_params_v1_add(params, fd, 0, 0, gbm_bo_get_stride(bo),
                                  modifier >> 32, modifier & 0xffffffff);
   c->ctx.buffer = NULL;
   c->ctx.failed = 0;
   zwp_linux_buffer_params_v1_create(params, BUFFER_W, BUFFER_H, format, 0);
   close(fd);
   gbm_bo_destroy(bo);
}

static uint32_t
_black(int x __attribute__((unused)), int y __attribute__((unused)),
       void *data __attribute__((unused)))
{
   return 0xff000000;
}

static void
_refused(Check *c, const char *what)
{
   const struct wl_interface *iface = NULL;
   int err;

   err = tk_protocol_error(c->ctx.tk, &iface);
   if (err < 0)
     tk_fail(c->ctx.tk, "%s was not refused (%s)", what,
             c->ctx.failed ? "its import failed" : "it was imported");
   if ((err != ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT) ||
       (iface != &zwp_linux_buffer_params_v1_interface))
     tk_fail(c->ctx.tk, "%s: error %d on %s, not INVALID_FORMAT", what, err,
             iface ? iface->name : "nothing");
   printf(PROG ": %s is refused\n", what);
}

int
main(void)
{
   Check c;

   _connect(&c);
   printf(PROG ": %u format and modifier pairs advertised\n", c.pairs);
   _buffer_new(&c.ctx, c.dmabuf, c.gbm, GBM_FORMAT_XRGB8888, _black, NULL);
   if (!c.ctx.buffer)
     tk_fail(c.ctx.tk, "an advertised linear XRGB8888 buffer was refused");
   printf(PROG ": an advertised buffer is created\n");
   tk_disconnect(c.ctx.tk);

   _connect(&c);
   _create(&c, FORMAT_NOWHERE, MODIFIER_LINEAR);
   _refused(&c, "a format never advertised");
   tk_disconnect(c.ctx.tk);

   _connect(&c);
   _create(&c, GBM_FORMAT_XRGB8888, MODIFIER_NOWHERE);
   _refused(&c, "a modifier never advertised");
   tk_disconnect(c.ctx.tk);

   printf(PROG ": ok\n");
   return 0;
}
