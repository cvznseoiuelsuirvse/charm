#ifndef CHARM_COMPOSITOR_SEAT_H
#define CHARM_COMPOSITOR_SEAT_H

#include <xkbcommon/xkbcommon.h>

#include "wayland/impl/wayland.h"
#include "wayland/proto/relative-pointer-unstable-v1.h"

#include "util/list.h"

struct chrm_seat {
  struct chrm_wl_surface *pointer_focus;
  struct chrm_wl_surface *keyboard_focus;

  chrm_list *pointers;
  chrm_list *keyboards;

  struct {
    int32_t key;
    int pressed;
    xkb_mod_mask_t mods_depressed;
    xkb_mod_mask_t mods_latched;
    xkb_mod_mask_t mods_locked;
    xkb_layout_index_t group;
  } kb_state;

  struct {
    double x, y;
    uint32_t button;
    int pressed;
  } ptr_state;

  struct wl_surface   wl_surface;
  struct wl_seat      wl_seat;
  struct wl_pointer   wl_pointer;
  struct wl_keyboard  wl_keyboard;
  struct zwp_relative_pointer_manager_v1 zwp_relative_pointer_manager_v1;
};

struct chrm_seat *chrm_seat_init();
void chrm_seat_free(struct chrm_seat *seat);

void chrm_seat_pointer_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface, double x, double y);
void chrm_seat_pointer_relative_motion(struct chrm_seat *seat, double dx,
                                       double dy, double dx_unaccel,
                                       double dy_unaccel);
void chrm_seat_pointer_button(struct chrm_seat *seat, uint32_t button, int pressed);
void chrm_seat_pointer_scroll(struct chrm_seat *seat, double axis, double axis120,
                             enum wl_pointer_axis_source_enum axis_source,
                             enum wl_pointer_axis_enum axis_orient,
                             int axis_discrete);

void chrm_seat_keyboard_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface);
void chrm_seat_keyboard_key(struct chrm_seat *seat, int32_t key, int pressed, 
		xkb_mod_mask_t mods_depressed, xkb_mod_mask_t mods_latched, xkb_mod_mask_t mods_locked, 
		xkb_layout_index_t group, int send_mods);

#endif
