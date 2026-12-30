#include <drm_fourcc.h>
#include <inttypes.h>
#include <stdlib.h>
#include <unistd.h>
#include <xf86drmMode.h>
#include <xf86drm.h>

#include "render/types.h"
#include "render/b_allocator.h"
#include "util/log.h"

void chrm_gbm_buffer_destroy(struct chrm_gbm_buffer *buf) {
  if (buf->fb_id) drmModeRmFB(buf->drm_fd, buf->fb_id);
  if (buf->bo) gbm_bo_destroy(buf->bo);
}

int chrm_gbm_buffer_create_fb(int drm_fd, struct gbm_device *gbm_device,
                           uint32_t gbm_bo_flags, uint32_t format,
                           struct chrm_gbm_buffer *buf, uint32_t width,
                           uint32_t height) {
  buf->drm_fd = drm_fd;
  buf->format = format;

  struct gbm_bo *gbm_bo = gbm_bo_create(gbm_device, width, height, buf->format, gbm_bo_flags);
  if (!gbm_bo) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_bo_create failed");
    chrm_gbm_buffer_destroy(buf);
    return -1;
  }
  buf->bo = gbm_bo;

  uint32_t handles[MAX_PLANES] = {0};
  uint32_t pitches[MAX_PLANES] = {0};
  uint32_t offsets[MAX_PLANES] = {0};
  uint64_t modifier[MAX_PLANES] = {0};

  struct chrm_dmabuf_params *params = &buf->params;
  params->width = width;
  params->height = height;
  params->drm_format = buf->format;
  params->modifier = gbm_bo_get_modifier(gbm_bo);
  params->n_planes = gbm_bo_get_plane_count(gbm_bo);

  for (size_t i = 0; i < params->n_planes; i++) {
    struct chrm_dmabuf_plane *plane = &params->planes[i];
    plane->fd = gbm_bo_get_fd(gbm_bo);
    plane->stride = gbm_bo_get_stride(gbm_bo);
    plane->offset = gbm_bo_get_offset(gbm_bo, i);

    // gbm_bo_get_handle won't work here because gbm_bo was created using
    // gbm_device which uses render node fd, but handles will be handed to drmModeAddFB2* which uses
    // primary node fd. so we have to convert plane fd from render node table,
    // to a handle in primary node table
    drmPrimeFDToHandle(drm_fd, plane->fd, &handles[i]);

    pitches[i] = plane->stride;
    offsets[i] = plane->offset;
    modifier[i] = params->modifier;
  }

  int ret;
  if (params->modifier == DRM_FORMAT_MOD_INVALID || params->modifier == DRM_FORMAT_MOD_NONE) {
    ret = drmModeAddFB2(drm_fd, width, height, buf->format,
                        handles, pitches, offsets, &buf->fb_id, 0);
  } else {
    ret = drmModeAddFB2WithModifiers(drm_fd, width, height, buf->format, handles,
                                   pitches, offsets, modifier, &buf->fb_id,
                                   DRM_MODE_FB_MODIFIERS);
  }

  if (ret < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, 
        "drmModeAddFB2%s(format=0x%"PRIX32", modifier=0x%"PRIX64") failed",
        params->modifier == DRM_FORMAT_MOD_INVALID || params->modifier == DRM_FORMAT_MOD_NONE ? "" : "withModifiers", buf->format, modifier[0]);

    goto out;
  }

out:
  if (ret < 0) chrm_gbm_buffer_destroy(buf);
  return ret;
}

int chrm_gbm_buffer_create2(int drm_fd, struct gbm_device *gbm_device,
                           uint32_t gbm_bo_flags, uint32_t format,
                           struct chrm_gbm_buffer *buf, uint32_t width,
                           uint32_t height) {
  buf->drm_fd = drm_fd;
  buf->format = format;

  struct gbm_bo *gbm_bo = gbm_bo_create(gbm_device, width, height, buf->format, gbm_bo_flags);
  if (!gbm_bo) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_bo_create failed");
    chrm_gbm_buffer_destroy(buf);
    return -1;
  }
  buf->bo = gbm_bo;
  return 0;
}
