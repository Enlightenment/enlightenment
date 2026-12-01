/* Shamelessly stolen from weston and modified, original license boiler plate
 * follows.
 */

#if defined(__clang__)
# pragma clang diagnostic ignored "-Wunused-parameter"
#elif (__GNUC__ == 4 && __GNUC_MINOR__ >= 6) || __GNUC__ > 4
# pragma GCC diagnostic ignored "-Wunused-parameter"
#endif


/*
 * Copyright © 2014, 2015 Collabora, Ltd.
 *
 * Permission to use, copy, modify, distribute, and sell this software and
 * its documentation for any purpose is hereby granted without fee, provided
 * that the above copyright notice appear in all copies and that both that
 * copyright notice and this permission notice appear in supporting
 * documentation, and that the name of the copyright holders not be used in
 * advertising or publicity pertaining to distribution of the software
 * without specific, written prior permission.  The copyright holders make
 * no representations about the suitability of this software for any
 * purpose.  It is provided "as is" without express or implied warranty.
 *
 * THE COPYRIGHT HOLDERS DISCLAIM ALL WARRANTIES WITH REGARD TO THIS
 * SOFTWARE, INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND
 * FITNESS, IN NO EVENT SHALL THE COPYRIGHT HOLDERS BE LIABLE FOR ANY
 * SPECIAL, INDIRECT OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER
 * RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF
 * CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#define E_COMP_WL
#include "e.h"

#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>

#include <assert.h>

#include "linux-dmabuf-unstable-v1-server-protocol.h"

#ifndef DRM_FORMAT_MOD_LINEAR
# define DRM_FORMAT_MOD_LINEAR 0
#endif

/* Defined in e_comp_wl.c, which is where the Evas_GL handle lives. Declared
 * here rather than in a header for the same reason e_pixmap.c declares its two
 * siblings that way: they are one wire between two files in the same binary. */
extern Eina_Bool e_comp_wl_dmabuf_importable(void);
extern Eina_Bool e_comp_wl_query_dmabuf_device(uint64_t *device);

void
linux_dmabuf_buffer_ref(struct linux_dmabuf_buffer *buffer)
{
   buffer->refs++;
}

void
linux_dmabuf_buffer_unref(struct linux_dmabuf_buffer *buffer)
{
   int i;

   buffer->refs--;
   if (buffer->refs > 0) return;

   for (i = 0; i < buffer->attributes.n_planes; i++)
     {
        close(buffer->attributes.fd[i]);
        buffer->attributes.fd[i] = -1;
     }

   buffer->attributes.n_planes = 0;
   free(buffer);
}

static void
linux_dmabuf_buffer_destroy(struct linux_dmabuf_buffer *buffer)
{
   linux_dmabuf_buffer_unref(buffer);
}

static void
destroy_params(struct wl_resource *params_resource)
{
   struct linux_dmabuf_buffer *buffer;

   buffer = wl_resource_get_user_data(params_resource);

   if (!buffer) return;

   linux_dmabuf_buffer_destroy(buffer);
}

static void
params_destroy(struct wl_client *client, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
params_add(struct wl_client *client, struct wl_resource *params_resource,
	   int32_t name_fd, uint32_t plane_idx, uint32_t offset,
	   uint32_t stride, uint32_t modifier_hi, uint32_t modifier_lo)
{
   struct linux_dmabuf_buffer *buffer;

   buffer = wl_resource_get_user_data(params_resource);
   if (!buffer)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED,
                               "params was already used to create a wl_buffer");
        close(name_fd);
        return;
     }

   assert(buffer->params_resource == params_resource);
   assert(!buffer->buffer_resource);

   if (plane_idx >= MAX_DMABUF_PLANES)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX,
                               "plane index %u is too high", plane_idx);
        close(name_fd);
        return;
     }

   if (buffer->attributes.fd[plane_idx] != -1)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET,
                               "a dmabuf has already been added for plane %u",
                               plane_idx);
        close(name_fd);
        return;
     }

   buffer->attributes.fd[plane_idx] = name_fd;
   buffer->attributes.offset[plane_idx] = offset;
   buffer->attributes.stride[plane_idx] = stride;
   if (wl_resource_get_version(params_resource) < ZWP_LINUX_DMABUF_V1_MODIFIER_SINCE_VERSION)
     buffer->attributes.modifier[plane_idx] = DRM_FORMAT_MOD_INVALID;
   else
     {
        buffer->attributes.modifier[plane_idx] =
          ((uint64_t)modifier_hi << 32) | modifier_lo;
     }

   buffer->attributes.n_planes++;
}

static void
linux_dmabuf_wl_buffer_destroy(struct wl_client *client, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct wl_buffer_interface linux_dmabuf_buffer_implementation =
{
   linux_dmabuf_wl_buffer_destroy
};

static void
destroy_linux_dmabuf_wl_buffer(struct wl_resource *resource)
{
   struct linux_dmabuf_buffer *buffer;

   buffer = wl_resource_get_user_data(resource);
   assert(buffer->buffer_resource == resource);
   assert(!buffer->params_resource);

   if (buffer->user_data_destroy_func)
     buffer->user_data_destroy_func(buffer);

   linux_dmabuf_buffer_destroy(buffer);
}

typedef struct
{
   uint32_t format;
   uint64_t modifier;
} Dmabuf_Advertised;

/* What E advertises, a format with no modifier of its own as
 * DRM_FORMAT_MOD_INVALID. Built on first use: it cannot change while E runs,
 * and asking EGL for it takes about a millisecond, too long to do for each
 * buffer a client makes. */
static Dmabuf_Advertised *dmabuf_advertised = NULL;
static int dmabuf_advertised_num = -1;

static void
_dmabuf_advertised_build(void)
{
   uint64_t *modifiers;
   int *formats = NULL;
   int num_formats = 0, num_modifiers, i, j, n = 0;

   dmabuf_advertised_num = 0;
   if (!e_pixmap_dmabuf_formats_query(&formats, &num_formats)) return;
   for (i = 0; i < num_formats; i++)
     {
        Dmabuf_Advertised *grown;

        modifiers = NULL;
        if (!e_pixmap_dmabuf_modifiers_query(formats[i], &modifiers,
                                             &num_modifiers))
          num_modifiers = 0;
        grown = realloc(dmabuf_advertised, (n + num_modifiers + 1) *
                        sizeof(Dmabuf_Advertised));
        if (!grown)
          {
             free(modifiers);
             break;
          }
        dmabuf_advertised = grown;
        dmabuf_advertised[n].format = formats[i];
        dmabuf_advertised[n++].modifier = DRM_FORMAT_MOD_INVALID;
        for (j = 0; j < num_modifiers; j++)
          {
             dmabuf_advertised[n].format = formats[i];
             dmabuf_advertised[n++].modifier = modifiers[j];
          }
        free(modifiers);
     }
   free(formats);
   dmabuf_advertised_num = n;
}

/* Whether a buffer with format and modifier is one E advertised. A buffer
 * made without modifiers carries DRM_FORMAT_MOD_INVALID, and one with an
 * advertised format and no modifier of its own may be linear. */
static Eina_Bool
_dmabuf_advertised(uint32_t format, uint64_t modifier)
{
   Eina_Bool explicit = EINA_FALSE, known = EINA_FALSE;
   int i;

   if (dmabuf_advertised_num < 0) _dmabuf_advertised_build();
   for (i = 0; i < dmabuf_advertised_num; i++)
     {
        if (dmabuf_advertised[i].format != format) continue;
        known = EINA_TRUE;
        if (dmabuf_advertised[i].modifier == modifier) return EINA_TRUE;
        if (dmabuf_advertised[i].modifier != DRM_FORMAT_MOD_INVALID)
          explicit = EINA_TRUE;
     }
   return known && (!explicit) && (modifier == DRM_FORMAT_MOD_LINEAR);
}

static void
params_create_common(struct wl_client *client, struct wl_resource *params_resource,
		     uint32_t buffer_id, int32_t width, int32_t height,
		     uint32_t format, uint32_t flags)
{
   struct linux_dmabuf_buffer *buffer;
   int i;

   buffer = wl_resource_get_user_data(params_resource);

   if (!buffer)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED,
                               "params was already used to create a wl_buffer");
        return;
     }

   assert(buffer->params_resource == params_resource);
   assert(!buffer->buffer_resource);

   /* Switch the linux_dmabuf_buffer object from params resource to
    * eventually wl_buffer resource.
    */
   wl_resource_set_user_data(buffer->params_resource, NULL);
   buffer->params_resource = NULL;

   if (!buffer->attributes.n_planes)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
                               "no dmabuf has been added to the params");
        goto err_out;
     }

   /* Check for holes in the dmabufs set (e.g. [0, 1, 3]) */
   for (i = 0; i < buffer->attributes.n_planes; i++)
     {
        if (buffer->attributes.fd[i] == -1)
          {
             wl_resource_post_error(params_resource,
                                    ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
                                    "no dmabuf has been added for plane %i", i);
             goto err_out;
          }
     }

   buffer->attributes.version = 1;
   buffer->attributes.width = width;
   buffer->attributes.height = height;
   buffer->attributes.format = format;
   buffer->attributes.flags = flags;

   if (width < 1 || height < 1)
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS,
                               "invalid width %d or height %d", width, height);
        goto err_out;
     }

   for (i = 0; i < buffer->attributes.n_planes; i++)
     {
        off_t size;

        if ((uint64_t) buffer->attributes.offset[i] + buffer->attributes.stride[i] > UINT32_MAX) {
           wl_resource_post_error(params_resource,
                                  ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                                  "size overflow for plane %i", i);
           goto err_out;
        }

        if (i == 0 &&
            (uint64_t) buffer->attributes.offset[i] +
            (uint64_t) buffer->attributes.stride[i] * height > UINT32_MAX)
          {
             wl_resource_post_error(params_resource,
                                    ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                                    "size overflow for plane %i", i);
             goto err_out;
          }

        /* Don't report an error as it might be caused
         * by the kernel not supporting seeking on dmabuf */
        size = lseek(buffer->attributes.fd[i], 0, SEEK_END);
        if (size == -1) continue;

        if (buffer->attributes.offset[i] >= size)
          {
             wl_resource_post_error(params_resource,
                                    ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                                    "invalid offset %i for plane %i",
                                    buffer->attributes.offset[i], i);
             goto err_out;
          }

        if (buffer->attributes.offset[i] + buffer->attributes.stride[i] > size)
          {
             wl_resource_post_error(params_resource,
                                    ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                                    "invalid stride %i for plane %i",
                                    buffer->attributes.stride[i], i);
             goto err_out;
          }

        /* Only valid for first plane as other planes might be
         * sub-sampled according to fourcc format */
        if (i == 0 &&
            buffer->attributes.offset[i] + buffer->attributes.stride[i] * height > size)
          {
             wl_resource_post_error(params_resource,
                                    ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS,
                                    "invalid buffer stride or height for plane %i", i);
             goto err_out;
          }
     }

   /* The protocol has no error of its own for a modifier. */
   if (!_dmabuf_advertised(format, buffer->attributes.modifier[0]))
     {
        wl_resource_post_error(params_resource,
                               ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT,
                               "format %#x with modifier %#llx was not advertised",
                               format,
                               (unsigned long long)buffer->attributes.modifier[0]);
        goto err_out;
     }

   /* XXX: Some additional sanity checks could be done with respect
    * to the fourcc format. A centralized collection (kernel or
    * libdrm) would be useful to avoid code duplication for these
    * checks (e.g. drm_format_num_planes).
    */

   if (!e_pixmap_dmabuf_test(buffer)) goto err_failed;

   buffer->buffer_resource =
     wl_resource_create(client, &wl_buffer_interface, 1, buffer_id);
   if (!buffer->buffer_resource)
     {
        wl_resource_post_no_memory(params_resource);
        goto err_buffer;
     }

   wl_resource_set_implementation(buffer->buffer_resource,
                                  &linux_dmabuf_buffer_implementation,
                                  buffer, destroy_linux_dmabuf_wl_buffer);

   /* send 'created' event when the request is not for an immediate
    * import, ie buffer_id is zero */
   if (buffer_id == 0)
     zwp_linux_buffer_params_v1_send_created(params_resource,
                                             buffer->buffer_resource);

   return;

err_buffer:
   if (buffer->user_data_destroy_func) buffer->user_data_destroy_func(buffer);

err_failed:
   if (buffer_id == 0)
     zwp_linux_buffer_params_v1_send_failed(params_resource);
   else
     /* since the behavior is left implementation defined by the
      * protocol in case of create_immed failure due to an unknown cause,
      * we choose to treat it as a fatal error and immediately kill the
      * client instead of creating an invalid handle and waiting for it
      * to be used.
      */
     wl_resource_post_error(params_resource,
                            ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_WL_BUFFER,
                            "importing the supplied dmabufs failed");

err_out:
   linux_dmabuf_buffer_destroy(buffer);
}

static void
params_create(struct wl_client *client, struct wl_resource *params_resource,
	      int32_t width, int32_t height, uint32_t format, uint32_t flags)
{
   params_create_common(client, params_resource, 0, width, height, format, flags);
}

static void
params_create_immed(struct wl_client *client, struct wl_resource *params_resource,
		    uint32_t buffer_id, int32_t width, int32_t height,
		    uint32_t format, uint32_t flags)
{
   params_create_common(client, params_resource, buffer_id, width, height,
                        format, flags);
}

static const struct zwp_linux_buffer_params_v1_interface
zwp_linux_buffer_params_implementation =
{
   params_destroy,
   params_add,
   params_create,
   params_create_immed
};

static void
linux_dmabuf_destroy(struct wl_client *client, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static void
linux_dmabuf_create_params(struct wl_client *client,
			   struct wl_resource *linux_dmabuf_resource,
			   uint32_t params_id)
{
   void *compositor;
   struct linux_dmabuf_buffer *buffer;
   uint32_t version;
   int i;

   version = wl_resource_get_version(linux_dmabuf_resource);
   compositor = wl_resource_get_user_data(linux_dmabuf_resource);

   buffer = calloc(1, sizeof *buffer);
   if (!buffer) goto err_out;

   buffer->refs = 1;
   for (i = 0; i < MAX_DMABUF_PLANES; i++)
     buffer->attributes.fd[i] = -1;

   buffer->compositor = compositor;
   buffer->params_resource =
     wl_resource_create(client, &zwp_linux_buffer_params_v1_interface,
                        version, params_id);
   if (!buffer->params_resource)
     goto err_dealloc;

   wl_resource_set_implementation(buffer->params_resource,
                                  &zwp_linux_buffer_params_implementation,
                                  buffer, destroy_params);

   return;

err_dealloc:
   free(buffer);

err_out:
   wl_resource_post_no_memory(linux_dmabuf_resource);
}

/** Get the linux_dmabuf_buffer from a wl_buffer resource
 *
 * If the given wl_buffer resource was created through the linux_dmabuf
 * protocol interface, returns the linux_dmabuf_buffer object. This can
 * be used as a type check for a wl_buffer.
 *
 * \param resource A wl_buffer resource.
 * \return The linux_dmabuf_buffer if it exists, or NULL otherwise.
 */
EINTERN struct linux_dmabuf_buffer *
linux_dmabuf_buffer_get(struct wl_resource *resource)
{
   struct linux_dmabuf_buffer *buffer;

   if (!resource) return NULL;

   if (!wl_resource_instance_of(resource, &wl_buffer_interface,
                                &linux_dmabuf_buffer_implementation))
     return NULL;

   buffer = wl_resource_get_user_data(resource);
   assert(buffer);
   assert(!buffer->params_resource);
   assert(buffer->buffer_resource == resource);

   return buffer;
}

/** Set renderer-private data
 *
 * Set the user data for the linux_dmabuf_buffer. It is invalid to overwrite
 * a non-NULL user data with a new non-NULL pointer. This is meant to
 * protect against renderers fighting over linux_dmabuf_buffer user data
 * ownership.
 *
 * The renderer-private data is usually set from the
 * weston_renderer::import_dmabuf hook.
 *
 * \param buffer The linux_dmabuf_buffer object to set for.
 * \param data The new renderer-private data pointer.
 * \param func Destructor function to be called for the renderer-private
 *             data when the linux_dmabuf_buffer gets destroyed.
 *
 * \sa weston_compositor_import_dmabuf
 */
EINTERN void
linux_dmabuf_buffer_set_user_data(struct linux_dmabuf_buffer *buffer, void *data,
				  dmabuf_user_data_destroy_func func)
{
   assert(data == NULL || buffer->user_data == NULL);

   buffer->user_data = data;
   buffer->user_data_destroy_func = func;
}

/** Get renderer-private data
 *
 * Get the user data from the linux_dmabuf_buffer.
 *
 * \param buffer The linux_dmabuf_buffer to query.
 * \return Renderer-private data pointer.
 *
 * \sa linux_dmabuf_buffer_set_user_data
 */
EINTERN void *
linux_dmabuf_buffer_get_user_data(struct linux_dmabuf_buffer *buffer)
{
   return buffer->user_data;
}


/* ------------------------------------------------------- dmabuf feedback
 *
 * zwp_linux_dmabuf_v1 version 4 stops answering "what can you import" and
 * starts answering "what should you allocate, and where". The format and
 * modifier events are not merely superseded, they are forbidden from version 4
 * on, so a client that binds v4 is told through feedback objects or not at all.
 *
 * The point of the change is the device. A client that renders on one GPU and
 * hands the buffer to a compositor importing on another gets a copy through
 * system memory on every frame, and before feedback there was no way for it to
 * find out. main_device is how it finds out, which is why E declines to
 * advertise v4 at all when it cannot name its own device - see
 * linux_dmabuf_setup below.
 *
 * What E does not do is direct scan-out: nothing here ever puts a client
 * buffer on a KMS plane. So there is exactly one tranche, targeting the main
 * device, with no scanout flag - which is a complete and honest answer for a
 * compositor that composites everything, not a stub. A second tranche would be
 * a claim about hardware behaviour E has no way to make good on.
 */

/* Format table shared by every feedback object: a tightly packed array of
 * {u32 format, u32 padding, u64 modifier}, 16 bytes an entry, in a memfd the
 * clients map read-only.
 *
 * Built once. The protocol forbids mutating a table after sending it, so a
 * table that could change would have to become a new fd and a fresh round of
 * parameters to every client holding feedback. E's format list comes from the
 * GL engine and does not change while the compositor runs, so the simple
 * version is also the correct one - but the seals are what make that true
 * rather than merely intended, and they are why the fd can be handed to
 * untrusted clients at all.
 *
 * The fd stays open for as long as the compositor runs, and there is no
 * function here to close it. That matches the global it belongs to - see
 * linux_dmabuf_setup's own note that globals are only reaped when the
 * wl_display is destroyed - and a teardown path nothing can reach would be
 * dead code pretending to be tidiness. */
typedef struct
{
   uint32_t format;
   uint32_t padding;
   uint64_t modifier;
} Dmabuf_Table_Entry;

static int dmabuf_table_fd = -1;
static size_t dmabuf_table_size = 0;
static uint16_t dmabuf_table_entries = 0;
static uint64_t dmabuf_main_device = 0;

/* Collect every format/modifier pair the GL engine will import, and seal it
 * into a memfd. Returns false if there is nothing to say, which is a reason
 * not to offer v4 rather than something to paper over. */
static Eina_Bool
_dmabuf_table_build(void)
{
   Eina_Array *entries;
   Dmabuf_Table_Entry *e;
   int *formats = NULL;
   int num_formats = 0, i, j;
   unsigned int n;
   void *map;
   int fd;

   if (dmabuf_table_fd >= 0) return EINA_TRUE;

   if (!e_pixmap_dmabuf_formats_query(&formats, &num_formats)) return EINA_FALSE;
   if (num_formats <= 0)
     {
        free(formats);
        return EINA_FALSE;
     }

   entries = eina_array_new(64);
   for (i = 0; i < num_formats; i++)
     {
        uint64_t *modifiers = NULL;
        int num_modifiers = 0;

        if (!e_pixmap_dmabuf_modifiers_query(formats[i], &modifiers, &num_modifiers))
          num_modifiers = 0;

        /* A format with no explicit modifiers is still usable - it means the
         * layout is whatever the dmabuf itself carries. Say so with
         * DRM_FORMAT_MOD_INVALID rather than dropping the format, which is
         * what the version 3 path above does for the same case. */
        if (num_modifiers == 0)
          {
             e = malloc(sizeof(*e));
             if (e)
               {
                  e->format = (uint32_t)formats[i];
                  e->padding = 0;
                  e->modifier = DRM_FORMAT_MOD_INVALID;
                  eina_array_push(entries, e);
               }
          }
        for (j = 0; j < num_modifiers; j++)
          {
             e = malloc(sizeof(*e));
             if (!e) continue;
             e->format = (uint32_t)formats[i];
             e->padding = 0;
             e->modifier = modifiers[j];
             eina_array_push(entries, e);
          }
        free(modifiers);
     }
   free(formats);

   n = eina_array_count(entries);
   /* tranche_formats indexes the table with 16-bit values, so a table that
    * cannot be indexed is not a table. Nothing observed comes close, but
    * truncating silently would be the kind of cap that reads as coverage. */
   if ((n == 0) || (n > 65535))
     {
        if (n > 65535)
          ERR("dmabuf: %u format/modifier pairs exceeds the 16-bit index the "
              "protocol allows; not advertising feedback", n);
        while (eina_array_count(entries)) free(eina_array_pop(entries));
        eina_array_free(entries);
        return EINA_FALSE;
     }

   fd = memfd_create("e-dmabuf-format-table", MFD_CLOEXEC | MFD_ALLOW_SEALING);
   if (fd < 0)
     {
        ERR("dmabuf: could not create the format table memfd: %m");
        while (eina_array_count(entries)) free(eina_array_pop(entries));
        eina_array_free(entries);
        return EINA_FALSE;
     }

   dmabuf_table_size = (size_t)n * sizeof(Dmabuf_Table_Entry);
   if (ftruncate(fd, dmabuf_table_size) < 0)
     {
        ERR("dmabuf: could not size the format table: %m");
        close(fd);
        while (eina_array_count(entries)) free(eina_array_pop(entries));
        eina_array_free(entries);
        dmabuf_table_size = 0;
        return EINA_FALSE;
     }

   map = mmap(NULL, dmabuf_table_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
   if (map == MAP_FAILED)
     {
        ERR("dmabuf: could not map the format table: %m");
        close(fd);
        while (eina_array_count(entries)) free(eina_array_pop(entries));
        eina_array_free(entries);
        dmabuf_table_size = 0;
        return EINA_FALSE;
     }

   for (i = 0; i < (int)n; i++)
     {
        e = eina_array_data_get(entries, i);
        ((Dmabuf_Table_Entry *)map)[i] = *e;
     }
   munmap(map, dmabuf_table_size);

   while (eina_array_count(entries)) free(eina_array_pop(entries));
   eina_array_free(entries);

   /* Sealed against every kind of change, because clients get this fd and the
    * protocol promises them the contents will not move under their feet. */
   if (fcntl(fd, F_ADD_SEALS,
             F_SEAL_SEAL | F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_WRITE) < 0)
     {
        ERR("dmabuf: could not seal the format table: %m");
        close(fd);
        dmabuf_table_size = 0;
        return EINA_FALSE;
     }

   dmabuf_table_fd = fd;
   dmabuf_table_entries = (uint16_t)n;
   return EINA_TRUE;
}

/* Send one complete set of parameters. Order matters: everything, then
 * tranches, then done - the client applies nothing until done arrives, which
 * is what makes a change atomic. */
static void
_dmabuf_feedback_send(struct wl_resource *resource)
{
   struct wl_array device, indices;
   uint64_t dev = dmabuf_main_device;
   uint16_t *idx;
   void *slot;
   int i;

   /* dev_t on the wire is an array of bytes, not an integer field: the
    * protocol says so because dev_t's width is a platform matter. */
   wl_array_init(&device);
   slot = wl_array_add(&device, sizeof(dev));
   if (!slot)
     {
        wl_array_release(&device);
        return;
     }
   memcpy(slot, &dev, sizeof(dev));

   zwp_linux_dmabuf_feedback_v1_send_format_table(resource, dmabuf_table_fd,
                                                  dmabuf_table_size);
   zwp_linux_dmabuf_feedback_v1_send_main_device(resource, &device);

   /* The one tranche: the main device, no scanout, every format in the table.
    * "All of them" is not laziness - E composites everything through the GL
    * engine, so anything it can import is equally good, and inventing an order
    * of preference would be inventing information. */
   wl_array_init(&indices);
   for (i = 0; i < (int)dmabuf_table_entries; i++)
     {
        idx = wl_array_add(&indices, sizeof(uint16_t));
        if (!idx)
          {
             /* Half a tranche is worse than none: the client would allocate
              * against a list that silently omits formats E can import. Say
              * nothing at all rather than something partly true. */
             ERR("dmabuf: out of memory building the tranche; sending no feedback");
             wl_array_release(&indices);
             wl_array_release(&device);
             return;
          }
        *idx = (uint16_t)i;
     }

   zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(resource, &device);
   zwp_linux_dmabuf_feedback_v1_send_tranche_flags(resource, 0);
   zwp_linux_dmabuf_feedback_v1_send_tranche_formats(resource, &indices);
   zwp_linux_dmabuf_feedback_v1_send_tranche_done(resource);

   zwp_linux_dmabuf_feedback_v1_send_done(resource);

   wl_array_release(&indices);
   wl_array_release(&device);
}

static void
_dmabuf_feedback_destroy(struct wl_client *client, struct wl_resource *resource)
{
   wl_resource_destroy(resource);
}

static const struct zwp_linux_dmabuf_feedback_v1_interface dmabuf_feedback_implementation =
{
   _dmabuf_feedback_destroy,
};

static void
_dmabuf_feedback_create(struct wl_client *client, struct wl_resource *dmabuf_resource, uint32_t id)
{
   struct wl_resource *resource;

   resource = wl_resource_create(client, &zwp_linux_dmabuf_feedback_v1_interface,
                                 wl_resource_get_version(dmabuf_resource), id);
   if (!resource)
     {
        wl_client_post_no_memory(client);
        return;
     }
   wl_resource_set_implementation(resource, &dmabuf_feedback_implementation,
                                  NULL, NULL);

   _dmabuf_feedback_send(resource);
}

static void
linux_dmabuf_get_default_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
   _dmabuf_feedback_create(client, resource, id);
}

/* Per-surface feedback exists so a compositor can tailor the answer to what it
 * is doing with that particular surface - scanning it out, or compositing it
 * on another GPU. E does neither, so the surface makes no difference and the
 * answer is the default one. That is correct rather than incomplete: the
 * protocol asks for the best available answer, not for a different one. */
static void
linux_dmabuf_get_surface_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface EINA_UNUSED)
{
   _dmabuf_feedback_create(client, resource, id);
}

static const struct zwp_linux_dmabuf_v1_interface linux_dmabuf_implementation =
{
   linux_dmabuf_destroy,
   linux_dmabuf_create_params,
   linux_dmabuf_get_default_feedback,
   linux_dmabuf_get_surface_feedback
};

static void
bind_linux_dmabuf(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
   void *compositor = data;
   struct wl_resource *resource;
   int *formats = NULL;
   uint64_t *modifiers = NULL;
   int num_formats, num_modifiers;
   uint64_t modifier_invalid = DRM_FORMAT_MOD_INVALID;
   int i, j;

   resource =
     wl_resource_create(client, &zwp_linux_dmabuf_v1_interface, version, id);
   if (resource == NULL)
     {
        wl_client_post_no_memory(client);
        return;
     }

   wl_resource_set_implementation(resource, &linux_dmabuf_implementation,
                                  compositor, NULL);

   /* From version 4 the format and modifier events are not deprecated in the
    * usual sense of "still sent, please stop reading them" - the protocol says
    * they must not be sent at all, and a client on 4 or later learns what it
    * can allocate through feedback instead. Sending both would have a
    * conforming client counting the same formats twice from two sources that
    * are not required to agree. */
   if (version >= ZWP_LINUX_DMABUF_V1_GET_DEFAULT_FEEDBACK_SINCE_VERSION)
     return;

   /*
    * Use EGL_EXT_image_dma_buf_import_modifiers to query and advertise
    * format/modifier codes.
    */
   e_pixmap_dmabuf_formats_query(&formats, &num_formats);

   for (i = 0; i < num_formats; i++)
     {
        e_pixmap_dmabuf_modifiers_query(formats[i], &modifiers, &num_modifiers);

        /* send DRM_FORMAT_MOD_INVALID token when no modifiers are supported
         * for this format */
        if (num_modifiers == 0)
          {
             num_modifiers = 1;
             modifiers = &modifier_invalid;
          }

        for (j = 0; j < num_modifiers; j++)
          {
             if (version >= ZWP_LINUX_DMABUF_V1_MODIFIER_SINCE_VERSION)
               {
                  uint32_t modifier_lo = modifiers[j] & 0xFFFFFFFF;
                  uint32_t modifier_hi = modifiers[j] >> 32;

                  zwp_linux_dmabuf_v1_send_modifier(resource, formats[i],
                                                    modifier_hi,
                                                    modifier_lo);
               }
             else if (modifiers[j] == DRM_FORMAT_MOD_LINEAR ||
                      modifiers == &modifier_invalid)
               {
                  zwp_linux_dmabuf_v1_send_format(resource, formats[i]);
               }
          }
        if (modifiers != &modifier_invalid)
          free(modifiers);
     }
   free(formats);
}

/** Advertise linux_dmabuf support
 *
 * Calling this initializes the zwp_linux_dmabuf protocol support, so that
 * the interface will be advertised to clients. Essentially it creates a
 * global. Do not call this function multiple times in the compositor's
 * lifetime. There is no way to deinit explicitly, globals will be reaped
 * when the wl_display gets destroyed.
 *
 * \param compositor The compositor to init for.
 * \return Zero on success, -1 on failure.
 */
EINTERN int
linux_dmabuf_setup(struct wl_display *display)
{
   int version = 3;

   /* A client that sees the global prefers it to shm, so offering an import
    * path that does not exist would leave its buffers with nowhere to go. */
   if (!e_comp_wl_dmabuf_importable()) return 0;

   /* Version 4 is offered only if both halves of a feedback answer can be
    * had: the device E imports on, and a format table to point at. Neither is
    * something to guess.
    *
    * The device especially. A client takes main_device, resolves it to a real
    * DRM node and allocates there - it does not merely compare the number - so
    * naming the wrong node sends the client to the wrong GPU and reinstates
    * the very copy through system memory that feedback exists to remove. On a
    * single-GPU machine any plausible guess is right, which is exactly what
    * makes guessing tempting and wrong: it would be correct everywhere it does
    * not matter and wrong in the one case the protocol was written for.
    *
    * Staying at 3 is not a degraded mode. Version 3 is what E has always
    * advertised, it is what Brave runs on today, and a client that gets it is
    * no worse off than it was. */
   if (e_comp_wl_query_dmabuf_device(&dmabuf_main_device) &&
       dmabuf_main_device && _dmabuf_table_build())
     version = 4;
   else
     dmabuf_main_device = 0;

   if (!wl_global_create(display, &zwp_linux_dmabuf_v1_interface, version,
                         NULL, bind_linux_dmabuf))
     return -1;

   return 0;
}

/** Resolve an internal compositor error by disconnecting the client.
 *
 * This function is used in cases when the dmabuf-based wl_buffer
 * turns out unusable and there is no fallback path. This is used by
 * renderers which are the fallback path in the first place.
 *
 * It is possible the fault is caused by a compositor bug, the underlying
 * graphics stack bug or normal behaviour, or perhaps a client mistake.
 * In any case, the options are to either composite garbage or nothing,
 * or disconnect the client. This is a helper function for the latter.
 *
 * The error is sent as an INVALID_OBJECT error on the client's wl_display.
 *
 * \param buffer The linux_dmabuf_buffer that is unusable.
 * \param msg A custom error message attached to the protocol error.
 */
EINTERN void
linux_dmabuf_buffer_send_server_error(struct linux_dmabuf_buffer *buffer,
				      const char *msg)
{
   struct wl_client *client;
   struct wl_resource *display_resource;
   uint32_t id;

   assert(buffer->buffer_resource);
   id = wl_resource_get_id(buffer->buffer_resource);
   client = wl_resource_get_client(buffer->buffer_resource);
   display_resource = wl_client_get_object(client, 1);

   assert(display_resource);
   wl_resource_post_error(display_resource, WL_DISPLAY_ERROR_INVALID_OBJECT,
                          "linux_dmabuf server error with "
                          "wl_buffer@%u: %s", id, msg);
}
