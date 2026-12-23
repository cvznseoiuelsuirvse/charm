#ifndef CHARM_WAYLAND_IMPL_POINTER_CONSTRAINTS_UNSTABLE_V1_H
#define CHARM_WAYLAND_IMPL_POINTER_CONSTRAINTS_UNSTABLE_V1_H

#include "wayland/types.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/pointer-constraints-unstable-v1.h"

enum chrm_zwp_confined_pointer_v1_state_commited {
  CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION = 1 << 0,
};

enum chrm_zwp_locked_pointer_v1_state_commited {
  CHRM_ZWP_LOCKED_POINTER_V1_STATE_REGION = 1 << 0,
  CHRM_ZWP_LOCKED_POINTER_V1_STATE_HINT   = 1 << 1,
};

struct chrm_zwp_confined_pointer_v1_state {
  struct chrm_wl_region_rect region; 

  enum chrm_zwp_confined_pointer_v1_state_commited commited;
};

struct chrm_zwp_locked_pointer_v1_state {
  struct chrm_wl_region_rect region; 
  chrm_wl_fixed hint_x, hint_y;

  enum chrm_zwp_locked_pointer_v1_state_commited commited;
};

struct chrm_zwp_locked_pointer_v1 {
  CHRM_WL_BASE;

  struct chrm_zwp_locked_pointer_v1_state pending, active;

  struct chrm_wl_pointer *wl_pointer; 
  struct chrm_wl_surface *wl_surface; 
  enum zwp_pointer_constraints_v1_lifetime_enum lifeteime;
};

struct chrm_zwp_confined_pointer_v1 {
  CHRM_WL_BASE;

  struct chrm_zwp_confined_pointer_v1_state pending, active;

  struct chrm_wl_pointer *wl_pointer; 
  struct chrm_wl_surface *wl_surface; 
  enum zwp_pointer_constraints_v1_lifetime_enum lifeteime;
};

void chrm_zwp_confined_pointer_v1_state_apply(struct chrm_zwp_confined_pointer_v1 *pointer);
void chrm_zwp_locked_pointer_v1_state_apply(struct chrm_zwp_locked_pointer_v1 *pointer);

#endif
