#ifndef CHARM_RENDER_B_ALLOCATOR_H
#define CHARM_RENDER_B_ALLOCATOR_H

#include <stdint.h>
#include <gbm.h>

#include "render/types.h"

struct chrm_gbm_buffer {
  int      drm_fd;
  uint32_t drm_format;
  uint32_t fb_id;

  struct chrm_dmabuf_params params;
};

int chrm_gbm_buffer_create(int drm_fd,
                           struct gbm_device *gbm_device,
                           struct chrm_gbm_buffer *buf, uint32_t width,
                           uint32_t height);
void chrm_gbm_buffer_destroy(struct chrm_gbm_buffer *buf);
#endif
