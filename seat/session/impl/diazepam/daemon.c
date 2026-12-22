#include <assert.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <signal.h>
#include <grp.h>
#include <sys/stat.h>

#include "util/log.h"
#include "util/helpers.h"
#include "util/signal.h"
#include "util/event_loop.h"
#include "util/list.h"

#include "sock.h"
#include "vt.h"

#define MAX_DEVICES 256
static uint32_t __dev_id = 1;

#define __DRM_SET_MASTER  0x641e
#define __DRM_DROP_MASTER 0x641f

struct diazepam_device {
  int fd;
  uint32_t id;
  int is_drm;
};

struct diazepam_client {
  int fd;
  int vt;
  int vt_fd;
  size_t n_devices;
  chrm_list *devices;
};

struct diazepam_server {
  int fd;
  int cur_vt;
  struct chrm_event_loop *event_loop;
  chrm_list *clients;
  chrm_list *signals;
};

static void cleanup(int code, void *userdata) {
  struct diazepam_server *serv = userdata;

  if (serv->fd) {
    unlink(DIAZEPAM_SOCKET_PATH);
    close(serv->fd);
  }
  if (serv->clients) {
    struct diazepam_client *c;
    chrm_list_for_each(serv->clients, c) {
      vt_enable(c->vt_fd);
      chrm_list_destroy(c->devices);
    }
    chrm_list_destroy(serv->clients);
  }
  close(serv->fd);
  exit(code);
}

static void send_ack(int client_fd) {
  struct diazepam_msg msg = {0};
  msg.header.op = DIAZEPAM_MSG_ACK;
  assert(sock_send(client_fd, &msg) >= 0);
}

static void seat_enable(struct diazepam_server *serv, int client_fd, int vt) {
  struct diazepam_msg send_msg = {0};
  send_msg.header.op = DIAZEPAM_MSG_ENABLE_SEAT;

  serv->cur_vt = vt;
  sock_send(client_fd, &send_msg);
}

static void seat_disable(int client_fd) {
  struct diazepam_msg send_msg = {0};
  send_msg.header.op = DIAZEPAM_MSG_DISABLE_SEAT;

  sock_send(client_fd, &send_msg);

}

static int drm_ioctl(int fd, int req) {
  int ret;
  do {
      ret = ioctl(fd, req, NULL);
  } while (ret == -1 && (errno == EINTR || errno == EAGAIN));
  return ret;
}

static inline int drm_set_master(int fd) {
  return drm_ioctl(fd, __DRM_SET_MASTER);
}

static inline int drm_drop_master(int fd) {
  return drm_ioctl(fd, __DRM_DROP_MASTER);
}

static int drm_activate_master(struct diazepam_server *serv, int vt) {
  struct diazepam_client *c;
  chrm_list_for_each(serv->clients, c) {
    struct diazepam_device *d;
    chrm_list_for_each(c->devices, d) {
      if (d->is_drm) {
        int req = c->vt == vt ? drm_set_master(d->fd) : drm_drop_master(d->fd);
        if (req < 0) return -1;
      }
    }
  }
  return 0;
}

static struct diazepam_client *get_client_from_fd(struct diazepam_server *serv, int fd) {
  struct diazepam_client *c;
  chrm_list_for_each(serv->clients, c) {
    if (fd == c->fd) return c;
  }
  return NULL;
}

static void open_device(struct diazepam_server *serv, int client_fd, struct diazepam_msg *msg) {
  struct diazepam_client *client = get_client_from_fd(serv, client_fd);
  if (!client) {
    sock_send_error(client_fd, "no clients registered with fd %d", client_fd);
    return;
  }

  if (client->n_devices > MAX_DEVICES) {
    sock_send_error(client_fd, "can't open more than %d devices", MAX_DEVICES);
    return;
  }

  const char *path = msg->body;
  int is_drm = 0;
  if (starts_with(path, "/dev/dri/card")) {
    is_drm = 1;
  } else if (!starts_with(path, "/dev/input/event")) {
    sock_send_error(client_fd, "can't open %s. not allowed", path);
    return;
  }

  int fd = open(path, O_RDWR | O_NOCTTY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) {
    sock_send_error(client_fd, "failed to open %s: %s", path, strerror(errno));
    return;
  }

  if (drm_activate_master(serv, client->vt) < 0) {
    sock_send_error(client_fd, "drm_activate_master(%d) failed: %s", client->vt, strerror(errno));
    return;
  }

  struct diazepam_msg send_msg = {0};
  send_msg.fd = fd;
  send_msg.header.op = DIAZEPAM_MSG_ACK;
  *(uint32_t *)send_msg.body = __dev_id;
  send_msg.header.body_size = sizeof(__dev_id);

  struct diazepam_device d = {
    .fd = fd,
    .id = __dev_id++,
    .is_drm = is_drm,
  };

  chrm_list_push(client->devices, &d, sizeof(d));
  client->n_devices++;
  sock_send(client_fd, &send_msg);
}

static void close_device(struct diazepam_server *serv, int client_fd, struct diazepam_msg *msg) {
  struct diazepam_client *client = get_client_from_fd(serv, client_fd);
  if (!client) {
      sock_send_error(client_fd, "no clients registered with fd %d", client_fd);
      return;
  }

  uint32_t id = *(uint32_t *)msg->body;
  struct diazepam_device *d;
  chrm_list_for_each(client->devices, d) {
    if (d->id == id) {
      close(d->fd);
      client->n_devices--;
      chrm_list_remove(&client->devices, d);
      send_ack(client_fd);
      return;
    }
  }

  sock_send_error(client_fd, "invalid fd");
}

static void switch_to(struct diazepam_server *serv, int client_fd, struct diazepam_msg *msg) {
  int vt = *(int *)msg->body;

  struct diazepam_client *target = NULL;
  struct diazepam_client *c;
  chrm_list_for_each(serv->clients, c) {
    if (c->vt == vt) {
      vt_disable(c->vt_fd);
      target = c;
    } else if (c->fd == client_fd) {
      vt_enable(c->vt_fd);
    }
  }

  if (target && vt_switch_to(target->vt_fd, vt))
    sock_send_error(target->fd, "failed to switch to %d: %s", vt, strerror(errno));

  send_ack(client_fd);
}

static void vt_ack(struct diazepam_server *serv, struct diazepam_client *client, int acquire) {
  int ret;
  if (acquire) {
    seat_enable(serv, client->fd, client->vt);
    drm_activate_master(serv, client->vt);
    ret = vt_acquire(client->vt_fd);
  } else {
    seat_disable(client->fd); 
    ret = vt_release(client->vt_fd);
  }

  if (ret < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to %s vt %d", acquire ? "acquire" : "release", client->vt);
    sock_send_error(client->fd, "failed to %s vt %d", acquire ? "acquire" : "release", client->vt);
    return;
  }

}

static void on_vt_release(int sig, void *userdata) {
  chrm_log(CHRM_LOG_DEBUG, __PRETTY_FUNCTION__);
  struct diazepam_server *serv = userdata;
  int cur_vt = vt_get_current_num();

  struct diazepam_client *client;
  chrm_list_for_each(serv->clients, client) {
    if (client->vt == cur_vt) vt_ack(serv, client, 0);
  }
}

static void on_vt_activate(int sig, void *userdata) {
  chrm_log(CHRM_LOG_DEBUG, __PRETTY_FUNCTION__);
  struct diazepam_server *serv = userdata;
  int cur_vt = vt_get_current_num();

  struct diazepam_client *client;
  chrm_list_for_each(serv->clients, client) {
    if (client->vt == cur_vt) vt_ack(serv, client, 1);
  }
}

static void open_seat(struct diazepam_server *serv, int client_fd, struct diazepam_msg *msg) {
  int vt = vt_get_current_num();
  chrm_log(CHRM_LOG_DEBUG, "current vt number: %d", vt);

  struct diazepam_client *c;
  chrm_list_for_each(serv->clients, c) {
    if (c->vt == vt) {
      sock_send_error(client_fd, "there is already a client using vt %d", vt);
      return;
    }
  }

  int vt_fd = vt_open(vt);
  if (!vt_fd) {
    sock_send_error(client_fd, "failed to open vt %d", vt);
    goto err;
  }

  if (vt_disable(vt_fd) < 0) {
    sock_send_error(client_fd, "failed to disable vt %d", vt);
    goto err;
  }

  struct diazepam_client new_client = {
    .fd = client_fd,
    .vt = vt,
    .vt_fd = vt_fd,
    .devices = chrm_list_new(),
  };

  chrm_list_push(serv->clients, &new_client, sizeof(new_client));
  seat_enable(serv, client_fd, vt);
  return;

err:  
  close(vt_fd);

};

static void close_seat(struct diazepam_server *serv, int client_fd) {
  struct diazepam_client *client = get_client_from_fd(serv, client_fd);
  if (!client) {
    sock_send_error(client_fd, "no clients registered with fd %d", client_fd);
    return;
  }

  vt_enable(client->vt_fd);
  close(client->vt_fd);

  struct diazepam_device *d;
  chrm_list_for_each(client->devices, d)
    if (d->is_drm) drm_drop_master(d->fd);

  chrm_list_destroy(client->devices);
  chrm_list_remove(&serv->clients, client);

}

CHRM_EVENT_CALLBACK diazepam_client_callback(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct diazepam_server *serv = userdata;
  struct diazepam_msg msg;
  int n = sock_recv(fd, &msg);
  if (n <= 0) {
    close_seat(serv, fd);
    return CHRM_EVENT_ERROR_FD_GONE;
  }

  switch (msg.header.op) {
    case DIAZEPAM_MSG_OPEN_SEAT:
      open_seat(serv, fd, &msg);
      break;

    case DIAZEPAM_MSG_CLOSE_SEAT:
      close_seat(serv, fd);
      break;

    case DIAZEPAM_MSG_OPEN_DEVICE:
      open_device(serv, fd, &msg);
      break;

    case DIAZEPAM_MSG_CLOSE_DEVICE:
      close_device(serv, fd, &msg);
      break;

    case DIAZEPAM_MSG_SWITCH_TO:
      switch_to(serv, fd, &msg);
      break;
  }

  return CHRM_EVENT_OK;

}


CHRM_EVENT_CALLBACK seat_server_callback(struct chrm_event_loop *loop, int fd, void *userdata) {
  int client_fd = accept(fd, NULL, NULL);

  if (set_nonblocking(client_fd) == -1) {
    chrm_log(CHRM_LOG_WARNING, "failed to set client fd to non-blocking");
  }

  if (chrm_event_loop_add(loop, client_fd, diazepam_client_callback, userdata, NULL) == -1) {
    chrm_log(CHRM_LOG_ERROR, "chrm_event_loop_add failed");
    return CHRM_EVENT_ERROR_FATAL;
  }

  return CHRM_EVENT_OK;
} 

int main() {
  struct chrm_log_config cfg;
  cfg.level_mask = CHRM_LOG_ERROR | CHRM_LOG_DEBUG | CHRM_LOG_INFO | CHRM_LOG_WARNING;
  cfg.color = 1;
  chrm_log_setup(&cfg);

  struct diazepam_server serv;
                                                                  
  serv.clients = chrm_list_new();

  serv.fd = socket(AF_UNIX, DIAZEPAM_SOCKET_FLAGS, 0);
  if (serv.fd == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket failed");
    goto error_socket;
  }

  struct sockaddr_un sock_addr = {0};
  sock_addr.sun_family = AF_UNIX;
  snprintf(sock_addr.sun_path, sizeof(sock_addr.sun_path), DIAZEPAM_SOCKET_PATH);

  if (bind(serv.fd, (struct sockaddr *)&sock_addr, sizeof(sock_addr)) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "bind failed");
    goto error_socket;
  }
  
  if (listen(serv.fd, 16) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "listen failed");
    goto error;
  }

  serv.event_loop = chrm_event_loop_init();
  if (!serv.event_loop) {
    chrm_log(CHRM_LOG_ERROR, "chrm_event_loop_init failed");
    goto error;
  }

  struct group *grp = getgrnam("charm");
  if (!grp) {
    chrm_log(CHRM_LOG_ERROR, "'charm' group doesn't exist");
    goto error;
  }

  if (chmod(DIAZEPAM_SOCKET_PATH, 0770) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket chmod failed");
    goto error;
  }
  if (chown(DIAZEPAM_SOCKET_PATH, getuid(), grp->gr_gid) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket chown failed");
    goto error;
  }

  chrm_signal_handler_add(SIGUSR1, on_vt_release, &serv);
  chrm_signal_handler_add(SIGUSR2, on_vt_activate, &serv);
  chrm_signal_handler_add(SIGINT,  cleanup, &serv);

  chrm_event_loop_add(serv.event_loop, serv.fd, seat_server_callback, &serv, NULL);
  chrm_event_loop_run(serv.event_loop);

  cleanup(0, &serv);

error:
  cleanup(1, &serv);
  return 1;

error_socket:
  chrm_list_destroy(serv.clients);
  return 1;
}
