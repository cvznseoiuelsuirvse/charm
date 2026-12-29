#ifndef CHARM_RENDER_GL_GLES_H
#define CHARM_RENDER_GL_GLES_H

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <EGL/egl.h>

#include "render/types.h"
#include "output/output.h"
#include "render/b_allocator.h"

struct chrm_gles_framebuffer {
  struct chrm_gbm_buffer gbm;

  EGLImage image;
  GLuint texture;
  GLuint fbo;
};

struct chrm_gles_texture_rawbuf {
  struct chrm_rawbuf buf;

  GLuint texture;
  GLenum target;
  GLenum internal_format, format, type;
};

struct chrm_gles_texture_dmabuf {
  struct chrm_dmabuf buf;

  GLuint texture;
  GLenum target;

  EGLImage image;
};

struct chrm_gles {
	GLuint solid_program;
	GLuint tex_program;
	GLuint tex_ext_program;

	GLuint vbo;
	GLuint vao;
	struct {
		PFNGLEGLIMAGETARGETTEXTURE2DOESPROC 		      glEGLImageTargetTexture2DOES;
		PFNGLDEBUGMESSAGECONTROLKHRPROC 			        glDebugMessageControlKHR;
		PFNGLDEBUGMESSAGECALLBACKKHRPROC 			        glDebugMessageCallbackKHR;
	} proc;

	struct {
		int OES_EGL_image_external;
    int EXT_texture_format_BGRA8888;
	} ext_support;
};

int chrm_gles_init(struct chrm_gles *gl);
void chrm_gles_free(struct chrm_gles *gl);

int chrm_gles_gen_framebuffer(struct chrm_gles *gl, struct chrm_gles_framebuffer *fb);
void chrm_gles_del_framebuffer(struct chrm_gles *gl, struct chrm_gles_framebuffer *fb);

int chrm_gles_texture_from_dma(struct chrm_gles *gl, struct chrm_gles_texture_dmabuf *texture);
int chrm_gles_texture_from_raw(struct chrm_gles *gl, struct chrm_gles_texture_rawbuf *texture);
int chrm_gles_texture_rawbuf_damage(struct chrm_gles *gl, struct chrm_gles_texture_rawbuf *texture);

void chrm_gles_add_solid(struct chrm_gles *gl, struct chrm_output *output, struct chrm_quad *quad);
void chrm_gles_add_texture_dmabuf(struct chrm_gles *gl, struct chrm_output *output, struct chrm_quad *quad, struct chrm_gles_texture_dmabuf *texture);
void chrm_gles_add_texture_rawbuf(struct chrm_gles *gl, struct chrm_output *output, struct chrm_quad *quad, struct chrm_gles_texture_rawbuf *texture);

int chrm_gles_read_pixels(struct chrm_gles *gl, GLuint src_fbo,
                          uint32_t src_format, GLint dst_x, GLint dst_y,
                          GLsizei dst_w, GLsizei dst_h, GLint dst_stride,
                          void *dst);

#endif
