#ifndef CHARM_RENDER_RENDER_H
#define CHARM_RENDER_RENDER_H

#include "output/output.h"
#include "render/types.h"

#include "wayland/proto/wayland.h"
#include "wayland/proto/linux-dmabuf-v1.h"

struct chrm_renderer {
  int primary_fd;
  int render_fd;
  struct gbm_device *gbm_device;

  struct {
    int dma_buf;
    int explicit_sync;
  } support;

  void *api_data;
  struct chrm_renderer_impl *api;

  struct wl_shm_pool wl_shm_pool;
  struct zwp_linux_dmabuf_v1 zwp_linux_dmabuf_v1;
  struct zwp_linux_buffer_params_v1 zwp_linux_buffer_params_v1;
};

struct chrm_renderer_impl {
  int    (*init_backend)(void **backend, struct chrm_renderer *renderer);
  void   (*free_backend)(void *backend);

  // probably temp
  void   (*set_viewport)(void *backend, int32_t, int32_t, uint32_t, uint32_t);

  size_t (*query_formats)(void *backend, struct chrm_format *);

  int (*frame_begin)(void *backend, struct chrm_output *);
  int (*frame_draw)(void *backend, struct chrm_output *, struct chrm_quad *);
  int (*frame_commit)(void *backend, struct chrm_output *);

  struct chrm_gbm_buffer * (*create_framebuffer)(void *backend, int, struct gbm_device *, uint32_t, uint32_t);
  void   (*destroy_framebuffer)(void *backend, struct chrm_gbm_buffer *);

  struct chrm_dmabuf *(*texture_from_dmabuf)(void *backend, struct chrm_dmabuf_params *);
  void (*destroy_texture_dmabuf)(void *backend, struct chrm_dmabuf *);

  struct chrm_rawbuf *(*texture_from_rawbuf)(void *backend, struct chrm_rawbuf_params *);
  void (*destroy_texture_rawbuf)(void *backend, struct chrm_rawbuf *);

  void (*read_pixels_into_raw)(void *backend, struct chrm_gbm_buffer *, int32_t,
                               int32_t, uint32_t, uint32_t, uint32_t, void *);
};

struct chrm_renderer *chrm_renderer_init(int render_fd);
void chrm_renderer_free(struct chrm_renderer *renderer);
int chrm_renderer_create_format_table(struct chrm_renderer *renderer);

// probably temp
void chrm_renderer_set_viewport(struct chrm_renderer *renderer, int32_t x, int32_t y, uint32_t width, uint32_t height);

size_t chrm_renderer_query_formats(struct chrm_renderer *renderer, struct chrm_format *out);

void chrm_renderer_frame_begin(struct chrm_renderer *renderer, struct chrm_output *output);
int chrm_renderer_frame_draw(struct chrm_renderer *renderer, struct chrm_output *output, struct chrm_quad *quad);
int chrm_renderer_frame_commit(struct chrm_renderer *renderer, struct chrm_output *output);

struct chrm_dmabuf *chrm_renderer_texture_from_dmabuf(struct chrm_renderer *renderer, struct chrm_dmabuf_params *params);
void chrm_renderer_destroy_texture_dmabuf(struct chrm_renderer *renderer, struct chrm_dmabuf *buf);

struct chrm_rawbuf *chrm_renderer_texture_from_rawbuf(struct chrm_renderer *renderer, struct chrm_rawbuf_params *params);
void chrm_renderer_destroy_texture_rawbuf(struct chrm_renderer *renderer, struct chrm_rawbuf *buf);

struct chrm_gbm_buffer *chrm_renderer_create_framebuffer(struct chrm_renderer *renderer, int drm_fd, uint32_t width, int32_t height);
void chrm_renderer_destroy_framebuffer(struct chrm_renderer *renderer, struct chrm_gbm_buffer *buf);
void chrm_renderer_read_pixels_into_raw(struct chrm_renderer *renderer,
                                        struct chrm_gbm_buffer *src,
                                        int32_t dst_x, int32_t dst_y,
                                        uint32_t dst_w, uint32_t dst_h,
                                        uint32_t dst_stride, void *dst);
#endif
