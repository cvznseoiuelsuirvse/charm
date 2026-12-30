#ifndef CHARM_SEAT_SEAT_H
#define CHARM_SEAT_SEAT_H

typedef void (*chrm_session_seat_enable)(void *);
typedef void (*chrm_session_seat_disable)(void *);

struct chrm_session_seat_impl {
	int  (*open)(void **backend, chrm_session_seat_enable enable, chrm_session_seat_disable disable, void *data);
	void (*close)(void *backend);
	int  (*dispatch)(void *backend);
	int  (*open_device)(void *backend, const char *path, int *fd);
	int  (*close_device)(void *backend, int fd);
	int  (*get_fd)(void *backend);
  int  (*switch_vt)(void *backend, int vt);
};

#endif
