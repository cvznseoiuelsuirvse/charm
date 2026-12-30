#include <assert.h>
#include <unistd.h>
#include <gbm.h>
#include <stdlib.h>
#include <xf86drm.h>
#include <sys/stat.h>

#include "output/drm/util.h"

#include "render/renderer.h"
#include "render/config.h"

#include "wayland/display.h"
#include "wayland/impl/wayland.h"

#include "util/log.h"
#include "util/shm.h"
#include "util/mem.h"
#include "util/helpers.h"

extern struct chrm_renderer_impl gl_impl;
#ifdef CHARM_HAVE_VULKAN
extern struct chrm_renderer_impl vk_impl;
#else
struct chrm_renderer_impl vk_impl = {};
#endif

static void defer_dma(void *data, void *userdata) {
  struct chrm_renderer *renderer = userdata;
  struct chrm_dmabuf *buf = data;

  if (buf->acquire_tl) chrm_unref(buf->acquire_tl);
  if (buf->release_tl) chrm_unref(buf->release_tl);

  renderer->api->destroy_texture_dmabuf(renderer->api_data, buf);

  for (uint32_t i = 0; i < buf->params.n_planes; i++) {
    close(buf->params.planes[i].fd);
    buf->params.planes[i].fd = -1;
  }

  chrm_log(CHRM_LOG_DEBUG, "DMA %p destroyed", buf);
}

static void defer_shm(void *data, void *userdata) {
  struct chrm_renderer *renderer = userdata;
  struct chrm_rawbuf *buf = data;

  renderer->api->destroy_texture_rawbuf(renderer->api_data, buf);

  chrm_log(CHRM_LOG_DEBUG, "SHM %p destroyed", buf);
}

static int create_format_table(struct chrm_renderer *renderer, size_t *entries) {
  int rfd, rwfd;

  *entries = renderer->api->query_formats(renderer->api_data, NULL);
  struct chrm_format formats[*entries];
  *entries = renderer->api->query_formats(renderer->api_data, formats);

  size_t table_size = 0;
  for (size_t i = 0; i < *entries; i++)
    table_size += formats[i].n_modifiers * 16;

  if (new_shm(table_size, &rfd, &rwfd) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to create new shm file");
    return -1;
  }

  for (size_t i = 0; i < *entries; i++) {
    struct chrm_format *format = &formats[i];
    for (size_t j = 0; j < format->n_modifiers; j++) {
      struct {
        uint32_t format;
        uint32_t pad;
        uint64_t modifier;
      } entry = {
        .format = format->drm_format,
        .modifier = format->modifiers[j].modifier
      };
      write(rwfd, &entry, sizeof(entry));
    }
  }

  close(rwfd);
  return rfd;
}

static void *on_wl_shm_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *wl_shm, void *userdata) {
  struct chrm_renderer *renderer = userdata;

  size_t entries = renderer->api->query_formats(renderer->api_data, NULL);
  struct chrm_format formats[entries];
  entries = renderer->api->query_formats(renderer->api_data, formats);

  for (size_t i = 0; i < entries; i++) {
    enum wl_shm_format_enum wl_format = drm_fmt_to_wl_shm_fmt(formats[i].drm_format);
    wl_shm_format(conn, wl_shm->id, wl_format);
  }

  return NULL;
}

static int on_zwp_linux_dmabuf_v1_get_default_feedback(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_renderer *renderer = userdata;
  struct chrm_wl_object *feedback = chrm_wl_object_get(conn, args[1].n);

  dev_t drm_dev_id;
  if (get_rdev(renderer->render_fd, &drm_dev_id) == -1)  {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to get drm rdev"); 
    return 1;
  }

  chrm_wl_array device = {
    sizeof(drm_dev_id), 
    &drm_dev_id,
  };

  size_t format_table_entries;
  int ft_fd = create_format_table(renderer, &format_table_entries);
  if (ft_fd == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create format table");
    return 1;
  }

  zwp_linux_dmabuf_feedback_v1_main_device(conn, feedback->id, &device);

  zwp_linux_dmabuf_feedback_v1_format_table(conn, feedback->id, ft_fd, format_table_entries * 16);
  zwp_linux_dmabuf_feedback_v1_tranche_target_device(conn, feedback->id, &device);
  zwp_linux_dmabuf_feedback_v1_tranche_flags(conn, feedback->id, ZWP_LINUX_DMABUF_FEEDBACK_V1_TRANCHE_FLAGS_SCANOUT);

  uint16_t data[format_table_entries];
  chrm_wl_array arr = {
    .size = format_table_entries * 2,
  };

  for (size_t i = 0; i < format_table_entries; i++) {
    data[i] = i;
  }

  arr.data = data;

  zwp_linux_dmabuf_feedback_v1_tranche_formats(conn, feedback->id, &arr);
  zwp_linux_dmabuf_feedback_v1_tranche_done(conn, feedback->id);
  zwp_linux_dmabuf_feedback_v1_done(conn, feedback->id);

  return 0;
}

static int on_zwp_linux_dmabuf_v1_get_surface_feedback(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  return on_zwp_linux_dmabuf_v1_get_default_feedback(conn, args, userdata);
}

static int dmabuf_create(struct chrm_wl_connection *conn, chrm_wl_args args,
                         struct chrm_wl_buffer *wl_buffer,
                         struct chrm_renderer *renderer) {

  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_dmabuf_params *params = self->data;

  struct chrm_dmabuf *dma = renderer->api->texture_from_dmabuf(renderer->api_data, params);
  if (!dma) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed to import DMA-BUF as texture");
  }

  wl_buffer->dma = dma;
  chrm_defer(dma, defer_dma, renderer);

  return 0;
}

static int on_zwp_linux_buffer_params_v1_create_immed(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_buffer *buffer = chrm_wl_object_get(conn, args[1].o)->data;
  return dmabuf_create(conn, args, buffer, userdata);
}
static int on_zwp_linux_buffer_params_v1_create(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_buffer *buffer = chrm_wl_object_get(conn, conn->last_server_id)->data;
  return dmabuf_create(conn, args, buffer, userdata);
}

void chrm_renderer_set_viewport(struct chrm_renderer *renderer, int32_t x, int32_t y, uint32_t width, uint32_t height) {
  renderer->api->set_viewport(renderer->api_data, x, y, width, height);
}

void chrm_renderer_frame_begin(struct chrm_renderer *renderer, struct chrm_output *output) {
  renderer->api->frame_begin(renderer->api_data, output);
}

int chrm_renderer_frame_draw(struct chrm_renderer *renderer, struct chrm_output *output,
                    struct chrm_quad *quad) {
  return renderer->api->frame_draw(renderer->api_data, output, quad);
}

int chrm_renderer_frame_commit(struct chrm_renderer *renderer, struct chrm_output *output) {
  return renderer->api->frame_commit(renderer->api_data, output);
}

struct chrm_dmabuf *
chrm_renderer_texture_from_dmabuf(struct chrm_renderer *renderer,
                                  struct chrm_dmabuf_params *params) {
  return renderer->api->texture_from_dmabuf(renderer->api_data, params);
}

void chrm_renderer_destroy_texture_dmabuf(struct chrm_renderer *renderer, struct chrm_dmabuf *buf) {
  renderer->api->destroy_texture_dmabuf(renderer->api_data, buf);
}

struct chrm_rawbuf *
chrm_renderer_texture_from_rawbuf(struct chrm_renderer *renderer,
                                  struct chrm_rawbuf_params *params) {
  return renderer->api->texture_from_rawbuf(renderer->api_data, params);
}

void chrm_renderer_destroy_texture_rawbuf(struct chrm_renderer *renderer, struct chrm_rawbuf *buf) {
  renderer->api->destroy_texture_rawbuf(renderer->api_data, buf);
}

static int on_wl_shm_pool_create_buffer(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_renderer *renderer = userdata;

  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_shm_pool *pool = self->data;

  chrm_wl_int offset = args[2].i;
  chrm_wl_int width =  args[3].i;
  chrm_wl_int height = args[4].i;
  chrm_wl_int stride = args[5].i;
  enum wl_shm_format_enum format = args[6].e;

  size_t entries = renderer->api->query_formats(renderer->api_data, NULL);
  struct chrm_format formats[entries];
  entries = renderer->api->query_formats(renderer->api_data, formats);

  int fmt_supported = 0;
  for (size_t i = 0; i < entries; i++) {
    uint32_t supported_format = drm_fmt_to_wl_shm_fmt(formats[i].drm_format);
    if (supported_format == format) {
      fmt_supported = 1;
      break;
    }
  }

  if (!fmt_supported)
    chrm_wl_error_set_and_return(self->id, WL_SHM_ERROR_INVALID_FORMAT, "format not supported");

  struct chrm_rawbuf_params params = {
    .width = width,
    .height = height,
    .stride = stride,
    .format = wl_shm_fmt_to_drm_fmt(format),
    .offset = offset,
    .base_ptr = pool->ptr,
  };

  struct chrm_rawbuf *rawbuf = renderer->api->texture_from_rawbuf(renderer->api_data, &params);
  if (!rawbuf)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed to SHM buffer import as texture");

  chrm_defer(rawbuf, defer_shm, renderer);

  struct chrm_wl_buffer *buffer = chrm_wl_object_get(conn, args[1].n)->data;
  buffer->shm = rawbuf;

  return 0;
}

size_t chrm_renderer_query_formats(struct chrm_renderer *renderer, struct chrm_format *out) {
  return renderer->api->query_formats(renderer->api_data, out);
}

struct chrm_gbm_buffer *chrm_renderer_create_framebuffer(
    struct chrm_renderer *renderer, int drm_fd, uint32_t width, int32_t height) {
  return renderer->api->create_framebuffer(renderer->api_data, drm_fd,
                                           renderer->gbm_device, width, height);
}

void chrm_renderer_destroy_framebuffer(struct chrm_renderer *renderer, struct chrm_gbm_buffer *buf) {
  renderer->api->destroy_framebuffer(renderer->api_data, buf);
}

void chrm_renderer_read_pixels_into_raw(struct chrm_renderer *renderer,
                                        struct chrm_gbm_buffer *src,
                                        int32_t dst_x, int32_t dst_y,
                                        uint32_t dst_w, uint32_t dst_h,
                                        uint32_t dst_stride, void *dst) {
  renderer->api->read_pixels_into_raw(renderer->api_data, src, dst_x, dst_y, dst_w, dst_h, dst_stride, dst);
}


struct chrm_renderer *chrm_renderer_init(int render_fd) {
  struct chrm_renderer *renderer = calloc(1, sizeof(struct chrm_renderer));
  if (!renderer) 
    return NULL;

  renderer->gbm_device = gbm_create_device(render_fd);
  if (!renderer->gbm_device) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to create gbm device");
    goto error;
  }

  renderer->render_fd = render_fd;

  char *backend_type = getenv("CHARM_RENDERER");
  if (!backend_type || STREQ(backend_type, "opengl")) {
default_renderer:
    chrm_log(CHRM_LOG_INFO, "using '%s' rendering backend", backend_type ? backend_type : "opengl");
    renderer->api = &gl_impl;
  } else if (STREQ(backend_type, "vulkan")) {
    if (!vk_impl.init_backend) {
      chrm_log(CHRM_LOG_ERROR, "can't use '%s' rendering backend. Vulkan isn't installed", backend_type);
      goto error;
    }

    chrm_log(CHRM_LOG_INFO, "using '%s' rendering backend", backend_type);
    renderer->api = &vk_impl;
    goto default_renderer;
  } else {
    chrm_log(CHRM_LOG_WARNING, "invalid CHARM_RENDERER value '%s', expected 'vulkan' or 'opengl'", backend_type);
    goto default_renderer;
  }

  if (renderer->api->init_backend(&renderer->api_data, renderer) == -1) goto error;

  renderer->wl_shm_pool.create_buffer = on_wl_shm_pool_create_buffer;
  wl_shm_pool_listen(&renderer->wl_shm_pool, renderer);

  renderer->zwp_linux_dmabuf_v1.get_default_feedback = on_zwp_linux_dmabuf_v1_get_default_feedback;
  renderer->zwp_linux_dmabuf_v1.get_surface_feedback = on_zwp_linux_dmabuf_v1_get_surface_feedback;
  zwp_linux_dmabuf_v1_listen(&renderer->zwp_linux_dmabuf_v1, renderer);

  renderer->zwp_linux_buffer_params_v1.create = on_zwp_linux_buffer_params_v1_create;
  renderer->zwp_linux_buffer_params_v1.create_immed = on_zwp_linux_buffer_params_v1_create_immed;
  zwp_linux_buffer_params_v1_listen(&renderer->zwp_linux_buffer_params_v1, renderer);

  chrm_wl_interface_support("wl_shm", on_wl_shm_bind, renderer);
  
  if (renderer->support.dma_buf)
    chrm_wl_interface_support("zwp_linux_dmabuf_v1", NULL, NULL);

  return renderer;

error:
  chrm_renderer_free(renderer);
  return NULL;
}

void chrm_renderer_free(struct chrm_renderer *renderer) {
  renderer->api->free_backend(renderer->api_data);
  if (renderer->gbm_device) gbm_device_destroy(renderer->gbm_device);

  free(renderer);
}
