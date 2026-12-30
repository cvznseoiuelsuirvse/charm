#include <fcntl.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "wayland/display.h"

#include "wayland/impl/wayland.h"
#include "wayland/impl/ext-image-copy-capture-v1.h"
#include "wayland/proto/wayland-drm.h"

#include "render/b_allocator.h"
#include "render/renderer.h"

#include "output/output.h"
#include "output/drm/drm.h"
#include "output/drm/syncobj.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/event_loop.h"
#include "util/callback.h"
#include "util/helpers.h"

static int open_gpu(struct chrm_session *session, struct chrm_output_manager *mgr) {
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
    goto error_post_open;
  }

  if (drmSetClientCap(dev->fd, DRM_CLIENT_CAP_ATOMIC, 1)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to set DRM_CLIENT_CAP_ATOMIC cap");
    goto error_post_open;
  }

  char *render_node_path = drmGetRenderDeviceNameFromFd(dev->fd);
  int render_fd = open(gpu_path, O_RDWR | O_CLOEXEC);

  if (render_fd < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to open render node %s", render_node_path);
    free(render_node_path);
    goto error_post_open;
  }

  mgr->primary = dev;
  mgr->render_fd = render_fd;

  free(render_node_path);

  return 0;


error_post_open:
  chrm_session_device_close(session, dev);

error:
  return -1;
}


static int create_swapchain(struct chrm_output *output, struct chrm_output_manager *mgr) {
  struct chrm_output_mode *mode = output->current_mode;
  uint32_t width = mode->width;
  uint32_t height = mode->height;

  output->swapchain.buffers[0] = chrm_renderer_create_framebuffer(mgr->renderer, mgr->primary->fd, width, height);
  if (!(output->swapchain.buffers[0])) {
    chrm_log(CHRM_LOG_ERROR, "failed to create swapchain buffer[0]");
    return -1;
  }

  output->swapchain.buffers[1] = chrm_renderer_create_framebuffer(mgr->renderer, mgr->primary->fd, width, height);
  if (!(output->swapchain.buffers[1])) {
    chrm_log(CHRM_LOG_ERROR, "failed to create swapchain buffer[1]");
    return -1;
  }

  output->swapchain.front = 0;

  return 0;
}


static void destroy_swapchain(struct chrm_renderer *renderer, struct chrm_output *output) {
  if (output->swapchain.buffers[0])
    chrm_renderer_destroy_framebuffer(renderer, output->swapchain.buffers[0]); 

  if (output->swapchain.buffers[1])
    chrm_renderer_destroy_framebuffer(renderer, output->swapchain.buffers[1]); 
}

static int wp_presentation_presented_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {
  struct chrm_wl_surface *surface = userdata;
  struct chrm_wl_object *wl_surface = surface->obj;

  struct chrm_wl_object *feedback = NULL;
  chrm_list_for_each(surface->active.feedbacks, feedback) {
    if (surface->wl_output)
      wp_presentation_feedback_sync_output(wl_surface->conn, feedback->id, surface->wl_output);

    wp_presentation_feedback_presented(
        wl_surface->conn, feedback->id, 0,
        tv_sec & 0xFFFFFFFF, tv_usec * 1000,
        1000000000LL / output->current_mode->refresh_rate, 0,
        sequence,
        WP_PRESENTATION_FEEDBACK_KIND_HW_CLOCK |
            WP_PRESENTATION_FEEDBACK_KIND_HW_COMPLETION |
            WP_PRESENTATION_FEEDBACK_KIND_VSYNC);
    chrm_wl_object_del(wl_surface->conn, feedback->id);
  }

  if (feedback) chrm_wl_connection_flush(wl_surface->conn);

  chrm_callback_remove(surface->feedback_cb);
  surface->feedback_cb = NULL;
  chrm_list_clear(surface->active.feedbacks);
  return 0;
}

static int wl_buffer_release_on_pageflip(struct chrm_output *output,
              unsigned int sequence, unsigned int tv_sec, unsigned int tv_usec,
              unsigned int crtc_id, void *userdata) {

  struct chrm_wl_buffer *buf = userdata;
  struct chrm_dmabuf *dma = buf->dma;

  if (dma) {
    // scannout_counter will be 0 only if its not being scanned out or it just
    // finished. meaning we can't release it yet if its > 0
    if (dma->scanout_counter) return 0;

    if (dma->release_tl) {
      if (chrm_drm_sync_object_signal(dma->release_tl, dma->release_point)) return -1;
    }

    dma->release_deferred = 0;
  }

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

  struct chrm_wl_object *frame = NULL;
  chrm_list_for_each(surface->active.frames, frame) {
    wl_callback_done(frame->conn, frame->id, chrm_wl_serial());
    chrm_wl_object_del(frame->conn, frame->id);
  }

  if (frame) chrm_wl_connection_flush(wl_surface->conn);

  chrm_callback_remove(surface->frame_cb);
  surface->frame_cb = NULL;
  chrm_list_clear(surface->active.frames);
  return 0;
}

static int ext_image_copy_capture_frame_capture_on_schedule(struct chrm_output_manager *mgr, struct chrm_output *output, void *userdata) {
  struct chrm_ext_image_copy_capture_frame *frame = userdata;
  struct chrm_wl_buffer *buffer = frame->buffer;
  struct chrm_gbm_buffer *back = chrm_output_backbuffer(output);

  frame->captured = 1;

  if (buffer->dma) {
  } else if (buffer->shm) {
    struct chrm_rawbuf_params *params = &buffer->shm->params;
    chrm_renderer_read_pixels_into_raw(
        mgr->renderer, back, frame->damage.x, frame->damage.y,
        CLAMP((uint32_t)frame->damage.width, 0, output->current_mode->width),
        CLAMP((uint32_t)frame->damage.height, 0, output->current_mode->height),
        params->stride, params->base_ptr + params->offset);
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

static void pageflip_handler(int fd, unsigned int sequence,
                              unsigned int tv_sec, unsigned int tv_usec,
                              unsigned int crtc_id, void *userdata) {
  struct chrm_output *output = userdata;

  output->swapchain.front ^= 1;
  output->waiting_for_flip = 0;


  struct chrm_dmabuf *old = output->scanout.active;
  output->scanout.active = output->scanout.pending;
  output->scanout.pending = NULL;

  if (old) {
    old->scanout_counter--;
    chrm_unref(old);
  }

  chrm_callback_notify_all(output->cb, chrm_output_events, pageflip, output,
                        sequence, tv_sec, tv_usec, crtc_id);

}

static int handle_drm_event(struct chrm_output_manager *mgr) {
  drmEventContext ctx = {
    .version = DRM_EVENT_CONTEXT_VERSION,
    .page_flip_handler2 = pageflip_handler,
  };

  if (drmHandleEvent(mgr->primary->fd, &ctx) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "drmHandleEvent failed");
    return -1;
  }
  return 0;
}

static int schedule_pageflip(struct chrm_output_manager *mgr, struct chrm_output *output) {
  if (mgr->session.away) return 0;

  int ret = 0;
  if (output->need_redraw && !output->waiting_for_flip) {
    chrm_callback_notify_all(output->cb, chrm_output_events, schedule, mgr, output);

    int fence_fd = -1;
    int fb_id;
    if (output->scanout.pending) {
      struct chrm_dmabuf *buf = output->scanout.pending;
      if (buf->acquire_tl && (fence_fd = chrm_drm_export_sync_file(buf->acquire_tl, buf->acquire_point)) == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to export fence fd from acquire timeline (direct scanout)");
        ret = -1;
        goto out;
      }

      fb_id = buf->fb_id;

    } else {
      fb_id = chrm_output_backbuffer(output)->fb_id;
    }

    if (!output->scanout.pending && output->timeline) {
      // save timeline_point and pass saved point so that even if export fails,
      // counter is still increased by 1
      uint64_t pt = output->timeline_point++;
      fence_fd = chrm_drm_export_sync_file(output->timeline, pt); 
      if (fence_fd == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to export sync file");
        ret = -1;
        goto out;
      }

    }
    
    if (chrm_drm_atomic_commit(mgr->primary->fd, output, output->current_mode,
                            DRM_MODE_ATOMIC_NONBLOCK | DRM_MODE_PAGE_FLIP_EVENT,
                            output, fence_fd, fb_id)) {
      chrm_log(CHRM_LOG_ERROR, "failed to atomic commit");
      if (output->scanout.pending) {
        output->scanout.pending->scanout_counter--;
        chrm_unref(output->scanout.pending);
        output->scanout.pending = NULL;
      }

      ret = -1;
    } else  {
      output->waiting_for_flip = 1;
      output->need_redraw = 0;
    }
      

    if (fence_fd > -1) {
      close(fence_fd);
    }

  }

out:
  return ret;
}

static int session_enable(struct chrm_session *session, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  mgr->session.away = 0;

  struct chrm_output *o;
  chrm_list_for_each(mgr->outputs, o) {
    chrm_output_commit(mgr, o);
  }

  return 0;
}

static int session_disable(struct chrm_session *session, void *userdata) {
  struct chrm_output_manager *mgr = userdata;
  mgr->session.away = 1;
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
  char *render_node = drmGetRenderDeviceNameFromFd(mgr->primary->fd);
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
      if (dma->scanout_counter) {
        dma->release_deferred = 1;

      } else if (dma->release_tl && dma->sampled_pt && surface->output) {
        if (chrm_drm_sync_object_transfer(surface->output->timeline,
                                          dma->sampled_pt, dma->release_tl,
                                          dma->release_point) == -1)
          return -1;

        dma->sampled_pt = 0;

      } else if (dma->release_tl && chrm_drm_sync_object_signal(dma->release_tl, dma->release_point) == -1) 
        return -1;
      
    }

    if (old->obj && !old->cb && surface->output) {
      chrm_ref(old);
      old->cb = chrm_output_listen(surface->output, &mgr->wl_buffer_released, old);
    } else if (old->obj && !old->cb) {
      // no output and no callback, meaning the surface was probably unmapped,
      // therefore no pageflip, therefore must release the buffer now
      wl_buffer_release(old->obj->conn, old->obj->id);
    }

    chrm_unref(old);
  }

  if (!surface->frame_cb && surface->output && surface->active.frames->size > 0) {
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

  struct chrm_drm_sync_object *syncobj = chrm_drm_sync_object_import(mgr->primary->fd, obj_fd);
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

int chrm_output_set_mode(struct chrm_output_manager *mgr, struct chrm_output *output, struct chrm_output_mode *mode) {
  while (output->waiting_for_flip)
    handle_drm_event(mgr);

  destroy_swapchain(mgr->renderer, output);

  output->current_mode = mode;
  if (create_swapchain(output, mgr)) {
    chrm_log(CHRM_LOG_ERROR, "failed to create swapchain for output %s", output->name);
    return -1;
  }

  chrm_drm_atomic_commit(mgr->primary->fd, output, mode,
                         DRM_MODE_ATOMIC_ALLOW_MODESET, NULL, -1,
                         chrm_output_backbuffer(output)->fb_id);

  chrm_renderer_set_viewport(mgr->renderer, 0, 0, mode->width, mode->height);
  chrm_output_commit(mgr, output);
  return 0;
}

int chrm_output_try_scanout(struct chrm_output_manager *mgr, struct chrm_output *output, struct chrm_dmabuf *buf) {
  if (buf->fb_id > 0) {
do_scanout:
    output->scanout.pending = buf;
    buf->scanout_counter++;
    chrm_ref(buf);

    return 0;
  }

  if (buf->fb_id == -1)
    return -1;

  if (!buf->fb_id && chrm_drm_import_fb_from_dmabuf(mgr->primary->fd, buf) < 0)
    return -1;

  if (chrm_drm_atomic_commit(mgr->primary->fd, output, output->current_mode,
                             DRM_MODE_ATOMIC_TEST_ONLY, NULL, -1,
                             buf->fb_id) < 0)
    return -1;

  goto do_scanout;
}

struct chrm_callback *chrm_output_listen(struct chrm_output *output,
                                         struct chrm_output_events *listeners,
                                         void *userdata) {
  return chrm_callback_add(output->cb, listeners, userdata);
}

void chrm_output_manager_free(struct chrm_output_manager *mgr) {
  if (mgr->outputs) {
    struct chrm_output *output;
    chrm_list_for_each(mgr->outputs, output) {
      destroy_swapchain(mgr->renderer, output);
      chrm_list_destroy(output->cb);
      chrm_drm_free_output(mgr->primary->fd, output);
    }
    chrm_list_destroy(mgr->outputs);
  }

  if (mgr->renderer)
    chrm_renderer_free(mgr->renderer);

  if (mgr->primary)
    chrm_session_device_close(mgr->session.session, mgr->primary);

  if (mgr->render_fd)
    close(mgr->render_fd);

  free(mgr);
}

struct chrm_output_manager *chrm_output_manager_init(struct chrm_session *session, struct chrm_event_loop *loop) {
  struct chrm_output_manager *mgr = calloc(1, sizeof(*mgr));
  if (!mgr) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_output_manager");
    return NULL;
  }

  int res = open_gpu(session, mgr);
  if (res == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to open a GPU");
    goto error;
  }

  mgr->outputs = chrm_drm_get_outputs(mgr->primary->fd);
  if (!mgr->outputs) {
    chrm_log(CHRM_LOG_ERROR, "failed to get outputs");
    goto error;
  }


  mgr->renderer = chrm_renderer_init(mgr->render_fd);
  if (!mgr->renderer) {
    chrm_log(CHRM_LOG_ERROR, "failed to initialize renderer");
    goto error;
  }

  struct chrm_output *output;
  chrm_list_for_each(mgr->outputs, output) {
    output->cb = chrm_list_new();

    output->timeline = chrm_drm_sync_object_create(mgr->primary->fd);
    output->timeline_point = 1;

    if (!output->timeline) {
      chrm_log(CHRM_LOG_WARNING, "failed to create timeline sync object for %s", output->name);
    } else {
      chrm_log(CHRM_LOG_DEBUG, "created timeline sync object for %s", output->name);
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
  drmGetCap(mgr->primary->fd, DRM_CAP_SYNCOBJ_TIMELINE, &value);
  if (value && mgr->renderer->support.explicit_sync)
    chrm_wl_interface_support("wp_linux_drm_syncobj_manager_v1", NULL, NULL);

  mgr->session.session = session;
  mgr->session.events.enable = session_enable;
  mgr->session.events.disable = session_disable;
  chrm_session_listen(session, &mgr->session.events, mgr);

  chrm_event_loop_add(loop, mgr->primary->fd, drm_callback, mgr, NULL);

  return mgr;

error:
  chrm_output_manager_free(mgr);
  return NULL;
}
