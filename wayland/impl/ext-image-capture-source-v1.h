#ifndef CHARM_WAYLAND_IMPL_EXT_IMAGE_CAPTURE_SOURCE_V1_H
#define CHARM_WAYLAND_IMPL_EXT_IMAGE_CAPTURE_SOURCE_V1_H

#include "wayland/types.h"
#include "wayland/impl/wayland.h"

struct chrm_ext_image_capture_source {
  CHRM_WL_BASE;
  struct chrm_wl_output *output;
};

#endif
