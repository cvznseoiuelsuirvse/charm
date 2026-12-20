#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "wayland/display.h"
#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/linux-dmabuf-v1.h"
#include "wayland/server.h"

#include "render/types.h"
#include "util/mem.h"
#include "util/log.h"

void defer_wl_buffer(void *data);

int zwp_linux_dmabuf_v1_get_surface_feedback(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_feedback_v1_id = args[1].n;
  struct chrm_wl_object *zwp_linux_buffer_feedback_v1;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_feedback_v1_id, zwp_linux_buffer_feedback_v1);

  chrm_wl_object_add(conn, zwp_linux_buffer_feedback_v1_id, self->version, chrm_wl_interface_get("zwp_linux_dmabuf_feedback_v1"), NULL);
  return 0;
}


int zwp_linux_dmabuf_v1_get_default_feedback(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_feedback_v1_id = args[1].n;
  struct chrm_wl_object *zwp_linux_buffer_feedback_v1;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_feedback_v1_id, zwp_linux_buffer_feedback_v1);

  chrm_wl_object_add(conn, zwp_linux_buffer_feedback_v1_id, self->version, chrm_wl_interface_get("zwp_linux_dmabuf_feedback_v1"), NULL);
  return 0;
}

int zwp_linux_dmabuf_v1_create_params(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_params_v1_id = args[1].n;
  struct chrm_wl_object *zwp_linux_buffer_params_v1;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_params_v1_id, zwp_linux_buffer_params_v1);

  struct chrm_wl_buffer *buffer = chrm_malloc(sizeof(*buffer));
  if (!buffer) {
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_IMPLEMENTATION, "calloc failed");
  }

  chrm_wl_object_add(conn, zwp_linux_buffer_params_v1_id, self->version,
                  chrm_wl_interface_get("zwp_linux_buffer_params_v1"), buffer);

  return 0;
}

int zwp_linux_dmabuf_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int zwp_linux_dmabuf_feedback_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int zwp_linux_buffer_params_v1_add(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_buffer *buffer = chrm_wl_self(conn, args)->data;
  if (!buffer->dma)
    buffer->dma = chrm_malloc(sizeof(*buffer->dma));

  struct chrm_dmabuf *dma = buffer->dma;

  chrm_wl_fd fd            = args[1].F;
  chrm_wl_uint plane_idx   = args[2].u;
  chrm_wl_uint offset      = args[3].u;
  chrm_wl_uint stride      = args[4].u;
  chrm_wl_uint modifier_hi = args[5].u;
  chrm_wl_uint modifier_lo = args[6].u;

  if (plane_idx >= 4)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "only 4 planes are supported");

  if (plane_idx != dma->n_planes)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, 
                          "invalid plane_idx %d (expected %d)", plane_idx, dma->n_planes);

  uint64_t modifier = (uint64_t)modifier_hi << 32 | modifier_lo;
  if (dma->modifier > 0 && modifier != dma->modifier)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT, "invalid modifier");

  struct chrm_dmabuf_plane *plane = &dma->planes[dma->n_planes++];
  plane->fd = fd;
  plane->offset = offset;
  plane->stride = stride;
  dma->modifier = modifier;

  return 0;
}

int zwp_linux_buffer_params_v1_create_immed(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_buffer *buffer = self->data;
  if (!buffer->dma)
    chrm_wl_error_set_and_return(
        self->id, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
        "params are incomplete (no add requests were called)");

  struct chrm_dmabuf *dma = buffer->dma;

  struct chrm_wl_object *wl_buffer;
  chrm_wl_new_id wl_buffer_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_buffer_id, wl_buffer);

  chrm_wl_int width           = args[2].i;
  chrm_wl_int height          = args[3].i;
  chrm_wl_uint format         = args[4].u;
  // enum zwp_linux_buffer_params_v1_flags_enum flags = args[5].e;

  if (width <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid width");

  if (height <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid height");

  chrm_defer(buffer, defer_wl_buffer); 
  dma->drm_format = format;
  dma->width = width;
  dma->height = height;

  buffer->dma = dma;

  buffer->obj = chrm_wl_object_add(conn, wl_buffer_id, self->version, chrm_wl_interface_get("wl_buffer"), buffer);
  chrm_ref(buffer);

  return 0;
}

int zwp_linux_buffer_params_v1_create(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_buffer *buffer = self->data;
  if (!buffer->dma)
    chrm_wl_error_set_and_return(
        self->id, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE,
        "params are incomplete (no add request was called)");

  struct chrm_dmabuf *dma = buffer->dma;

  chrm_wl_int width           = args[1].i;
  chrm_wl_int height          = args[2].i;
  chrm_wl_uint format         = args[3].u;
  // enum zwp_linux_buffer_params_v1_flags_enum flags = args[4].e;

  if (width <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid width");

  if (height <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid height");

  chrm_defer(buffer, defer_wl_buffer); 

  dma->drm_format = format;
  dma->width = width;
  dma->height = height;

  buffer->dma = dma;

  buffer->obj = chrm_wl_object_add(conn, CHRM_WL_OBJECT_NEW_SERVER_ID, self->version, chrm_wl_interface_get("wl_buffer"), buffer);
  chrm_ref(buffer);

  zwp_linux_buffer_params_v1_created(conn, self->id, buffer->obj->id);
  return 0;
}

int zwp_linux_buffer_params_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
