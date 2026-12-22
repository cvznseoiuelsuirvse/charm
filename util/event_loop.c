#include <unistd.h>
#include <stdlib.h>

#include "util/event_loop.h"
#include "util/list.h"
#include "util/log.h"

struct chrm_event_loop * chrm_event_loop_init() {
  struct chrm_event_loop *loop = calloc(1, sizeof(struct chrm_event_loop));

  loop->epfd = epoll_create1(0);
  if (loop->epfd == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "epoll_create1 failed");
    free(loop);
    return NULL;
  }

  loop->resources = chrm_list_new();
  return loop;
}

int chrm_event_loop_add(struct chrm_event_loop *loop, int fd,
                        chrm_event_callback callback, void *userdata,
                        struct chrm_event_loop_resource **res) {
  struct chrm_event_loop_resource resource = {fd, callback, userdata};
  struct chrm_event_loop_resource *resource_cpy = chrm_list_push(loop->resources, &resource, sizeof(struct chrm_event_loop_resource));

  struct epoll_event ev;
  ev.events = EPOLLIN | EPOLLHUP | EPOLLERR;
  ev.data.ptr = resource_cpy;
  if (epoll_ctl(loop->epfd, EPOLL_CTL_ADD, resource.fd, &ev) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "epoll_ctl(EPOLL_CTL_ADD) failed");
    return -1;
  }

  if (res) *res = resource_cpy;
  return 0;
}

int chrm_event_loop_del(struct chrm_event_loop *loop, struct chrm_event_loop_resource *resource) {
  if (epoll_ctl(loop->epfd, EPOLL_CTL_DEL, resource->fd, NULL) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to del event %d", resource->fd);
    return -1;
  }
  close(resource->fd);
  chrm_list_remove(&loop->resources, resource);
  return 0;
}


int chrm_event_loop_del_fd(struct chrm_event_loop *loop, int fd) {
  struct chrm_event_loop_resource *resource;
  chrm_list_for_each(loop->resources, resource) {
    if (resource->fd == fd)
      return chrm_event_loop_del(loop, resource);
  }
  return -1;
}

void chrm_event_loop_free(struct chrm_event_loop *loop) {
  if (loop->epfd) close(loop->epfd);
  if (loop->resources) chrm_list_destroy(loop->resources);
  free(loop);
}


void chrm_event_loop_stop(struct chrm_event_loop *loop) {
  close(loop->epfd);
  loop->epfd = 0;
}

int chrm_event_loop_run(struct chrm_event_loop *loop) {
  int ret = 0;
  int n;
  struct epoll_event *events = loop->events;

  while (loop->epfd) {
    n = epoll_wait(loop->epfd, loop->events, MAX_EPOLL_EVENTS, -1);

    if (n == -1) {
      if (errno != EINTR) {
        chrm_log_errno(CHRM_LOG_ERROR, "epoll_wait failed");
        return -1;
      }
    }
  
    for (int i = 0; i < n; i++) {
      struct chrm_event_loop_resource *resource = events[i].data.ptr;
      if (events[i].events & EPOLLIN) {
        ret = resource->callback(loop, resource->fd, resource->userdata);
        switch (ret) {
          case CHRM_EVENT_ERROR_FATAL:
            goto out;

          case CHRM_EVENT_ERROR_FD_GONE:
            chrm_event_loop_del(loop, resource);
            break;
        }
          
      } else if (events[i].events & (EPOLLHUP | EPOLLERR))
        chrm_event_loop_del(loop, resource);
    }

  }

out:
  return ret;
}

