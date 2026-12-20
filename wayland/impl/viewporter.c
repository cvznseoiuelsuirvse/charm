#include "wayland/proto/viewporter.h"
#include "wayland/impl/wayland.h"
#include "wayland/impl/viewporter.h"
#include "wayland/server.h"

#include "wayland/display.h"
#include "render/types.h"
#include "util/mem.h"

int chrm_wp_viewport_state_apply(struct chrm_wp_viewport *vp) {
  struct chrm_wp_viewport_state *p = &vp->pending;
  struct chrm_wp_viewport_state *a = &vp->active;

  if (p->commited & CHRM_WP_VIEWPORT_STATE_SRC) { 
    struct chrm_wl_surface *surface = vp->surface;
    if (surface->pending.buffer) {
      chrm_wl_int width, height;
      if (surface->pending.buffer->dma) {
        width = surface->pending.buffer->dma->width;
        height = surface->pending.buffer->dma->height;
      } else {
        width = surface->pending.buffer->shm->width;
        height = surface->pending.buffer->shm->height;
      }

      if (vp->pending.src.x + vp->pending.src.width > width || vp->pending.src.y + vp->pending.src.height > height)
        chrm_wl_error_set_and_return(
            vp->obj->id, WP_VIEWPORT_ERROR_OUT_OF_BUFFER,
            "viewport source rect exceeds wl_surface's buffer");
    }

    a->src = p->src;
    p->commited &= ~CHRM_WP_VIEWPORT_STATE_SRC;
  }

  if (p->commited & CHRM_WP_VIEWPORT_STATE_DST) { 
    a->dst = p->dst;    
    p->commited &= ~CHRM_WP_VIEWPORT_STATE_DST;
  }

  return 0;
}

int wp_viewporter_get_viewport(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wp_viewport_id = args[1].n;
  struct chrm_wl_object *wp_viewport;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wp_viewport_id, wp_viewport)

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);


  struct chrm_wl_surface *surface = wl_surface->data;
  if (surface->viewport) {
    chrm_wl_error_set_and_return(self->id, WP_VIEWPORTER_ERROR_VIEWPORT_EXISTS,
                              "surface#%d already has a viewport",
                              wl_surface_id);
  }

  struct chrm_wp_viewport *viewport = chrm_malloc(sizeof(*viewport));

  viewport->surface = surface;
  chrm_ref(surface);
  surface->viewport = viewport;
  chrm_ref(viewport);

  viewport->obj = chrm_wl_object_add(conn, wp_viewport_id, self->version, chrm_wl_interface_get("wp_viewport"), viewport);
  return 0;
}

int wp_viewporter_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }


int wp_viewport_set_source(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *wp_viewport = chrm_wl_self(conn, args); 
  struct chrm_wp_viewport *viewport = wp_viewport->data;
  struct chrm_wl_surface *surface = viewport->surface;

  if (!surface) {
    chrm_wl_error_set_and_return(wp_viewport->id, WP_VIEWPORT_ERROR_NO_SURFACE, "associated wl_surface was already destroyed");
  }

  double x      = chrm_wl_fixed_to_double(args[1].f);
  double y      = chrm_wl_fixed_to_double(args[2].f);
  double width  = chrm_wl_fixed_to_double(args[3].f);
  double height = chrm_wl_fixed_to_double(args[4].f);

  if (x == -1 && y == -1 && width == -1 && height == -1) {
    goto out;
  } else if (x < 0 || y < 0) {
    chrm_wl_error_set_and_return(wp_viewport->id, WP_VIEWPORT_ERROR_BAD_SIZE, "x or y are negative");

  } else if (width <= 0 || height <= 0) {
    chrm_wl_error_set_and_return(wp_viewport->id, WP_VIEWPORT_ERROR_BAD_VALUE, "width or height are equal or less than 0");
  }

out:
  viewport->pending.src.x = x;
  viewport->pending.src.y = y;
  viewport->pending.src.width = width;
  viewport->pending.src.height = height;

  viewport->pending.commited |= CHRM_WP_VIEWPORT_STATE_SRC;
  return 0;
}

int wp_viewport_set_destination(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *wp_viewport = chrm_wl_self(conn, args); 
  struct chrm_wp_viewport *viewport = wp_viewport->data;
  struct chrm_wl_surface *surface = viewport->surface;

  if (!surface) {
    chrm_wl_error_set_and_return(wp_viewport->id, WP_VIEWPORT_ERROR_NO_SURFACE, "associated wl_surface was already destroyed");
  }

  chrm_wl_int width  = args[1].i;
  chrm_wl_int height = args[2].i;

  if (width == -1 && height == -1) {
    goto out;
  } else if (width <= 0 || height <= 0) {
    chrm_wl_error_set_and_return(wp_viewport->id, WP_VIEWPORT_ERROR_BAD_VALUE, "width or height are equal or less than 0");
  }

out:
  viewport->pending.dst.width = width;
  viewport->pending.dst.height = height;
  viewport->pending.commited |= CHRM_WP_VIEWPORT_STATE_DST;

  return 0;
}


int wp_viewport_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *wp_viewport = chrm_wl_self(conn, args); 
  struct chrm_wp_viewport *viewport = wp_viewport->data;
  struct chrm_wl_surface *surface = viewport->surface;

  if (surface) {
    surface->viewport = NULL;
    chrm_unref(viewport);
    chrm_unref(surface);
  }

  viewport->surface = NULL;

  CHRM_WL_DESTRUCTOR(conn, args);
}
