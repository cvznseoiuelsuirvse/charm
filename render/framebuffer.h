#ifndef CHARM_RENDER_BUFFER_H
#define CHARM_RENDER_BUFFER_H

#include "render/renderer.h"

struct chrm_framebuffer {
  int drm_fd;
  EGLDisplay display;
  uint32_t drm_fb_id;
  EGLImageKHR egl_image;
  GLuint texture;
  GLuint fbo;
  uint32_t drm_format;
};

struct chrm_framebuffer *chrm_framebuffer_create(struct chrm_renderer *renderer,
                                           int drm_fd,
                                           struct gbm_device *gbm_device,
                                           uint32_t width, uint32_t height);
void chrm_framebuffer_destroy(struct chrm_framebuffer *buf);

#endif
