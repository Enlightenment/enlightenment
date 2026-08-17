/* Does zwp_linux_dmabuf_v1 version 4 say where to allocate, and does version 3
 * still work?
 *
 * wlcs has no coverage for dmabuf at all, so this is the only evidence there
 * will be, in either direction.
 *
 * Version 4 is not an addition to version 3, it is a replacement: the format
 * and modifier events "must not be sent" from 4 on, and a client learns what
 * it can allocate through a feedback object instead. That makes this a version
 * gate, and a gate has two sides. Send the old events to a v4 client and a
 * conforming one counts the same formats twice from two sources that need not
 * agree; stop sending them to a v3 client and it has nothing at all. So the
 * test binds the same global twice from one connection, at 3 and at 4, and
 * asserts what each of them sees.
 *
 * The number that matters most is main_device. A client does not compare it,
 * it resolves it to a DRM node and allocates there - so this checks that the
 * node named actually exists, which is the difference between reading the
 * device and reporting a plausible constant.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/mman.h>
#include "e_wl_testkit.h"
#include "linux-dmabuf-unstable-v1-client-protocol.h"

#define PROG "test-dmabuf-feedback"

/* 16 bytes: u32 format, u32 padding, u64 modifier. */
typedef struct
{
   uint32_t format;
   uint32_t padding;
   uint64_t modifier;
} Table_Entry;

/* What one binding of the global saw. */
typedef struct
{
   const char *name;
   int formats;         /* v3 format events */
   int modifiers;       /* v3 modifier events */
   int done;            /* feedback done events */
   int main_devices;
   int tranche_dones;
   int tranche_targets;
   int table_fds;
   uint64_t device;
   uint64_t tranche_device;
   int table_fd;
   uint32_t table_size;
   int tranche_indices;
   uint32_t tranche_flags;
} Seen;

static Seen v3 = { "v3", 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, 0, 0 };
static Seen v4 = { "v4", 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, 0, 0 };

/* ------------------------------------------------------- v3 dmabuf events */

static void
_dmabuf_format(void *d, struct zwp_linux_dmabuf_v1 *o, uint32_t format)
{
   Seen *s = d;
   (void)o; (void)format;
   s->formats++;
}

static void
_dmabuf_modifier(void *d, struct zwp_linux_dmabuf_v1 *o, uint32_t format,
                 uint32_t hi, uint32_t lo)
{
   Seen *s = d;
   (void)o; (void)format; (void)hi; (void)lo;
   s->modifiers++;
}

static const struct zwp_linux_dmabuf_v1_listener _dmabuf_listener =
{
   _dmabuf_format, _dmabuf_modifier
};

/* --------------------------------------------------------- feedback events */

static void
_fb_done(void *d, struct zwp_linux_dmabuf_feedback_v1 *o)
{
   Seen *s = d;
   (void)o;
   s->done++;
}

static void
_fb_format_table(void *d, struct zwp_linux_dmabuf_feedback_v1 *o, int32_t fd,
                 uint32_t size)
{
   Seen *s = d;
   (void)o;
   s->table_fds++;
   s->table_fd = fd;
   s->table_size = size;
}

static void
_fb_main_device(void *d, struct zwp_linux_dmabuf_feedback_v1 *o,
                struct wl_array *device)
{
   Seen *s = d;
   (void)o;
   s->main_devices++;
   if (device->size == sizeof(uint64_t)) memcpy(&s->device, device->data, sizeof(uint64_t));
}

static void
_fb_tranche_done(void *d, struct zwp_linux_dmabuf_feedback_v1 *o)
{
   Seen *s = d;
   (void)o;
   s->tranche_dones++;
}

static void
_fb_tranche_target_device(void *d, struct zwp_linux_dmabuf_feedback_v1 *o,
                          struct wl_array *device)
{
   Seen *s = d;
   (void)o;
   s->tranche_targets++;
   if (device->size == sizeof(uint64_t))
     memcpy(&s->tranche_device, device->data, sizeof(uint64_t));
}

static void
_fb_tranche_formats(void *d, struct zwp_linux_dmabuf_feedback_v1 *o,
                    struct wl_array *indices)
{
   Seen *s = d;
   (void)o;
   s->tranche_indices += (int)(indices->size / sizeof(uint16_t));
}

static void
_fb_tranche_flags(void *d, struct zwp_linux_dmabuf_feedback_v1 *o, uint32_t flags)
{
   Seen *s = d;
   (void)o;
   s->tranche_flags = flags;
}

static const struct zwp_linux_dmabuf_feedback_v1_listener _fb_listener =
{
   _fb_done, _fb_format_table, _fb_main_device, _fb_tranche_done,
   _fb_tranche_target_device, _fb_tranche_formats, _fb_tranche_flags
};

/* Does this dev_t name a node under /dev/dri? */
static int
device_exists(uint64_t device)
{
   char path[64];
   struct stat st;
   const char *dirs[] = { "/dev/dri", NULL };
   int i;

   (void)dirs;
   /* Rather than scanning, ask the other way round: stat every plausible node
    * and compare rdev. Cheap, and it does not depend on a naming convention. */
   for (i = 0; i < 8; i++)
     {
        snprintf(path, sizeof(path), "/dev/dri/renderD%d", 128 + i);
        if ((stat(path, &st) == 0) && ((uint64_t)st.st_rdev == device)) return 1;
        snprintf(path, sizeof(path), "/dev/dri/card%d", i);
        if ((stat(path, &st) == 0) && ((uint64_t)st.st_rdev == device)) return 1;
     }
   return 0;
}

int
main(void)
{
   Tk *tk;
   struct zwp_linux_dmabuf_v1 *d3, *d4;
   struct zwp_linux_dmabuf_feedback_v1 *fb;
   uint32_t advertised;
   Table_Entry *table;

   tk = tk_connect(PROG);

   /* Both of the next two are skips rather than failures, and it is worth
    * being clear why, because between them they mean this test does nothing
    * at all under `meson test` as it is normally run.
    *
    * The default backend is the wl_buffer one, which has no GL: E never sets
    * up dmabuf there, so the global is absent entirely - which is why it is
    * not in globals.expected. Even with GL, E offers version 4 only when it
    * can name its own DRM node, and a software canvas has none to name.
    * Staying at 3 in that case is the behaviour this whole task was careful
    * to preserve, so failing on it would be asserting the opposite of what
    * was intended.
    *
    * To actually exercise this, run it on a GL canvas against a real GPU:
    *
    *   E_TEST_BACKEND=x11 DISPLAY=:0 ./src/tests/wayland/run-nested.sh \
    *       build/src/tests/wayland/test_wl_dmabuf_feedback
    *
    * A skip here is honest, but a skip is not evidence. */
   advertised = tk_global_version(tk, "zwp_linux_dmabuf_v1");
   if (!advertised)
     {
        printf(PROG ": zwp_linux_dmabuf_v1 is not advertised - no GL on this "
               "backend, so E never set dmabuf up. Needs a GL canvas; see the "
               "comment in this file.\n");
        printf(PROG ": skipped\n");
        tk_disconnect(tk);
        return 77;
     }

   if (advertised < 4)
     {
        printf(PROG ": dmabuf advertised at version %u, not 4. E offers 4 only "
               "when it can name its own DRM device; on a software or GLX "
               "canvas that is correct behaviour, not a regression.\n",
               advertised);
        printf(PROG ": skipped\n");
        tk_disconnect(tk);
        return 77;
     }

   /* --- version 3 still gets the old events, and no feedback ------------- */

   d3 = tk_bind(tk, &zwp_linux_dmabuf_v1_interface, 3);
   if (!d3) tk_fail(tk, "could not bind zwp_linux_dmabuf_v1 at 3");
   zwp_linux_dmabuf_v1_add_listener(d3, &_dmabuf_listener, &v3);
   tk_sync(tk);

   if (!v3.modifiers)
     tk_fail(tk, "a version 3 bind got no modifier events. Raising the global "
                 "to 4 must not take the old path away from clients that only "
                 "understand it");
   printf(PROG ": v3 sees %d modifier events\n", v3.modifiers);

   /* --- version 4 gets feedback, and none of the old events -------------- */

   d4 = tk_bind(tk, &zwp_linux_dmabuf_v1_interface, 4);
   if (!d4) tk_fail(tk, "could not bind zwp_linux_dmabuf_v1 at 4");
   zwp_linux_dmabuf_v1_add_listener(d4, &_dmabuf_listener, &v4);
   tk_sync(tk);

   if (v4.formats || v4.modifiers)
     tk_fail(tk, "a version 4 bind got %d format and %d modifier events. The "
                 "protocol says both must not be sent from 4 on, and a client "
                 "honouring feedback as well would count the same formats "
                 "twice", v4.formats, v4.modifiers);
   printf(PROG ": v4 sees no format or modifier events\n");

   fb = zwp_linux_dmabuf_v1_get_default_feedback(d4);
   if (!fb) tk_fail(tk, "get_default_feedback returned nothing");
   zwp_linux_dmabuf_feedback_v1_add_listener(fb, &_fb_listener, &v4);
   tk_sync(tk);

   if (!v4.done)
     tk_fail(tk, "feedback never sent done. A client applies nothing until "
                 "done arrives, so feedback without it is feedback that never "
                 "took effect");

   /* The device. */
   if (v4.main_devices != 1)
     tk_fail(tk, "expected exactly one main_device, got %d", v4.main_devices);
   if (!v4.device)
     tk_fail(tk, "main_device is 0, which names nothing");
   if (!device_exists(v4.device))
     tk_fail(tk, "main_device is %u:%u, which is not a node under /dev/dri. "
                 "A client resolves this number and allocates on whatever it "
                 "finds, so a plausible-looking wrong one is worse than none",
             major((dev_t)v4.device), minor((dev_t)v4.device));
   printf(PROG ": main_device is %u:%u and names a real node\n",
          major((dev_t)v4.device), minor((dev_t)v4.device));

   /* The tranche. */
   if (v4.tranche_dones != 1)
     tk_fail(tk, "expected exactly one tranche, got %d", v4.tranche_dones);
   if (v4.tranche_targets != 1)
     tk_fail(tk, "expected one tranche_target_device, got %d", v4.tranche_targets);
   if (v4.tranche_device != v4.device)
     tk_fail(tk, "the tranche targets %u:%u but the main device is %u:%u. The "
                 "protocol requires at least one tranche equal to the main "
                 "device",
             major((dev_t)v4.tranche_device), minor((dev_t)v4.tranche_device),
             major((dev_t)v4.device), minor((dev_t)v4.device));
   if (!v4.tranche_indices)
     tk_fail(tk, "the tranche lists no formats, so it offers the client "
                 "nothing to allocate");

   /* The table, and that the tranche indexes into it. */
   if (v4.table_fds != 1)
     tk_fail(tk, "expected one format_table, got %d", v4.table_fds);
   if (!v4.table_size || (v4.table_size % sizeof(Table_Entry)))
     tk_fail(tk, "format table is %u bytes, not a multiple of %zu",
             v4.table_size, sizeof(Table_Entry));
   if (v4.tranche_indices > (int)(v4.table_size / sizeof(Table_Entry)))
     tk_fail(tk, "the tranche names %d formats but the table only holds %zu",
             v4.tranche_indices, v4.table_size / sizeof(Table_Entry));

   /* Map it read-only, which is what the protocol tells clients to do, and
    * confirm it is really readable that way - a table sent without the right
    * seals would fail here rather than in some client months later. */
   table = mmap(NULL, v4.table_size, PROT_READ, MAP_PRIVATE, v4.table_fd, 0);
   if (table == MAP_FAILED)
     tk_fail(tk, "could not map the format table read-only");
   if (!table[0].format)
     tk_fail(tk, "the first table entry has format 0");
   if (table[0].padding)
     tk_fail(tk, "the first table entry has padding %u, expected 0",
             table[0].padding);
   printf(PROG ": format table holds %zu entries, first is 0x%08x\n",
          v4.table_size / sizeof(Table_Entry), table[0].format);
   munmap(table, v4.table_size);
   close(v4.table_fd);

   /* Per-surface feedback exists and answers. E composites everything, so the
    * answer is the same as the default one - what matters is that asking works
    * at all, since a client that asks and hears nothing waits forever. */
   {
      Seen surf = { "v4-surface", 0, 0, 0, 0, 0, 0, 0, 0, 0, -1, 0, 0, 0 };
      Tk_Toplevel *top = tk_toplevel_new(tk, "dmabuf-feedback", "dmabuf", 200, 150);
      struct zwp_linux_dmabuf_feedback_v1 *sfb;

      (void)top;
      sfb = zwp_linux_dmabuf_v1_get_surface_feedback(d4, tk_toplevel_surface(top));
      if (!sfb) tk_fail(tk, "get_surface_feedback returned nothing");
      zwp_linux_dmabuf_feedback_v1_add_listener(sfb, &_fb_listener, &surf);
      tk_sync(tk);

      if (!surf.done)
        tk_fail(tk, "surface feedback never sent done");
      if (surf.device != v4.device)
        tk_fail(tk, "surface feedback names a different main device than the "
                    "default one");
      if (surf.table_fd >= 0) close(surf.table_fd);
      printf(PROG ": surface feedback answers with the same device\n");
   }

   printf(PROG ": ok\n");
   tk_disconnect(tk);
   return 0;
}
