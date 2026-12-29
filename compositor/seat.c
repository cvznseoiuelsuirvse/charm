#include <stdlib.h>

#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"

#include "compositor/seat.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/helpers.h"

#define EVENT_POINTER  1 << 0
#define EVENT_KEYBOARD 1 << 1

static void enter_pointer_single(struct chrm_wl_object *obj,
                         struct chrm_wl_surface *surface, double mx, double my, int serial) {
  struct chrm_wl_pointer *ptr = obj->data;
  ptr->serials[CHRM_WL_POINTER_SERIAL_ENTER] = serial;
  ptr->seat->last_serial = serial;

  chrm_wl_fixed hotspot_x = chrm_wl_fixed_from_double(mx);
  chrm_wl_fixed hotspot_y = chrm_wl_fixed_from_double(my);

  wl_pointer_enter(obj->conn, obj->id, serial, surface->obj->id, hotspot_x, hotspot_y);
  if (obj->version >= WL_POINTER_FRAME_SINCE)
    wl_pointer_frame(obj->conn, obj->id);
}

static void enter_keyboard_single(struct chrm_wl_object *obj,
                                  struct chrm_wl_surface *surface,
                                  int serials[2], xkb_mod_mask_t mods_depressed,
                                  xkb_mod_mask_t mods_latched,
                                  xkb_mod_mask_t mods_locked,
                                  xkb_layout_index_t group) {
  struct chrm_wl_keyboard *kbd = obj->data;

  chrm_wl_array arr = {0};
  wl_keyboard_enter(obj->conn, obj->id, serials[0], surface->obj->id, &arr);
  wl_keyboard_modifiers(obj->conn, obj->id, serials[1],
                        mods_depressed,
                        mods_latched,
                        mods_locked, group);
  kbd->serials[CHRM_WL_KEYBOARD_SERIAL_ENTER]     = serials[0];
  kbd->serials[CHRM_WL_KEYBOARD_SERIAL_MODIFIERS] = serials[1];
  kbd->seat->last_serial = serials[1];
}

static void enter(struct chrm_seat *seat, double mx, double my, int devs) {
  struct chrm_wl_surface *surface;
  struct chrm_wl_connection *conn;

  int wl_pointer_serial = chrm_wl_serial();
  int wl_keyboard_serials[2] = {chrm_wl_serial(), chrm_wl_serial()};

  struct chrm_wl_object *o;
  if (devs & EVENT_POINTER) {
    surface = seat->pointer_focus;
    conn = surface->obj->conn;

    seat->ptr_state.x = mx;
    seat->ptr_state.y = my;

    chrm_list_for_each(seat->pointers, o) {
      if (o->conn == conn) enter_pointer_single(o, surface, mx, my, wl_pointer_serial);
    }
  }

  if (devs & EVENT_KEYBOARD) {
    surface = seat->keyboard_focus;
    conn = surface->obj->conn;

    chrm_list_for_each(seat->keyboards, o) {
      if (o->conn == conn)
        enter_keyboard_single(o, surface, wl_keyboard_serials,
                              seat->kb_state.mods_depressed,
                              seat->kb_state.mods_latched,
                              seat->kb_state.mods_locked, seat->kb_state.group);
    }
  }
}

static void leave(struct chrm_seat *seat, int devs) {
  struct chrm_wl_surface *surface;
  struct chrm_wl_connection *conn;

  int wl_keyboard_serial = chrm_wl_serial();
  int wl_pointer_serial = chrm_wl_serial();

  struct chrm_wl_object *o;
  if (devs & EVENT_POINTER) {
    surface = seat->pointer_focus;
    conn = surface->obj->conn;

    chrm_list_for_each(seat->pointers, o) {
      struct chrm_wl_pointer *ptr = o->data;
      ptr->serials[CHRM_WL_POINTER_SERIAL_LEAVE] = wl_pointer_serial;

      if (conn == o->conn) {
        wl_pointer_leave(conn, o->id, wl_pointer_serial, surface->obj->id);
        if (o->version >= WL_POINTER_FRAME_SINCE)
          wl_pointer_frame(conn, o->id);
        ptr->seat->last_serial = wl_pointer_serial;
      }
    }
  }

  if (devs & EVENT_KEYBOARD) {
    surface = seat->keyboard_focus;
    conn = surface->obj->conn;

    chrm_list_for_each(seat->keyboards, o) {
      struct chrm_wl_keyboard *kbd = o->data;
      kbd->serials[CHRM_WL_KEYBOARD_SERIAL_LEAVE] = wl_keyboard_serial;

      if (conn == o->conn) {
        wl_keyboard_leave(conn, o->id, wl_keyboard_serial, surface->obj->id);
        kbd->seat->last_serial = wl_keyboard_serial;
      }
    }
  }

}

static void motion(struct chrm_seat *seat, double x, double y) {
  struct chrm_wl_surface *surface = seat->pointer_focus;

  seat->ptr_state.x = x;
  seat->ptr_state.y = y;

  chrm_wl_fixed hotspot_x = chrm_wl_fixed_from_double(x);
  chrm_wl_fixed hotspot_y = chrm_wl_fixed_from_double(y);

  struct chrm_wl_object *o;
  chrm_list_for_each(seat->pointers, o) {
    if (surface->obj->conn == o->conn) {
      wl_pointer_motion(o->conn, o->id, chrm_since_start_ms(), hotspot_x, hotspot_y);
      if (o->version >= WL_POINTER_FRAME_SINCE)
        wl_pointer_frame(o->conn, o->id);
    }
  }

  chrm_wl_connection_flush(surface->obj->conn);
}

static void press(struct chrm_seat *seat, int32_t key, int pressed, 
		xkb_mod_mask_t mods_depressed, xkb_mod_mask_t mods_latched, xkb_mod_mask_t mods_locked, 
		xkb_layout_index_t group, int send_mods) {

  struct chrm_wl_connection *conn = seat->keyboard_focus->obj->conn;

  int serial = chrm_wl_serial();
  int serial2 = chrm_wl_serial();
  
  struct chrm_wl_object *o;
  chrm_list_for_each(seat->keyboards, o) {
    if (o->conn == conn) {
      struct chrm_wl_keyboard *kbd = o->data;
      kbd->serials[CHRM_WL_KEYBOARD_SERIAL_KEY]       = serial;
      kbd->serials[CHRM_WL_KEYBOARD_SERIAL_MODIFIERS] = serial2;

      wl_keyboard_key(conn, o->id, serial, chrm_since_start_ms(), 
                      key, pressed ? WL_KEYBOARD_KEY_STATE_PRESSED : WL_KEYBOARD_KEY_STATE_RELEASED);
      kbd->seat->last_serial = serial;

      if (send_mods) {
        wl_keyboard_modifiers(conn, o->id, serial2, mods_depressed, mods_latched, mods_locked, group);
        kbd->seat->last_serial = serial2;
      }

    }
  }
  
  seat->kb_state.key = key;
  seat->kb_state.pressed = 1;
  seat->kb_state.mods_depressed = mods_depressed;
  seat->kb_state.mods_latched = mods_latched;
  seat->kb_state.mods_locked = mods_locked;
  seat->kb_state.group = group;

  chrm_wl_connection_flush(conn);
}

static int on_wl_seat_get_pointer(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_object *wl_pointer = chrm_wl_object_get(conn, args[1].n);
  chrm_list_push(seat->pointers, wl_pointer, 0);

  if (seat->pointer_focus && seat->pointer_focus->obj->conn == conn)
    enter_pointer_single(wl_pointer, seat->pointer_focus, seat->ptr_state.x, seat->ptr_state.y, chrm_wl_serial());

  return 0;
}

static int on_wl_seat_get_keyboard(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_object *wl_keyboard = chrm_wl_object_get(conn, args[1].n);
  chrm_list_push(seat->keyboards, wl_keyboard, 0);

  int serials[2] = {chrm_wl_serial(), chrm_wl_serial()};
  if (seat->keyboard_focus && seat->keyboard_focus->obj->conn == conn)
    enter_keyboard_single(wl_keyboard, seat->keyboard_focus, serials,
                          seat->kb_state.mods_depressed,
                          seat->kb_state.mods_latched,
                          seat->kb_state.mods_locked, seat->kb_state.group);

  return 0;
}

static int on_wl_pointer_release(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  if (seat->pointer_focus && seat->pointer_focus->obj->conn == conn)
    seat->pointer_focus = NULL;

  chrm_list_remove(seat->pointers, self);
  return 0;
}

static int on_wl_keyboard_release(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  if (seat->keyboard_focus && seat->keyboard_focus->obj->conn == conn)
    seat->keyboard_focus = NULL;

  chrm_list_remove(seat->keyboards, self);
  return 0;
}

static int on_wl_surface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_seat *seat = userdata;
  struct chrm_wl_surface *s = chrm_wl_self(conn, args)->data;

  if (seat->pointer_focus  == s) seat->pointer_focus  = NULL;
  if (seat->keyboard_focus == s) seat->keyboard_focus = NULL;
  return 0;
}

struct chrm_seat *chrm_seat_init() {
  struct chrm_seat *seat = calloc(1, sizeof(*seat));
  if (!seat) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocated chrm_seat");
    return NULL;
  }

  seat->wl_seat.get_pointer = on_wl_seat_get_pointer;
  seat->wl_seat.get_keyboard = on_wl_seat_get_keyboard;
  wl_seat_listen(&seat->wl_seat, seat);

  seat->wl_pointer.release = on_wl_pointer_release;;
  wl_pointer_listen(&seat->wl_pointer, seat);

  seat->wl_keyboard.release = on_wl_keyboard_release;
  wl_keyboard_listen(&seat->wl_keyboard, seat);

  seat->wl_surface.destroy = on_wl_surface_destroy;
  wl_surface_listen(&seat->wl_surface, seat);

  seat->pointers = chrm_list_new();
  seat->keyboards = chrm_list_new();

  return seat;
}

void chrm_seat_free(struct chrm_seat *seat) { 
  chrm_list_destroy(seat->keyboards);
  chrm_list_destroy(seat->pointers);
  chrm_unref(seat); 
}

void chrm_seat_pointer_focus(struct chrm_seat *seat, struct chrm_wl_surface *surface, double x, double y) {
  if (surface == seat->pointer_focus) {
    motion(seat, x, y);

  } else {
    if (seat->pointer_focus) leave(seat, EVENT_POINTER);

    seat->pointer_focus = surface;
    if (surface) enter(seat, x, y, EVENT_POINTER);
  }
}

void chrm_seat_pointer_relative_motion(struct chrm_seat *seat, double dx,
                                       double dy, double dx_unaccel,
                                       double dy_unaccel) {
  if (!seat->pointer_focus) return;

  chrm_wl_fixed fixed_dx = chrm_wl_fixed_from_double(dx);
  chrm_wl_fixed fixed_dy = chrm_wl_fixed_from_double(dy);
  chrm_wl_fixed fixed_dx_unaccel = chrm_wl_fixed_from_double(dx_unaccel);
  chrm_wl_fixed fixed_dy_unaccel = chrm_wl_fixed_from_double(dy_unaccel);

  int64_t now = now_us();
  int32_t now_hi = (now & 0xFFFFFFFF) >> 32;
  int32_t now_lo = now & 0xFFFFFFFF;

  struct chrm_wl_object *o;
  chrm_list_for_each(seat->pointers, o) {
    struct chrm_wl_pointer *ptr = o->data;
    struct chrm_wl_object *relative_ptr = ptr->zwp_relative_pointer_v1;
    if (o->conn == seat->pointer_focus->obj->conn && relative_ptr) {
      zwp_relative_pointer_v1_relative_motion(
          ptr->obj->conn, relative_ptr->id, now_hi, now_lo, fixed_dx, fixed_dy,
          fixed_dx_unaccel, fixed_dy_unaccel);
      if (o->version >= WL_POINTER_FRAME_SINCE)
        wl_pointer_frame(o->conn, o->id);
    }
  }

  chrm_wl_connection_flush(seat->pointer_focus->obj->conn);
}

void chrm_seat_pointer_button(struct chrm_seat *seat, uint32_t button, int pressed) {
  if (!seat->pointer_focus) return;
  struct chrm_wl_connection *conn = seat->pointer_focus->obj->conn;

  int serial = chrm_wl_serial();

  struct chrm_wl_object *o;
  chrm_list_for_each(seat->pointers, o) {
    if (o->conn == conn) {
      struct chrm_wl_pointer *ptr = o->data;
      wl_pointer_button(conn, o->id, serial, chrm_since_start_ms(), button, pressed);
      seat->ptr_state.button = button;
      seat->ptr_state.pressed = pressed;
      ptr->serials[CHRM_WL_POINTER_SERIAL_BUTTON] = serial;
      if (o->version >= WL_POINTER_FRAME_SINCE)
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
  chrm_list_for_each(seat->pointers, o) {
    if (o->conn == conn) {
      if (o->version >= WL_POINTER_AXIS_SOURCE_SINCE)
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

  if (seat->keyboard_focus) leave(seat, EVENT_KEYBOARD);
  seat->keyboard_focus = surface;
  if (surface) enter(seat, 0, 0, EVENT_KEYBOARD);
}

void chrm_seat_keyboard_key(struct chrm_seat *seat, int32_t key, int pressed, 
		xkb_mod_mask_t mods_depressed, xkb_mod_mask_t mods_latched, xkb_mod_mask_t mods_locked, 
		xkb_layout_index_t group, int send_mods) {

  if (!seat->keyboard_focus) return;
  press(seat, key, pressed, mods_depressed, mods_latched, mods_locked, group, send_mods);
}

