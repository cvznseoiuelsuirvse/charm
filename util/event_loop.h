
#ifndef CHARM_SERVER_COMPOSITOR_H
#define CHARM_SERVER_COMPOSITOR_H

#define MAX_EPOLL_EVENTS 512

#include <sys/socket.h>
#include <sys/un.h>
#include <sys/epoll.h>

#include "../util/list.h"

typedef enum chrm_event_callback_status {
	CHRM_EVENT_OK,
	CHRM_EVENT_ERROR_FATAL,
	CHRM_EVENT_ERROR_FD_GONE,
} chrm_event_callback_status;

#define CHRM_EVENT_CALLBACK static chrm_event_callback_status

struct chrm_event_loop {
	int 		 epfd;
	chrm_list	*resources;
	struct epoll_event events[MAX_EPOLL_EVENTS];
};

typedef chrm_event_callback_status(*chrm_event_callback)(struct chrm_event_loop *loop, int fd, void *userdata);

struct chrm_event_loop_resource {
	int fd;
	chrm_event_callback callback;
	void *userdata;
};


struct chrm_event_loop * chrm_event_loop_init();
int chrm_event_loop_run(struct chrm_event_loop *loop);
int chrm_event_loop_add(struct chrm_event_loop *loop, int fd,
                        chrm_event_callback callback, void *userdata,
                        struct chrm_event_loop_resource **res);
int chrm_event_loop_del(struct chrm_event_loop *loop, struct chrm_event_loop_resource *res);
void chrm_event_loop_stop(struct chrm_event_loop *loop);
void chrm_event_loop_free(struct chrm_event_loop *loop);

#endif
