#ifndef CHARM_SEAT_SESSION_H
#define CHARM_SEAT_SESSION_H

#include "seat/seat.h"
#include "util/list.h"

struct chrm_session_device {
	int fd;
	int id;
	char path[256];
};

struct chrm_session;
struct chrm_session_events {
  int (*enable)(struct chrm_session *session, void *userdata);
  int (*disable)(struct chrm_session *session, void *userdata);
};

struct chrm_session {
  struct chrm_event_loop *loop;
  struct chrm_session_seat *seat;

  chrm_list *devices;
  chrm_list *cb; // struct chrm_callback *
};

struct chrm_session *chrm_session_init(struct chrm_event_loop *loop);
void chrm_session_free(struct chrm_session *session);
struct chrm_session_device *chrm_session_device_open(struct chrm_session *session, const char *path);
void chrm_session_device_close(struct chrm_session *session, struct chrm_session_device *device);
int chrm_session_switch_vt(struct chrm_session *session, int vt);
struct chrm_callback *chrm_session_listen(struct chrm_session *session,
                                          struct chrm_session_events *events,
                                          void *userdata);
#endif
