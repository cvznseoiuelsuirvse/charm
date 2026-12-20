#ifndef CHARM_RENDER_GL_GLES_H
#define CHARM_RENDER_GL_GLES_H

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "render/types.h"
#include "output/output.h"

struct chrm_gles_texture {
  GLuint texture;
  GLenum target;
  GLenum internal_format, format, type;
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

struct chrm_gles *chrm_gles_init();
void chrm_gles_free(struct chrm_gles *gl);

int chrm_gles_texture_from_dma(struct chrm_gles *gl, struct chrm_dmabuf *buf);
int chrm_gles_texture_from_raw(struct chrm_gles *gl, struct chrm_rawbuf *buf);
int chrm_gles_texture_damage(struct chrm_gles *gl, struct chrm_rawbuf *buf);
void chrm_gles_add_solid(struct chrm_gles *gl, struct chrm_output *output, struct chrm_renderer_quad *quad);
void chrm_gles_add_texture(struct chrm_gles *gl, struct chrm_output *output,
                        struct chrm_renderer_quad *quad,
                        struct chrm_gles_texture *texture);
int chrm_gles_gen_framebuffer(struct chrm_gles *gl, struct chrm_framebuffer *fb);
int chrm_gles_read_pixels(struct chrm_gles *gl, GLuint fbo,
                       uint32_t drm_format, GLint src_x, GLint src_y,
                       GLsizei src_w, GLsizei src_h, void *data);

#endif
