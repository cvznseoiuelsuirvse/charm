#ifndef CHARM_WAYLAND_IMPL_XDG_SHELL_H
#define CHARM_WAYLAND_IMPL_XDG_SHELL_H

#include "wayland/types.h"
#include "wayland/proto/xdg-shell.h"
#include "util/list.h"

enum chrm_xdg_surface_state_commited {
  CHRM_XDG_SURFACE_STATE_MAX_SIZE = 1 << 0,
  CHRM_XDG_SURFACE_STATE_MIN_SIZE = 1 << 1,
  CHRM_XDG_SURFACE_STATE_GEO      = 1 << 2,
};

struct chrm_xdg_surface_state {
  uint32_t commited;

  struct { chrm_wl_int width, height; } max;
  struct { chrm_wl_int width, height; } min;

  struct {
    chrm_wl_int x, y;
    chrm_wl_int width, height;
  } geo;
  
};

struct chrm_xdg_positioner {
  CHRM_WL_BASE;
  chrm_wl_uint token;

  chrm_wl_int x; 
  chrm_wl_int y; 

  chrm_wl_int width;
  chrm_wl_int height;

  enum xdg_positioner_gravity_enum               gravity;
  enum xdg_positioner_anchor_enum                anchor;
  enum xdg_positioner_constraint_adjustment_enum constraint_adjustment;

  struct {
    chrm_wl_int x; 
    chrm_wl_int y; 

    chrm_wl_int width;
    chrm_wl_int height;
  } anchor_rect;
};

struct chrm_xdg_surface {
  CHRM_WL_BASE;

  chrm_wl_uint configure;
  chrm_wl_uint ack_configure;

  int init_pending;
  int initialized;

  struct chrm_xdg_surface_state pending, active;
  
  struct {
    struct chrm_wl_object *obj;
    char *title;
    char *app_id;
  } toplevel;

  struct chrm_wl_surface *surface;

  struct {
    struct chrm_xdg_positioner *positioner;
    chrm_wl_int x, y;
  } popup;

  chrm_list *children;
  struct chrm_xdg_surface *parent;
};

void chrm_xdg_surface_state_apply(struct chrm_xdg_surface *surface);

#endif
