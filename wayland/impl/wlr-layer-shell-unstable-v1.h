#ifndef CHARM_WAYLAND_IMPL_WLR_LAYER_SHELL_H
#define CHARM_WAYLAND_IMPL_WLR_LAYER_SHELL_H

#include "wayland/impl/wayland.h"
#include "wayland/proto/wlr-layer-shell-unstable-v1.h"

#define CHRM_ZWLR_LAYER_SURFACE_CONFIGURE_CONFIGURE     0
#define CHRM_ZWLR_LAYER_SURFACE_CONFIGURE_ACK_CONFIGURE 1

enum chrm_zwlr_layer_surface_state_commited {
  CHRM_ZWLR_LAYER_SURFACE_STATE_LAYER            = 1 << 0,
  CHRM_ZWLR_LAYER_SURFACE_STATE_ANCHOR           = 1 << 1,
  CHRM_ZWLR_LAYER_SURFACE_STATE_SIZE             = 1 << 2,
  CHRM_ZWLR_LAYER_SURFACE_STATE_EXCLUSIVE_ZONE   = 1 << 3,
  CHRM_ZWLR_LAYER_SURFACE_STATE_KEYBOARD_INTERAC = 1 << 4,
};

struct chrm_zwlr_layer_surface_state {
  uint32_t commited;

  enum zwlr_layer_shell_v1_layer_enum    layer;
  enum zwlr_layer_surface_v1_anchor_enum anchor;

  chrm_wl_uint width, height;
  chrm_wl_int  exclusive_zone;
  enum zwlr_layer_surface_v1_keyboard_interactivity_enum keyboard_interactivity;
};

struct chrm_zwlr_layer_surface {
  CHRM_WL_BASE;
  struct chrm_zwlr_layer_surface_state pending, active;

  struct chrm_wl_surface *surface;

  chrm_wl_uint configures[2];
  chrm_wl_int  exclusive_edge;
  char *namespace;
};

void chrm_zwlr_layer_surface_state_apply(struct chrm_zwlr_layer_surface *surface);

#endif
