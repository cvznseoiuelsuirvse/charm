#include "wayland/server.h"
#include "wayland/types.h"

#include "wayland/display.h"
#include "wayland/proto/presentation-time.h"
#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"

#include "util/helpers.h"

int wp_presentation_feedback(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wp_feedback_id = args[2].n;
  struct chrm_wl_object *wp_feedback;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wp_feedback_id, wp_feedback);

  chrm_wl_object_id wl_surface_id = args[1].o;
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);

  struct chrm_wl_surface *surface = wl_surface->data;

  if (surface->feedbacks_n >= LENGTH(surface->feedbacks)) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION,
                              "too many feebacks per surface");
  }

  surface->feedbacks[surface->feedbacks_n++] = wp_feedback_id;
  chrm_wl_object_add(conn, wp_feedback_id, self->version, chrm_wl_interface_get("wp_presentation_feedback"), NULL);

  return 0;
}

int wp_presentation_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
