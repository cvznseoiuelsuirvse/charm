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

void defer_wl_buffer(void *, void *);

int zwp_linux_dmabuf_v1_get_surface_feedback(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_feedback_v1_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_feedback_v1_id);

  chrm_wl_object_add(conn, zwp_linux_buffer_feedback_v1_id, self->version, chrm_wl_interface_get("zwp_linux_dmabuf_feedback_v1"), NULL);
  return 0;
}


int zwp_linux_dmabuf_v1_get_default_feedback(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_feedback_v1_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_feedback_v1_id);

  chrm_wl_object_add(conn, zwp_linux_buffer_feedback_v1_id, self->version, chrm_wl_interface_get("zwp_linux_dmabuf_feedback_v1"), NULL);
  return 0;
}

int zwp_linux_dmabuf_v1_create_params(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id zwp_linux_buffer_params_v1_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(zwp_linux_buffer_params_v1_id);

  struct chrm_dmabuf_params *params = chrm_malloc(sizeof(*params));
  if (!params) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate chrm_dmabuf_params");
  }

  chrm_wl_object_add(conn, zwp_linux_buffer_params_v1_id, self->version,
                  chrm_wl_interface_get("zwp_linux_buffer_params_v1"), params);

  return 0;
}

int zwp_linux_dmabuf_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int zwp_linux_dmabuf_feedback_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int zwp_linux_buffer_params_v1_add(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_dmabuf_params *params = chrm_wl_self(conn, args)->data;

  chrm_wl_fd fd            = args[1].F;
  chrm_wl_uint plane_idx   = args[2].u;
  chrm_wl_uint offset      = args[3].u;
  chrm_wl_uint stride      = args[4].u;
  chrm_wl_uint modifier_hi = args[5].u;
  chrm_wl_uint modifier_lo = args[6].u;

  if (plane_idx >= 4)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "only 4 planes are supported");

  if (self->version >= 5 && plane_idx != params->n_planes)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, 
                          "invalid plane_idx %d (expected %d)", plane_idx, params->n_planes);

  uint64_t modifier = (uint64_t)modifier_hi << 32 | modifier_lo;
  if (params->modifier > 0 && modifier != params->modifier)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT, "invalid modifier");

  struct chrm_dmabuf_plane *plane = &params->planes[params->n_planes++];
  plane->fd = fd;
  plane->offset = offset;
  plane->stride = stride;
  params->modifier = modifier;

  return 0;
}

int zwp_linux_buffer_params_v1_create_immed(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_dmabuf_params *params = self->data;

  chrm_wl_new_id wl_buffer_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_buffer_id);

  chrm_wl_int width   = args[2].i;
  chrm_wl_int height  = args[3].i;
  chrm_wl_uint format = args[4].u;

  if (width <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid width");

  if (height <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid height");

  struct chrm_wl_buffer *buffer = chrm_malloc(sizeof(*buffer)); 
  if (!buffer)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate chrm_wl_buffer");

  params->drm_format = format;
  params->width = width;
  params->height = height;

  chrm_defer(buffer, defer_wl_buffer, NULL); 

  buffer->obj = chrm_wl_object_add(conn, wl_buffer_id, self->version, chrm_wl_interface_get("wl_buffer"), buffer);
  return 0;
}

int zwp_linux_buffer_params_v1_create(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_dmabuf_params *params = self->data;

  chrm_wl_int width   = args[1].i;
  chrm_wl_int height  = args[2].i;
  chrm_wl_uint format = args[3].u;

  if (width <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid width");

  if (height <= 0)
    chrm_wl_error_set_and_return(args[0].o, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "invalid height");

  struct chrm_wl_buffer *buffer = chrm_malloc(sizeof(*buffer)); 
  if (!buffer)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate chrm_wl_buffer");

  params->drm_format = format;
  params->width = width;
  params->height = height;

  chrm_defer(buffer, defer_wl_buffer, NULL); 

  buffer->obj = chrm_wl_object_add(conn, CHRM_WL_OBJECT_NEW_SERVER_ID, self->version, chrm_wl_interface_get("wl_buffer"), buffer);

  zwp_linux_buffer_params_v1_created(conn, self->id, buffer->obj->id);
  return 0;
}

int zwp_linux_buffer_params_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
