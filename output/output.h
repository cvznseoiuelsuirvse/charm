#ifndef CHARM_OUTPUT_H
#define CHARM_OUTPUT_H

#include <stdint.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <drm_fourcc.h>
#include <gbm.h>

#include "util/list.h"
#include "util/event_loop.h"
#include "seat/session/session.h"

#include "wayland/proto/presentation-time.h"
#include "wayland/proto/ext-image-copy-capture-v1.h"
#include "wayland/proto/linux-drm-syncobj-v1.h"

#define chrm_output_backbuffer(output) (output)->swapchain.buffers[(output)->swapchain.front ^ 1]
#define chrm_output_frontbuffer(output) (output)->swapchain.buffers[(output)->swapchain.front]

struct chrm_output_mode {
	uint32_t width, height;
	double refresh_rate;
	int preferred;

  struct {
    drmModeModeInfo info;
    uint32_t blob_id;
  } drm;
};

struct chrm_output_drm_object {
	drmModeObjectProperties *props;
	drmModePropertyRes **props_info;
	uint32_t id;
};

struct chrm_output {
	char name[16];
	char manufacturer_name[13];

  char make[4];
  uint16_t model;
  uint32_t serial;

	uint32_t mm_width, mm_height;
	int subpixel;

	chrm_list *modes;
  struct chrm_output_mode *current_mode;

  struct chrm_output_drm_object connector;
  struct chrm_output_drm_object crtc;
  struct chrm_output_drm_object plane;

	drmModeCrtcPtr orig_crtc;

	int waiting_for_flip;
	int need_redraw;

	struct {
		int front;
		struct chrm_framebuffer *buffers[2];
	} swapchain;

  struct chrm_drm_sync_object *timeline;
  uint64_t timeline_point;

  chrm_list *cb; // struct chrm_callback *
};


struct chrm_output_manager;
struct chrm_output_events {
  int (*schedule)(struct chrm_output_manager *mgr, struct chrm_output *output, void *userdata);
  int (*pageflip)(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata);
};
struct chrm_output_manager {
  int drm_fd;
  struct gbm_device *gbm_device;
  struct chrm_renderer *renderer;
  chrm_list *outputs; // struct chrm_output *
                     
  struct chrm_output_events wl_surface_frames;
  struct chrm_output_events ext_image_copy_capture_frames;
  struct chrm_output_events wp_presentation_feedback;
  struct chrm_output_events wl_buffer_released;

  struct wl_surface wl_surface;
  struct wp_presentation wp_presentation;
  struct ext_image_copy_capture_frame_v1 ext_image_copy_capture_frame_v1;
  struct wp_linux_drm_syncobj_manager_v1 wp_linux_drm_syncobj_manager_v1;
};

struct chrm_output_manager *chrm_output_manager_init(struct chrm_session *session, struct chrm_event_loop *loop);
void chrm_output_manager_free(struct chrm_output_manager *mgr);
void chrm_output_set_mode(struct chrm_output_manager *mgr, struct chrm_output *output, struct chrm_output_mode *mode);
int  chrm_output_commit(struct chrm_output_manager *mgr, struct chrm_output *output);
struct chrm_callback *chrm_output_listen(struct chrm_output *output, struct chrm_output_events *listeners, void *userdata);

#endif
