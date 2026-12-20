#include "wayland/display.h"
#include "wayland/proto/xdg-decoration-unstable-v1.h"
#include "util/mem.h"

int zxdg_decoration_manager_v1_get_toplevel_decoration(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_object_id new_id = args[1].n;
  struct chrm_wl_object *toplevel_dec;
  struct chrm_wl_object *toplevel;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(new_id, toplevel_dec);
  CHRM_WL_CHECK_IF_REGISTERED(args[2].o, toplevel);

  chrm_ref(toplevel->data);
  chrm_wl_object_add(conn, new_id, self->version, chrm_wl_interface_get("zxdg_toplevel_decoration_v1"), toplevel->data);
  return 0;
}

int zxdg_decoration_manager_v1_destroy(struct chrm_wl_connection *conn,
                                       union chrm_wl_arg *args) {
  CHRM_WL_DESTRUCTOR(conn, args);
}

int zxdg_toplevel_decoration_v1_set_mode(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  if (!(args[1].e & (ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE |
                     ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE)))
    chrm_wl_error_set_and_return(args[0].o,
                              ZXDG_TOPLEVEL_DECORATION_V1_ERROR_INVALID_MODE,
                              "invalid mode");

  return 0;
}

int zxdg_toplevel_decoration_v1_destroy(struct chrm_wl_connection *conn,
                                        union chrm_wl_arg *args) {
  CHRM_WL_DESTRUCTOR(conn, args);
}
