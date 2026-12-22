#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"

#include "wayland/display.h"
#include "compositor/seat.h"
#include "util/helpers.h"
#include "util/log.h"

#define EVENT_POINTER  1 << 0
#define EVENT_KEYBOARD 1 << 1

static void enter(struct chrm_wl_surface *surface, double mx, double my, int devs) {
  struct chrm_wl_connection *conn = surface->obj->conn;
  struct chrm_wl_pointer *ptr;

  int wl_pointer_serial = chrm_wl_serial();
  int wl_keyboard_serial = chrm_wl_serial();
  int wl_keyboard_modifiers_serial = chrm_wl_serial();

  struct chrm_wl_object *o = NULL;
  chrm_wl_objects_for_each(conn, o) {
    SWITCH_STR(o->iface->name)
      CASE_STR("wl_keyboard")
        if (devs & EVENT_KEYBOARD) {
          chrm_wl_array arr = {0};
          wl_keyboard_enter(conn, o->id, wl_keyboard_serial, surface->obj->id, &arr);
          wl_keyboard_modifiers(conn, o->id, wl_keyboard_modifiers_serial, 0, 0, 0, 0);
        }

      CASE_STR("wl_pointer")
        if (devs & EVENT_POINTER) {
          chrm_wl_fixed hotspot_x = chrm_wl_fixed_from_double(mx);
          chrm_wl_fixed hotspot_y = chrm_wl_fixed_from_double(my);

          ptr = o->data;
          ptr->serial = wl_pointer_serial;

          wl_pointer_enter(conn, o->id, wl_pointer_serial, surface->obj->id, hotspot_x, hotspot_y);
          if (o->version >= WL_POINTER_FRAME_SINCE)
            wl_pointer_frame(conn, o->id);
        }

    SWITCH_STR_END
    }
}

static void leave(struct chrm_wl_surface *surface, int devs) {
  struct chrm_wl_connection *conn = surface->obj->conn;

  int wl_keyboard_serial = chrm_wl_serial();
  int wl_pointer_serial = chrm_wl_serial();

  struct chrm_wl_object *o = NULL;
  chrm_wl_objects_for_each(conn, o) {
    SWITCH_STR(o->iface->name)
      CASE_STR("wl_keyboard")
        if (devs & EVENT_KEYBOARD) {
          wl_keyboard_leave(conn, o->id, wl_keyboard_serial, surface->obj->id);
        }
      CASE_STR("wl_pointer")
        if (devs & EVENT_POINTER) {
          wl_pointer_leave(conn, o->id, wl_pointer_serial, surface->obj->id);
          if (o->version >= WL_POINTER_FRAME_SINCE)
            wl_pointer_frame(conn, o->id);
        }
    SWITCH_STR_END
  }

}

static void motion(struct chrm_wl_surface *surface, double x, double y) {
  struct chrm_wl_connection *conn = surface->obj->conn;

  chrm_wl_fixed hotspot_x = chrm_wl_fixed_from_double(x);
  chrm_wl_fixed hotspot_y = chrm_wl_fixed_from_double(y);

  struct chrm_wl_object *o = NULL;
  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_pointer")) {
      wl_pointer_motion(conn, o->id, chrm_since_start_ms(), hotspot_x, hotspot_y);
      if (o->version >= WL_POINTER_FRAME_SINCE)
        wl_pointer_frame(conn, o->id);
    }
  }

  chrm_wl_connection_flush(conn);
}

static int on_surface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_surface *s = chrm_wl_self(conn, args)->data;

  if (seat->pointer_focus  == s) seat->pointer_focus  = NULL;
  if (seat->keyboard_focus == s) seat->keyboard_focus = NULL;
  return 0;
}

void chrm_seat_init(struct chrm_seat *seat) {
  *seat = (struct chrm_seat){0};
  seat->surface_listeners.destroy = on_surface_destroy;
  wl_surface_listen(&seat->surface_listeners, seat);
}


void chrm_seat_pointer_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface, double x, double y) {
  if (surface == seat->pointer_focus) {
    motion(surface, x, y);

  } else {
    if (seat->pointer_focus) leave(seat->pointer_focus, EVENT_POINTER);
    seat->pointer_focus = surface;
    if (surface) enter(surface, x, y, EVENT_POINTER);
  }
}

void chrm_seat_pointer_button(struct chrm_seat *seat, uint32_t button, int pressed) {
  if (!seat->pointer_focus) return;
  struct chrm_wl_connection *conn = seat->pointer_focus->obj->conn;

  int serial = chrm_wl_serial();

  struct chrm_wl_object *o = NULL;
  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_pointer")) {
      wl_pointer_button(conn, o->id, serial, chrm_since_start_ms(), button, pressed);
      wl_pointer_frame(conn, o->id);
    }
  }
  chrm_wl_connection_flush(conn);
}

void chrm_seat_pointer_scroll(struct chrm_seat *seat, double axis, double axis120,
                             enum wl_pointer_axis_source_enum axis_source,
                             enum wl_pointer_axis_enum axis_orient,
                             int axis_discrete) {
  if (!seat->pointer_focus) return;
  struct chrm_wl_connection *conn = seat->pointer_focus->obj->conn;

  struct chrm_wl_object *o;
  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_pointer")) {
      wl_pointer_axis_source(conn, o->id, axis_source);

      if (WL_POINTER_AXIS_DISCRETE_SINCE <= o->version &&
          o->version < WL_POINTER_AXIS_DISCRETE_DEPRECATED_SINCE) {
        wl_pointer_axis_discrete(conn, o->id, axis_orient, axis_discrete);

      } else if (o->version >= WL_POINTER_AXIS_VALUE120_SINCE) {
        if (o->version >= WL_POINTER_AXIS_RELATIVE_DIRECTION_SINCE)
          wl_pointer_axis_relative_direction(conn, o->id, axis_orient, WL_POINTER_AXIS_RELATIVE_DIRECTION_IDENTICAL);
        wl_pointer_axis_value120(conn, o->id, axis_orient, (chrm_wl_int)axis120);
      }

      wl_pointer_axis(conn, o->id, chrm_since_start_ms(), axis_orient, chrm_wl_fixed_from_double(axis));
      wl_pointer_frame(conn, o->id);
    }
  }
  chrm_wl_connection_flush(conn);
}

void chrm_seat_keyboard_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface) {
  if (surface == seat->keyboard_focus) return;

  if (seat->keyboard_focus) leave(seat->keyboard_focus, EVENT_KEYBOARD);
  seat->keyboard_focus = surface;
  if (surface) enter(surface, 0, 0, EVENT_KEYBOARD);
}

void chrm_seat_keyboard_key(struct chrm_seat *seat, int32_t key, int pressed, 
		xkb_mod_mask_t mods_depressed, xkb_mod_mask_t mods_latched, xkb_mod_mask_t mods_locked, 
		xkb_layout_index_t group, int send_mods) {

  if (!seat->keyboard_focus) return;
  struct chrm_wl_connection *conn = seat->keyboard_focus->obj->conn;

  int serial = chrm_wl_serial();
  int serial2 = chrm_wl_serial();
  
  struct chrm_wl_object *o = NULL;
  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_keyboard")) {
      wl_keyboard_key(conn, o->id, serial, chrm_since_start_ms(), 
                      key, pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);

      if (send_mods)
        wl_keyboard_modifiers(conn, o->id, serial2, mods_depressed, mods_latched, mods_locked, group);

    }
  }
  chrm_wl_connection_flush(conn);
}
