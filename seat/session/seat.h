#ifndef CHARM_BACKEND_SEAT_SEAT_H
#define CHARM_BACKEND_SEAT_SEAT_H

#include <stdint.h>

struct chrm_seat;
struct chrm_seat_listener {
	void (*seat_enable)(struct chrm_seat *seat, void *userdata);
	void (*seat_disable)(struct chrm_seat *seat, void *userdata);
};

struct chrm_seat_impl {
	int  (*open)(void **backend, struct chrm_seat_listener *listener, void *listener_data);
	void (*close)(void *backend);
	int  (*dispatch)(void *backend);
	int  (*open_device)(void *backend, const char *path, int *fd);
	int  (*close_device)(void *backend, int fd);
	int  (*get_fd)(void *backend);
  int  (*switch_vt)(void *backend, int vt);
};

struct chrm_seat *chrm_seat_open(struct chrm_seat_listener *listener, void *userdata);
void chrm_seat_close(struct chrm_seat *seat);
int chrm_seat_dispatch(struct chrm_seat *seat);
int chrm_seat_open_device(struct chrm_seat *seat, const char *path, int *fd);
int chrm_seat_close_device(struct chrm_seat *seat, int fd);
int chrm_seat_get_fd(struct chrm_seat *seat);
int chrm_seat_switch_vt(struct chrm_seat *seat, int vt);

#endif
