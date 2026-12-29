#include <stdlib.h>
#include <string.h>

#include "wayland/types.h"

#include "wayland/display.h"
#include "wayland/impl/wayland.h"
#include "wayland/impl/xdg-shell.h"
#include "wayland/proto/wayland.h"
#include "wayland/proto/xdg-shell.h"
#include "wayland/util.h"

#include "util/mem.h"

void chrm_xdg_surface_state_apply(struct chrm_xdg_surface *surface) {
  struct chrm_xdg_surface_state *p = &surface->pending;
  struct chrm_xdg_surface_state *a = &surface->active;
  enum chrm_wl_surface_roles role = surface->surface->role;

  if (role == CHRM_WL_SURFACE_ROLE_XDG_POPUP ||
      role == CHRM_WL_SURFACE_ROLE_XDG_TOPLEVEL) {
    surface->init_pending = !surface->initialized;
    surface->initialized = 1;
  }

  if (p->commited & CHRM_XDG_SURFACE_STATE_GEO) {
    a->geo = p->geo;
  }

  p->commited = 0;
}

void chrm_xdg_toplevel_state_apply(struct chrm_xdg_toplevel *toplevel) {
  struct chrm_xdg_toplevel_state *p = &toplevel->pending;
  struct chrm_xdg_toplevel_state *a = &toplevel->active;

  if (p->commited & CHRM_XDG_TOPLEVEL_STATE_MAX_SIZE) {
    a->max_width = p->max_width;
    a->max_height = p->max_height;
  }
  if (p->commited & CHRM_XDG_TOPLEVEL_STATE_MIN_SIZE) {
    a->min_width = p->min_width;
    a->min_height = p->min_height;
  }

  p->commited = 0;
}

int xdg_wm_base_get_xdg_surface(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id xdg_surface_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(xdg_surface_id);

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface_o;
  CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface_o);

  struct chrm_wl_surface *wl_surface = wl_surface_o->data;

  struct chrm_xdg_surface *xdg_surface = chrm_malloc(sizeof(*xdg_surface));
  if (!xdg_surface) 
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_NO_MEMORY, "failed to calloc chrm_xdg_surface");


  chrm_wl_add_mutual(xdg_surface->surface, wl_surface, xdg_surface->surface->xdg_surface, xdg_surface);

  xdg_surface->obj =
      chrm_wl_object_add(conn, xdg_surface_id, self->version,
                      chrm_wl_interface_get("xdg_surface"), xdg_surface);

  xdg_surface->children = chrm_list_new();
  return 0;
}

int xdg_wm_base_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_object_del(conn, args[0].o);
  return 0;
}

int xdg_surface_ack_configure(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_surface *xs = self->data;

  chrm_wl_uint serial = args[1].u;

  if (!serial) {
    chrm_wl_error_set_and_return(self->id, XDG_SURFACE_ERROR_INVALID_SERIAL, "invalid serial");
    return -1;
  }
  
  xs->configures[CHRM_XDG_SURFACE_CONFIGURE_ACK_CONFIGURE] = serial;
  return 0;
}

int xdg_surface_destroy(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  chrm_wl_object_id xdg_surface_id = args[0].o;
  struct chrm_xdg_surface *surface = chrm_wl_object_get(conn, xdg_surface_id)->data;
  struct chrm_xdg_toplevel *toplevel = surface->xdg_toplevel;
  struct chrm_xdg_popup *popup = surface->xdg_popup;

  if (surface->children) {
    struct chrm_xdg_popup *popup;
    chrm_list_for_each(surface->children, popup) {
      chrm_unref(popup->parent); popup->parent = NULL;
      chrm_unref(popup);
    }
    chrm_list_destroy(surface->children);
    surface->children = NULL;
  }

  if (surface->surface) chrm_wl_unref_mutual(surface->surface->xdg_surface, surface->surface);

  if (toplevel) chrm_wl_unref_mutual(surface->xdg_toplevel->xdg_surface, surface->xdg_toplevel);
  if (popup)    chrm_wl_unref_mutual(surface->xdg_popup->xdg_surface, surface->xdg_popup);

  chrm_wl_object_del(conn, xdg_surface_id);
  return 0;
}

int xdg_surface_set_window_geometry(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_surface *surface = chrm_wl_self(conn, args)->data;

  chrm_wl_int x = args[1].i;
  chrm_wl_int y = args[2].i;
  chrm_wl_int width = args[3].i;
  chrm_wl_int height = args[4].i;

  surface->pending.geo.x = x;
  surface->pending.geo.y = y;
  surface->pending.geo.width = width;
  surface->pending.geo.height = height;

  surface->pending.commited |= CHRM_XDG_SURFACE_STATE_GEO;

  return 0;
}

int xdg_surface_get_toplevel(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id xdg_toplevel_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(xdg_toplevel_id);

  struct chrm_xdg_surface *xdg_surface = self->data;
  if (xdg_surface->surface->role)
    chrm_wl_error_set_and_return(self->id, XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED, "specified surface already has a role");

  xdg_surface->surface->role = CHRM_WL_SURFACE_ROLE_XDG_TOPLEVEL;

  struct chrm_xdg_toplevel *toplevel = chrm_malloc(sizeof(*toplevel));
  if (!toplevel)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate chrm_xdg_toplevel");

  chrm_wl_add_mutual(xdg_surface->xdg_toplevel, toplevel, xdg_surface->xdg_toplevel->xdg_surface, xdg_surface);
  toplevel->obj =
      chrm_wl_object_add(conn, xdg_toplevel_id, self->version,
                         chrm_wl_interface_get("xdg_toplevel"), toplevel);

  toplevel->children = chrm_list_new();

  return 0;
}

int xdg_toplevel_set_app_id(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  if (toplevel->app_id) free(toplevel->app_id);
  toplevel->app_id = strdup(args[1].s);
  return 0;
}

int xdg_toplevel_set_title(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  if (toplevel->title) free(toplevel->title);
  toplevel->title = strdup(args[1].s);
  return 0;
}

int xdg_toplevel_move(struct chrm_wl_connection *conn, chrm_wl_args args) { return 0; }

int xdg_toplevel_set_min_size(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;

  chrm_wl_int min_width = args[1].i;
  chrm_wl_int min_height = args[2].i;

  toplevel->pending.min_width = min_width;
  toplevel->pending.min_height = min_height;

  toplevel->pending.commited |= CHRM_XDG_TOPLEVEL_STATE_MIN_SIZE;
  return 0;
}

int xdg_toplevel_set_max_size(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;

  chrm_wl_int max_width = args[1].i;
  chrm_wl_int max_height = args[2].i;

  toplevel->pending.max_width = max_width;
  toplevel->pending.max_height = max_height;

  toplevel->pending.commited |= CHRM_XDG_TOPLEVEL_STATE_MAX_SIZE;
  return 0;
}

int xdg_toplevel_set_parent(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_toplevel *toplevel = self->data;
  struct chrm_xdg_toplevel *parent = toplevel->parent;

  chrm_wl_object_id xdg_toplevel_id = args[1].o;
  if (xdg_toplevel_id == self->id)
    chrm_wl_error_set_and_return(args[0].o, XDG_TOPLEVEL_ERROR_INVALID_PARENT,
                              "parent and child cannot be the same objects");

  if (!xdg_toplevel_id && parent) {
    struct chrm_xdg_toplevel *c;
    chrm_list_for_each(parent->children, c) {
      if (c == toplevel) {
        chrm_list_remove(parent->children, c);
        chrm_unref(c);
        break;
      }
    }
    chrm_unref(toplevel->parent);
    toplevel->parent = NULL;
    return 0;

  } else if (!xdg_toplevel_id && !parent) 
    return 0;
  
  struct chrm_wl_object *xdg_toplevel;
  CHRM_WL_CHECK_IF_REGISTERED(xdg_toplevel_id, xdg_toplevel);
  parent = xdg_toplevel->data;

  if (parent && !parent->xdg_surface->surface->mapped) return 0;
  
  toplevel->parent = parent;
  chrm_ref(parent);

  chrm_list_push(parent->children, toplevel, 0);
  chrm_ref(toplevel);
  return 0;
}

int xdg_toplevel_destroy(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_toplevel *toplevel = self->data;
  struct chrm_xdg_surface  *surface  = toplevel->xdg_surface;
  struct chrm_xdg_toplevel *parent   = toplevel->parent;

  if (parent) {
    chrm_unref(toplevel);
    chrm_list_remove(parent->children, toplevel);

    chrm_unref(toplevel->parent);
    toplevel->parent = NULL;
  }

  struct chrm_xdg_toplevel *c;
  chrm_list_for_each(toplevel->children, c) {
    c->parent = toplevel->parent;
    if (toplevel->parent) {
      chrm_ref(toplevel->parent);
      chrm_list_push(toplevel->parent->children, c, 0);
      // no need to ref a child because it already holds a ref from
      // xdg_toplevel.set_parent
    }
  }

  if (surface) surface->surface->role = 0;
  if (toplevel->title)  free(toplevel->title);
  if (toplevel->app_id) free(toplevel->app_id);

  if (surface) chrm_wl_unref_mutual(toplevel->xdg_surface->xdg_toplevel, toplevel->xdg_surface);

  chrm_list_destroy(toplevel->children);
  toplevel->children = NULL;

  chrm_wl_object_del(conn, self->id);
  return 0;
}


int xdg_wm_base_create_positioner(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  CHRM_WL_CHECK_IF_NOT_REGISTERED(args[1].n);

  struct chrm_xdg_positioner *p = chrm_malloc(sizeof(*p));
  if (!p) {
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_NO_MEMORY, "failed to calloc chrm_xdg_positioner");
    return -1;
  }

  p->obj = chrm_wl_object_add(conn, args[1].n, self->version, chrm_wl_interface_get("xdg_positioner"), p);
  return 0;
}

int xdg_positioner_set_size(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->width = args[1].i;
  p->height = args[2].i;
  return 0;
}

int xdg_positioner_set_offset(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->x = args[1].i;
  p->y = args[2].i;
  return 0;
}

int xdg_positioner_set_gravity(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->gravity = args[1].e;
  return 0;
}

int xdg_positioner_set_constraint_adjustment(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->constraint_adjustment = args[1].e;
  return 0;
}

int xdg_positioner_set_anchor(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->anchor =  args[1].e;
  return 0;
}

int xdg_positioner_set_anchor_rect(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_xdg_positioner *p = chrm_wl_self(conn, args)->data;
  p->anchor_rect.x =       args[1].i;
  p->anchor_rect.y =       args[2].i;
  p->anchor_rect.width =   args[3].i;
  p->anchor_rect.height =  args[4].i;
  return 0;
}

int xdg_positioner_destroy(struct chrm_wl_connection *conn, union chrm_wl_arg *args) { CHRM_WL_DESTRUCTOR(conn, args); }

int xdg_surface_get_popup(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_surface *surface = self->data;

  chrm_wl_new_id xdg_popup_id      = args[1].n;
  chrm_wl_new_id xdg_surface_id    = args[2].o;
  chrm_wl_new_id xdg_positioner_id = args[3].o;

  struct chrm_wl_object *xdg_surface = NULL;
  struct chrm_wl_object *xdg_positioner;

  CHRM_WL_CHECK_IF_NOT_REGISTERED(xdg_popup_id);

  if (xdg_surface_id) {
    CHRM_WL_CHECK_IF_REGISTERED(xdg_surface_id, xdg_surface);
  }

  CHRM_WL_CHECK_IF_REGISTERED(xdg_positioner_id, xdg_positioner);

  
  if (surface->surface->role)
    chrm_wl_error_set_and_return(self->id,
                                 XDG_SURFACE_ERROR_ALREADY_CONSTRUCTED,
                                 "specified surface already has a role (%s)",
                                 role_to_string(surface->surface->role));

  surface->surface->role = CHRM_WL_SURFACE_ROLE_XDG_POPUP;

  struct chrm_xdg_positioner *positioner = xdg_positioner->data;
  struct chrm_xdg_surface *parent = xdg_surface ? xdg_surface->data : NULL;

  struct chrm_xdg_popup *popup = chrm_malloc(sizeof(*popup));
  if (!popup)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate chrm_xdg_popup");

  if (parent) {
    chrm_list_push(parent->children, popup, 0);
    chrm_ref(popup);

    popup->parent = parent->surface;
    chrm_ref(parent);
  }

  chrm_wl_add_mutual(surface->xdg_popup, popup, surface->xdg_popup->xdg_surface, surface);

  popup->positioner = positioner;
  chrm_ref(positioner);

  popup->obj = chrm_wl_object_add(conn, xdg_popup_id, self->version, chrm_wl_interface_get("xdg_popup"), popup);

  return 0;
}

int xdg_popup_grab(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_popup *popup = self->data;

  if (popup->xdg_surface->initialized)
    chrm_wl_error_set_and_return(self->id, XDG_POPUP_ERROR_INVALID_GRAB, "grab after initial commit");

  chrm_wl_object_id wl_seat_id = args[1].o;
  struct chrm_wl_object *wl_seat;
  CHRM_WL_CHECK_IF_REGISTERED(wl_seat_id, wl_seat);

  chrm_wl_uint serial = args[2].i;

  struct chrm_wl_seat *seat = wl_seat->data;

  struct chrm_wl_pointer *pointer = seat->wl_pointer;
  struct chrm_wl_keyboard *keyboard = seat->wl_keyboard;

  int valid_ptr_serial = pointer && pointer->serials[CHRM_WL_POINTER_SERIAL_BUTTON] == serial;
  int valid_kbd_serial = keyboard && keyboard->serials[CHRM_WL_KEYBOARD_SERIAL_KEY] == serial;
  int valid_serial = valid_ptr_serial || valid_kbd_serial;

  if (!valid_serial)
    xdg_popup_popup_done(conn, self->id);
  else
    popup->grab = 1;

  return 0;
}

int xdg_popup_reposition(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_popup *popup = self->data;

  chrm_wl_object_id xdg_positioner_id = args[1].o;

  struct chrm_wl_object *xdg_positioner;
  CHRM_WL_CHECK_IF_REGISTERED(xdg_positioner_id, xdg_positioner);

  struct chrm_xdg_positioner *positioner = xdg_positioner->data;
  if (popup->positioner) chrm_unref(popup->positioner);

  popup->positioner = positioner;
  chrm_ref(popup->positioner);

  return 0;
}


int xdg_popup_destroy(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_popup *popup = self->data;
  struct chrm_xdg_surface *parent = popup->parent && popup->parent->xdg_surface ? popup->parent->xdg_surface: NULL;
  struct chrm_xdg_positioner *positioner = popup->positioner;

  if (parent) {
    chrm_list_remove(parent->children, popup);
    chrm_unref(popup);

    popup->parent = NULL;
    chrm_unref(parent);
  }

  if (positioner) {
    chrm_unref(positioner);
    popup->positioner = NULL;
  }

  popup->xdg_surface->surface->role = 0;
  chrm_wl_unref_mutual(popup->xdg_surface->xdg_popup, popup->xdg_surface);

  popup->x = 0;
  popup->y = 0;

  chrm_wl_object_del(conn, args[0].o);
  return 0;
}
