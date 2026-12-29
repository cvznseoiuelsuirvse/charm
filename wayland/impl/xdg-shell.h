#ifndef CHARM_WAYLAND_IMPL_XDG_SHELL_H
#define CHARM_WAYLAND_IMPL_XDG_SHELL_H

#include "wayland/types.h"
#include "wayland/proto/xdg-shell.h"
#include "util/list.h"

#define CHRM_XDG_SURFACE_CONFIGURE_CONFIGURE     0
#define CHRM_XDG_SURFACE_CONFIGURE_ACK_CONFIGURE 1

enum chrm_xdg_surface_state_commited {
  CHRM_XDG_SURFACE_STATE_GEO = 1 << 0,
};

struct chrm_xdg_surface_state {
  uint32_t commited;

  struct {
    chrm_wl_int x, y;
    chrm_wl_int width, height;
  } geo;
};

enum chrm_xdg_toplevel_state_commited {
  CHRM_XDG_TOPLEVEL_STATE_MAX_SIZE = 1 << 0,
  CHRM_XDG_TOPLEVEL_STATE_MIN_SIZE = 1 << 1,
};

struct chrm_xdg_toplevel_state {
  uint32_t commited;

  chrm_wl_int max_width, max_height;
  chrm_wl_int min_width, min_height;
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

struct chrm_xdg_toplevel {
  CHRM_WL_BASE;

  struct chrm_xdg_toplevel_state pending, active;

  char *title;
  char *app_id;

  struct chrm_xdg_surface  *xdg_surface;
  struct chrm_xdg_toplevel *parent;

  chrm_list *children; // struct xdg_toplevel
};

struct chrm_xdg_popup {
  CHRM_WL_BASE;

  chrm_wl_int x, y;
  int grab;

  struct chrm_xdg_surface *xdg_surface;
  struct chrm_wl_surface *parent;
      
  struct chrm_xdg_positioner *positioner;
};

struct chrm_xdg_surface {
  CHRM_WL_BASE;

  struct chrm_xdg_surface_state pending, active;

  chrm_wl_uint configures[2];

  int init_pending;
  int initialized;

  struct chrm_wl_surface *surface;

  struct chrm_xdg_toplevel *xdg_toplevel;
  struct chrm_xdg_popup    *xdg_popup;

  chrm_list *children; // struct xdg_popup
};

void chrm_xdg_surface_state_apply(struct chrm_xdg_surface *surface);
void chrm_xdg_toplevel_state_apply(struct chrm_xdg_toplevel *toplevel);

#endif
