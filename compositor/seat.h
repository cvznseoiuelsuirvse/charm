#ifndef CHARM_COMPOSITOR_SURFACE_H
#define CHARM_COMPOSITOR_SURFACE_H

#include <xkbcommon/xkbcommon.h>
#include "wayland/impl/wayland.h"

struct chrm_seat {
  struct chrm_wl_surface *pointer_focus;
  struct chrm_wl_surface *keyboard_focus;

  struct wl_surface surface_listeners;
};

void chrm_seat_init(struct chrm_seat *seat);

void chrm_seat_pointer_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface, double x, double y);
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
