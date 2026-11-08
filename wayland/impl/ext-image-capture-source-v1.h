#ifndef CUTS_WAYLAND_IMPL_EXT_IMAGE_CAPTURE_SOURCE_V1_H
#define CUTS_WAYLAND_IMPL_EXT_IMAGE_CAPTURE_SOURCE_V1_H

#include "wayland/types.h"
#include "wayland/impl/wayland.h"

struct c_ext_image_capture_source {
  C_WL_BASE;
  struct c_wl_output *output;
};

#endif
