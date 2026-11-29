/* Which buffer formats is a window blended for? A format with an alpha
 * channel that E takes as opaque shows the client's transparent pixels, the
 * corners and shadow of a menu, as solid black.
 *
 * The formats are those E advertises over zwp_linux_dmabuf_v1, which are
 * whatever EGL can import, so most never come through wl_shm. */
#include <stdio.h>
#include <stdint.h>

#include "e_wl_testkit.h"

#define PROG "test-format-alpha"

#define FOURCC(a, b, c, d) \
   ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | \
    ((uint32_t)(d) << 24))

typedef struct
{
   const char *name;
   uint32_t format;
   int alpha;
} Format;

static const Format _formats[] =
{
   { "wl_shm argb8888", WL_SHM_FORMAT_ARGB8888, 1 },
   { "wl_shm xrgb8888", WL_SHM_FORMAT_XRGB8888, 0 },
   { "EGL_TEXTURE_RGBA", 0x305E, 1 },
   { "EGL_TEXTURE_RGB", 0x305D, 0 },

   { "ARGB8888", FOURCC('A', 'R', '2', '4'), 1 },
   { "ABGR8888", FOURCC('A', 'B', '2', '4'), 1 },
   { "RGBA8888", FOURCC('R', 'A', '2', '4'), 1 },
   { "BGRA8888", FOURCC('B', 'A', '2', '4'), 1 },
   { "XRGB8888", FOURCC('X', 'R', '2', '4'), 0 },
   { "XBGR8888", FOURCC('X', 'B', '2', '4'), 0 },
   { "RGBX8888", FOURCC('R', 'X', '2', '4'), 0 },
   { "BGRX8888", FOURCC('B', 'X', '2', '4'), 0 },
   { "RGB888", FOURCC('R', 'G', '2', '4'), 0 },
   { "RGB565", FOURCC('R', 'G', '1', '6'), 0 },

   { "ARGB2101010", FOURCC('A', 'R', '3', '0'), 1 },
   { "ABGR2101010", FOURCC('A', 'B', '3', '0'), 1 },
   { "RGBA1010102", FOURCC('R', 'A', '3', '0'), 1 },
   { "BGRA1010102", FOURCC('B', 'A', '3', '0'), 1 },
   { "XRGB2101010", FOURCC('X', 'R', '3', '0'), 0 },
   { "XBGR2101010", FOURCC('X', 'B', '3', '0'), 0 },

   { "ARGB4444", FOURCC('A', 'R', '1', '2'), 1 },
   { "ABGR4444", FOURCC('A', 'B', '1', '2'), 1 },
   { "RGBA4444", FOURCC('R', 'A', '1', '2'), 1 },
   { "BGRA4444", FOURCC('B', 'A', '1', '2'), 1 },
   { "ARGB1555", FOURCC('A', 'R', '1', '5'), 1 },
   { "ABGR1555", FOURCC('A', 'B', '1', '5'), 1 },
   { "RGBA5551", FOURCC('R', 'A', '1', '5'), 1 },
   { "BGRA5551", FOURCC('B', 'A', '1', '5'), 1 },

   { "ARGB16161616", FOURCC('A', 'R', '4', '8'), 1 },
   { "ABGR16161616", FOURCC('A', 'B', '4', '8'), 1 },
   { "XBGR16161616", FOURCC('X', 'B', '4', '8'), 0 },
   { "ARGB16161616F", FOURCC('A', 'R', '4', 'H'), 1 },
   { "ABGR16161616F", FOURCC('A', 'B', '4', 'H'), 1 },
   { "XBGR16161616F", FOURCC('X', 'B', '4', 'H'), 0 },

   { "AYUV", FOURCC('A', 'Y', 'U', 'V'), 1 },
   { "XYUV8888", FOURCC('X', 'Y', 'U', 'V'), 0 },
   { "NV12", FOURCC('N', 'V', '1', '2'), 0 },
   { "YUYV", FOURCC('Y', 'U', 'Y', 'V'), 0 },
};

typedef struct
{
   uint32_t format, alpha;
   int answered;
} Answer;

static void
_format_alpha(void *data, struct wl_test *t __attribute__((unused)),
              uint32_t format, uint32_t alpha)
{
   Answer *answer = data;

   answer->format = format;
   answer->alpha = alpha;
   answer->answered = 1;
}

/* Only the requests this test sends are answered on its own wl_test. */
static const struct wl_test_listener _tester_listener =
{
   .format_alpha = _format_alpha
};

int
main(void)
{
   struct wl_test *tester;
   Answer answer = { 0 };
   unsigned int i;
   int wrong = 0;
   Tk *tk;

   tk = tk_connect(PROG);
   tester = tk_bind(tk, &wl_test_interface, 12);
   if (!tester) tk_fail(tk, "no wl_test version 12");
   wl_test_add_listener(tester, &_tester_listener, &answer);

   for (i = 0; i < sizeof(_formats) / sizeof(_formats[0]); i++)
     {
        const Format *f = &_formats[i];

        answer.answered = 0;
        wl_test_get_format_alpha(tester, f->format);
        tk_sync(tk);
        if ((!answer.answered) || (answer.format != f->format))
          tk_fail(tk, "%s: no answer to get_format_alpha", f->name);
        if ((int)answer.alpha == f->alpha) continue;
        fprintf(stderr, PROG ": %s is %s, wanted %s\n", f->name,
                answer.alpha ? "blended" : "opaque",
                f->alpha ? "blended" : "opaque");
        wrong++;
     }

   if (wrong) tk_fail(tk, "%d formats are drawn the wrong way", wrong);

   tk_disconnect(tk);
   printf(PROG ": ok\n");
   return 0;
}
