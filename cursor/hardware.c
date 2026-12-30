#include <stdlib.h>
#include <gbm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "render/b_allocator.h"

#include "cursor/cursor.h"
#include "util/log.h"

struct hw_data {
  struct gbm_device *gbm_dev;
  struct chrm_gbm_buffer buf;
};

int hw_move(struct chrm_cursor *cur, double x, double y, void *data) {
  struct hw_data *d = data;
  int ret = drmModeMoveCursor(d->buf.drm_fd, cur->output->crtc.id, x, y);
  if (ret)
    chrm_log_errno(CHRM_LOG_ERROR, "drmModeMoveCursor failed");

  return ret;
}

int hw_write(struct chrm_cursor *cur, void *buffer, size_t size, void *data) {
  int ret = 0;
  struct hw_data *d = data;

  if (gbm_bo_write(d->buf.bo, buffer, size) != 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_bo_write failed");
    ret = 1;
    goto out;
 }

  uint32_t bo_handle = gbm_bo_get_handle(d->buf.bo).u32;
  if (drmModeSetCursor(d->buf.drm_fd, cur->output->crtc.id, bo_handle, cur->max_size, cur->max_size) != 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "drmModeSetCursor failed");
    ret = 1;
    goto out;
  }

out:
  return ret;
}

int hw_hide(struct chrm_cursor *cur, void *data) {
  struct hw_data *d = data;

  if (drmModeSetCursor(d->buf.drm_fd, cur->output->crtc.id, 0, cur->max_size, cur->max_size) != 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "drmModeSetCursor failed");
    return 1;
  }
  return 0;
}

void hw_free(struct chrm_cursor *cursor, void *data) {
  struct hw_data *d = data;
  if (d->buf.bo) chrm_gbm_buffer_destroy(&d->buf);
  if (d->gbm_dev) gbm_device_destroy(d->gbm_dev);
  free(d);
}

int hw_create(struct chrm_cursor *cur, void **data, void *userdata) {
  struct chrm_output_manager *mgr = userdata;

  struct hw_data *d = calloc(1, sizeof(*d));
  if (!d) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate data for hardware cursor");
    return 1;
  }

  d->gbm_dev = gbm_create_device(mgr->primary->fd);
  if (!d->gbm_dev) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_create_device failed");
    goto error;
  }

  if (drmGetCap(mgr->primary->fd, DRM_CAP_CURSOR_WIDTH, &cur->max_size) != 0) cur->max_size = cur->size;
  if (drmGetCap(mgr->primary->fd, DRM_CAP_CURSOR_HEIGHT, &cur->max_size) != 0) cur->max_size = cur->size;
  
  if (cur->max_size < cur->size) {
    chrm_log(CHRM_LOG_WARNING, "requested cursor size is too big. using %d", cur->max_size);
    cur->size = cur->max_size;
  }

  int res = chrm_gbm_buffer_create2(mgr->primary->fd, d->gbm_dev, GBM_BO_USE_CURSOR | GBM_BO_USE_WRITE,
                                    GBM_FORMAT_ARGB8888, &d->buf, cur->max_size,
                                    cur->max_size);
  if (res < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to create gbm buffer");
    goto error;
  }

  *data = d;
  return 0;

error:
  hw_free(cur, d);
  *data = NULL;
  return 1;
}

struct chrm_cursor_impl hw_impl = {
  .create = hw_create,
  .free   = hw_free,
  .move   = hw_move,
  .write  = hw_write,
  .hide   = hw_hide,
};
