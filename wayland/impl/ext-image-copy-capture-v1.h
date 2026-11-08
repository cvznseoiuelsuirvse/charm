#ifndef CUTS_WAYLAND_IMPL_EXT_IMAGE_COPY_CAPTURE_V1
#define CUTS_WAYLAND_IMPL_EXT_IMAGE_COPY_CAPTURE_V1

#include "wayland/types.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/ext-image-copy-capture-v1.h"

struct c_ext_image_copy_capture_session {
  C_WL_BASE;

  struct c_wl_output *output;
  enum ext_image_copy_capture_manager_v1_options_enum options;
};

struct c_ext_image_copy_capture_frame {
  C_WL_BASE;
  struct c_ext_image_copy_capture_session *session;
  struct c_wl_buffer *buffer;
  struct c_wl_region_rect damage;
  int captured;
};

#endif
