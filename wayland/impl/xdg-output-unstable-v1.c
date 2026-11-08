#include "wayland/display.h"
#include "wayland/server.h"

int zxdg_output_manager_v1_get_xdg_output(struct c_wl_connection *conn, c_wl_args args) {
  struct c_wl_object *self = c_wl_self(conn, args);

  c_wl_new_id xdg_output_id = args[1].n;
  struct c_wl_object *o;
  C_WL_CHECK_IF_NOT_REGISTERED(xdg_output_id, o);

  c_wl_object_id wl_output_id = args[2].o;
  C_WL_CHECK_IF_REGISTERED(wl_output_id, o);

  c_wl_object_add(conn, xdg_output_id, self->version, c_wl_interface_get("zxdg_output_v1"), NULL);
  return 0;
}

int zxdg_output_v1_destroy(struct c_wl_connection *conn, c_wl_args args) { C_WL_DESTRUCTOR(conn, args); }
