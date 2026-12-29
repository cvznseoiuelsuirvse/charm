#include <stdlib.h>

#include "wayland/display.h"
#include "wayland/proto/wayland.h"
#include "wayland/impl/wayland.h"

#include "seat/session/session.h"
#include "seat/input.h"

#include "util/event_loop.h"
#include "util/log.h"
#include "util/mem.h"

static struct chrm_session_seat_listener seat_listener;

static void seat_enable_cb(struct chrm_session_seat *seat, void *userdata) {
  struct chrm_session *session = userdata;
  session->active = 1;
  if (session->cb.enable) session->cb.enable(session, session->cb.userdata);
}

static void seat_disable_cb(struct chrm_session_seat *seat, void *userdata) {
  struct chrm_session *session = userdata;
  session->active = 0;
  if (session->cb.disable) session->cb.disable(session, session->cb.userdata);
}

CHRM_EVENT_CALLBACK seat_event_cb(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct chrm_session_seat *seat = userdata;
  if (chrm_session_seat_dispatch(seat) < 0)
    return CHRM_EVENT_ERROR_FATAL;

  return CHRM_EVENT_OK;
  
}

static int input_open_restricted(const char *path, int flags, void *userdata) {
  struct chrm_session *backend = userdata;
  struct chrm_session_device *dev = chrm_session_device_open(backend, path);
  if (!dev) return -1;
  return dev->fd;
}

static void input_close_restricted(int fd, void *userdata) {
  struct chrm_session *backend = userdata;
  struct chrm_session_device *dev;
  chrm_list_for_each(backend->devices, dev) {
    if (dev->fd == fd) {
      chrm_session_device_close(backend, dev);
      break;
    }
  }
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

void chrm_session_device_close(struct chrm_session *backend, struct chrm_session_device *device) {
  if (chrm_session_seat_close_device(backend->seat, device->id) < 0) {
    chrm_log(CHRM_LOG_WARNING, "failed to close device: %s", device->path);

  } else {
    chrm_log(CHRM_LOG_DEBUG, "closed device: %s", device->path);
    chrm_list_remove(backend->devices, device);
  }
}

struct chrm_session_device *chrm_session_device_open(struct chrm_session *backend, const char *path) {
  int fd;
  int id;
  if ((id = chrm_session_seat_open_device(backend->seat, path, &fd)) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open %s", path);
    return NULL;
  }

  struct chrm_session_device dev = {0};
  dev.fd = fd;
  dev.id = id;
  snprintf(dev.path, sizeof(dev.path), "%s", path);

  chrm_log(CHRM_LOG_DEBUG, "opened new device: %s", path);

  return chrm_list_push(backend->devices, &dev, sizeof(dev));
}

void chrm_session_free(struct chrm_session *backend) {
  if (backend->input)   chrm_input_free(backend->input);
  if (backend->seat)    chrm_session_seat_close(backend->seat);
  chrm_list_destroy(backend->devices);

  free(backend);
}

struct chrm_session *chrm_session_init(struct chrm_event_loop *loop, struct chrm_input_config *config) {
  struct chrm_session *backend = calloc(1, sizeof(*backend));
  if (!backend) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }

  seat_listener.seat_enable = seat_enable_cb;
  seat_listener.seat_disable = seat_disable_cb;

  backend->loop = loop;
  backend->devices = chrm_list_new();
  backend->seat = chrm_session_seat_open(&seat_listener, backend);
  if (!backend->seat) goto error;

  chrm_event_loop_add(loop, chrm_session_seat_get_fd(backend->seat), seat_event_cb, backend->seat, NULL);
  if (chrm_session_seat_dispatch(backend->seat) == -1) goto error;

  struct chrm_input_libinput_interface libinput_interface = {
    .open_restricted = input_open_restricted,
    .close_restricted = input_close_restricted,
    .userdata = backend,
  };

  backend->input = chrm_input_init(loop, &libinput_interface, config);
  if (!backend->input) goto error;

  chrm_wl_interface_support("wl_seat", on_wl_seat_bind, backend->input);

  return backend;

error:
  chrm_session_free(backend);
  return NULL;
}
