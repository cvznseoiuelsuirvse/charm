#include <assert.h>
#include <unistd.h>

#include "wayland/display.h"
#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"

#include "seat/input.h"
#include "seat/session.h"
#include "util/callback.h"
#include "util/event_loop.h"
#include "util/log.h"
#include "util/shm.h"
#include "util/mem.h"

#define IS_MOUSE_COMBO(cl, input)                                              \
  ((cl->mod_mask & input->state.mod_mask) == cl->mod_mask) &&                  \
      input->state.button == cl->btn

#define IS_KEYBOARD_COMBO(cl)                                                  \
  cl->keysym == keysym && ((cl->mod_mask & mod_mask) == cl->mod_mask) &&       \
      !cl->btn

enum input_event_listener_type {
  INPUT_EVENT_LISTENER_MOUSE = 1 << 5,
  INPUT_EVENT_LISTENER_KEYBOARD,
};

struct input_combo_listener {
  uint32_t     mod_mask;
  xkb_keysym_t keysym;
  uint32_t     btn;

  chrm_input_combo_handler handler;

  void *userdata;
};

enum chrm_input_notifier {
	CHRM_INPUT_NOTIFY_ON_MOUSE_MOVEMENT,
	CHRM_INPUT_NOTIFY_ON_MOUSE_SCROLL, 
	CHRM_INPUT_NOTIFY_ON_MOUSE_BUTTON, 

	CHRM_INPUT_NOTIFY_ON_KEYBOARD_KEY,
};


static struct xkb_state *get_xkb_state(struct chrm_input *input) {
  if (!input->xkb.state) {
    chrm_log(CHRM_LOG_ERROR, "can't get xkb_state from chrm_input. chrm_input_init_xkb_state() was never called");
    return NULL;
  }
  return input->xkb.state;
}

static struct xkb_keymap *get_xkb_keymap(struct chrm_input *input) {
  if (!input->xkb.keymap) {
    chrm_log(CHRM_LOG_ERROR, "can't get xkb_keymap from chrm_input. chrm_input_init_xkb_state() was never called");
    return NULL;
  }
  return input->xkb.keymap;
}

static void handle_event_mouse(struct chrm_input *input, struct libinput_event_pointer *event, enum libinput_event_type type) {
  assert(event);
  struct chrm_input_mouse_event mouse_event = {0};
  mouse_event.libinput_event = event;

  switch (type) {
    case LIBINPUT_EVENT_POINTER_MOTION:
    case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
      mouse_event.abs = type == LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE;

      chrm_callback_notify_all(input->event_cb, chrm_input_events, mouse_motion, &mouse_event);

      struct input_combo_listener *cl = input->state.current_listener;
      if (cl) cl->handler(cl, 0, cl->userdata);

      break;

    case LIBINPUT_EVENT_POINTER_BUTTON:
      mouse_event.button = libinput_event_pointer_get_button(event);
      mouse_event.is_pressed = libinput_event_pointer_get_button_state(event);

      if (mouse_event.is_pressed) {
        input->state.button = mouse_event.button;

        struct input_combo_listener *cl;
        chrm_list_for_each(input->combo_cb, cl) {
          if (IS_MOUSE_COMBO(cl, input)) {
            if (cl->handler) {
              input->state.current_listener = cl;
              cl->handler(cl, 0, cl->userdata);

            }
            return;
          }
        }
      } else if (input->state.current_listener) {
        struct input_combo_listener *cl = input->state.current_listener;
        input->state.button = 0;

        cl->handler(cl, 1, cl->userdata);
        input->state.current_listener = NULL;
      }

      chrm_callback_notify_all(input->event_cb, chrm_input_events, mouse_button, &mouse_event);
      break;

    case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
      mouse_event.axis = libinput_event_pointer_get_scroll_value(event, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL);
      mouse_event.axis120 = libinput_event_pointer_get_scroll_value_v120(event, LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL);
      mouse_event.axis_discrete = mouse_event.axis120 / 120;
      mouse_event.axis_source = CHRM_MOUSE_AXIS_SOURCE_WHEEL;

      chrm_callback_notify_all(input->event_cb, chrm_input_events, mouse_scroll, &mouse_event);
      break;

    case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
    default:
      return;
  }

}
static void handle_event_keyboard(struct chrm_input *input,
                                  struct libinput_event_keyboard *event,
                                  struct libinput_device *libinput_dev) {
  assert(event);

  struct xkb_state *state = get_xkb_state(input);
  if (!state) return;

  struct chrm_input_keyboard_event keyboard_event = {0};
  keyboard_event.key = libinput_event_keyboard_get_key(event);
  keyboard_event.pressed = libinput_event_keyboard_get_key_state(event);

  enum xkb_state_component changed = xkb_state_update_key(
    state, 
    keyboard_event.key + 8,
    keyboard_event.pressed ? XKB_KEY_DOWN : XKB_KEY_UP
  );

  if (changed & 
    (XKB_STATE_MODS_DEPRESSED | 
     XKB_STATE_MODS_LATCHED | 
     XKB_STATE_MODS_LOCKED | 
     XKB_STATE_LAYOUT_EFFECTIVE)) {
    keyboard_event.changed = 1;
  }

	keyboard_event.mods_depressed = xkb_state_serialize_mods(state, XKB_STATE_MODS_DEPRESSED);
	keyboard_event.mods_latched   = xkb_state_serialize_mods(state, XKB_STATE_MODS_LATCHED);
	keyboard_event.mods_locked    = xkb_state_serialize_mods(state, XKB_STATE_MODS_LOCKED);
  keyboard_event.group = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);


  xkb_keysym_t keysym = xkb_state_key_get_one_sym(state, keyboard_event.key + 8);
  xkb_mod_mask_t mod_mask = xkb_state_serialize_mods(state, XKB_STATE_MODS_EFFECTIVE);
  char b[64] = {0};
  xkb_keysym_get_name(keysym, b, sizeof(b));

  input->state.mod_mask = mod_mask;
  if (keyboard_event.pressed == 1) {
    struct input_combo_listener *cl;
    chrm_list_for_each(input->combo_cb, cl) {
      if (IS_KEYBOARD_COMBO(cl)) {
        cl->handler(cl, 1, cl->userdata);
        return;
      }
    }
  }
  chrm_callback_notify_all(input->event_cb, chrm_input_events, keyboard_key, &keyboard_event);
}

static void set_accel_profile(struct libinput_device *dev, enum libinput_config_accel_profile profile) {
  const char *profile_str;
  switch (profile) {
    case LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE:
      profile_str = "adaptive";
      break;
    case LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT:
      profile_str = "flat";
      break;
    case LIBINPUT_CONFIG_ACCEL_PROFILE_CUSTOM:
      profile_str = "custom";
      break;
    case LIBINPUT_CONFIG_ACCEL_PROFILE_NONE:
      profile_str = "none";
      break;
    default:
      profile_str = "unknown";
      break;
  }

  enum libinput_config_status status = libinput_device_config_accel_set_profile(dev, profile);
  if (status == LIBINPUT_CONFIG_STATUS_INVALID) {
    chrm_log(CHRM_LOG_WARNING, "failed to set %s acceleration profile: invalid", profile_str);
  } else if (status == LIBINPUT_CONFIG_STATUS_UNSUPPORTED) {
    chrm_log(CHRM_LOG_WARNING, "failed to set %s acceleration profile: unsupported", profile_str);
  }
}

static void handle_event_dev_added(struct chrm_input *input, struct libinput_device *libinput_dev) {
  assert(libinput_dev);

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_POINTER)) {
    input->capabilities |= 1;
    set_accel_profile(libinput_dev, input->config->accel_profile);
  }

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_KEYBOARD)) {
    input->capabilities |= 2;
  }

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_TOUCH)) {
    input->capabilities |= 4;
    set_accel_profile(libinput_dev, input->config->accel_profile);
  }

}

static void handle_event_dev_removed(struct chrm_input *input, struct libinput_device *libinput_dev) {
  assert(libinput_dev);

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_POINTER)) {
    input->capabilities &= ~1;
  }

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_KEYBOARD)) {
    input->capabilities &= ~2;
  }

  if (libinput_device_has_capability(libinput_dev, LIBINPUT_DEVICE_CAP_TOUCH)) {
    input->capabilities &= ~4;
  }

}

static void handle_event(struct chrm_input *input, struct libinput_event *event) {
  enum libinput_event_type event_type = libinput_event_get_type(event);

  switch (event_type) {
    case LIBINPUT_EVENT_DEVICE_ADDED:
      handle_event_dev_added(input, libinput_event_get_device(event));
      return;

    case LIBINPUT_EVENT_DEVICE_REMOVED:
      // FIXME: unset cap bit only if no other devices have the same cap
      handle_event_dev_removed(input, libinput_event_get_device(event));
      return;

    case LIBINPUT_EVENT_KEYBOARD_KEY:
      handle_event_keyboard(input, libinput_event_get_keyboard_event(event), libinput_event_get_device(event));
      return;

    case LIBINPUT_EVENT_POINTER_MOTION:
    case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE:
    case LIBINPUT_EVENT_POINTER_BUTTON:
    case LIBINPUT_EVENT_POINTER_AXIS:
    case LIBINPUT_EVENT_POINTER_SCROLL_WHEEL:
    case LIBINPUT_EVENT_POINTER_SCROLL_FINGER:
      handle_event_mouse(input, libinput_event_get_pointer_event(event), event_type);
      return;

    default:
      chrm_log(CHRM_LOG_WARNING, "unsupported event %d. ignoring", event_type);
      return;
  }
}

static int input_dispatch(struct chrm_input *input) {
  if (libinput_dispatch(input->libinput) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libinput_dispatch failed");
    return -1;
  }

  struct libinput_event *event;
  while ((event = libinput_get_event(input->libinput))) {
    handle_event(input, event);
    libinput_event_destroy(event);
  }
  return 0;

}

static void *on_wl_seat_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *wl_seat, void *userdata) {
  struct chrm_input *input = userdata;
  if (wl_seat->version >= WL_SEAT_NAME_SINCE)
    wl_seat_name(conn, wl_seat->id, "seat0");

  wl_seat_capabilities(conn, wl_seat->id, input->capabilities);

  struct chrm_wl_seat *seat = chrm_malloc(sizeof(*seat));
  seat->obj = wl_seat;
  return seat;
}

static int session_enable(struct chrm_session *session, void *userdata) {
  struct chrm_input *input = userdata;
  libinput_resume(input->libinput);
  return 0;
}

static int session_disable(struct chrm_session *session, void *userdata) {
  struct chrm_input *input = userdata;
  libinput_suspend(input->libinput);
  return 0;
}



CHRM_EVENT_CALLBACK libinput_dispatch_handler(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct chrm_input *input = userdata;
  int ret = input_dispatch(input);
  return ret == 0 ? CHRM_EVENT_OK : CHRM_EVENT_ERROR_FATAL;
}

void chrm_input_add_event_listener(struct chrm_input *input, struct chrm_input_events *subs, void *userdata) {
  chrm_callback_add(input->event_cb, subs, userdata);
}

void chrm_input_add_combo(struct chrm_input *input, uint32_t mod_mask,
                               xkb_keysym_t keysym, uint32_t btn,
                               chrm_input_combo_handler handler, void *userdata) {
  struct input_combo_listener l = {
    .mod_mask = mod_mask,
    .keysym = keysym,
    .btn = btn,
    .handler = handler,
    .userdata = userdata,
  };
  struct input_combo_listener *cl = chrm_list_push(input->combo_cb, &l, sizeof(l));
  if (input->state.button && !input->state.current_listener)
    input->state.current_listener = cl;
}

void chrm_input_del_combo(struct chrm_input *input, void *cl) {
  if (input->state.current_listener == cl) input->state.current_listener = NULL;
  chrm_list_remove(input->combo_cb, cl);
}

int chrm_input_init_xkb_state(struct chrm_input *input, struct xkb_rule_names *rule_names) {
  input->xkb.keymap = xkb_keymap_new_from_names(input->xkb.ctx, rule_names, XKB_KEYMAP_COMPILE_NO_FLAGS);
  if (!input->xkb.keymap) {
    chrm_log(CHRM_LOG_ERROR, "xkb_keymap_new_from_names2 failed");
    return -1;
  }

  input->xkb.state = xkb_state_new(input->xkb.keymap);
  if (!input->xkb.state) {
    chrm_log(CHRM_LOG_ERROR, "xkb_state_new failed");
    xkb_keymap_unref(input->xkb.keymap);
    input->xkb.keymap = NULL;
    return -1;
  }
  input->xkb.rule_names = rule_names;

  return 0;
}

int chrm_input_get_xkb_keymap_fd(struct chrm_input *input, int *fd) {
  struct xkb_keymap *keymap = get_xkb_keymap(input);
  if (!keymap) return -1;

  char *keymap_string = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
  if (!keymap_string) {
    chrm_log(CHRM_LOG_ERROR, "xkb_keymap_get_as_string failed");
    return -1;
  }

  int keymap_string_len = strlen(keymap_string) + 1;

  int rfd, rwfd;
  if (new_shm(keymap_string_len, &rfd, &rwfd) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to create new shm file");
    keymap_string_len = -1;
    goto error;
  }

  write(rwfd, keymap_string, keymap_string_len);
  close(rwfd);

  *fd = rfd;

out:
  free(keymap_string);
  return keymap_string_len; 

error:
  close(rwfd);
  close(rfd);
  goto out;
}

void chrm_input_free(struct chrm_input *input) {
  if (input->libinput)
    libinput_unref(input->libinput);

  if (input->combo_cb) {
    chrm_list_destroy(input->combo_cb);
  }

  if (input->xkb.state)
    xkb_state_unref(input->xkb.state);

  if (input->xkb.keymap)
    xkb_keymap_unref(input->xkb.keymap);

  if (input->xkb.ctx)
    xkb_context_unref(input->xkb.ctx);

  if (input->event_cb)
    chrm_list_destroy(input->event_cb);

  free(input);
}

struct chrm_input *chrm_input_init(struct chrm_session *session,
                                   struct chrm_input_interface *interface,
                                   struct chrm_input_config *config) {
  struct chrm_input *input = calloc(1, sizeof(*input));
  if (!input) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    goto error;
  }

  input->config = config;

  input->interface.open_restricted = interface->open_restricted;
  input->interface.close_restricted = interface->close_restricted;

  struct udev *udev = udev_new();
  struct libinput *libinput = libinput_udev_create_context(&input->interface, interface->userdata, udev);
  if (!libinput) {
    chrm_log(CHRM_LOG_ERROR, "libinput_udev_create_context failed");
    goto error;
  }
  udev_unref(udev);

  if (libinput_udev_assign_seat(libinput, "seat0") < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libinput_udev_assign_seat failed");
    goto error;
  }

  input->libinput = libinput;
  
  if (input_dispatch(input) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libinput_dispatch failed");
    goto error;
  }

  int fd = libinput_get_fd(libinput);
  chrm_event_loop_add(session->loop, fd, libinput_dispatch_handler, input, NULL);

  input->event_cb = chrm_list_new();
  input->combo_cb = chrm_list_new();

  input->xkb.ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
  if (!input->xkb.ctx) {
    chrm_log(CHRM_LOG_ERROR, "xkb_context_new failed");
    goto error;
  }

  input->session_events.enable = session_enable;
  input->session_events.disable = session_disable;
  chrm_session_listen(session, &input->session_events, input);

  chrm_wl_interface_support("wl_seat", on_wl_seat_bind, input);

  return input;

error:
  chrm_input_free(input);
  return NULL;
}
