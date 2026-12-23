#include <string.h>
#include <assert.h>

#include "wayland/types.h"
#include "wayland/server.h"
#include "wayland/display.h"

#include "wayland/proto/pointer-constraints-unstable-v1.h"
#include "wayland/impl/pointer-constraints-unstable-v1.h"
#include "wayland/impl/wayland.h"

#include "util/mem.h"
#include "util/log.h"

void cpy_first_region(struct chrm_wl_object *wl_region,
                      struct chrm_wl_surface *surface,
                      struct chrm_wl_region_rect *rect) {
  struct chrm_wl_region_rect *first;
  struct chrm_wl_surface_state *a = &surface->active;

  if (wl_region) {
    chrm_log(CHRM_LOG_DEBUG, "copying from region");
    struct chrm_wl_region *region = wl_region->data;
    first = chrm_list_get(region->rects, 0);
  } else if (a->input_count == 1) {
    chrm_log(CHRM_LOG_DEBUG, "copying from input region");
    first = &a->input[0];
  } else {
    struct chrm_wl_region_rect r = {
      .x = 0, 
      .y = 0, 
      .width = surface->width, 
      .height = surface->height
    };
    chrm_log(CHRM_LOG_DEBUG, "copying from surface dims (%d:%d %dx%d)", r.x, r.y, r.width, r.height);
    memcpy(rect, &r, sizeof(*rect));
    return;
  };

  assert(first);
  memcpy(rect, first, sizeof(*rect));
}

void chrm_zwp_locked_pointer_v1_state_apply(struct chrm_zwp_locked_pointer_v1 *pointer) {
  struct chrm_zwp_locked_pointer_v1_state *p = &pointer->pending;
  struct chrm_zwp_locked_pointer_v1_state *a = &pointer->active;

  if (p->commited & CHRM_ZWP_LOCKED_POINTER_V1_STATE_REGION) {
    memcpy(&a->region, &p->region, sizeof(a->region));
  }

  if (p->commited & CHRM_ZWP_LOCKED_POINTER_V1_STATE_HINT) {
    a->hint_x = p->hint_x;
    a->hint_y = p->hint_y;
  }

  p->commited = 0;
}

void chrm_zwp_confined_pointer_v1_state_apply(struct chrm_zwp_confined_pointer_v1 *pointer) {
  struct chrm_zwp_confined_pointer_v1_state *p = &pointer->pending;
  struct chrm_zwp_confined_pointer_v1_state *a = &pointer->active;

  if (p->commited & CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION) {
    memcpy(&a->region, &p->region, sizeof(a->region));
  }

  p->commited = 0;
}

int zwp_pointer_constraints_v1_lock_pointer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  chrm_wl_new_id locked_pointer_id  = args[1].n;
  chrm_wl_object_id wl_surface_id     = args[2].o;
  chrm_wl_object_id wl_pointer_id     = args[3].o;
  chrm_wl_object_id wl_region_id      = args[4].o;
  enum zwp_pointer_constraints_v1_lifetime_enum lifetime = args[5].e;

  CHRM_WL_CHECK_IF_NOT_REGISTERED(locked_pointer_id);
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);
  struct chrm_wl_object *wl_pointer;
  CHRM_WL_CHECK_IF_REGISTERED(wl_pointer_id, wl_pointer);

  struct chrm_wl_object *wl_region = NULL;
  if (wl_region_id) {
    CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, wl_region);
  }

  struct chrm_zwp_locked_pointer_v1 *locked_pointer = chrm_malloc(sizeof(*locked_pointer));
  if (!locked_pointer)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate zwp_locked_pointer_v1");

  struct chrm_wl_surface *surface = wl_surface->data;

  locked_pointer->wl_pointer = wl_pointer->data;
  chrm_ref(locked_pointer->wl_pointer);
  locked_pointer->wl_pointer->zwp_locked_pointer_v1 = locked_pointer;
  chrm_ref(locked_pointer);

  locked_pointer->wl_surface = surface;
  chrm_ref(surface);
  locked_pointer->wl_surface->zwp_locked_pointer_v1 = locked_pointer;
  chrm_ref(locked_pointer);

  cpy_first_region(wl_region, surface, &locked_pointer->pending.region);
  locked_pointer->pending.commited |= CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION;

  locked_pointer->lifeteime = lifetime;

  locked_pointer->obj = chrm_wl_object_add(conn, locked_pointer_id, self->id,
                     chrm_wl_interface_get("zwp_locked_pointer_v1"),
                     locked_pointer);

  return 0;
}

int zwp_locked_pointer_v1_set_cursor_position_hint(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwp_locked_pointer_v1 *locked_pointer = self->data;
  chrm_wl_fixed hint_x = args[1].f;
  chrm_wl_fixed hint_y = args[2].f;
  locked_pointer->pending.hint_x = hint_x;
  locked_pointer->pending.hint_y = hint_y;
  locked_pointer->pending.commited |= CHRM_ZWP_LOCKED_POINTER_V1_STATE_HINT;

  return 0;
}

int zwp_locked_pointer_v1_set_region(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwp_locked_pointer_v1 *locked_pointer = self->data;
  struct chrm_wl_surface *surface = locked_pointer->wl_surface;
  
  chrm_wl_object_id wl_region_id = args[1].o;
  struct chrm_wl_object *wl_region;
  CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, wl_region);

  cpy_first_region(wl_region, surface, &locked_pointer->pending.region);
  locked_pointer->pending.commited |= CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION;

  return 0;
}

int zwp_pointer_constraints_v1_confine_pointer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  chrm_wl_new_id confined_pointer_id  = args[1].n;
  chrm_wl_object_id wl_surface_id     = args[2].o;
  chrm_wl_object_id wl_pointer_id     = args[3].o;
  chrm_wl_object_id wl_region_id      = args[4].o;
  enum zwp_pointer_constraints_v1_lifetime_enum lifetime = args[5].e;

  CHRM_WL_CHECK_IF_NOT_REGISTERED(confined_pointer_id);
  struct chrm_wl_object *wl_surface;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);
  struct chrm_wl_object *wl_pointer;
  CHRM_WL_CHECK_IF_REGISTERED(wl_pointer_id, wl_pointer);

  struct chrm_wl_object *wl_region = NULL;
  if (wl_region_id) {
    CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, wl_region);
  }

  struct chrm_zwp_confined_pointer_v1 *confined_pointer = chrm_malloc(sizeof(*confined_pointer));
  if (!confined_pointer)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate zwp_confined_pointer_v1");

  struct chrm_wl_surface *surface = wl_surface->data;

  confined_pointer->wl_pointer = wl_pointer->data;
  chrm_ref(confined_pointer->wl_pointer);
  confined_pointer->wl_pointer->zwp_confined_pointer_v1 = confined_pointer;
  chrm_ref(confined_pointer);

  confined_pointer->wl_surface = wl_surface->data;
  chrm_ref(confined_pointer->wl_surface);
  confined_pointer->wl_surface->zwp_confined_pointer_v1 = confined_pointer;
  chrm_ref(confined_pointer);

  cpy_first_region(wl_region, surface, &confined_pointer->pending.region);
  confined_pointer->pending.commited |= CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION;

  confined_pointer->lifeteime = lifetime;

  confined_pointer->obj = chrm_wl_object_add(conn, confined_pointer_id, self->id,
                     chrm_wl_interface_get("zwp_confined_pointer_v1"),
                     confined_pointer);

  return 0;
}

int zwp_confined_pointer_v1_set_region(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwp_confined_pointer_v1 *confined_pointer = self->data;
  struct chrm_wl_surface *surface = confined_pointer->wl_surface;
  
  chrm_wl_object_id wl_region_id = args[1].o;
  struct chrm_wl_object *wl_region;
  CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, wl_region);

  cpy_first_region(wl_region, surface, &confined_pointer->pending.region);
  confined_pointer->pending.commited |= CHRM_ZWP_CONFINED_POINTER_V1_STATE_REGION;

  return 0;
}

int zwp_confined_pointer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwp_confined_pointer_v1 *confined_pointer = self->data;
  
  if (confined_pointer->wl_pointer) {
    chrm_unref(confined_pointer->wl_pointer->zwp_confined_pointer_v1);
    confined_pointer->wl_pointer->zwp_confined_pointer_v1 = NULL;
    chrm_unref(confined_pointer->wl_pointer);
  }
  
  if (confined_pointer->wl_surface) {
    chrm_unref(confined_pointer->wl_surface->zwp_confined_pointer_v1);
    confined_pointer->wl_surface->zwp_confined_pointer_v1 = NULL;
    chrm_unref(confined_pointer->wl_surface);
  }

  chrm_wl_object_del(conn, self->id);

  return 0;
}

int zwp_locked_pointer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwp_locked_pointer_v1 *locked_pointer = self->data;
  
  if (locked_pointer->wl_pointer) {
    chrm_unref(locked_pointer->wl_pointer->zwp_locked_pointer_v1);
    locked_pointer->wl_pointer->zwp_locked_pointer_v1 = NULL;
    chrm_unref(locked_pointer->wl_pointer);
  }
  
  if (locked_pointer->wl_surface) {
    chrm_unref(locked_pointer->wl_surface->zwp_locked_pointer_v1);
    locked_pointer->wl_surface->zwp_locked_pointer_v1 = NULL;
    chrm_unref(locked_pointer->wl_surface);
  }

  chrm_wl_object_del(conn, self->id);

  return 0;
}
