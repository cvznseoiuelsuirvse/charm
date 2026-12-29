#ifndef CHARM_COMPOSITOR_WINDOW_H
#define CHARM_COMPOSITOR_WINDOW_H

#include <stdint.h>
#include <xkbcommon/xkbcommon.h>

#include "wayland/impl/wayland.h"
#include "compositor/seat.h"

struct chrm_window {
  double x;
  double y;
  uint32_t width;
  uint32_t height;
  double scale;

  char **title;
  char **app_id;

  uint32_t states;

  struct chrm_wl_connection *conn;
  struct chrm_xdg_toplevel *toplevel;

  struct chrm_seat *seat;
};

struct chrm_scene;
struct chrm_window *chrm_window_new(struct chrm_seat *seat, struct chrm_xdg_toplevel *toplevel);
void chrm_window_free(struct chrm_window *window);

void chrm_window_activate(struct chrm_window *window);
void chrm_window_deactivate(struct chrm_window *window);
void chrm_window_focus(struct chrm_window *window, double mx, double my, int enter_kbd);
void chrm_window_unfocus(struct chrm_window *window, int leave_kbd);
void chrm_window_close(struct chrm_window *window);
void chrm_window_pointer_move(struct chrm_window *window, double x, double y);

struct chrm_wl_surface *chrm_window_surface_at(struct chrm_window *window, double x, double y, double *lx, double *ly);

#endif
