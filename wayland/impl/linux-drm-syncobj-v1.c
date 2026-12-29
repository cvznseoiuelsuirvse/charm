#include "wayland/types.h"
#include "wayland/display.h"
#include "wayland/server.h"

#include "wayland/proto/linux-drm-syncobj-v1.h"

#include "wayland/impl/wayland.h"
#include "wayland/impl/linux-drm-syncobj-v1.h"
#include "render/types.h"

#include "util/mem.h"

int chrm_wp_linux_drm_syncobj_surface_v1_state_apply(struct chrm_wp_linux_drm_syncobj_surface_v1 *syncobj_surface) {
  struct chrm_wp_linux_drm_syncobj_surface_v1_state *p = &syncobj_surface->pending;

  struct chrm_wl_surface *surface = syncobj_surface->surface;
  struct chrm_wl_buffer *buffer = surface->pending.buffer;

  int acq_set = p->commited & CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_ACQUIRE;
  int rel_set = p->commited & CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_RELEASE;

  if (buffer && buffer->shm) {
    chrm_wl_error_set_and_return(
        syncobj_surface->obj->id,
        WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_UNSUPPORTED_BUFFER,
        "SHM buffers do not support explicit sync");
  }

  if (!buffer) {
    if (acq_set || rel_set)
      chrm_wl_error_set_and_return(
          syncobj_surface->obj->id,
          WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_ERROR_NO_BUFFER,
          "no pending buffer while acquire point or release point is set");
    return 0;
  }

  struct chrm_dmabuf *dma = surface->pending.buffer->dma;

  if (p->commited & CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_ACQUIRE) {
    if (dma->acquire_tl) chrm_unref(dma->acquire_tl);

    dma->acquire_tl = p->acquire_tl;
    dma->acquire_point = p->acquire_point;

    p->acquire_tl = NULL;
    p->acquire_point = 0;
  }

  if (p->commited & CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_RELEASE) {
    if (dma->release_tl) chrm_unref(dma->release_tl);

    dma->release_tl = p->release_tl;
    dma->release_point = p->release_point;

    p->release_tl = NULL;
    p->release_point = 0;
  }

  p->commited = 0;

  return 0;
}

int wp_linux_drm_syncobj_manager_v1_get_surface(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_syncobj_surf_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_syncobj_surf_id);

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);

  struct chrm_wl_surface *surface = wl_surface->data;
  if (surface->wp_linux_drm_syncobj_surface_v1) {
    chrm_wl_error_set_and_return(
        self->id, WP_LINUX_DRM_SYNCOBJ_MANAGER_V1_ERROR_SURFACE_EXISTS,
        "provided surface already associated with an "
        "explicit synchronization object", );
  }

  struct chrm_wp_linux_drm_syncobj_surface_v1 *syncobj_surface = chrm_malloc(sizeof(*surface));
  if (!syncobj_surface) {
    chrm_wl_error_set_and_return(
        self->id, WL_DISPLAY_ERROR_NO_MEMORY,
        "failed to allocate wp_linux_drm_syncobj_surface_v1");
  }

  syncobj_surface->surface = surface;
  chrm_ref(surface);

  surface->wp_linux_drm_syncobj_surface_v1 = syncobj_surface;
  chrm_ref(syncobj_surface);

  chrm_wl_object_add(conn, wl_syncobj_surf_id, self->version,
                     chrm_wl_interface_get("wp_linux_drm_syncobj_surface_v1"),
                     syncobj_surface);
  return 0;
}

int wp_linux_drm_syncobj_manager_v1_import_timeline(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_syncobj_tl_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_syncobj_tl_id);
  chrm_wl_object_add(conn, wl_syncobj_tl_id, self->version,
                     chrm_wl_interface_get("wp_linux_drm_syncobj_timeline_v1"),
                     NULL);
  return 0;
}

int wp_linux_drm_syncobj_manager_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  CHRM_WL_DESTRUCTOR(conn, args); 
}

int wp_linux_drm_syncobj_timeline_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  CHRM_WL_DESTRUCTOR(conn, args); 
}

int wp_linux_drm_syncobj_surface_v1_set_acquire_point(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wp_linux_drm_syncobj_surface_v1 *syncobj_surface = self->data;

  chrm_wl_object_id wp_timeline_id = args[1].o;
  uint64_t point_hi = args[2].u;
  uint64_t point_lo = args[3].u;

  struct chrm_wl_object *wp_timeline;
  CHRM_WL_CHECK_IF_REGISTERED(wp_timeline_id, wp_timeline);

  struct chrm_drm_sync_object *timeline = wp_timeline->data;

  if (syncobj_surface->pending.acquire_tl)
    chrm_unref(syncobj_surface->pending.acquire_tl);

  syncobj_surface->pending.acquire_tl = timeline;
  chrm_ref(timeline);
  syncobj_surface->pending.acquire_point = point_hi << 32 | point_lo;
  syncobj_surface->pending.commited |= CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_ACQUIRE;

  return 0;
}

int wp_linux_drm_syncobj_surface_v1_set_release_point(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wp_linux_drm_syncobj_surface_v1 *syncobj_surface = self->data;

  chrm_wl_object_id wl_timeline_id = args[1].o;
  uint64_t point_hi = args[2].u;
  uint64_t point_lo = args[3].u;

  struct chrm_wl_object *wl_timeline;
  CHRM_WL_CHECK_IF_REGISTERED(wl_timeline_id, wl_timeline);

  struct chrm_drm_sync_object *timeline = wl_timeline->data;

  if (syncobj_surface->pending.release_tl)
    chrm_unref(syncobj_surface->pending.release_tl);

  syncobj_surface->pending.release_tl = timeline;
  chrm_ref(timeline);
  syncobj_surface->pending.release_point = point_hi << 32 | point_lo;
  syncobj_surface->pending.commited |= CHRM_WP_LINUX_DRM_SYNCOBJ_SURFACE_V1_STATE_RELEASE;

  return 0;
}

int wp_linux_drm_syncobj_surface_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wp_linux_drm_syncobj_surface_v1 *syncobj_surface = self->data;

  chrm_unref(syncobj_surface);
  syncobj_surface->surface->wp_linux_drm_syncobj_surface_v1 = NULL;

  chrm_unref(syncobj_surface->surface);
  syncobj_surface->surface = NULL;

  if (syncobj_surface->pending.acquire_tl) chrm_unref(syncobj_surface->pending.acquire_tl);
  if (syncobj_surface->pending.release_tl) chrm_unref(syncobj_surface->pending.release_tl);

  chrm_wl_object_del(conn, self->id);
  return 0;
}
