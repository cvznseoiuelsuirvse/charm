#include <drm_fourcc.h>
#include <xf86drmMode.h>
#include <EGL/egl.h>
#include <unistd.h>
#include <inttypes.h>
#include <stdlib.h>

#include "render/gl/gles.h"
#include "render/gl/egl.h"
#include "render/framebuffer.h"

#include "util/log.h"

#define MAX_PLANES 4

void chrm_framebuffer_destroy(struct chrm_framebuffer *buf) {
  if (buf->texture) glDeleteTextures(1, &buf->texture);
  if (buf->drm_fb_id) drmModeRmFB(buf->drm_fd, buf->drm_fb_id);
  if (buf->egl_image) eglDestroyImage(buf->display, buf->egl_image);
  free(buf);
}

struct chrm_framebuffer *chrm_framebuffer_create(struct chrm_renderer *renderer,
                                           int drm_fd,
                                           struct gbm_device *gbm_device,
                                           uint32_t width, uint32_t height) {
  int success = 1;
  struct chrm_framebuffer *buf = calloc(1, sizeof(*buf));
  if (!buf) {
    return NULL;
  }

  buf->drm_fd = drm_fd;

  buf->drm_format = DRM_FORMAT_XRGB8888;

  struct gbm_bo *gbm_bo = gbm_bo_create(gbm_device, width, height, buf->drm_format, 
      GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
  if (!gbm_bo) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_bo_create failed");
    chrm_framebuffer_destroy(buf);
    return NULL;
  }

  uint32_t handles[MAX_PLANES] = {0};
  uint32_t pitches[MAX_PLANES] = {0};
  uint32_t offsets[MAX_PLANES] = {0};
  uint64_t modifier[MAX_PLANES] = {0};

  struct chrm_dmabuf dmabuf = {
    .width = width,
    .height = height,
    .drm_format = buf->drm_format,
    .modifier = gbm_bo_get_modifier(gbm_bo),
    .n_planes = gbm_bo_get_plane_count(gbm_bo),
  };

  for (size_t i = 0; i < dmabuf.n_planes; i++) {
    struct chrm_dmabuf_plane *plane = &dmabuf.planes[i];
    plane->fd = gbm_bo_get_fd(gbm_bo);
    plane->stride = gbm_bo_get_stride(gbm_bo);
    plane->offset = gbm_bo_get_offset(gbm_bo, i);

    handles[i] = gbm_bo_get_handle(gbm_bo).u32;
    pitches[i] = plane->stride;
    offsets[i] = plane->offset;
    modifier[i] = dmabuf.modifier;
  }

  int ret;
  ret = drmModeAddFB2WithModifiers(drm_fd, width, height, buf->drm_format, handles,
                                   pitches, offsets, modifier, &buf->drm_fb_id,
                                   DRM_MODE_FB_MODIFIERS);

  if (ret < 0) {
    chrm_log_errno(CHRM_LOG_WARNING, "falling back to drmModeAddFB2. "
        "drmModeAddFB2WithModifiers(format=0x%"PRIX32", modifier=0x%"PRIX64") failed", buf->drm_format, modifier[0]);

    if (drmModeAddFB2(drm_fd, width, height, buf->drm_format, handles, pitches, offsets, &buf->drm_fb_id, 0) < 0) {
      chrm_log_errno(CHRM_LOG_ERROR, "drmModeAddFB2(format=0x%"PRIX32") failed", buf->drm_format);
      success = 0;
      goto out;

    }
  }

  buf->egl_image = chrm_egl_create_image_from_dmabuf(renderer->egl, &dmabuf);

  for (uint32_t i = 0; i < dmabuf.n_planes; i++) {
    close(dmabuf.planes[i].fd);
  } 

  if (!buf->egl_image) {
    success = 0;
    goto out;
  }
 
  success = !chrm_gles_gen_framebuffer(renderer->gl, buf);

out:
  gbm_bo_destroy(gbm_bo);
  if (!success) {
    chrm_framebuffer_destroy(buf);
    buf = NULL;
  }

  return buf;
}
