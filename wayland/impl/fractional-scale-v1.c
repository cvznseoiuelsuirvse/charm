#include "wayland/display.h"
#include "wayland/server.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/fractional-scale-v1.h"
#include "util/mem.h"

int wp_fractional_scale_manager_v1_get_fractional_scale(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wp_fractional_scale_id = args[1].n;
  struct chrm_wl_object *wp_fractional_scale;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wp_fractional_scale_id, wp_fractional_scale);

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);

  struct chrm_wl_surface *surface = wl_surface->data;
  if (surface->fscale)
    chrm_wl_error_set_and_return(
        args[0].o, WP_FRACTIONAL_SCALE_MANAGER_V1_ERROR_FRACTIONAL_SCALE_EXISTS,
        "this surface already has fractional scale of %f",
        surface->fscale / 120.0f);

  chrm_wl_object_add(conn, wp_fractional_scale_id, self->id, chrm_wl_interface_get("wp_fractional_scale_v1"), surface);
  chrm_ref(surface);

  return 0;
}
int wp_fractional_scale_manager_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }


int wp_fractional_scale_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { 
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  surface->fscale = 0;
  CHRM_WL_DESTRUCTOR(conn, args);
}
