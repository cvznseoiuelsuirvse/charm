#ifndef CHARM_OUTPUT_DRM_SYNCOBJ_H
#define CHARM_OUTPUT_DRM_SYNCOBJ_H

#include <stdint.h>

struct chrm_drm_sync_object {
  int drm_fd;
  uint32_t handle;
};

void chrm_drm_sync_object_unref(struct chrm_drm_sync_object *syncobj);
struct chrm_drm_sync_object *chrm_drm_sync_object_create(int drm_fd);
struct chrm_drm_sync_object *chrm_drm_sync_object_import(int drm_fd, int obj_fd);

int chrm_drm_import_sync_file(struct chrm_drm_sync_object *syncobj, uint64_t point, int fd);
int chrm_drm_export_sync_file(struct chrm_drm_sync_object *syncobj, uint64_t point);

int chrm_drm_sync_object_transfer(struct chrm_drm_sync_object *src,
                                  uint64_t src_point,
                                  struct chrm_drm_sync_object *dst,
                                  uint64_t dst_point);
int chrm_drm_sync_object_signal(struct chrm_drm_sync_object *syncobj, uint64_t point);

#endif
