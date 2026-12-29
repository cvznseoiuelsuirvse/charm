#include <stdlib.h>

#include "seat/session/seat.h"
#include "seat/session/config.h"

#include "util/log.h"
#include "util/helpers.h"

struct chrm_session_seat {
  const struct chrm_session_seat_impl *impl;
  void *backend;
};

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

struct chrm_session_seat *chrm_session_seat_open(struct chrm_session_seat_listener *listener, void *listener_data) {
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

  if (seat->impl->open(&seat->backend, listener, listener_data) < 0) goto error;
  return seat;

error:
  chrm_log(CHRM_LOG_ERROR, "failed to initialize seat");
  free(seat);
  return NULL;
}

void chrm_session_seat_close(struct chrm_session_seat *seat) {
  seat->impl->close(seat->backend);
  free(seat);
}

int chrm_session_seat_dispatch(struct chrm_session_seat *seat) {
  return seat->impl->dispatch(seat->backend);
}

int chrm_session_seat_open_device(struct chrm_session_seat *seat, const char *path, int *fd) {
  return seat->impl->open_device(seat->backend, path, fd);
}

int chrm_session_seat_close_device(struct chrm_session_seat *seat, int id) {
  return seat->impl->close_device(seat->backend, id);
}

int chrm_session_seat_get_fd(struct chrm_session_seat *seat) {
  return seat->impl->get_fd(seat->backend);
}

int chrm_session_seat_switch_vt(struct chrm_session_seat *seat, int vt) {
  return seat->impl->switch_vt(seat->backend, vt);
}
