#include <assert.h>
#include <unistd.h>
#include <inttypes.h>
#include <gbm.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "output/drm/util.h"
#include "output/drm/syncobj.h"

#include "render/renderer.h"
#include "render/gl/egl.h"
#include "render/gl/gles.h"
#include "render/framebuffer.h"

#include "wayland/display.h"
#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"
#include "wayland/proto/linux-dmabuf-v1.h"

#include "util/log.h"
#include "util/shm.h"
#include "util/mem.h"
#include "util/helpers.h"

static struct wl_shm_pool shm_pool;
static struct zwp_linux_dmabuf_v1 linux_dmabuf;
static struct zwp_linux_buffer_params_v1 linux_dmabuf_params;

static int update_raw(struct chrm_renderer *render, struct chrm_rawbuf *shm) {
	if (chrm_gles_texture_damage(render->gl, shm) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to damage texture");
    return -1;
  }

	char *format_name = drmGetFormatName(shm->format);
  chrm_log(CHRM_LOG_DEBUG, "updated SHM %p: %dx%d %s (0x%08"PRIx32")",
        shm, shm->width, shm->height, format_name, shm->format);

  free(format_name);
	return 0;
}

static int import_raw(struct chrm_renderer *render, struct chrm_rawbuf *shm) {
	if (chrm_gles_texture_from_raw(render->gl, shm) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create a texture from shm");
    return -1;
  }

	char *format_name = drmGetFormatName(shm->format);
  chrm_log(CHRM_LOG_DEBUG, "imported SHM %p: %dx%d %s (0x%08"PRIx32")",
        shm, shm->width, shm->height, format_name, shm->format);

  free(format_name);
	return 0;
}

static int import_dmabuf(struct chrm_renderer *render, struct chrm_dmabuf *dmabuf) {
	int ret = 0;

	struct chrm_format *format = NULL;
	for (size_t i = 0; i < render->format_table_entries; i++) {
		format = &render->formats[i];
		if (format->drm_format == dmabuf->drm_format && format->modifier == dmabuf->modifier) break;
	}

	char *format_name = drmGetFormatName(dmabuf->drm_format);

	if (!format) {
		chrm_log(CHRM_LOG_ERROR, "%s (0x%08"PRIx32") 0x%08"PRIx64" pair not found",
		      format_name, dmabuf->drm_format, dmabuf->modifier);
		ret = -1;
		goto out;
	}

	if (format->n_planes != dmabuf->n_planes) {
		chrm_log(CHRM_LOG_ERROR, "%s (0x%08"PRIx32") requires %d planes, but %d was specified",
		      format_name, dmabuf->drm_format, format->n_planes, dmabuf->n_planes);
		ret = -1;
		goto out;
	}

	if (dmabuf->width > format->max_width || dmabuf->height > format->max_height) {
		chrm_log(CHRM_LOG_ERROR, "buffer is too large. %s (0x%08"PRIx32") max resolution: %ux%u",
		      format_name, format->drm_format, format->max_width, format->max_height);
		ret = -1;
		goto out;
	}

	dmabuf->image = chrm_egl_create_image_from_dmabuf(render->egl, dmabuf);
	if (!dmabuf->image) {
		chrm_log(CHRM_LOG_ERROR, "failed to import dmabuf");
		ret = -1;
		goto out;
	}

	if (chrm_gles_texture_from_dma(render->gl, dmabuf) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create a texture from dmabuf");
    ret = -1;
    goto out;
  }

  chrm_log(CHRM_LOG_DEBUG, "imported DMA %p: %dx%d %s (0x%08" PRIx32 ") 0x%08" PRIx64,
        dmabuf, dmabuf->width, dmabuf->height, format_name, dmabuf->drm_format, dmabuf->modifier);
out:

	free(format_name);
	return ret;
}

static void defer_dma(void *data) {
  struct chrm_dmabuf *buf = data;
  struct chrm_renderer *renderer = buf->renderer;
  if (buf->image && renderer->egl->proc.eglDestroyImageKHR)
    renderer->egl->proc.eglDestroyImageKHR(renderer->egl->display, buf->image);

  if (buf->texture) {
    glDeleteTextures(1, &buf->texture->texture);
    free(buf->texture);
  }

	for (uint32_t i = 0; i < buf->n_planes; i++) close(buf->planes[i].fd);

  chrm_log(CHRM_LOG_DEBUG, "DMA %p destroyed", buf);
}

static void defer_shm(void *data) {
  struct chrm_rawbuf *buf = data;
  if (buf->texture) {
    glDeleteTextures(1, &buf->texture->texture);
    free(buf->texture);
  }
  chrm_log(CHRM_LOG_DEBUG, "SHM %p destroyed", buf);
}

static struct chrm_gles_texture *ensure_imported(struct chrm_renderer *render, void *buffer,
                enum chrm_render_buffer_type buf_type) {

  if (buf_type == CHRM_BUFFER_DMA) {
    struct chrm_dmabuf *buf = buffer;
		if (!buf->texture) {
			if (import_dmabuf(render, buf) < 0) return NULL;
    }

		return buf->texture;

	} else if (buf_type == CHRM_BUFFER_RAW) {
    struct chrm_rawbuf *buf = buffer;

		if (!buf->texture || buf->dirty) {
      if (!buf->texture) {
        if (import_raw(render, buf) < 0) return NULL;
        chrm_defer(buf, defer_shm);
      } else {
        if (update_raw(render, buf) < 0) return NULL;
      }
      buf->dirty = 0;
    }
		return buf->texture;
	}

	assert(0);
}

static int create_format_table(struct chrm_renderer *render) {
  int rfd, rwfd;
  size_t table_size = render->format_table_entries * sizeof(*render->formats); 

  if (new_shm(table_size, &rfd, &rwfd) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to create new shm file");
    return -1;
  }

  for (size_t i = 0; i < render->format_table_entries; i++) {
    struct chrm_format format = render->formats[i];
    struct {
      uint32_t format;
      uint32_t pad;
      uint64_t modifier;
    } entry = {
      .format = format.drm_format,
      .modifier = format.modifier
    };
    write(rwfd, &entry, sizeof(entry));
  }

  close(rwfd);
  return rfd;
}

static void *on_wl_shm_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *wl_shm, void *userdata) {
  struct chrm_renderer *render = userdata;

  uint32_t prev = 0;
  for (size_t i = 0; i < render->format_table_entries; i++) {
    enum wl_shm_format_enum wl_format = drm_fmt_to_wl_shm_fmt(render->formats[i].drm_format);
    if (wl_format == prev) continue;

    wl_shm_format(conn, wl_shm->id, wl_format);
    prev = wl_format;
  }

  return NULL;
}

static int send_feedback(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_renderer *renderer = userdata;
  struct chrm_wl_object *feedback = chrm_wl_object_get(conn, args[1].n);

  dev_t drm_dev_id;
  if (get_rdev(renderer->drm_fd, &drm_dev_id) == -1)  {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to get drm rdev"); 
    return 1;
  }

  chrm_wl_array device = {
    sizeof(drm_dev_id), 
    &drm_dev_id,
  };

  int ft_fd = create_format_table(renderer);
  if (ft_fd == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create format table");
    return 1;
  }

  size_t format_table_entries = renderer->format_table_entries;

  zwp_linux_dmabuf_feedback_v1_main_device(conn, feedback->id, &device);

  zwp_linux_dmabuf_feedback_v1_format_table(conn, feedback->id, ft_fd, format_table_entries * 16);
  zwp_linux_dmabuf_feedback_v1_tranche_target_device(conn, feedback->id, &device);
  zwp_linux_dmabuf_feedback_v1_tranche_flags(conn, feedback->id, ZWP_LINUX_DMABUF_FEEDBACK_V1_TRANCHE_FLAGS_SCANOUT);

  uint16_t data[format_table_entries];
  chrm_wl_array arr = {
    .size = format_table_entries * 2,
  };

  for (size_t i = 0; i < format_table_entries; i++) {
    data[i] = i;
  }

  arr.data = data;

  zwp_linux_dmabuf_feedback_v1_tranche_formats(conn, feedback->id, &arr);
  zwp_linux_dmabuf_feedback_v1_tranche_done(conn, feedback->id);
  zwp_linux_dmabuf_feedback_v1_done(conn, feedback->id);

  return 0;
}

static int on_create(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_buffer *buffer = chrm_wl_self(conn, args)->data;
  chrm_defer(buffer->dma, defer_dma);
  buffer->dma->renderer = userdata;
  return 0;
}

int chrm_renderer_draw(struct chrm_renderer *renderer, struct chrm_output *output,
                    struct chrm_renderer_quad *quad) {
  struct chrm_gles_texture *texture;

  if (quad->type == CHRM_RENDERER_BUFFER) {
    if (quad->buffer_type == CHRM_BUFFER_DMA && ((struct chrm_dmabuf *)quad->buffer)->acquire_tl) {
      struct chrm_dmabuf *buf = quad->buffer;
      int fence_fd = chrm_drm_export_sync_file(buf->acquire_tl, buf->acquire_point);

      if (fence_fd == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to export fence fd from acquire timeline");
        goto sync_error;
      }

      const EGLint attrib_list[3] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fence_fd, EGL_NONE};
      EGLSyncKHR sync = chrm_egl_create_sync(renderer->egl, attrib_list);
      if (!sync) {
        chrm_log(CHRM_LOG_ERROR, "failed to create EGLSyncKHR");
        goto sync_error_create_sync;
      }

      if (!chrm_egl_wait_sync(renderer->egl, sync)) {
        chrm_log(CHRM_LOG_ERROR, "failed to wait EGLSyncKHR");
        goto sync_error_wait_sync;
      }

      chrm_egl_destroy_sync(renderer->egl, sync);
      close(fence_fd);
      goto draw_texture;

    sync_error_wait_sync:
      chrm_egl_destroy_sync(renderer->egl, sync);

    sync_error_create_sync:
      close(fence_fd);

    sync_error:
      return -1;
    }

  draw_texture:
    texture = ensure_imported(renderer, quad->buffer, quad->buffer_type);

    if (!texture) {
      chrm_log(CHRM_LOG_ERROR, "failed to import %s buffer", quad->buffer_type == CHRM_BUFFER_DMA ? "DMA" : "SHM");
      return -1;
    }

    chrm_gles_add_texture(renderer->gl, output, quad, texture);

    if (quad->buffer_type == CHRM_BUFFER_DMA)
      ((struct chrm_dmabuf *)quad->buffer)->sampled_pt = output->timeline_point;

  } else {
    chrm_gles_add_solid(renderer->gl, output, quad);
  }

  return 0;
}

void chrm_renderer_begin(struct chrm_renderer *renderer, struct chrm_output *output) {
  struct chrm_framebuffer *back_buffer = output->swapchain.buffers[output->swapchain.front ^ 1];
  glBindFramebuffer(GL_FRAMEBUFFER, back_buffer->fbo);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
}

int chrm_renderer_commit(struct chrm_renderer *render, struct chrm_output *output) {
  int ret = 0;

  if (render->egl->ext_support.KHR_fence_sync) {
    EGLSyncKHR sync = chrm_egl_create_sync(render->egl, NULL);
    if (!sync) {
      chrm_log(CHRM_LOG_ERROR, "failed to create EGLSyncKHR");
      goto fence_error;
    }

    glFlush();

    EGLint fence_fd = chrm_egl_dup_fence_fd(render->egl, sync);
    if (fence_fd == -1) {
      chrm_log(CHRM_LOG_ERROR, "failed to dup fence fd");
      goto fence_error_dup;
    }

    if (chrm_drm_import_sync_file(output->timeline, output->timeline_point, fence_fd)) {
      chrm_log(CHRM_LOG_ERROR, "failed to import sync file into timeline");
      goto fence_error_import;
    }

    chrm_egl_destroy_sync(render->egl, sync);
    close(fence_fd);

    goto out;


fence_error_import:
    close(fence_fd);

fence_error_dup:
    chrm_egl_destroy_sync(render->egl, sync);

fence_error:
    ret = 1;
    goto out;

  } else {
    glFlush();
    glFinish();
  }

  output->need_redraw = 0;

out:
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return ret;

}

static int on_shm_buffer_create(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_renderer *renderer = userdata;

  struct chrm_wl_buffer *buffer = chrm_wl_object_get(conn, args[1].n)->data;
  struct chrm_rawbuf *rawbuf = buffer->shm;

  for (size_t i = 0; i < renderer->format_table_entries; i++) {
    uint32_t supported_format = renderer->formats[i].drm_format;
    if (supported_format == rawbuf->format) return 0;
  }

  chrm_wl_error_set_and_return(args[0].o, WL_SHM_ERROR_INVALID_FORMAT, "format not supported");
  chrm_defer(rawbuf, defer_shm);
}

struct chrm_renderer *chrm_renderer_init(struct chrm_output_manager *mgr) {
  struct chrm_renderer *render = calloc(1, sizeof(struct chrm_renderer));
  if (!render) 
    return NULL;

  render->drm_fd = mgr->drm_fd;
  render->egl = chrm_egl_init(mgr->gbm_device);
  if (!render->egl) goto error;

  render->gl = chrm_gles_init();
  if (!render->gl) goto error;

  render->formats = chrm_egl_query_formats(render->egl, &render->format_table_entries);
  render->format_table_fd = create_format_table(render);

  shm_pool.create_buffer = on_shm_buffer_create;
  wl_shm_pool_listen(&shm_pool, render);

  linux_dmabuf.get_default_feedback = send_feedback;
  linux_dmabuf.get_surface_feedback = send_feedback;
  zwp_linux_dmabuf_v1_listen(&linux_dmabuf, render);

  linux_dmabuf_params.create = on_create;
  linux_dmabuf_params.create_immed = on_create;
  zwp_linux_buffer_params_v1_listen(&linux_dmabuf_params, render);

  chrm_wl_interface_support("wl_shm", on_wl_shm_bind, render);
  
  if (render->egl->ext_support.EXT_image_dma_buf_import)
    chrm_wl_interface_support("zwp_linux_dmabuf_v1", NULL, NULL);

  return render;

error:
  chrm_renderer_free(render);
  return NULL;
}

void chrm_renderer_free(struct chrm_renderer *render) {
  if (render->egl) chrm_egl_free(render->egl);
  if (render->gl)  chrm_gles_free(render->gl);

  if (render->formats)    free(render->formats);

  free(render);
}
