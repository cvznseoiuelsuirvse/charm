#include "wayland/display.h"
#include "wayland/server.h"

int zxdg_output_manager_v1_get_xdg_output(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id xdg_output_id = args[1].n;
  struct chrm_wl_object *o;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(xdg_output_id, o);

  chrm_wl_object_id wl_output_id = args[2].o;
  CHRM_WL_CHECK_IF_REGISTERED(wl_output_id, o);

  chrm_wl_object_add(conn, xdg_output_id, self->version, chrm_wl_interface_get("zxdg_output_v1"), NULL);
  return 0;
}

int zxdg_output_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
