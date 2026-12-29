#include <drm.h>
#include <xf86drm.h>

#include "util/log.h"
#include "util/mem.h"
#include "output/drm/syncobj.h"
#include "output/drm/util.h"

static void defer_destroy_syncobj(void *data, void *userdata) {
  struct chrm_drm_sync_object *syncobj = data;
  if (syncobj->handle)
    drm_call(drmSyncobjDestroy, out, syncobj->drm_fd, syncobj->handle);

out:
  return;
}

void chrm_drm_sync_object_unref(struct chrm_drm_sync_object *syncobj) {
  chrm_unref(syncobj);
}

struct chrm_drm_sync_object *chrm_drm_sync_object_create(int drm_fd) {
  struct chrm_drm_sync_object *syncobj = chrm_malloc(sizeof(*syncobj));
  if (!syncobj) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate syncobj");
    return NULL;
  }

  syncobj->drm_fd = drm_fd;
  drm_call(drmSyncobjCreate, error, syncobj->drm_fd, 0, &syncobj->handle);

  chrm_defer(syncobj, defer_destroy_syncobj, NULL);

  return syncobj;

error:
  chrm_drm_sync_object_unref(syncobj);
  return NULL;
}

struct chrm_drm_sync_object *chrm_drm_sync_object_import(int drm_fd, int obj_fd) {
  struct chrm_drm_sync_object *syncobj = chrm_malloc(sizeof(*syncobj));
  if (!syncobj) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate syncobj");
    return NULL;
  }

  syncobj->drm_fd = drm_fd;
  drm_call(drmSyncobjFDToHandle, error, syncobj->drm_fd, obj_fd, &syncobj->handle);

  chrm_defer(syncobj, defer_destroy_syncobj, NULL);
  return syncobj;

error:
  chrm_drm_sync_object_unref(syncobj);
  return NULL;
}

int chrm_drm_import_sync_file(struct chrm_drm_sync_object *syncobj, uint64_t point, int fd) {
  uint32_t handle;

  drm_call(drmSyncobjCreate,error, syncobj->drm_fd, 0, &handle);
  drm_call(drmSyncobjImportSyncFile, error_after_create, syncobj->drm_fd, handle, fd);
  drm_call(drmSyncobjTransfer, error_after_create, syncobj->drm_fd, syncobj->handle, point, handle, 0, 0);
  drmSyncobjDestroy(syncobj->drm_fd, handle);

  return 0;

error_after_create:
  drmSyncobjDestroy(syncobj->drm_fd, handle);
error:
  return -1;
}

int chrm_drm_export_sync_file(struct chrm_drm_sync_object *syncobj, uint64_t point) {
  int sync_file_fd;
  uint32_t handle;

  drm_call(drmSyncobjCreate, error, syncobj->drm_fd, 0, &handle);
  drm_call(drmSyncobjTransfer, error_after_create, syncobj->drm_fd, handle, 0, syncobj->handle, point, 0);
  drm_call(drmSyncobjExportSyncFile, error_after_create, syncobj->drm_fd, handle, &sync_file_fd);

  drmSyncobjDestroy(syncobj->drm_fd, handle);
  return sync_file_fd;

error_after_create:
  drmSyncobjDestroy(syncobj->drm_fd, handle);
error:
  return -1;
}

int chrm_drm_sync_object_transfer(struct chrm_drm_sync_object *src,
                                  uint64_t src_point,
                                  struct chrm_drm_sync_object *dst,
                                  uint64_t dst_point) {
  chrm_log_value(src->drm_fd, "%d");
  chrm_log_value(src->handle, "%d");
  chrm_log_value(src_point, "%d");
  chrm_log_value(dst->handle, "%d");
  chrm_log_value(dst_point, "%d");
  drm_call(drmSyncobjTransfer, error, src->drm_fd, dst->handle, dst_point, src->handle, src_point, 0);
  return 0;

error:
  return -1;
}

int chrm_drm_sync_object_signal(struct chrm_drm_sync_object *syncobj, uint64_t point) {
  drm_call(drmSyncobjTimelineSignal, error, syncobj->drm_fd, &syncobj->handle, &point, 1);
  return 0;

error:
  return -1;

}
