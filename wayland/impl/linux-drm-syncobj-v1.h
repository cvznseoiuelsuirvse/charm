#ifndef CHARM_WAYLAND_IMPL_LINUX_DRM_SYNCOBJ_V1_H
#define CHARM_WAYLAND_IMPL_LINUX_DRM_SYNCOBJ_V1_H

#include "wayland/types.h"
#include "wayland/impl/wayland.h"

#include "output/drm/syncobj.h"

enum chrm_wp_linux_drm_syncobj_surface_v1_state_commited {
  CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_ACQUIRE = 1 << 0,
  CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_RELEASE = 1 << 1,
};

struct chrm_wp_linux_drm_syncobj_surface_v1_state {
  uint32_t commited;

  struct chrm_drm_sync_object *acquire_tl;
  uint64_t acquire_point;

  struct chrm_drm_sync_object *release_tl;
  uint64_t release_point;
};

struct chrm_wp_linux_drm_syncobj_surface_v1 {
  CHRM_WL_BASE;

  struct chrm_wp_linux_drm_syncobj_surface_v1_state pending, active;
  struct chrm_wl_surface *surface; 
};

int chrm_wp_linux_drm_syncobj_surface_v1_state_apply(struct chrm_wp_linux_drm_syncobj_surface_v1 *surface);

#endif
