#ifndef CHARM_OUTPUT_DRM_SYNCOBJ_H
#define CHARM_OUTPUT_DRM_SYNCOBJ_H

#include <stdint.h>

struct chrm_drm_sync_object {
  int drm_fd;
  uint32_t handle;
  uint64_t point;
};

void chrm_drm_sync_object_free(struct chrm_drm_sync_object *syncobj);
struct chrm_drm_sync_object *chrm_drm_sync_object_init(int drm_fd);

int chrm_drm_import_sync_file(struct chrm_drm_sync_object *syncobj, int sync_file_fd);
int chrm_drm_export_sync_file(struct chrm_drm_sync_object *syncobj);

#endif
