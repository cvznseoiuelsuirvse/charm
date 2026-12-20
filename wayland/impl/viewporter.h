#ifndef CHARM_WAYLAND_IMPL_VIEWPORTER_H
#define CHARM_WAYLAND_IMPL_VIEWPORTER_H

#include "wayland/types.h"

enum chrm_wp_viewport_state_commited {
  CHRM_WP_VIEWPORT_STATE_SRC = 1 << 0,
  CHRM_WP_VIEWPORT_STATE_DST = 1 << 1,
};

struct chrm_wp_viewport_state {
  uint32_t commited;

  struct { 
    double x, y;
    double width, height;
  } src;

  struct {
    chrm_wl_int width, height;
  } dst;
};

struct chrm_wp_viewport {
  CHRM_WL_BASE;
  struct chrm_wl_surface *surface;

  struct chrm_wp_viewport_state pending, active;
};

int chrm_wp_viewport_state_apply(struct chrm_wp_viewport *viewport);

#endif
