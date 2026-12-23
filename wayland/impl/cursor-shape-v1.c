#include "wayland/display.h"
#include "wayland/impl/cursor-shape-v1.h"
#include "util/mem.h"


int wp_cursor_shape_manager_v1_get_pointer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wp_cursor_shape_device_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wp_cursor_shape_device_id);

  chrm_wl_object_id wl_pointer_id = args[2].o;
  struct chrm_wl_object *wl_pointer;
  CHRM_WL_CHECK_IF_REGISTERED(wl_pointer_id, wl_pointer);

  struct chrm_wp_cursor_shape_device_v1 *shape_dev = chrm_malloc(sizeof(*shape_dev));
  if (!shape_dev)
    chrm_wl_error_set_and_return(
        self->id, WL_DISPLAY_ERROR_NO_MEMORY,
        "failed to allocate wp_cursor_shape_device_v1");

  shape_dev->wl_pointer = wl_pointer->data;
  chrm_ref(shape_dev->wl_pointer);
  shape_dev->wl_pointer->wp_cursor_shape_device_v1 = shape_dev;
  chrm_ref(shape_dev);

  shape_dev->obj = chrm_wl_object_add(
      conn, wp_cursor_shape_device_id, self->version,
      chrm_wl_interface_get("wp_cursor_shape_device_v1"), shape_dev);

  return 0;
}

int wp_cursor_shape_manager_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  CHRM_WL_DESTRUCTOR(conn, args);
}

int wp_cursor_shape_device_v1_set_shape(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wp_cursor_shape_device_v1 *shape_dev = self->data;
  enum wp_cursor_shape_device_v1_shape_enum shape = args[2].u;

  uint32_t max_val = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ZOOM_OUT;
  if (self->version >= WP_CURSOR_SHAPE_DEVICE_V1_ALL_RESIZE_SINCE)
    max_val = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ALL_RESIZE;
  if (self->version >= WP_CURSOR_SHAPE_DEVICE_V1_DND_ASK_SINCE)
    max_val = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DND_ASK;

  if (shape > max_val) {
    chrm_wl_error_set_and_return(args[0].o, WP_CURSOR_SHAPE_DEVICE_V1_ERROR_INVALID_SHAPE, "invalid shape");
  }

  shape_dev->shape = shape;
  return 0;
}

int wp_cursor_shape_device_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wp_cursor_shape_device_v1 *shape_dev = chrm_wl_self(conn, args)->data;

  if (shape_dev->wl_pointer) {
    shape_dev->wl_pointer->wp_cursor_shape_device_v1 = NULL;
    chrm_unref(shape_dev->wl_pointer);
    shape_dev->wl_pointer = NULL;
    chrm_unref(shape_dev);
  }

  CHRM_WL_DESTRUCTOR(conn, args);
}
