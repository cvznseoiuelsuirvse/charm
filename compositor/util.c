#include "render/types.h"
#include "wayland/impl/wayland.h"
#include "compositor/util.h"

double get_surface_scale(struct chrm_wl_surface *surface) {
  if (surface->fscale)
    return surface->fscale / 120.0f;

  return surface->active.scale;
}

void get_surface_raw_buf_size(struct chrm_wl_surface *surface, int32_t *width, int32_t *height) {
  if (surface->active.buffer->dma) {
    *width = surface->active.buffer->dma->params.width;
    *height = surface->active.buffer->dma->params.height;
  } else {
    *width = surface->active.buffer->shm->params.width;
    *height = surface->active.buffer->shm->params.height;
  }
}

void get_surface_logical_buf_size(struct chrm_wl_surface *surface, double *width, double *height) {
  double scale = get_surface_scale(surface);
  if (surface->active.buffer->dma) {
    *width = surface->active.buffer->dma->params.width / scale;
    *height = surface->active.buffer->dma->params.height / scale;
  } else {
    *width = surface->active.buffer->shm->params.width / scale;
    *height = surface->active.buffer->shm->params.height / scale;
  }
}
