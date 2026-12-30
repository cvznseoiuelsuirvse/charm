#include <stdlib.h>
#include <unistd.h>
#include <inttypes.h>
#include <gbm.h>
#include <xf86drm.h>
#include <drm_fourcc.h>

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES3/gl3.h>

#include "render/renderer.h"
#include "render/b_allocator.h"
#include "render/gl/egl.h"

#include "output/drm/syncobj.h"
#include "output/drm/util.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/helpers.h"

#define EGL_DMA_BUF_PLANEX_FD_EXT(n)          EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3
#define EGL_DMA_BUF_PLANEX_OFFSET_EXT(n)      EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3 + 1
#define EGL_DMA_BUF_PLANEX_PITCH_EXT(n)       EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3 + 2
#define EGL_DMA_BUF_PLANEX_MODIFIER_LO_EXT(n) EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT + (n) * 2
#define EGL_DMA_BUF_PLANEX_MODIFIER_HI_EXT(n) EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT + (n) * 2 + 1

#define egl_error(func, ...) chrm_log(CHRM_LOG_ERROR, func " failed: %s", __VA_ARGS__ __VA_OPT__(,) egl_error_string(eglGetError()))
#define egl_case_str(value) case value: return #value

const char* egl_error_string(EGLint error) {
  switch(error) {
  egl_case_str( EGL_NOT_INITIALIZED     );
  egl_case_str( EGL_BAD_ACCESS          );
  egl_case_str( EGL_BAD_ALLOC           );
  egl_case_str( EGL_BAD_ATTRIBUTE       );
  egl_case_str( EGL_BAD_CONTEXT         );
  egl_case_str( EGL_BAD_CONFIG          );
  egl_case_str( EGL_BAD_CURRENT_SURFACE );
  egl_case_str( EGL_BAD_DISPLAY         );
  egl_case_str( EGL_BAD_SURFACE         );
  egl_case_str( EGL_BAD_MATCH           );
  egl_case_str( EGL_BAD_PARAMETER       );
  egl_case_str( EGL_BAD_NATIVE_PIXMAP   );
  egl_case_str( EGL_BAD_NATIVE_WINDOW   );
  egl_case_str( EGL_CONTEXT_LOST        );
  default: return "Unknown";
  }
}

static int has_ext_egl(const char *ext, const char *exts) {
  if (!exts) return 0;

  size_t exts_len = strlen(exts);
  char exts_cpy[exts_len + 1];
  snprintf(exts_cpy, sizeof(exts_cpy), "%s", exts);

  char *token = strtok(exts_cpy, " ");
  while (token != NULL) {
    if (STREQ(token, ext)) { 
      chrm_log(CHRM_LOG_DEBUG, "loaded EGL %s extension", ext);
      return 1;
    }
    token = strtok(NULL, " ");
  }

  return 0;

}

static int load_egl_exts(struct chrm_egl *egl) {
#define load_egl_proc(name) egl->proc.name = (void *)eglGetProcAddress(#name);

  const char *exts_display = eglQueryString(egl->display, EGL_EXTENSIONS);

  if (!has_ext_egl("EGL_KHR_surfaceless_context", exts_display)) {
    chrm_log(CHRM_LOG_ERROR, "EGL_KHR_surfaceless_context not supported");
    return -1;
  }

  if (has_ext_egl("EGL_EXT_image_dma_buf_import", exts_display)) {
    egl->ext_support.EXT_image_dma_buf_import = 1;
  }

  if (has_ext_egl("EGL_EXT_image_dma_buf_import_modifiers", exts_display)) {
    egl->ext_support.EXT_image_dma_buf_import_modifiers = 1;
    load_egl_proc(eglQueryDmaBufFormatsEXT);
    load_egl_proc(eglQueryDmaBufModifiersEXT);
  }

  if (egl->ext_support.EXT_image_dma_buf_import &&
      !has_ext_egl("EGL_KHR_image_base", exts_display)) {
    chrm_log(CHRM_LOG_ERROR, "EGL_KHR_image_base not supported (required for import DMA buffers)");
    return -1;
  }

  load_egl_proc(eglCreateImageKHR);
  load_egl_proc(eglDestroyImageKHR);

  if (has_ext_egl("EGL_KHR_fence_sync", exts_display) &&
      has_ext_egl("EGL_ANDROID_native_fence_sync", exts_display)) {
    egl->ext_support.ANDROID_native_fence_sync = 1;
    egl->ext_support.KHR_fence_sync = 1;
    load_egl_proc(eglCreateSyncKHR);
    load_egl_proc(eglDestroySyncKHR);
    load_egl_proc(eglDupNativeFenceFDANDROID);
  }

  if (has_ext_egl("EGL_KHR_wait_sync", exts_display)) {
    egl->ext_support.KHR_wait_sync = 1;
    load_egl_proc(eglWaitSyncKHR);
  }

  return 0;

}

static int get_modifiers(struct chrm_egl *egl, EGLint format, 
                                 EGLuint64KHR **modifiers, EGLBoolean **external_only) {
  EGLint num_modifiers;
  if (egl->proc.eglQueryDmaBufModifiersEXT(egl->display, format, 0, NULL, NULL, &num_modifiers) != EGL_TRUE) {
    egl_error("eglQueryDmaBufModifiersEXT(format=0x%"PRIX32") 1", format);
    return -1;
  }

  *modifiers = calloc(num_modifiers, sizeof(**modifiers));
  if (!modifiers) {
    chrm_log(CHRM_LOG_ERROR, "calloc modifiers failed");
    goto error;
  }
  *external_only = calloc(num_modifiers, sizeof(**external_only));
  if (!external_only) {
    chrm_log(CHRM_LOG_ERROR, "calloc external_only failed");
    goto error;
  }

  if (egl->proc.eglQueryDmaBufModifiersEXT(egl->display, format, num_modifiers, 
                                           *modifiers, *external_only, &num_modifiers) != EGL_TRUE) {
    egl_error("eglQueryDmaBufModifiersEXT(format=0x%"PRIX32") 2", format);
    goto error;
  }

  return num_modifiers;

error:
  if (modifiers) free(*modifiers);
  if (external_only) free(*external_only);
  return -1;

}

static int get_formats(struct chrm_egl *egl, EGLint **formats) {
  EGLint num_formats;
  if (egl->proc.eglQueryDmaBufFormatsEXT(egl->display, 0, NULL, &num_formats) != EGL_TRUE) {
    egl_error("eglQueryDmaBufFormatsEXT(NULL)");
    return -1;
  }
  if (!formats) return num_formats;

  *formats = calloc(num_formats, sizeof(**formats));
  if (!formats) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return -1;
  }

  if (egl->proc.eglQueryDmaBufFormatsEXT(egl->display, num_formats, *formats, &num_formats) != EGL_TRUE) {
    free(*formats);
    egl_error("eglQueryDmaBufFormatsEXT");
    return -1;
  }

  return num_formats;
}

static int update_raw(struct chrm_egl *egl, struct chrm_gles_texture_rawbuf *texture) {
	if (chrm_gles_texture_rawbuf_damage(&egl->gles, texture) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to damage texture");
    return -1;
  }

  struct chrm_rawbuf_params *params = &texture->buf.params;
	char *format_name = drmGetFormatName(params->format);
  chrm_log(CHRM_LOG_DEBUG, "updated SHM %p: %dx%d %s (0x%08"PRIx32")",
        &texture->buf, params->width, params->height, format_name, params->format);

  free(format_name);
	return 0;
}


EGLSyncKHR chrm_egl_create_sync(struct chrm_egl *egl, const EGLint *attrib_list) {
  EGLSyncKHR sync = egl->proc.eglCreateSyncKHR(egl->display, EGL_SYNC_NATIVE_FENCE_ANDROID, attrib_list);
  if (sync == EGL_NO_SYNC_KHR) {
    egl_error("eglCreateSyncKHR");
    return NULL;
  }

  return sync;
}

EGLBoolean chrm_egl_wait_sync(struct chrm_egl *egl, EGLSyncKHR sync) {
  EGLint error = egl->proc.eglWaitSyncKHR(egl->display, sync, 0);
  if (error == EGL_FALSE) {
    egl_error("eglWaitSyncKHR");
    return EGL_FALSE;
  }

  return EGL_TRUE;
}

void chrm_egl_destroy_sync(struct chrm_egl *egl, EGLSyncKHR sync) {
  if (egl->proc.eglDestroySyncKHR(egl->display, sync) != EGL_TRUE)
    egl_error("eglDestroySyncKHR");
}

EGLint chrm_egl_dup_fence_fd(struct chrm_egl *egl, EGLSyncKHR sync) {
  EGLint fence_fd = egl->proc.eglDupNativeFenceFDANDROID(egl->display, sync);
  if (fence_fd == EGL_NO_NATIVE_FENCE_FD_ANDROID) {
    egl_error("eglDupNativeFenceFDANDROID");
    return -1;
  }
  return fence_fd;
}

int chrm_egl_frame_begin(void *backend, struct chrm_output *output) {
  struct chrm_gles_framebuffer *back = (struct chrm_gles_framebuffer *)chrm_output_backbuffer(output);

  glBindFramebuffer(GL_FRAMEBUFFER, back->fbo);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);

  return 0;
}

int chrm_egl_frame_draw(void *backend, struct chrm_output *output, struct chrm_quad *quad) {
  struct chrm_egl *egl = backend;

  if (quad->type == CHRM_QUAD_BUFFER) {
    if (quad->buffer_type == CHRM_QUAD_BUFFER_DMA && ((struct chrm_dmabuf *)quad->buffer)->acquire_tl) {
      struct chrm_dmabuf *buf = quad->buffer;
      int fence_fd = chrm_drm_export_sync_file(buf->acquire_tl, buf->acquire_point);

      if (fence_fd == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to export fence fd from acquire timeline (composite)");
        goto sync_error;
      }

      const EGLint attrib_list[3] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fence_fd, EGL_NONE};
      EGLSyncKHR sync = chrm_egl_create_sync(egl, attrib_list);
      if (!sync) {
        chrm_log(CHRM_LOG_ERROR, "failed to create EGLSyncKHR");
        goto sync_error_create_sync;
      }

      if (!chrm_egl_wait_sync(egl, sync)) {
        chrm_log(CHRM_LOG_ERROR, "failed to wait EGLSyncKHR");
        goto sync_error_wait_sync;
      }

      chrm_egl_destroy_sync(egl, sync);
      close(fence_fd);
      goto draw_texture;

    sync_error_wait_sync:
      chrm_egl_destroy_sync(egl, sync);

    sync_error_create_sync:
      close(fence_fd);

    sync_error:
      return -1;
    }

  draw_texture:
    if (quad->buffer_type == CHRM_QUAD_BUFFER_DMA) {
      struct chrm_gles_texture_dmabuf *texture = quad->buffer;
      chrm_gles_add_texture_dmabuf(&egl->gles, output, quad, texture);
      texture->buf.sampled_pt = output->timeline_point;

    } else {
      struct chrm_gles_texture_rawbuf *texture = quad->buffer;

      if (texture->buf.dirty) {
        update_raw(egl, texture);
        texture->buf.dirty = 0;
      }

      chrm_gles_add_texture_rawbuf(&egl->gles, output, quad, texture);
    }

  } else {
    chrm_gles_add_solid(&egl->gles, output, quad);
  }

  return 0;
}
int chrm_egl_frame_commit(void *backend, struct chrm_output *output) {
  int ret = 0;
  struct chrm_egl *egl = backend;

  if (egl->ext_support.KHR_fence_sync) {
    EGLSyncKHR sync = chrm_egl_create_sync(egl, NULL);
    if (!sync) {
      chrm_log(CHRM_LOG_ERROR, "failed to create EGLSyncKHR");
      goto fence_error;
    }

    glFlush();

    EGLint fence_fd = chrm_egl_dup_fence_fd(egl, sync);
    if (fence_fd == -1) {
      chrm_log(CHRM_LOG_ERROR, "failed to dup fence fd");
      goto fence_error_dup;
    }

    if (chrm_drm_import_sync_file(output->timeline, output->timeline_point, fence_fd)) {
      chrm_log(CHRM_LOG_ERROR, "failed to import sync file into timeline");
      goto fence_error_import;
    }

    chrm_egl_destroy_sync(egl, sync);
    close(fence_fd);

    goto out;

fence_error_import:
    close(fence_fd);

fence_error_dup:
    chrm_egl_destroy_sync(egl, sync);

fence_error:
    ret = 1;
    goto out;

  } else {
    glFlush();
    glFinish();
  }

out:
  output->need_redraw = ret;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return ret;
}

void chrm_egl_set_viewport(void *backend, int32_t x, int32_t y, uint32_t width, uint32_t height) {
  glViewport(x, y, width, height);
}

size_t chrm_egl_query_formats(void *backend, struct chrm_format *out) {
  struct chrm_egl *egl = backend;

  EGLint *formats;
  size_t num_formats = get_formats(egl, out ? &formats : NULL);
  if (!out) return num_formats;

  size_t num_formats2 = num_formats;
  for (size_t f = 0, i = 0; f < num_formats2; f++) {
    EGLint format = formats[f];    

    EGLuint64KHR *modifiers = NULL;
    EGLBoolean *external_only = NULL;

    EGLint num_modifiers = get_modifiers(egl, format, &modifiers, &external_only);

    int no_modifiers_found = 0;
    if (num_modifiers == 0) {
      no_modifiers_found = 1;
      num_modifiers = 1;
    }

    if (num_modifiers < 0) {
      num_formats--;
      continue;
    }

    struct chrm_format *entry = &out[i++];
    entry->n_modifiers = 0;
    entry->drm_format = format;

    GLint max_tex_size;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex_size);

    entry->max_width = max_tex_size;
    entry->max_height = max_tex_size;
    entry->n_planes = drm_format_num_planes(format);

    for (int m = 0; m < num_modifiers; m++) {
      struct chrm_format_modifier *mod = &entry->modifiers[entry->n_modifiers++];

      EGLuint64KHR modifier;
      if (no_modifiers_found)
        modifier = DRM_FORMAT_MOD_LINEAR;
      else
        modifier = modifiers[m];

      mod->modifier = modifier;
    }

    free(modifiers);
    free(external_only);
  }

  free(formats);
  return num_formats;
}

EGLImageKHR chrm_egl_create_image_from_dmabuf(struct chrm_egl *egl, struct chrm_dmabuf_params *params) {
  uint64_t modifier = params->modifier;
  uint32_t width = params->width;
  uint32_t height = params->height;

  int use_modifier = modifier != DRM_FORMAT_MOD_INVALID && egl->ext_support.EXT_image_dma_buf_import_modifiers;

  int image_attribs_size = 0;
  EGLint image_attribs[32];

#define add_attrib(key, value) \
  image_attribs[image_attribs_size++] = (key); \
  image_attribs[image_attribs_size++] = (value);

  add_attrib(EGL_WIDTH,  width);
  add_attrib(EGL_HEIGHT, height);
  add_attrib(EGL_LINUX_DRM_FOURCC_EXT, params->drm_format);

  for (size_t i = 0; i < params->n_planes; i++) {
    add_attrib(EGL_DMA_BUF_PLANEX_FD_EXT(i), params->planes[i].fd);
    add_attrib(EGL_DMA_BUF_PLANEX_OFFSET_EXT(i), params->planes[i].offset);
    add_attrib(EGL_DMA_BUF_PLANEX_PITCH_EXT(i), params->planes[i].stride);
    if (use_modifier) {
      add_attrib(EGL_DMA_BUF_PLANEX_MODIFIER_HI_EXT(i), modifier >> 32);
      add_attrib(EGL_DMA_BUF_PLANEX_MODIFIER_LO_EXT(i), modifier & 0xFFFFFFFF);
    }
  }

  image_attribs[image_attribs_size] = EGL_NONE;

  EGLImageKHR image = egl->proc.eglCreateImageKHR(egl->display, EGL_NO_CONTEXT, 
                                                  EGL_LINUX_DMA_BUF_EXT, NULL, image_attribs);
  if (!image)
    egl_error("eglCreateImageKHR");

  return image;
}

struct chrm_rawbuf *chrm_egl_texture_from_rawbuf(void *backend, struct chrm_rawbuf_params *params) {
  struct chrm_egl *egl = backend;

  struct chrm_gles_texture_rawbuf *texture = chrm_malloc(sizeof(*texture));
  if (!texture) {
    chrm_log(CHRM_LOG_ERROR, "failed to allocate chrm_gles_texture_rawbuf");
    return NULL;
  }
  memcpy(&texture->buf.params, params, sizeof(texture->buf.params));

	if (chrm_gles_texture_from_raw(&egl->gles, texture) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to create a GLES texture from shm");
    free(texture);
    return NULL;
  }

	char *format_name = drmGetFormatName(params->format);
  chrm_log(CHRM_LOG_DEBUG, "imported SHM %p: %dx%d %s (0x%08"PRIx32")",
        &texture->buf, params->width, params->height, format_name, params->format);
  free(format_name);

	return &texture->buf;
}

void chrm_egl_destroy_texture_rawbuf(void *backend, struct chrm_rawbuf *buf) {
  struct chrm_gles_texture_rawbuf *texture = (struct chrm_gles_texture_rawbuf *)buf;
  glDeleteTextures(1, &texture->texture);
}


struct chrm_dmabuf *chrm_egl_texture_from_dmabuf(void *backend, struct chrm_dmabuf_params *params) {
  struct chrm_egl *egl = backend;
	char *format_name = drmGetFormatName(params->drm_format);
	void *ret = NULL;

  size_t entries = chrm_egl_query_formats(egl, NULL);
  struct chrm_format formats[entries];
  entries = chrm_egl_query_formats(egl, formats);

	struct chrm_format *format;
	for (size_t i = 0; i < entries; i++) {
		format = &formats[i];
		if (format->drm_format == params->drm_format) {
      for (size_t j = 0; j < format->n_modifiers; j++) {
        if (format->modifiers[j].modifier == params->modifier) goto validate_format;
      }
    }
	}

  chrm_log(CHRM_LOG_ERROR, "%s (0x%08"PRIx32") 0x%08"PRIx64" pair not found",
        format_name, params->drm_format, params->modifier);
  goto out;

validate_format:
	if (format->n_planes != params->n_planes) {
		chrm_log(CHRM_LOG_ERROR, "%s (0x%08"PRIx32") requires %d planes, but %d was specified",
		      format_name, params->drm_format, format->n_planes, params->n_planes);
		goto out;
	}

	if (params->width > format->max_width || params->height > format->max_height) {
		chrm_log(CHRM_LOG_ERROR, "buffer is too large. %s (0x%08"PRIx32") max resolution: %ux%u",
		      format_name, format->drm_format, format->max_width, format->max_height);
		goto out;
	}

  struct chrm_gles_texture_dmabuf *texture = chrm_malloc(sizeof(*texture)); 
  if (!texture) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_gles_texture_dmabuf");
    goto out;
  }
  memcpy(&texture->buf.params, params, sizeof(texture->buf.params));

	texture->image = chrm_egl_create_image_from_dmabuf(egl, params);
	if (!texture->image) {
		chrm_log(CHRM_LOG_ERROR, "failed to import dmabuf");
    free(texture);
		goto out;
	}
	chrm_gles_texture_from_dma(&egl->gles, texture);

  ret = &texture->buf;

  chrm_log(CHRM_LOG_DEBUG, "imported DMA %p: %dx%d %s (0x%08" PRIx32 ") 0x%08" PRIx64,
        &texture->buf, params->width, params->height, format_name, params->drm_format, params->modifier);

out:
	free(format_name);
	return ret;
}

struct chrm_gbm_buffer *chrm_egl_create_framebuffer(void *backend, int drm_fd,
                                                    struct gbm_device *gbm_dev,
                                                    uint32_t width,
                                                    uint32_t height) {
  struct chrm_egl *egl = backend;
  struct chrm_gles_framebuffer *fb = calloc(1, sizeof(*fb));
  if (!fb) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_egl_framebuffer");
    return NULL;
  }

  if (chrm_gbm_buffer_create_fb(
          drm_fd, gbm_dev, GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING,
          DRM_FORMAT_XRGB8888, &fb->gbm, width, height) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to create chrm_gbm_buffer");
    goto error;
  }

  fb->image = chrm_egl_create_image_from_dmabuf(egl, &fb->gbm.params);
  if (!fb->image) {
    chrm_log(CHRM_LOG_ERROR, "failed to create image from gbm buffer");
    goto error_post_gbm;
  }

  for (uint32_t i = 0; i < fb->gbm.params.n_planes; i++) {
    close(fb->gbm.params.planes[i].fd);
    fb->gbm.params.planes[i].fd = -1;
  }

  if (chrm_gles_gen_framebuffer(&egl->gles, fb)) {
    chrm_log(CHRM_LOG_ERROR, "failed to create image from gbm buffer");
    goto error_post_img;
  }

  return &fb->gbm;

error_post_img:
  egl->proc.eglDestroyImageKHR(egl->display, fb->image);

error_post_gbm:
  chrm_gbm_buffer_destroy(&fb->gbm);

error:
  free(fb);
  return NULL;
 
}

void chrm_egl_destroy_framebuffer(void *backend, struct chrm_gbm_buffer *buf) {
  struct chrm_egl *egl = backend;
  struct chrm_gles_framebuffer *fb = (struct chrm_gles_framebuffer *)buf;

  chrm_gles_del_framebuffer(&egl->gles, fb);
  chrm_gbm_buffer_destroy(&fb->gbm);
  free(buf);
}


void chrm_egl_destroy_texture_dmabuf(void *backend, struct chrm_dmabuf *buf) {
  struct chrm_egl *egl = backend;
  struct chrm_gles_texture_dmabuf *texture = (struct chrm_gles_texture_dmabuf *)buf;

  egl->proc.eglDestroyImageKHR(egl->display, texture->image);
  glDeleteTextures(1, &texture->texture);
}

void chrm_egl_read_pixels_into_raw(void *backend, struct chrm_gbm_buffer *src,
                                   int32_t dst_x, int32_t dst_y, uint32_t dst_w,
                                   uint32_t dst_h, uint32_t dst_stride,
                                   void *dst) {

  struct chrm_egl *egl = backend;
  struct chrm_gles_framebuffer *fb = (struct chrm_gles_framebuffer *)src;
  chrm_gles_read_pixels(&egl->gles, fb->fbo, fb->gbm.format, dst_x, dst_y, dst_w, dst_h, dst_stride, dst);
}

void chrm_egl_free(void *data) {
  struct chrm_egl *egl = data;

  if (egl->gles.vao) chrm_gles_free(&egl->gles);

  if (egl->display) {
    eglMakeCurrent(egl->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (egl->context) eglDestroyContext(egl->display, egl->context);
    eglTerminate(egl->display);
  }

  free(egl);
}


int chrm_egl_init(void **data, struct chrm_renderer *renderer) {
  struct chrm_egl *egl = calloc(1, sizeof(struct chrm_egl));
  if (!egl) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return -1;
  }

  if (has_ext_egl("EGL_EXT_platform_device", eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS))) {
    egl->proc.eglGetPlatformDisplayEXT = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
  }
  

  EGLDisplay display;
  if (egl->proc.eglGetPlatformDisplayEXT) {
    display = egl->proc.eglGetPlatformDisplayEXT(EGL_PLATFORM_GBM_KHR, renderer->gbm_device, NULL);
  } else {
    chrm_log(CHRM_LOG_ERROR, "EGL_EXT_platform_device not supported");
    free(egl);
    return -1;
  }

  egl->display = display;

  int major, minor;
  if (!eglInitialize(display, &major, &minor)) {
    egl_error("eglInitialize");
    free(egl);
    return -1;
  }

  if (!eglBindAPI(EGL_OPENGL_ES_API)) {
    chrm_log(CHRM_LOG_ERROR, "failed to to bind api EGL_OPENGL_ES_API");
    chrm_egl_free(egl);
    return -1;
  }

  chrm_log(CHRM_LOG_INFO, "EGL version %s", eglQueryString(display, EGL_VERSION));
  chrm_log(CHRM_LOG_INFO, "EGL vendor %s", eglQueryString(display, EGL_VENDOR));
  chrm_log(CHRM_LOG_INFO, "EGL display extensions %s", eglQueryString(display, EGL_EXTENSIONS));

  if (load_egl_exts(egl) == -1) {
    chrm_egl_free(egl);
    return -1;
  }

  const EGLint config_attribs[] = {
    EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
    EGL_DEPTH_SIZE,      8,
    EGL_NONE,
  };
  
  EGLint n_configs;
  if (!eglGetConfigs(display, NULL, 0, &n_configs)) {
    egl_error("eglGetConfigs");
    chrm_egl_free(egl);
    return -1;
  }

  EGLConfig configs[n_configs];
  EGLint matched;
  if (!eglChooseConfig(display, config_attribs, configs, n_configs, &matched)) {
    egl_error("eglChooseConfig");
    chrm_egl_free(egl);
    return -1;
  }

  EGLConfig selected_config = NULL;
  for (int i = 0; i < matched; i++) {
    EGLint id;
    if (!eglGetConfigAttrib(display, configs[i], EGL_NATIVE_VISUAL_ID, &id)) continue;

    if (id == GBM_FORMAT_XRGB8888) { 
      selected_config = configs[i];
      break;
    }
  }

  if (!selected_config) {
    chrm_log(CHRM_LOG_ERROR, "no config selected");
    chrm_egl_free(egl);
    return -1;
  }

  const EGLint context_attribs[] = {
    EGL_CONTEXT_CLIENT_VERSION, 2,
    EGL_NONE,
  };

  egl->context = eglCreateContext(display, selected_config, EGL_NO_CONTEXT, context_attribs);
  if (!egl->context) {
    egl_error("eglCreateContext");
    chrm_egl_free(egl);
    return -1;
  }

  if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, egl->context)) {
    egl_error("eglMakeCurrent");
    chrm_egl_free(egl);
    return -1;
  };

  if (chrm_gles_init(&egl->gles) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to initialize GLES");
    chrm_egl_free(egl);
    return -1;
  }

  if (egl->ext_support.EXT_image_dma_buf_import)
    renderer->support.dma_buf = 1;

  if (egl->ext_support.ANDROID_native_fence_sync && egl->ext_support.KHR_wait_sync)
    renderer->support.explicit_sync = 1;

  size_t entries = chrm_egl_query_formats(egl, NULL);
  struct chrm_format formats[entries];
  entries = chrm_egl_query_formats(egl, formats);

  for (size_t i = 0; i < entries; i++) {
    struct chrm_format *format = &formats[i];

    char *format_name = drmGetFormatName(format->drm_format);
    chrm_log(CHRM_LOG_DEBUG, "format=0x%"PRIX32" %4s", format->drm_format, format_name);
    free(format_name);

    for (size_t j = 0; j < format->n_modifiers; j++) {
      char *modifier_name = drmGetFormatModifierName(format->modifiers[j].modifier);
      chrm_log(CHRM_LOG_DEBUG, "   modifier=0x%"PRIX64" %s", format->modifiers[j].modifier, modifier_name);
      free(modifier_name);
    }
  }


  *data = egl;
  return 0;
}

struct chrm_renderer_impl gl_impl = {
  .init_backend = chrm_egl_init,
  .free_backend = chrm_egl_free,
  .set_viewport = chrm_egl_set_viewport,
  .query_formats = chrm_egl_query_formats,
  .frame_begin = chrm_egl_frame_begin,
  .frame_draw = chrm_egl_frame_draw,
  .frame_commit = chrm_egl_frame_commit,
  .texture_from_rawbuf = chrm_egl_texture_from_rawbuf,
  .destroy_texture_rawbuf = chrm_egl_destroy_texture_rawbuf,
  .texture_from_dmabuf = chrm_egl_texture_from_dmabuf,
  .destroy_texture_dmabuf = chrm_egl_destroy_texture_dmabuf,
  .create_framebuffer = chrm_egl_create_framebuffer,
  .destroy_framebuffer = chrm_egl_destroy_framebuffer,
  .read_pixels_into_raw = chrm_egl_read_pixels_into_raw,
};
