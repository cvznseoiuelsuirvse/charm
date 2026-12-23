#ifndef CHARM_BACKEND_H
#define CHARM_BACKEND_H

#include "seat/input.h"
#include "seat/session/seat.h"
#include "util/list.h"

struct chrm_session_device {
	int fd;
	int id;
	char path[256];
};

struct chrm_session {
  struct chrm_session_seat *seat;
  struct chrm_input *input;
  struct chrm_event_loop *loop;
  int active;
  chrm_list *devices;
  struct { 
    int (*enable)(struct chrm_session *session, void *userdata);
    int (*disable)(struct chrm_session *session, void *userdata);
    void *userdata;
  } cb;
};

struct chrm_session *chrm_session_init(struct chrm_event_loop *loop, struct chrm_input_config *config);
void chrm_session_free(struct chrm_session *backend);
struct chrm_session_device *chrm_session_device_open(struct chrm_session *backend,
                                               const char *path);
void chrm_session_device_close(struct chrm_session *backend,
                            struct chrm_session_device *device);
#endif
