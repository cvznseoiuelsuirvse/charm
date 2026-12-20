#include <stdlib.h>

#include "wayland/display.h"
#include "wayland/server.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/wlr-layer-shell-unstable-v1.h"
#include "wayland/impl/wlr-layer-shell-unstable-v1.h"
#include "util/mem.h"

void chrm_zwlr_layer_surface_state_apply(struct chrm_zwlr_layer_surface *surface) {
  struct chrm_zwlr_layer_surface_state *p = &surface->pending;
  struct chrm_zwlr_layer_surface_state *a = &surface->active;

  if (p->commited & CHRM_ZWLR_LAYER_SURFACE_STATE_LAYER) {
    a->layer = p->layer;
    p->commited &= ~CHRM_ZWLR_LAYER_SURFACE_STATE_LAYER;
  }
  if (p->commited & CHRM_ZWLR_LAYER_SURFACE_STATE_ANCHOR) {
    a->anchor = p->anchor;
    p->commited &= ~CHRM_ZWLR_LAYER_SURFACE_STATE_ANCHOR;
  }
  if (p->commited & CHRM_ZWLR_LAYER_SURFACE_STATE_SIZE) {
    a->width = p->width;
    a->height = p->height;
    p->commited &= ~CHRM_ZWLR_LAYER_SURFACE_STATE_SIZE;
  }
  if (p->commited & CHRM_ZWLR_LAYER_SURFACE_STATE_EXCLUSIVE_ZONE) {
    a->exclusive_zone = p->exclusive_zone;
    p->commited &= ~CHRM_ZWLR_LAYER_SURFACE_STATE_EXCLUSIVE_ZONE;
  }
  if (p->commited & CHRM_ZWLR_LAYER_SURFACE_STATE_KEYBOARD_INTERAC) {
    a->keyboard_interactivity = p->keyboard_interactivity;
    p->commited &= ~CHRM_ZWLR_LAYER_SURFACE_STATE_KEYBOARD_INTERAC;
  }
};

int zwlr_layer_shell_v1_get_layer_surface(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_object_id wlr_layer_surface_id = args[1].n;
  struct chrm_wl_object *wlr_layer_surface;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wlr_layer_surface_id, wlr_layer_surface);

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);
  struct chrm_wl_surface *surface = wl_surface->data;

  chrm_wl_object_id wl_output_id = args[3].o;
  struct chrm_wl_object *wl_output;
  if (wl_output_id) {
    CHRM_WL_CHECK_IF_REGISTERED(wl_output_id, wl_output);
  }

  chrm_wl_enum layer = args[4].e;
  chrm_wl_string namespace = args[5].s;

  if (surface->role)
    chrm_wl_error_set_and_return(self->id, ZWLR_LAYER_SHELL_V1_ERROR_ROLE,
                              "specifed surface already has a role");

  if ((surface->pending.commited | surface->active.commited) & CHRM_WL_SURFACE_STATE_BUFFER)
    chrm_wl_error_set_and_return(
        self->id, ZWLR_LAYER_SHELL_V1_ERROR_ALREADY_CONSTRUCTED,
        "specifed surface already has an attached or commited buffer");

  if (layer > ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY)
    chrm_wl_error_set_and_return(self->id, ZWLR_LAYER_SHELL_V1_ERROR_INVALID_LAYER,
                              "invalid layer");

  struct chrm_zwlr_layer_surface *layer_surface = chrm_malloc(sizeof(*layer_surface));
  layer_surface->surface = surface;
  chrm_ref(surface);
  surface->role = CHRM_WL_SURFACE_ROLE_LAYER_SURFACE;

  surface->wlr_layer_surface = layer_surface;
  chrm_ref(layer_surface);

  layer_surface->pending.layer = layer;
  layer_surface->namespace = strdup(namespace);

  layer_surface->obj = chrm_wl_object_add(
      conn, wlr_layer_surface_id, self->version,
      chrm_wl_interface_get("zwlr_layer_surface_v1"), layer_surface);

  return 0;
}

int zwlr_layer_shell_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int zwlr_layer_surface_v1_set_anchor(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;
  layer_surface->pending.anchor = args[1].e;
  layer_surface->pending.commited |= CHRM_ZWLR_LAYER_SURFACE_STATE_ANCHOR;

  return 0;
}

int zwlr_layer_surface_v1_set_size(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;
  chrm_wl_uint width  = args[1].u;
  chrm_wl_uint height = args[2].u;

  enum zwlr_layer_surface_v1_anchor_enum anchor = layer_surface->pending.anchor;
  if (anchor) {
    if (!(anchor & (ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT)) && !width)
      chrm_wl_error_set_and_return(
          self->id, ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_SIZE,
          "width is 0 while surface isn't anchored to left and right");

    if (!(anchor & (ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM)) && !height)
    chrm_wl_error_set_and_return(
        self->id, ZWLR_LAYER_SURFACE_V1_ERROR_INVALID_SIZE,
        "height is 0 while surface isn't anchored to top and bottom");
  }

  layer_surface->pending.width  = args[1].u;
  layer_surface->pending.height = args[2].u;
  layer_surface->pending.commited |= CHRM_ZWLR_LAYER_SURFACE_STATE_SIZE;
  return 0;
}

int zwlr_layer_surface_v1_set_exclusive_zone(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;

  layer_surface->pending.exclusive_zone = args[1].i;
  layer_surface->pending.commited |= CHRM_ZWLR_LAYER_SURFACE_STATE_EXCLUSIVE_ZONE;
  return 0;
}

int zwlr_layer_surface_v1_set_keyboard_interactivity(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;

  layer_surface->pending.keyboard_interactivity = args[1].e;
  layer_surface->pending.commited |= CHRM_ZWLR_LAYER_SURFACE_STATE_KEYBOARD_INTERAC;
  return 0;
}

int zwlr_layer_surface_v1_ack_configure(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;
  layer_surface->ack_configure = args[1].u;
  return 0;
}

int zwlr_layer_surface_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;

  free(layer_surface->namespace);

  layer_surface->surface->wlr_layer_surface = NULL;
  chrm_unref(layer_surface->surface);
  
  layer_surface->surface = NULL;
  chrm_unref(layer_surface);

  CHRM_WL_DESTRUCTOR(conn, args);
}
