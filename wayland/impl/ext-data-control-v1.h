#ifndef CHARM_WAYLAND_IMPL_WLR_DATA_CONTROL_H
#define CHARM_WAYLAND_IMPL_WLR_DATA_CONTROL_H

#include <stdio.h>
#include "wayland/types.h"

struct chrm_ext_data_control_source {
  CHRM_WL_BASE;
  const char *mimetypes[64];
  size_t mimes;

  struct chrm_ext_data_control_device *device;

};

struct chrm_ext_data_control_device {
  CHRM_WL_BASE;
  struct chrm_ext_data_control_source *selection;
  struct chrm_ext_data_control_source *primary_selection;
  struct chrm_ext_data_control_offer  *offer;
};

#endif
