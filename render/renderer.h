#ifndef CHARM_RENDER_RENDER_H
#define CHARM_RENDER_RENDER_H

#include <stdint.h>
#include <gbm.h>

#include "output/output.h"
#include "render/types.h"

struct chrm_renderer {
  int drm_fd;

	struct chrm_egl *egl;
	struct chrm_gles *gl;

	struct chrm_format *formats;
	size_t format_table_entries;
  int format_table_fd;
};

struct chrm_renderer *chrm_renderer_init(struct chrm_output_manager *mgr);
void chrm_renderer_free(struct chrm_renderer *renderer);
int chrm_renderer_create_format_table(struct chrm_renderer *renderer);

void chrm_renderer_begin(struct chrm_renderer *renderer, struct chrm_output *output);
int chrm_renderer_draw(struct chrm_renderer *render, struct chrm_output *output, struct chrm_renderer_quad *quad);
int chrm_renderer_commit(struct chrm_renderer *render, struct chrm_output *output);
#endif
