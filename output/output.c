#include <stdlib.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include <assert.h>

#include "wayland/display.h"

#include "wayland/impl/wayland.h"
#include "wayland/impl/ext-image-copy-capture-v1.h"
#include "wayland/proto/wayland-drm.h"

#include "output/output.h"
#include "output/drm/drm.h"
#include "output/drm/syncobj.h"

#include "render/gl/gles.h"
#include "render/framebuffer.h"
#include "render/gl/egl.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/event_loop.h"
#include "util/callback.h"
#include "util/helpers.h"


static int open_gpu(struct chrm_session *session) {
  char gpu_path[128];
  int gpu_found = 0;
  for (int i = 0; i < 10; i++) {
    memset(gpu_path, 0, sizeof(gpu_path));
    snprintf(gpu_path, sizeof(gpu_path), "/dev/dri/card%d", i);
    int fd = open(gpu_path, O_RDWR | O_CLOEXEC);
    if (fd > 0) {
      gpu_found = 1;
      close(fd);
      break;
    }
  }

  if (!gpu_found) {
    chrm_log(CHRM_LOG_ERROR, "no GPUs found");
    goto error;
  }

  struct chrm_session_device *dev = chrm_session_device_open(session, gpu_path);
  if (!dev) {
    chrm_log(CHRM_LOG_ERROR, "failed to open GPU device");
    goto error;
  }


  if (drmSetClientCap(dev->fd, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to set DRM_CLIENT_CAP_UNIVERSAL_PLANES cap");
    goto error_set_cap;
  }

  if (drmSetClientCap(dev->fd, DRM_CLIENT_CAP_ATOMIC, 1)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to set DRM_CLIENT_CAP_ATOMIC cap");
    goto error_set_cap;
  }

  return dev->fd;

error_set_cap:
  chrm_session_device_close(session, dev);

error:
  return -1;
}


static int create_swapchain(struct chrm_output *output, struct chrm_output_manager *mgr) {
  struct chrm_output_mode *mode = output->current_mode;
  uint32_t width = mode->width;
  uint32_t height = mode->height;

  output->swapchain.buffers[0] = chrm_framebuffer_create(mgr->renderer, mgr->drm_fd, mgr->gbm_device, width, height);
  if (!(output->swapchain.buffers[0])) {
    chrm_log(CHRM_LOG_ERROR, "failed to create swapchain buffer[0]");
    return -1;
  }

  output->swapchain.buffers[1] = chrm_framebuffer_create(mgr->renderer, mgr->drm_fd, mgr->gbm_device, width, height);
  if (!(output->swapchain.buffers[1])) {
    chrm_log(CHRM_LOG_ERROR, "failed to create swapchain buffer[1]");
    return -1;
  }

  output->swapchain.front = 0;

  return 0;
}


static void destroy_swapchain(struct chrm_output *output) {
  if (output->swapchain.buffers[0])
    chrm_framebuffer_destroy(output->swapchain.buffers[0]);

  if (output->swapchain.buffers[1])
    chrm_framebuffer_destroy(output->swapchain.buffers[1]);
}

static int wp_presentation_presented_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {
  struct chrm_wl_surface *surface = userdata;
  struct chrm_wl_object *wl_surface = surface->obj;

  for (size_t i = 0; i< surface->feedbacks_n; i++) {
    if (surface->wl_output)
      wp_presentation_feedback_sync_output(wl_surface->conn, surface->feedbacks[i], surface->wl_output);

    wp_presentation_feedback_presented(
        wl_surface->conn, surface->feedbacks[i], 0,
        tv_sec & 0xFFFFFFFF, tv_usec * 1000,
        1000000000LL / output->current_mode->refresh_rate, 0,
        sequence,
        WP_PRESENTATION_FEEDBACK_KIND_HW_CLOCK |
            WP_PRESENTATION_FEEDBACK_KIND_HW_COMPLETION |
            WP_PRESENTATION_FEEDBACK_KIND_VSYNC);
    chrm_wl_object_del(wl_surface->conn, surface->feedbacks[i]);
  }

  if (surface->feedbacks_n)
    chrm_wl_connection_flush(wl_surface->conn);


  chrm_callback_remove(surface->feedback_cb);
  surface->feedbacks_n = 0;
  surface->feedback_cb = NULL;
  return 0;
}

static int wl_buffer_release_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {

  struct chrm_wl_buffer *buf = userdata;

  if (buf->obj) {
    wl_buffer_release(buf->obj->conn, buf->obj->id);
    chrm_wl_connection_flush(buf->obj->conn);
  }

  chrm_callback_remove(buf->cb);
  buf->cb = NULL;
  chrm_unref(buf);

  return 0;
}

static int wl_surface_frames_done_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {

  struct chrm_wl_surface *surface = userdata;
  struct chrm_wl_object *wl_surface = surface->obj;

  for (size_t i = 0; i < surface->frames_n; i++) {
    chrm_wl_connection_callback_done(wl_surface->conn, surface->frames[i]);
  }

  if (surface->frames_n)
    chrm_wl_connection_flush(wl_surface->conn);

  chrm_callback_remove(surface->frame_cb);
  surface->frames_n = 0;
  surface->frame_cb = NULL;
  chrm_log(CHRM_LOG_DEBUG, "surface callback removed");
  return 0;
}

static int ext_image_copy_capture_frame_capture_on_schedule(
    struct chrm_output_manager *mgr, struct chrm_output *output, void *userdata) {
  struct chrm_ext_image_copy_capture_frame *frame = userdata;
  struct chrm_wl_buffer *buffer = frame->buffer;
  struct chrm_framebuffer *back = chrm_output_backbuffer(output);

  frame->captured = 1;

  if (buffer->dma) {
  } else if (buffer->shm) {
    chrm_gles_read_pixels(mgr->renderer->gl, back->fbo, back->drm_format,
                       frame->damage.x, frame->damage.y, 
                       CLAMP((uint32_t)frame->damage.width, 0, output->current_mode->width), 
                       CLAMP((uint32_t)frame->damage.height, 0, output->current_mode->height), 
                       buffer->shm->base_ptr + buffer->shm->offset);
  }
  return 0;
}

static int ext_image_copy_capture_frame_ready_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {
  struct chrm_ext_image_copy_capture_frame *frame = userdata;
  if (!frame->captured) return 0;

  ext_image_copy_capture_frame_v1_damage(
      frame->obj->conn, frame->obj->id, 
      frame->damage.x, 
      frame->damage.y,
      CLAMP((uint32_t)frame->damage.width, 0, output->current_mode->width), 
      CLAMP((uint32_t)frame->damage.height, 0, output->current_mode->height));

  ext_image_copy_capture_frame_v1_transform(frame->obj->conn, frame->obj->id, WL_OUTPUT_TRANSFORM_NORMAL);

  ext_image_copy_capture_frame_v1_presentation_time(
      frame->obj->conn, frame->obj->id, 0, tv_sec & 0xFFFFFFFF, tv_usec * 1000);

  ext_image_copy_capture_frame_v1_ready(frame->obj->conn, frame->obj->id);
  chrm_wl_connection_flush(frame->obj->conn);
  
  chrm_callback_remove(frame->cb);
  frame->cb = NULL;

  return 0;
} 

static void page_flip_handler(int fd, unsigned int sequence,
                              unsigned int tv_sec, unsigned int tv_usec,
                              unsigned int crtc_id, void *userdata) {
  struct chrm_output *output = userdata;

  output->swapchain.front ^= 1;
  output->waiting_for_flip = 0;
  
  chrm_callback_notify_all(output->cb, chrm_output_events, pageflip, output,
                        sequence, tv_sec, tv_usec, crtc_id);

}

static int handle_drm_event(struct chrm_output_manager *mgr) {
  drmEventContext ctx = {
    .version = DRM_EVENT_CONTEXT_VERSION,
    .page_flip_handler2 = page_flip_handler,
  };

  if (drmHandleEvent(mgr->drm_fd, &ctx) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "drmHandleEvent failed");
    return -1;
  }
  return 0;
}

static int schedule_pageflip(struct chrm_output_manager *mgr, struct chrm_output *output) {
  int ret = 0;
  if (output->need_redraw && !output->waiting_for_flip) {
    chrm_callback_notify_all(output->cb, chrm_output_events, schedule, mgr, output);

    int fence_fd;
    if (mgr->renderer->egl->ext_support.KHR_fence_sync && output->timeline) {
      // save timeline_point and pass saved point so that even if export fails,
      // counter is increased by 1 eitherway
      uint64_t pt = output->timeline_point++;
      fence_fd = chrm_drm_export_sync_file(output->timeline, pt); 
      if (fence_fd == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to export sync file");
        ret = -1;
        goto out;
      }

    } else {
      fence_fd = -1;
    }

    if (chrm_drm_atomic_commit(mgr->drm_fd, output, output->current_mode,
                            DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT,
                            output, fence_fd)) {
      chrm_log(CHRM_LOG_ERROR, "failed to atomic commit");
      ret = -1;
    }

    if (fence_fd > -1) {
      close(fence_fd);
    }

    output->waiting_for_flip = 1;
  }

out:
  return ret;
}

static int session_enable(struct chrm_session *session, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  struct chrm_output *o;
  chrm_list_for_each(mgr->outputs, o) {
    chrm_output_commit(mgr, o);
  }
  return 0;
}
static int session_disable(struct chrm_session *session, void *userdata) {
  return 0;
}

CHRM_EVENT_CALLBACK drm_callback(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  if (handle_drm_event(mgr) == -1) 
    return CHRM_EVENT_ERROR_FATAL;

  struct chrm_output *output;
  chrm_list_for_each(mgr->outputs, output)
    if (schedule_pageflip(mgr, output)) return CHRM_EVENT_ERROR_FATAL;

  return CHRM_EVENT_OK;
}

static void *on_wp_presentation_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *self, void *userdata) {
  wp_presentation_clock_id(conn, self->id, CLOCK_MONOTONIC);
  return NULL;
}

static void *on_wl_drm_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *wl_drm, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  char *render_node = drmGetRenderDeviceNameFromFd(mgr->drm_fd);
  wl_drm_device(conn, wl_drm->id, render_node);
  wl_drm_capabilities(conn, wl_drm->id, WL_DRM_CAPABILITY_PRIME);
  free(render_node);
  return NULL;
}

static int swap_buffers(struct chrm_wl_surface *surface, struct chrm_output_manager *mgr) {
  struct chrm_wl_buffer *old = surface->prev_buffer;
  surface->prev_buffer = NULL;

  if (old) {
    struct chrm_dmabuf *dma = old->dma;

    if (dma) {
      if (dma->release_tl && dma->sampled_pt) {
        assert(surface->output);

        if (chrm_drm_sync_object_transfer(
                surface->output->timeline, dma->sampled_pt,
                dma->release_tl, dma->release_point) == -1) return -1;

        dma->sampled_pt = 0;

      } else if (dma->release_tl) {
        if (chrm_drm_sync_object_signal(dma->release_tl, dma->release_point) == -1) return -1;
      }
    }

    if (old->obj && surface->output && !old->cb) {
      chrm_ref(old);
      old->cb = chrm_output_listen(surface->output, &mgr->wl_buffer_released, old);
    } else if (old->obj) {
      wl_buffer_release(old->obj->conn, old->obj->id);
    }

    chrm_unref(old);
  }

  if (!surface->frame_cb && surface->output && surface->frames_n > 0) {
    surface->frame_cb = chrm_output_listen(surface->output, &mgr->wl_surface_frames, surface);
  }

  return 0;
}

static int on_wl_surface_commit(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  struct chrm_wl_surface *surface = chrm_wl_self(conn, args)->data;
  if (swap_buffers(surface, mgr) == -1)
    chrm_wl_error_set_and_return(
        surface->obj->id, WL_DISPLAY_ERROR_IMPLEMENTATION,
        "failed to apply state (swap buffers for parent surface#%d failed)",
        surface->obj->id);

  if (surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->children, ss) {
      if (ss->sync && swap_buffers(ss->surface, mgr) == -1)
        chrm_wl_error_set_and_return(surface->obj->id,
                                     WL_DISPLAY_ERROR_IMPLEMENTATION,
                                     "failed to apply state (swap buffers for "
                                     "subsurface surface#%d failed)",
                                     ss->obj->id);
    }
  }

  return 0;
}

static int on_wl_surface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_surface *surface = chrm_wl_self(conn, args)->data;

  if (surface->feedback_cb) {
    chrm_callback_remove(surface->feedback_cb);
    surface->feedback_cb = NULL;
  }

  if (surface->frame_cb) {
    chrm_callback_remove(surface->frame_cb);
    surface->frame_cb = NULL;
    chrm_log(CHRM_LOG_DEBUG, "surface callback removed");
  }

  return 0;
}

static int on_wp_presentation_feedback(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  struct chrm_wl_surface *surface = chrm_wl_object_get(conn, args[1].o)->data;
  if (!surface->feedback_cb && surface->output) {
    surface->feedback_cb = chrm_output_listen(surface->output, &mgr->wp_presentation_feedback, surface);
  }
  return 0;
}

static int on_ext_image_copy_capture_frame_v1_capture(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_image_copy_capture_frame *frame = self->data;
  struct chrm_output *output = frame->session->output->output;
  frame->cb = chrm_output_listen(output, &mgr->ext_image_copy_capture_frames, frame);
  chrm_output_commit(mgr, output);
  return 0;
}

static int on_ext_image_copy_capture_frame_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_image_copy_capture_frame *frame = self->data;
  
  if (frame->cb) {
    chrm_callback_remove(frame->cb);
  }

  return 0;
}

static int on_wp_linux_drm_syncobj_manager_v1_import_timeline(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_object *timeline = chrm_wl_object_get(conn, args[1].o);
  struct chrm_output_manager *mgr = userdata;
  chrm_wl_fd obj_fd = args[2].F;

  struct chrm_drm_sync_object *syncobj = chrm_drm_sync_object_import(mgr->drm_fd, obj_fd);
  close(obj_fd);

  if (!syncobj) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed to import timeline");
  }

  timeline->data = syncobj;
  return 0;
}

int chrm_output_commit(struct chrm_output_manager *mgr, struct chrm_output *output) {
  output->need_redraw = 1;
  return schedule_pageflip(mgr, output);
}

void chrm_output_set_mode(struct chrm_output_manager *mgr, struct chrm_output *output, struct chrm_output_mode *mode) {
  while (output->waiting_for_flip)
    handle_drm_event(mgr);

  destroy_swapchain(output);

  output->current_mode = mode;
  create_swapchain(output, mgr);

  chrm_drm_atomic_commit(mgr->drm_fd, output, mode, DRM_MODE_ATOMIC_ALLOW_MODESET, NULL, -1);

  glViewport(0, 0, mode->width, mode->height);
  chrm_output_commit(mgr, output);
}

struct chrm_callback *chrm_output_listen(struct chrm_output *output, struct chrm_output_events *listeners, void *userdata) {
  return chrm_callback_add(&output->cb, listeners, userdata);
}

void chrm_output_manager_free(struct chrm_output_manager *mgr) {
  if (mgr->outputs) {
    struct chrm_output *output;
    chrm_list_for_each(mgr->outputs, output) {
      destroy_swapchain(output);
      chrm_list_destroy(output->cb);
      chrm_drm_free_output(mgr->drm_fd, output);
    }
    chrm_list_destroy(mgr->outputs);
  }

  if (mgr->renderer)
    chrm_renderer_free(mgr->renderer);

  if (mgr->gbm_device)
    gbm_device_destroy(mgr->gbm_device);

  free(mgr);
}

struct chrm_output_manager *chrm_output_manager_init(struct chrm_session *session, struct chrm_event_loop *loop) {
  struct chrm_output_manager *mgr = calloc(1, sizeof(*mgr));
  if (!mgr) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_output_manager");
    return NULL;
  }

  int drm_fd = open_gpu(session);
  if (drm_fd == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to open a GPU");
    goto error;
  }

  mgr->outputs = chrm_drm_get_outputs(drm_fd);
  if (!mgr->outputs) {
    chrm_log(CHRM_LOG_ERROR, "failed to get outputs");
    goto error;
  }

  mgr->drm_fd = drm_fd;
  mgr->gbm_device = gbm_create_device(drm_fd);
  if (!mgr->gbm_device) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to create gbm device");
    goto error;
  }

  mgr->renderer = chrm_renderer_init(mgr);
  if (!mgr->renderer) {
    chrm_log(CHRM_LOG_ERROR, "failed to initialize renderer");
    goto error;
  }

  uint64_t w, h;
  if (drmGetCap(mgr->drm_fd, DRM_CAP_CURSOR_WIDTH, &w) != 0) w = 64;
  if (drmGetCap(mgr->drm_fd, DRM_CAP_CURSOR_HEIGHT, &h) != 0) h = 64;

  struct chrm_output *output;
  chrm_list_for_each(mgr->outputs, output) {
    output->cb = chrm_list_new();

    if (mgr->renderer->egl->ext_support.KHR_fence_sync) {
      output->timeline = chrm_drm_sync_object_create(drm_fd);
      output->timeline_point = 1;

      if (!output->timeline) {
        chrm_log(CHRM_LOG_WARNING, "failed to create timeline sync object for %s", output->name);
      } else {
        chrm_log(CHRM_LOG_DEBUG, "created timeline sync object for %s", output->name);
      }
    }
  }

  mgr->wl_buffer_released.pageflip = wl_buffer_release_on_pageflip;

  mgr->wl_surface_frames.pageflip = wl_surface_frames_done_on_pageflip;
  mgr->wl_surface.commit = on_wl_surface_commit;
  mgr->wl_surface.destroy = on_wl_surface_destroy;
  wl_surface_listen(&mgr->wl_surface, mgr);

  mgr->wp_presentation_feedback.pageflip = wp_presentation_presented_on_pageflip;
  mgr->wp_presentation.feedback = on_wp_presentation_feedback;
  wp_presentation_listen(&mgr->wp_presentation, mgr);

  mgr->ext_image_copy_capture_frames.schedule = ext_image_copy_capture_frame_capture_on_schedule;
  mgr->ext_image_copy_capture_frames.pageflip = ext_image_copy_capture_frame_ready_on_pageflip;
  mgr->ext_image_copy_capture_frame_v1.capture = on_ext_image_copy_capture_frame_v1_capture;
  mgr->ext_image_copy_capture_frame_v1.destroy = on_ext_image_copy_capture_frame_v1_destroy;
  ext_image_copy_capture_frame_v1_listen(&mgr->ext_image_copy_capture_frame_v1, mgr);

  mgr->wp_linux_drm_syncobj_manager_v1.import_timeline = on_wp_linux_drm_syncobj_manager_v1_import_timeline;
  wp_linux_drm_syncobj_manager_v1_listen(&mgr->wp_linux_drm_syncobj_manager_v1, mgr);

  chrm_wl_interface_support("wl_drm", on_wl_drm_bind, mgr);
  chrm_wl_interface_support("wp_presentation", on_wp_presentation_bind, NULL);

  uint64_t value = 0;
  drmGetCap(mgr->drm_fd, DRM_CAP_SYNCOBJ_TIMELINE, &value);
  if (value && 
      mgr->renderer->egl->ext_support.ANDROID_native_fence_sync &&
      mgr->renderer->egl->ext_support.KHR_wait_sync)
    chrm_wl_interface_support("wp_linux_drm_syncobj_manager_v1", NULL, NULL);

  session->cb.enable = session_enable;
  session->cb.disable = session_disable;
  session->cb.userdata = mgr;

  chrm_event_loop_add(loop, drm_fd, drm_callback, mgr, NULL);

  return mgr;

error:
  chrm_output_manager_free(mgr);
  return NULL;
}
