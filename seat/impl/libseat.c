#include <stdlib.h>
#include <libseat.h>

#include "seat/seat.h"

#include "util/log.h"

struct libseat_backend {
  struct libseat *libseat;

  chrm_session_seat_enable seat_enable;
  chrm_session_seat_enable seat_disable;
  void *userdata;

  struct libseat_seat_listener listener;
};

static void log_libseat(enum libseat_log_level level, const char *format, va_list args) {
  char buffer[1024];
  vsnprintf(buffer, sizeof(buffer), format, args);

  chrm_log(CHRM_LOG_INFO, "[libseat] %s", buffer);
}

static void handle_enable(struct libseat *libseat, void *userdata) {
  struct libseat_backend *ls_backend = userdata;
  if (ls_backend->seat_enable)
    ls_backend->seat_enable(ls_backend->userdata);
}

static void handle_disable(struct libseat *libseat, void *userdata) {
  struct libseat_backend *ls_backend = userdata;
  if (ls_backend->seat_disable)
    ls_backend->seat_disable(ls_backend->userdata);
  libseat_disable_seat(libseat);
}

static int _libseat_open(void **backend, chrm_session_seat_enable enable, chrm_session_seat_disable disable, void *data) {
  struct libseat_backend *libseat = calloc(1, sizeof(*libseat));
  if (!libseat) return -1;

  libseat->listener.enable_seat = handle_enable;
  libseat->listener.disable_seat = handle_disable;

  libseat_set_log_handler(log_libseat);
	libseat_set_log_level(LIBSEAT_LOG_LEVEL_INFO);

  struct libseat *seat = libseat_open_seat(&libseat->listener, libseat);
  if (!seat) {
    chrm_log_errno(CHRM_LOG_ERROR, "libseat_open_seat failed");
    free(libseat);
    return -1;
  }

  libseat->libseat = seat;
  libseat->seat_enable = enable;
  libseat->seat_disable = disable;
  libseat->userdata = data;

  *backend = libseat;

  return 0;
}

static void _libseat_close(void *backend) {
  struct libseat_backend *b = backend;
  libseat_close_seat(b->libseat);
  free(backend);
}

static int _libseat_device_open(void *backend, const char *path, int *fd) {
  struct libseat_backend *b = backend;
  int device_id = libseat_open_device(b->libseat, path, fd);
  if (device_id < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libseat_open_device failed");
    return -1;
  }
  return device_id;
}

static int _libseat_device_close(void *backend, int id) {
  struct libseat_backend *b = backend;
  if (libseat_close_device(b->libseat, id) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libseat_open_device failed");
    return -1;
  }
  return 0;
}

static int _libseat_dispatch(void *backend) {
  struct libseat_backend *b = backend;
  if (libseat_dispatch(b->libseat, 0) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "libseat_dispatch failed");
    return -1;
  }
  return 0;
}

static int _libseat_get_fd(void *backend) {
  struct libseat_backend *b = backend;
  return libseat_get_fd(b->libseat);
}

static int _libseat_switch_vt(void *backend, int vt) {
  struct libseat_backend *b = backend;
  return libseat_switch_session(b->libseat, vt);
}

const struct chrm_session_seat_impl libseat_impl = {
  .open = _libseat_open, 
  .close = _libseat_close, 
  .open_device = _libseat_device_open, 
  .close_device = _libseat_device_close, 
  .dispatch = _libseat_dispatch,
  .get_fd = _libseat_get_fd,
  .switch_vt = _libseat_switch_vt,
};
