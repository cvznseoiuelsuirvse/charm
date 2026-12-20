#ifndef CHARM_WAYLAND_IMPL_EXT_IMAGE_COPY_CAPTURE_V1
#define CHARM_WAYLAND_IMPL_EXT_IMAGE_COPY_CAPTURE_V1

#include "wayland/types.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/ext-image-copy-capture-v1.h"

struct chrm_ext_image_copy_capture_session {
  CHRM_WL_BASE;

  struct chrm_wl_output *output;
  enum ext_image_copy_capture_manager_v1_options_enum options;
};

struct chrm_ext_image_copy_capture_frame {
  CHRM_WL_BASE;
  struct chrm_ext_image_copy_capture_session *session;
  struct chrm_wl_buffer *buffer;
  struct chrm_wl_region_rect damage;
  int captured;
};

#endif
