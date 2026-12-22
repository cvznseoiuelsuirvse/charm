#ifndef CHARM_RENDER_GL_EGL_H
#define CHARM_RENDER_GL_EGL_H

#include <stdio.h>
#include <gbm.h>
#include "render/types.h"

struct chrm_egl {
	EGLDisplay  display; 
	EGLContext  context;

	struct {
		int EXT_image_dma_buf_import;
		int EXT_image_dma_buf_import_modifiers;
    int ANDROID_native_fence_sync;
    int KHR_fence_sync;
    int KHR_wait_sync;
	} ext_support;

	struct {
		PFNEGLCREATEIMAGEKHRPROC 		      eglCreateImageKHR;
		PFNEGLDESTROYIMAGEKHRPROC 		    eglDestroyImageKHR;
    PFNEGLCREATESYNCKHRPROC           eglCreateSyncKHR;
    PFNEGLDESTROYSYNCKHRPROC          eglDestroySyncKHR;
    PFNEGLWAITSYNCKHRPROC             eglWaitSyncKHR;
    PFNEGLDUPNATIVEFENCEFDANDROIDPROC eglDupNativeFenceFDANDROID;
		PFNEGLDEBUGMESSAGECONTROLKHRPROC  eglControlDebugMessageKHR;
		PFNEGLGETPLATFORMDISPLAYEXTPROC   eglGetPlatformDisplayEXT;
		PFNEGLQUERYDMABUFFORMATSEXTPROC   eglQueryDmaBufFormatsEXT;
		PFNEGLQUERYDMABUFMODIFIERSEXTPROC eglQueryDmaBufModifiersEXT;
	} proc;

};

struct chrm_egl *chrm_egl_init(struct gbm_device *device);
void chrm_egl_free(struct chrm_egl *egl);

struct chrm_format *chrm_egl_query_formats(struct chrm_egl *egl, size_t *n_entries);
EGLImageKHR chrm_egl_create_image_from_dmabuf(struct chrm_egl *egl, struct chrm_dmabuf *dmabuf);

EGLSyncKHR chrm_egl_create_sync(struct chrm_egl *egl, const EGLint *attrib_list);
EGLBoolean chrm_egl_wait_sync(struct chrm_egl *egl, EGLSyncKHR sync);
void chrm_egl_destroy_sync(struct chrm_egl *egl, EGLSyncKHR sync);
EGLint chrm_egl_dup_fence_fd(struct chrm_egl *egl, EGLSyncKHR sync);

#endif
