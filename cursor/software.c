#include <stdlib.h>
#include <drm_fourcc.h>

#include "cursor/cursor.h"
#include "util/log.h"

struct sw_data {
  struct chrm_scene *scene;
  struct chrm_scene_buffer cursor;
  struct chrm_scene_node *node;
};

int cur_update(struct chrm_cursor *cur, struct sw_data *d) {
  chrm_scene_node_update(d->node);
  return chrm_output_commit(cur->mgr, cur->output);
}

int sw_hide(struct chrm_cursor *cur, void *data) {
  struct sw_data *d = data;
  d->node->is_visible = 0; 
  cur_update(cur, d);
  return 0;
} 

int sw_write(struct chrm_cursor *cur, void *buffer, size_t size, void *data) {
  struct sw_data *d = data;
  memcpy(d->cursor.buffer, buffer, size);
  d->node->is_visible = 1;
  cur_update(cur, d);
  return 0;
}

int sw_move(struct chrm_cursor *cur, double x, double y, void *data) {
  struct sw_data *d = data;
  chrm_scene_node_move(d->node, x, y);
  cur_update(cur, d);
  return 0;
}

void sw_free(struct chrm_cursor *cur, void *data) {
  struct sw_data *d = data;
  if (d->node) chrm_scene_node_remove(d->scene, d->node);
  if (d->cursor.buffer) free(d->cursor.buffer);
  free(d);
}

int sw_create(struct chrm_cursor *cur, void **data, void *userdata) {
  struct chrm_scene *scene = userdata; 
  struct sw_data *d = calloc(1, sizeof(*d));
  if (!d) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate data for software cursor");
    return -1;
  }

  d->cursor.buffer = calloc(1, cur->max_size * cur->max_size *4);
  if (!d->cursor.buffer) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate cursor buffer");
    free(d);
    return -1;
  }
  d->scene = scene;
  d->cursor.width = cur->max_size;
  d->cursor.height = cur->max_size;
  d->cursor.layer = CHRM_SCENE_LAYER_CURSOR;
  d->cursor.format = DRM_FORMAT_ARGB8888; 

  d->node = chrm_scene_add_buffer(scene, &d->cursor);
  *data = d;
  return 0;
}

struct chrm_cursor_impl sw_impl = {
  .create = sw_create,
  .free   = sw_free,
  .move   = sw_move,
  .write  = sw_write,
  .hide   = sw_hide,
};
