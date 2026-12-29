#ifndef CHARM_RENDER_GL_EGL_H
#define CHARM_RENDER_GL_EGL_H

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include "render/gl/gles.h"

struct chrm_egl {
	EGLDisplay  display; 
	EGLContext  context;

  struct chrm_gles gles;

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

#endif
