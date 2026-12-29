#include <assert.h> 
#include <unistd.h>
#include <stdlib.h>

#include "wayland/proto/xdg-shell.h"
#include "wayland/impl/xdg-shell.h"
#include "wayland/impl/wayland.h"

#include "compositor/window.h"
#include "compositor/util.h"

#include "util/log.h"
#include "util/helpers.h"

struct chrm_wl_surface *surface_hit_test(struct chrm_window *window,
                                      struct chrm_wl_surface *surface,
                                      double scale, 
                                      double px, double py,
                                      double offset_x, double offset_y,
                                      double *x, double *y) {

  struct chrm_wl_buffer *buffer = surface->active.buffer;
  if (!buffer) return NULL;

  double surf_x = 0, surf_y = 0;
  double surf_w, surf_h;
  get_surface_logical_buf_size(surface, &surf_w, &surf_h);


  if (window) {
    px /= scale;
    py /= scale;
    offset_x /= scale;
    offset_y /= scale;
  }

  if (window && surface->xdg_surface) {
    double geo_x = surface->xdg_surface->active.geo.x;
    double geo_y = surface->xdg_surface->active.geo.y;
    surf_x = geo_x;
    surf_y = geo_y;
  }
  

  struct chrm_wl_surface *hit = NULL;

  if (surface->children) {
    struct chrm_wl_subsurface *ss;
    struct chrm_wl_surface *h;
    chrm_list_for_each(surface->children, ss) {
      h = surface_hit_test(NULL, ss->surface, scale, px, py,
                           offset_x + ss->x - surf_x,
                           offset_y + ss->y - surf_y,
                           x, y);
      if (h) hit = h;
    }
  }

  if (surface->xdg_surface && surface->xdg_surface->children) {
    struct chrm_xdg_popup *popup;
    struct chrm_wl_surface *h;
    chrm_list_for_each(surface->xdg_surface->children, popup) {
      struct chrm_xdg_surface *xs = popup->xdg_surface;
      if (!xs || !xs->surface) continue;           // already torn down

      h = surface_hit_test(NULL, xs->surface, scale, px, py,
                           offset_x + popup->x - xs->active.geo.x,
                           offset_y + popup->y - xs->active.geo.y,
                           x, y);
      if (h) hit = h;
    }
  }

  if (hit) return hit;


  if (CURSOR_INSIDE(px, py, offset_x, offset_y, surf_w, surf_h)) {
    double sx = px - offset_x + surf_x;
    double sy = py - offset_y + surf_y;

    for (size_t i = 0; i < surface->active.input_count; i++) {
      struct chrm_wl_region_rect r = surface->active.input[i];
      if (CURSOR_INSIDE(sx, sy, r.x, r.y, r.width, r.height)) goto hit;
    }

    return NULL;

hit:
    *x = sx;
    *y = sy;

    return surface;
  }

  return NULL;
}

struct chrm_wl_surface *chrm_window_surface_at(struct chrm_window *window, double x, double y, double *lx, double *ly) {
  struct chrm_wl_surface *surf = surface_hit_test(window,
      window->toplevel->xdg_surface->surface, window->scale, x, y, window->x, window->y, lx, ly);

  if (!surf) {
    *lx = (x - window->x) / window->scale;
    *ly = (y - window->y) / window->scale;
    return window->toplevel->xdg_surface->surface;
  }
  return surf;
}

struct chrm_window *chrm_window_new(struct chrm_seat *seat, struct chrm_xdg_toplevel *toplevel) {
  struct chrm_window *window = calloc(1, sizeof(*window));
  if (!window) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate window for a new client");
    return NULL;
  }

  window->seat = seat;
  window->conn = toplevel->obj->conn;
  window->toplevel = toplevel;
  window->title = &toplevel->title;
  window->app_id = &toplevel->app_id;
  return window;
}

static void add_states(struct chrm_window *window, chrm_wl_enum state[16], size_t *size) {
  if (ENUM_FLAG(XDG_TOPLEVEL_STATE_MAXIMIZED) & window->states)
    state[(*size)++] = XDG_TOPLEVEL_STATE_MAXIMIZED;

  if (ENUM_FLAG(XDG_TOPLEVEL_STATE_FULLSCREEN) & window->states)
    state[(*size)++] = XDG_TOPLEVEL_STATE_FULLSCREEN;

  if (ENUM_FLAG(XDG_TOPLEVEL_STATE_RESIZING) & window->states)
    state[(*size)++] = XDG_TOPLEVEL_STATE_RESIZING;

  if (window->toplevel->obj->version >= XDG_TOPLEVEL_TILED_TOP_SINCE) {
    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_TILED_TOP) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_TILED_TOP;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_TILED_RIGHT) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_TILED_RIGHT;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_TILED_BOTTOM) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_TILED_BOTTOM;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_TILED_LEFT) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_TILED_LEFT;
  }

  if (window->toplevel->obj->version >= XDG_TOPLEVEL_CONSTRAINED_TOP_SINCE) {
    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_CONSTRAINED_TOP) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_CONSTRAINED_TOP;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_CONSTRAINED_RIGHT) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_CONSTRAINED_RIGHT;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_CONSTRAINED_BOTTOM) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_CONSTRAINED_BOTTOM;

    if (ENUM_FLAG(XDG_TOPLEVEL_STATE_CONSTRAINED_LEFT) & window->states)
      state[(*size)++] = XDG_TOPLEVEL_STATE_CONSTRAINED_LEFT;
  }
}

void chrm_window_free(struct chrm_window *window) {
  free(window);
}

void chrm_window_deactivate(struct chrm_window *window) {
  struct chrm_xdg_toplevel *toplevel = window->toplevel;

  uint32_t width = window->width / window->scale;
  uint32_t height = window->height / window->scale;

  size_t state_size = 0;
  chrm_wl_enum state[16];
  add_states(window, state, &state_size);

  chrm_wl_array arr = {
    .size = state_size * sizeof(*state),
    .data = &state,
  };

  int serial = chrm_wl_serial();
  toplevel->xdg_surface->configures[CHRM_XDG_SURFACE_CONFIGURE_CONFIGURE] = serial;

  xdg_toplevel_configure(window->conn, toplevel->obj->id, width, height, &arr);
  xdg_surface_configure(window->conn, toplevel->xdg_surface->obj->id, serial);

  chrm_wl_connection_flush(window->conn);
}

void chrm_window_activate(struct chrm_window *window) {
  chrm_log(CHRM_LOG_INFO, "activating window");
  struct chrm_xdg_toplevel *toplevel = window->toplevel;

  uint32_t width = window->width / window->scale;
  uint32_t height = window->height / window->scale;
  
  size_t state_size = 1;
  chrm_wl_enum state[16] = {XDG_TOPLEVEL_STATE_ACTIVATED};
  add_states(window, state, &state_size);

  chrm_wl_array arr = {
    .size = state_size * sizeof(*state),
    .data = &state,
  };

  int serial = chrm_wl_serial();
  toplevel->xdg_surface->configures[CHRM_XDG_SURFACE_CONFIGURE_CONFIGURE] = serial;

  xdg_toplevel_configure(window->conn, toplevel->obj->id, width, height, &arr);
  xdg_surface_configure(window->conn, toplevel->xdg_surface->obj->id, serial);

  chrm_wl_connection_flush(window->conn);
};

void chrm_window_focus(struct chrm_window *window, double mx, double my, int enter_kbd) {
  chrm_log(CHRM_LOG_INFO, "focusing window");
  double lx, ly;
  struct chrm_wl_surface *hovered = chrm_window_surface_at(window, mx, my, &lx, &ly);

  chrm_seat_pointer_focus(window->seat, hovered, mx, my);
  if (enter_kbd)
    chrm_seat_keyboard_focus(window->seat, window->toplevel->xdg_surface->surface);

  chrm_window_activate(window);
  chrm_wl_connection_flush(window->conn);
}

void chrm_window_unfocus(struct chrm_window *window, int leave_kbd) {
  chrm_seat_pointer_focus(window->seat, NULL, 0, 0);
  if (leave_kbd)
    chrm_seat_keyboard_focus(window->seat, NULL);

  chrm_window_deactivate(window);
  chrm_wl_connection_flush(window->conn);
}

void chrm_window_close(struct chrm_window *window) {
  struct chrm_xdg_toplevel *toplevel = window->toplevel;
  xdg_toplevel_close(window->conn, toplevel->obj->id);
  chrm_wl_connection_flush(window->conn);
}

void chrm_window_pointer_move(struct chrm_window *window, double x, double y) {
  double lx, ly;
  struct chrm_wl_surface *hovered =
      surface_hit_test(window, window->toplevel->xdg_surface->surface, window->scale, x, y,
                       window->x, window->y, &lx, &ly);

  if (!hovered) {
    lx = (x - window->x) / window->scale;
    ly = (y - window->y) / window->scale;
    hovered = window->toplevel->xdg_surface->surface;
  }

  chrm_seat_pointer_focus(window->seat, hovered, lx, ly);

}
