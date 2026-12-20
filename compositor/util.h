#ifndef CHARM_COMPOSITOR_UTIL_H
#define CHARM_COMPOSITOR_UTIL_H

#include <stdint.h>

struct chrm_wl_surface;

double get_surface_scale(struct chrm_wl_surface *surface);
void get_surface_raw_buf_size(struct chrm_wl_surface *surface, int32_t *width, int32_t *height);
void get_surface_logical_buf_size(struct chrm_wl_surface *surface, double *width, double *height);

#endif
