#include <stdlib.h>

#include "seat/session.h"
#include "seat/config.h"

#include "util/event_loop.h"
#include "util/log.h"
#include "util/callback.h"
#include "util/helpers.h"

#ifdef CHARM_HAVE_LILAC
extern const struct chrm_session_seat_impl lilac_impl;
#else
const struct chrm_session_seat_impl lilac_impl = {};
#endif

#ifdef CHARM_HAVE_LIBSEAT
extern const struct chrm_session_seat_impl libseat_impl;
#else
const struct chrm_session_seat_impl libseat_impl = {};
#endif

struct chrm_session_seat {
  const struct chrm_session_seat_impl *impl;
  void *backend;
};

static void seat_enable_cb(void *userdata) {
  struct chrm_session *session = userdata;
  chrm_callback_notify_all(session->cb, chrm_session_events, enable, session);
}

static void seat_disable_cb(void *userdata) {
  struct chrm_session *session = userdata;
  chrm_callback_notify_all(session->cb, chrm_session_events, disable, session);
}

static void chrm_session_seat_close(struct chrm_session_seat *seat) {
  seat->impl->close(seat->backend);
  free(seat);
}

static int chrm_session_seat_dispatch(struct chrm_session_seat *seat) {
  return seat->impl->dispatch(seat->backend);
}

static int chrm_session_seat_open_device(struct chrm_session_seat *seat, const char *path, int *fd) {
  return seat->impl->open_device(seat->backend, path, fd);
}

static int chrm_session_seat_close_device(struct chrm_session_seat *seat, int id) {
  return seat->impl->close_device(seat->backend, id);
}

static int chrm_session_seat_get_fd(struct chrm_session_seat *seat) {
  return seat->impl->get_fd(seat->backend);
}

CHRM_EVENT_CALLBACK seat_event_cb(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct chrm_session_seat *seat = userdata;
  if (chrm_session_seat_dispatch(seat) < 0)
    return CHRM_EVENT_ERROR_FATAL;

  return CHRM_EVENT_OK;
}

struct chrm_session_seat *chrm_session_seat_open(struct chrm_session *session) {
  struct chrm_session_seat *seat = calloc(1, sizeof(*seat));
  if (!seat) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }

	char *backend_type = getenv("CHARM_SEAT_BACKEND");
  if (!backend_type || STREQ(backend_type, "seatd")) {
default_backend:
    if (!libseat_impl.open) {
      chrm_log(CHRM_LOG_ERROR, "can't use '%s' seat backend. libseat isn't installed", backend_type);
      goto error;
    }

    chrm_log(CHRM_LOG_INFO, "using '%s' seat backend", backend_type ? backend_type : "seatd");
    seat->impl = &libseat_impl;

  } else if (STREQ("lilac", backend_type)) {
    if (!libseat_impl.open) {
      chrm_log(CHRM_LOG_ERROR, "can't use '%s' seat backend. lilac was not included during compilation", backend_type);
      goto error;
    }
    chrm_log(CHRM_LOG_INFO, "using '%s' seat backend", backend_type);
    seat->impl = &lilac_impl;

  } else {
    chrm_log(CHRM_LOG_WARNING, "invalid CHARM_SEAT_BACKEND value '%s', expected 'lilac' or 'seatd'", backend_type);
    goto default_backend;
  }

  if (seat->impl->open(&seat->backend, seat_enable_cb, seat_disable_cb, session) < 0) goto error;
  return seat;

error:
  chrm_log(CHRM_LOG_ERROR, "failed to initialize seat");
  free(seat);
  return NULL;
}

struct chrm_session_device *chrm_session_device_open(struct chrm_session *session, const char *path) {
  int fd;
  int id;
  if ((id = chrm_session_seat_open_device(session->seat, path, &fd)) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open %s", path);
    return NULL;
  }

  struct chrm_session_device dev = {0};
  dev.fd = fd;
  dev.id = id;
  snprintf(dev.path, sizeof(dev.path), "%s", path);

  chrm_log(CHRM_LOG_DEBUG, "opened new device: %s", path);

  return chrm_list_push(session->devices, &dev, sizeof(dev));
}

void chrm_session_device_close(struct chrm_session *session, struct chrm_session_device *device) {
  if (chrm_session_seat_close_device(session->seat, device->id) < 0) {
    chrm_log(CHRM_LOG_WARNING, "failed to close device: %s", device->path);

  } else {
    chrm_log(CHRM_LOG_DEBUG, "closed device: %s", device->path);
    chrm_list_remove(session->devices, device);
  }
}

int chrm_session_switch_vt(struct chrm_session *session, int vt) {
  return session->seat->impl->switch_vt(session->seat->backend, vt);
}

void chrm_session_free(struct chrm_session *session) {
  if (session->seat)    chrm_session_seat_close(session->seat);
  if (session->cb)      chrm_list_destroy(session->cb);

  chrm_list_destroy(session->devices);

  free(session);
}

struct chrm_callback *chrm_session_listen(struct chrm_session *session,
                                          struct chrm_session_events *events,
                                          void *userdata) {
  return chrm_callback_add(session->cb, events, userdata);
}

struct chrm_session *chrm_session_init(struct chrm_event_loop *loop) {
  struct chrm_session *session = calloc(1, sizeof(*session));

  if (!session) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }

  session->loop = loop;
  session->devices = chrm_list_new();
  session->cb = chrm_list_new();

  session->seat = chrm_session_seat_open(session);
  if (!session->seat) goto error;

  chrm_event_loop_add(loop, chrm_session_seat_get_fd(session->seat), seat_event_cb, session->seat, NULL);
  if (chrm_session_seat_dispatch(session->seat) == -1) goto error;

  return session;

error:
  chrm_session_free(session);
  return NULL;
}
