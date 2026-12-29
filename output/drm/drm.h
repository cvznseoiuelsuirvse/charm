#ifndef CHARM_BACKEND_DRM_H
#define CHARM_BACKEND_DRM_H

#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <gbm.h>

#include "util/list.h"
#include "output/output.h"

void chrm_drm_free_output(int drm_fd, struct chrm_output *output);
chrm_list *chrm_drm_get_outputs(int drm_fd);
int chrm_drm_atomic_commit(int drm_fd, struct chrm_output *output,
                        struct chrm_output_mode *mode, int flags, void *userdata,
                        int in_fence_fd, int fb_id);
int chrm_drm_import_fb_from_dmabuf(int drm_fd, struct chrm_dmabuf *buf);
#endif
