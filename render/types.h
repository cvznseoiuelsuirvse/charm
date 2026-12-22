#ifndef CHARM_RENDER_TYPES_H
#define CHARM_RENDER_TYPES_H

#include <stdint.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>

#include "compositor/matrix.h"

enum chrm_render_buffer_type {
  CHRM_BUFFER_RAW,
  CHRM_BUFFER_DMA,
};

enum chrm_renderer_quad_type {
  CHRM_RENDERER_SOLID,
  CHRM_RENDERER_BUFFER,
};

struct chrm_format {
	uint32_t drm_format;
	uint64_t modifier;
	uint32_t n_planes;
	uint32_t max_width;
	uint32_t max_height;
};

struct chrm_dmabuf_plane {
	int fd;
	int stride;
	int offset;
};

struct chrm_dmabuf {
	uint32_t width, height;
	uint32_t drm_format;
	uint64_t modifier;
	uint32_t n_planes;
	struct chrm_dmabuf_plane planes[4];
	EGLImageKHR image;
	struct chrm_gles_texture *texture;

  struct chrm_renderer *renderer;

  struct chrm_drm_sync_object *acquire_tl;
  uint64_t acquire_point;

  struct chrm_drm_sync_object *release_tl;
  uint64_t release_point;

  int sampled_pt;
};

struct chrm_rawbuf {
	uint32_t width, height;
	uint32_t stride;
	uint8_t *base_ptr;
	uint32_t format;
	int offset;
	struct chrm_gles_texture *texture;
  int dirty;
};

struct chrm_renderer_quad {
  enum chrm_renderer_quad_type type;
  union {
    float color[4];
    struct {
      void *buffer;
      enum chrm_render_buffer_type buffer_type;
    };
  };

	double  x, y;
	int32_t width, height;
  mat3    transform;
};

#endif
