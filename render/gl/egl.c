#include <stdlib.h>
#include <unistd.h>
#include <inttypes.h>
#include <gbm.h>
#include <xf86drm.h>
#include <drm_fourcc.h>

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <GLES3/gl3.h>

#include "render/gl/egl.h"
#include "output/drm/util.h"

#include "util/log.h"
#include "util/helpers.h"

#define EGL_DMA_BUF_PLANEX_FD_EXT(n)          EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3
#define EGL_DMA_BUF_PLANEX_OFFSET_EXT(n)      EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3 + 1
#define EGL_DMA_BUF_PLANEX_PITCH_EXT(n)       EGL_DMA_BUF_PLANE0_FD_EXT + (n) * 3 + 2
#define EGL_DMA_BUF_PLANEX_MODIFIER_LO_EXT(n) EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT + (n) * 2
#define EGL_DMA_BUF_PLANEX_MODIFIER_HI_EXT(n) EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT + (n) * 2 + 1

#define egl_error(func) chrm_log(CHRM_LOG_ERROR, func " failed: %s", egl_error_string(eglGetError()))
#define egl_case_str( value ) case value: return #value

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

static int chrm_egl_get_modifiers(struct chrm_egl *egl, EGLint format, 
                                 EGLuint64KHR **modifiers, EGLBoolean **external_only) {
  EGLint num_modifiers;
  if (egl->proc.eglQueryDmaBufModifiersEXT(egl->display, format, 0, NULL, NULL, &num_modifiers) != EGL_TRUE) {
    egl_error("eglQueryDmaBufModifiersEXT(NULL)");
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
    egl_error("eglQueryDmaBufModifiersEXT");
    goto error;
  }

  return num_modifiers;

error:
  if (modifiers) free(*modifiers);
  if (external_only) free(*external_only);
  return -1;

}

static int chrm_egl_get_formats(struct chrm_egl *egl, EGLint **formats) {
  EGLint num_formats;
  if (egl->proc.eglQueryDmaBufFormatsEXT(egl->display, 0, NULL, &num_formats) != EGL_TRUE) {
    egl_error("eglQueryDmaBufFormatsEXT(NULL)");
    return -1;
  }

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


struct chrm_format *chrm_egl_query_formats(struct chrm_egl *egl, size_t *n_entries) {
  EGLint *formats = NULL;
  EGLint num_formats = chrm_egl_get_formats(egl, &formats);
  if (num_formats == -1) return NULL;


  for (int f = 0; f < num_formats; f++) {
    EGLint format = formats[f];    
    EGLuint64KHR *modifiers = NULL;
    EGLBoolean *external_only = NULL;

    EGLint num_modifiers = chrm_egl_get_modifiers(egl, format, &modifiers, &external_only);
    if (num_modifiers < 0) continue;

    if (num_modifiers == 0)
      (*n_entries)++;
    else
      for (int m = 0; m < num_modifiers; m++, (*n_entries)++);

    free(modifiers);
    free(external_only);
  }

  struct chrm_format *table = calloc(*n_entries, sizeof(*table));
  if (!table) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    free(formats);
    return NULL;
  }

  int i = 0;
  for (int f = 0; f < num_formats; f++) {
    EGLint format = formats[f];    

    EGLuint64KHR *modifiers = NULL;
    EGLBoolean *external_only = NULL;


    EGLint num_modifiers = chrm_egl_get_modifiers(egl, format, &modifiers, &external_only);

    int no_modifiers_found = 0;
    if (num_modifiers == 0) {
      no_modifiers_found = 1;
      num_modifiers = 1;
    }

    if (num_modifiers < 0)  continue;

    char *format_name = drmGetFormatName(format);
    chrm_log(CHRM_LOG_DEBUG, "format=0x%"PRIX32" %4s", format, format_name, num_modifiers);
    free(format_name);

    for (int m = 0; m < num_modifiers; m++) {
      struct chrm_format *entry = &table[i++];
      EGLuint64KHR modifier;
      if (no_modifiers_found)
        modifier = DRM_FORMAT_MOD_LINEAR;
      else
        modifier = modifiers[m];

      entry->drm_format = format;
      entry->modifier = modifier;
      entry->n_planes = drm_format_num_planes(format);

      GLint max_tex_size;
      glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex_size);

      entry->max_width = max_tex_size;
      entry->max_height = max_tex_size;
     
      char *modifier_name = drmGetFormatModifierName(modifier);
      if (!no_modifiers_found && external_only[m])
        chrm_log(CHRM_LOG_DEBUG, "   modifier=0x%"PRIX64" %s", modifier, modifier_name);
      else
        chrm_log(CHRM_LOG_DEBUG, "   modifier=0x%"PRIX64" %s (render)", modifier, modifier_name);
      free(modifier_name);
    }

    free(modifiers);
    free(external_only);
  }

  free(formats);
  return table;
}

EGLImageKHR chrm_egl_create_image_from_dmabuf(struct chrm_egl *egl, struct chrm_dmabuf *dmabuf) {
  uint64_t modifier = dmabuf->modifier;
  uint32_t width = dmabuf->width;
  uint32_t height = dmabuf->height;

  int use_modifier = modifier != DRM_FORMAT_MOD_INVALID && egl->ext_support.EXT_image_dma_buf_import_modifiers;

  int image_attribs_size = 0;
  EGLint image_attribs[32];

#define add_attrib(key, value) \
  image_attribs[image_attribs_size++] = (key); \
  image_attribs[image_attribs_size++] = (value);

  add_attrib(EGL_WIDTH,  width);
  add_attrib(EGL_HEIGHT, height);
  add_attrib(EGL_LINUX_DRM_FOURCC_EXT, dmabuf->drm_format);

  for (size_t i = 0; i < dmabuf->n_planes; i++) {
    add_attrib(EGL_DMA_BUF_PLANEX_FD_EXT(i), dmabuf->planes[i].fd);
    add_attrib(EGL_DMA_BUF_PLANEX_OFFSET_EXT(i), dmabuf->planes[i].offset);
    add_attrib(EGL_DMA_BUF_PLANEX_PITCH_EXT(i), dmabuf->planes[i].stride);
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

void chrm_egl_free(struct chrm_egl *egl) {
  if (egl->display) {
    eglMakeCurrent(egl->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (egl->context) eglDestroyContext(egl->display, egl->context);
    eglTerminate(egl->display);
  }

  free(egl);
}


struct chrm_egl *chrm_egl_init(struct gbm_device *device) {
  struct chrm_egl *egl = calloc(1, sizeof(struct chrm_egl));
  if (!egl) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }

  if (has_ext_egl("EGL_EXT_platform_device", eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS))) {
    egl->proc.eglGetPlatformDisplayEXT = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
  }
  

  EGLDisplay display;
  if (egl->proc.eglGetPlatformDisplayEXT) {
    display = egl->proc.eglGetPlatformDisplayEXT(EGL_PLATFORM_GBM_KHR, device, NULL);
  } else {
    chrm_log(CHRM_LOG_ERROR, "EGL_EXT_platform_device not supported");
    free(egl);
    return NULL;
  }

  egl->display = display;

  int major, minor;
  if (!eglInitialize(display, &major, &minor)) {
    egl_error("eglInitialize");
    free(egl);
    return NULL;
  }

  if (!eglBindAPI(EGL_OPENGL_ES_API)) {
    chrm_log(CHRM_LOG_ERROR, "failed to to bind api EGL_OPENGL_ES_API");
    chrm_egl_free(egl);
    return NULL;
  }

  chrm_log(CHRM_LOG_INFO, "EGL version %s", eglQueryString(display, EGL_VERSION));
  chrm_log(CHRM_LOG_INFO, "EGL vendor %s", eglQueryString(display, EGL_VENDOR));
  chrm_log(CHRM_LOG_INFO, "EGL display extensions %s", eglQueryString(display, EGL_EXTENSIONS));

  if (load_egl_exts(egl) == -1) {
    chrm_egl_free(egl);
    return NULL;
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
    return NULL;
  }

  EGLConfig configs[n_configs];
  EGLint matched;
  if (!eglChooseConfig(display, config_attribs, configs, n_configs, &matched)) {
    egl_error("eglChooseConfig");
    goto err;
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
    goto err;
  }

  const EGLint context_attribs[] = {
    EGL_CONTEXT_CLIENT_VERSION, 2,
    EGL_NONE,
  };

  egl->context = eglCreateContext(display, selected_config, EGL_NO_CONTEXT, context_attribs);
  if (!egl->context) {
    egl_error("eglCreateContext");
    goto err;
  }

  if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, egl->context)) {
    egl_error("eglMakeCurrent");
    goto err;
  };

  return egl;

err:
  chrm_egl_free(egl);
  return NULL;
}
