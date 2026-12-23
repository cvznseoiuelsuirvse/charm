#include "util/mem.h"
#include "wayland/display.h"
#include "wayland/impl/wayland.h"
#include "wayland/server.h"

int zwp_relative_pointer_manager_v1_get_relative_pointer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  chrm_wl_new_id relative_pointer_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(relative_pointer_id);

  chrm_wl_new_id wl_pointer_id = args[2].o;
  struct chrm_wl_object *wl_pointer;
  CHRM_WL_CHECK_IF_REGISTERED(wl_pointer_id, wl_pointer);

  struct chrm_wl_pointer *pointer = wl_pointer->data;
  pointer->zwp_relative_pointer_v1 = chrm_wl_object_add(
      conn, relative_pointer_id, self->version,
      chrm_wl_interface_get("zwp_relative_pointer_v1"), pointer);
  chrm_ref(pointer);

  return 0;
}

int zwp_relative_pointer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_pointer *pointer = self->data;
  pointer->zwp_relative_pointer_v1 = NULL;
  CHRM_WL_DESTRUCTOR(conn, args);
}
