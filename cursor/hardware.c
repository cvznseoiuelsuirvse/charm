#include <stdlib.h>
#include <gbm.h>

#include "render/b_allocator.h"

#include "cursor/cursor.h"
#include "util/log.h"

#define cursor_backbuffer(d) (d)->swapchain.buffers[(d)->swapchain.front ^ 1]
#define cursor_frontbuffer(d) (d)->swapchain.buffers[(d)->swapchain.front]

struct hw_data {
  struct gbm_device *gbm_dev;
  struct {
    int front;
    struct chrm_gbm_buffer buffers[2];
  } swapchain;
};

static void destroy_swapchain(struct hw_data *d) {
  if (cursor_backbuffer(d).fb_id) chrm_gbm_buffer_destroy(&cursor_backbuffer(d));
  if (cursor_frontbuffer(d).fb_id) chrm_gbm_buffer_destroy(&cursor_frontbuffer(d));
}

static int create_swapchain(struct chrm_output_manager *mgr, struct chrm_cursor *cur, struct hw_data *d) {
  int res;
  res = chrm_gbm_buffer_create_fb(mgr->primary->fd, d->gbm_dev, GBM_BO_USE_CURSOR | GBM_BO_USE_WRITE,
                                    GBM_FORMAT_ARGB8888, &cursor_frontbuffer(d), cur->max_size,
                                    cur->max_size);
  if (res < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to create gbm buffer[0]");
    return -1;
  }

  res = chrm_gbm_buffer_create_fb(mgr->primary->fd, d->gbm_dev, GBM_BO_USE_CURSOR | GBM_BO_USE_WRITE,
                                    GBM_FORMAT_ARGB8888, &cursor_backbuffer(d), cur->max_size,
                                    cur->max_size);
  if (res < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to create gbm buffer[1]");
    chrm_gbm_buffer_destroy(&cursor_frontbuffer(d));
    return -1;
  }

  return 0;
}

int hw_move(struct chrm_cursor *cur, double x, double y, void *data) {
  cur->output->cursor_plane_state.x = x;
  cur->output->cursor_plane_state.y = y;

  if (chrm_output_commit(cur->mgr, cur->output) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to commit");
    return -1;
  }

  return 0;
}

int hw_write(struct chrm_cursor *cur, void *buffer, size_t size, void *data) {
  struct hw_data *d = data;

  struct chrm_gbm_buffer *backbuffer = &cursor_backbuffer(d);

  if (gbm_bo_write(backbuffer->bo, buffer, size) != 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "gbm_bo_write failed");
    return -1;
 }

  cur->output->cursor_plane_state.fb_id = backbuffer->fb_id;
  d->swapchain.front ^= 1;

  if (chrm_output_commit(cur->mgr, cur->output) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to commit");
    return -1;
  }

  return 0;
}

int hw_hide(struct chrm_cursor *cur, void *data) {
  cur->output->cursor_plane_state.fb_id = 0;
  if (chrm_output_commit(cur->mgr, cur->output) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to commit");
    return -1;
  }

  return 0;
}

void hw_free(struct chrm_cursor *cur, void *data) {
  struct hw_data *d = data;
  destroy_swapchain(d);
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

  if (create_swapchain(mgr, cur, d) == -1) goto error;

  cur->output->cursor_plane_state.width = cur->max_size;
  cur->output->cursor_plane_state.height = cur->max_size;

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
