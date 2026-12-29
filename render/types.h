#ifndef CHARM_RENDER_TYPES_H
#define CHARM_RENDER_TYPES_H

#include <stdint.h>
#include "compositor/matrix.h"

#define MAX_PLANES 4

enum chrm_quad_buffer_type {
  CHRM_QUAD_BUFFER_RAW,
  CHRM_QUAD_BUFFER_DMA,
};

enum chrm_quad_type {
  CHRM_QUAD_SOLID,
  CHRM_QUAD_BUFFER,
};

struct chrm_format_modifier {
  uint64_t modifier;
  uint32_t n_planes;
};

struct chrm_format {
	uint32_t drm_format;
  size_t   n_modifiers;
	struct chrm_format_modifier modifiers[32];
  uint32_t n_planes;
	uint32_t max_width;
	uint32_t max_height;
};

struct chrm_dmabuf_plane {
	int fd;
	int stride;
	int offset;
};

struct chrm_dmabuf_params {
  uint32_t width, height;
  uint32_t drm_format;
  uint64_t modifier;
  uint32_t n_planes;
  struct chrm_dmabuf_plane planes[4];
};

struct chrm_dmabuf {
  // -1 addFB failed; 0 unset; > 0 set.
  //
  // int64_t is used (instead of uint32_t) so that it can hold all uint32_t as
  // well as negative values (for failed case)
  int64_t fb_id;
  int release_deferred;
  int scanout_counter;

  struct chrm_dmabuf_params params;
    
  // EGLImageKHR image;
  // struct chrm_gles_texture *texture;

  struct chrm_drm_sync_object *acquire_tl;
  uint64_t acquire_point;

  struct chrm_drm_sync_object *release_tl;
  uint64_t release_point;

  int sampled_pt;
};

struct chrm_rawbuf_params {
	uint32_t width, height;
	uint32_t stride;
	uint8_t *base_ptr;
	uint32_t format;
	int offset;
};

struct chrm_rawbuf {
  struct chrm_rawbuf_params params;
  int dirty;
};

struct chrm_quad {
  enum chrm_quad_type type;
  union {
    float color[4];
    struct {
      void *buffer;
      enum chrm_quad_buffer_type buffer_type;
    };
  };

	double  x, y;
	int32_t width, height;
  mat3    transform;
};

#endif
