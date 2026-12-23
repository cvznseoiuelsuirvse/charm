#include "wayland/types.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/cursor-shape-v1.h"

struct chrm_wp_cursor_shape_device_v1 {
  CHRM_WL_BASE;

  struct chrm_wl_pointer *wl_pointer;
  enum wp_cursor_shape_device_v1_shape_enum shape;
};
