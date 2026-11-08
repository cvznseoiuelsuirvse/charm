#ifndef CUTS_RENDER_GL_GLES_H
#define CUTS_RENDER_GL_GLES_H

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "render/types.h"
#include "output/output.h"

struct c_gles_texture {
  GLuint texture;
  GLenum target;
  GLenum internal_format, format, type;
};

struct c_gles {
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

struct c_gles *c_gles_init();
void c_gles_free(struct c_gles *gl);

int c_gles_texture_from_dma(struct c_gles *gl, struct c_dmabuf *buf);
int c_gles_texture_from_raw(struct c_gles *gl, struct c_rawbuf *buf);
int c_gles_texture_damage(struct c_gles *gl, struct c_rawbuf *buf);
void c_gles_add_solid(struct c_gles *gl, struct c_output *output, struct c_renderer_quad *quad);
void c_gles_add_texture(struct c_gles *gl, struct c_output *output,
                        struct c_renderer_quad *quad,
                        struct c_gles_texture *texture);
int c_gles_gen_framebuffer(struct c_gles *gl, struct c_framebuffer *fb);
int c_gles_read_pixels(struct c_gles *gl, GLuint fbo,
                       uint32_t drm_format, GLint src_x, GLint src_y,
                       GLsizei src_w, GLsizei src_h, void *data);

#endif
