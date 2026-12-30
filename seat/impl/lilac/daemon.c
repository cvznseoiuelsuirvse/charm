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


#define __DRM_SET_MASTER  0x641e
#define __DRM_DROP_MASTER 0x641f

struct lilac_device {
  int fd;
  uint32_t id;
  int is_drm;
};

struct lilac_client {
  int fd;
  int vt;
  int vt_fd;
  struct chrm_event_loop_resource *res;

  chrm_list *devices;

  int disable_pending;
  int disabled;
};

struct lilac_server {
  int fd;
  int cur_vt;
  struct chrm_event_loop *event_loop;
  chrm_list *clients;
  chrm_list *signals;
  uint32_t dev_id;
};

static void cleanup(int code, void *userdata) {
  struct lilac_server *serv = userdata;

  if (serv->fd) {
    unlink(LILAC_SOCKET_PATH);
    close(serv->fd);
  }
  if (serv->clients) {
    struct lilac_client *c;
    chrm_list_for_each(serv->clients, c) {
      vt_enable(c->vt_fd);
      chrm_list_destroy(c->devices);
    }
    chrm_list_destroy(serv->clients);
  }
  close(serv->fd);
  exit(code);
}

static void send_ack(int client_fd, uint32_t ack) {
  struct lilac_msg msg = {0};
  msg.header.op = ack;
  assert(sock_send(client_fd, &msg) >= 0);
}

static void seat_enable(struct lilac_server *serv, int client_fd, int vt) {
  struct lilac_msg send_msg = {0};
  send_msg.header.op = LILAC_SERV_ENABLE_SEAT;

  serv->cur_vt = vt;
  sock_send(client_fd, &send_msg);
}

static int seat_disable(int client_fd) {
  struct lilac_msg send_msg = {0};
  send_msg.header.op = LILAC_SERV_DISABLE_SEAT;

  if (sock_send(client_fd, &send_msg) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to process client response on seat_disable");
    return -1;
  }

  return 0;
}

static int drm_ioctl(int fd, int req) {
  int ret;
  do {
      ret = ioctl(fd, req, NULL);
  } while (ret == -1 && (errno == EINTR || errno == EAGAIN));
  return ret;
}

static int drm_set_master(struct lilac_client *client) {
  struct lilac_device *d;
  chrm_list_for_each(client->devices, d) {
    if (d->is_drm) {
      return drm_ioctl(d->fd, __DRM_SET_MASTER);
    }
  }
  return 0;
}

static int drm_drop_master(struct lilac_client *client) {
  struct lilac_device *d;
  chrm_list_for_each(client->devices, d) {
    if (d->is_drm) {
      return drm_ioctl(d->fd, __DRM_DROP_MASTER);
    }
  }
  return 0;
}

static struct lilac_client *get_client_from_fd(struct lilac_server *serv, int fd) {
  struct lilac_client *c;
  chrm_list_for_each(serv->clients, c) {
    if (fd == c->fd) return c;
  }
  return NULL;
}

static void open_device(struct lilac_server *serv, int client_fd, struct lilac_msg *msg) {
  struct lilac_client *client = get_client_from_fd(serv, client_fd);
  if (!client) {
    sock_send_error(client_fd, "no clients registered with fd %d", client_fd);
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

  struct lilac_msg send_msg = {0};
  send_msg.fd = fd;
  send_msg.header.op = LILAC_SERV_OPEN_DEVICE;
  *(uint32_t *)send_msg.body = ++serv->dev_id;
  send_msg.header.body_size = sizeof(serv->dev_id);

  struct lilac_device d = {
    .fd = fd,
    .id = serv->dev_id,
    .is_drm = is_drm,
  };

  chrm_list_push(client->devices, &d, sizeof(d));
  if (is_drm && drm_set_master(client) < 0) {
    sock_send_error(client_fd, "drm_activate_master(%d) failed: %s", client->vt, strerror(errno));
    return;
  }

  sock_send(client_fd, &send_msg);
}

static void close_device(struct lilac_server *serv, int client_fd, struct lilac_msg *msg) {
  struct lilac_client *client = get_client_from_fd(serv, client_fd);
  if (!client) {
    sock_send_error(client_fd, "no clients registered with fd %d", client_fd);
    return;
  }

  uint32_t id = *(uint32_t *)msg->body;
  struct lilac_device *d;
  chrm_list_for_each(client->devices, d) {
    if (d->id == id) {
      if (d->is_drm) {
        drm_ioctl(d->fd, __DRM_DROP_MASTER);
      }
      close(d->fd);
      chrm_list_remove(client->devices, d);
      send_ack(client->fd, LILAC_SERV_CLOSE_DEVICE);
      return;
    }
  }

  sock_send_error(client_fd, "invalid device id. no devices with id %d was found", id);
}

static void switch_to(struct lilac_server *serv, int client_fd, struct lilac_msg *msg) {
  int vt = *(int *)msg->body;

  struct lilac_client *client = get_client_from_fd(serv, client_fd);

  if (vt_switch_to(client->vt_fd, vt))
    sock_send_error(client_fd, "failed to switch to %d: %s", vt, strerror(errno));
}

static void on_vt_release(int sig, void *userdata) {
  chrm_log(CHRM_LOG_DEBUG, __PRETTY_FUNCTION__);
  struct lilac_server *serv = userdata;
  int cur_vt = vt_get_current_num();

  struct lilac_client *client;
  chrm_list_for_each(serv->clients, client) {
    if (client->vt == cur_vt) {
      seat_disable(client->fd); 
      client->disable_pending = 1;
    }
  }
}

static void on_vt_acquire(int sig, void *userdata) {
  chrm_log(CHRM_LOG_DEBUG, __PRETTY_FUNCTION__);
  struct lilac_server *serv = userdata;
  int cur_vt = vt_get_current_num();

  struct lilac_client *client;
  chrm_list_for_each(serv->clients, client) {
    if (client->vt == cur_vt)  {
      drm_set_master(client);
      seat_enable(serv, client->fd, client->vt);
      int ret = vt_acquire(client->vt_fd);

      if (ret < 0) {
        chrm_log_errno(CHRM_LOG_ERROR, "failed to acquire vt %d", client->vt);
        sock_send_error(client->fd, "failed to acquire vt %d", client->vt);
      }

      return;
    }
  }
}

static void open_seat(struct lilac_server *serv, int client_fd, struct lilac_msg *msg) {
  int vt = vt_get_current_num();
  chrm_log(CHRM_LOG_DEBUG, "current vt number: %d", vt);

  struct lilac_client *c;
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
  
  struct lilac_client *client = get_client_from_fd(serv, client_fd);
  client->vt = vt;
  client->vt_fd = vt_fd;

  seat_enable(serv, client_fd, vt);
  return;

err:  
  close(vt_fd);

};

static void close_seat(struct lilac_server *serv, int client_fd) {
  struct lilac_client *client = get_client_from_fd(serv, client_fd);
  if (!client) return;

  if (client->vt_fd) {
    vt_enable(client->vt_fd);
    close(client->vt_fd);
  }

  drm_drop_master(client);

  chrm_list_destroy(client->devices);
  chrm_event_loop_del(serv->event_loop, client->res);
  chrm_list_remove(serv->clients, client);
}

CHRM_EVENT_CALLBACK lilac_client_callback(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct lilac_server *serv = userdata;
  struct lilac_msg msg;

  int n = sock_recv(fd, &msg);
  if (n <= 0) {
    close_seat(serv, fd);
    return CHRM_EVENT_OK;
  }

  struct lilac_client *client = get_client_from_fd(serv, fd);

  switch (msg.header.op) {
    case LILAC_CLNT_OPEN_SEAT:
      open_seat(serv, fd, &msg);
      break;

    case LILAC_CLNT_CLOSE_SEAT:
      close_seat(serv, fd);
      break;

    case LILAC_CLNT_OPEN_DEVICE:
      open_device(serv, fd, &msg);
      break;

    case LILAC_CLNT_CLOSE_DEVICE:
      close_device(serv, fd, &msg);
      break;

    case LILAC_CLNT_SWITCH_TO:
      switch_to(serv, fd, &msg);
      break;

    case LILAC_CLNT_DISABLE_SEAT:
      if (client->disable_pending) {
        drm_drop_master(client);
        if (vt_release(client->vt_fd) < 0) {
          sock_send_error(client->fd, "failed to release display");
          chrm_log_errno(CHRM_LOG_ERROR, "failed to release display");
        }
        client->disable_pending = 0;
        client->disabled = 1;
      }
  }

  return CHRM_EVENT_OK;

}


CHRM_EVENT_CALLBACK seat_server_callback(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct lilac_server *serv = userdata;
  int client_fd = accept(fd, NULL, NULL);

  if (set_nonblocking(client_fd) == -1) {
    chrm_log(CHRM_LOG_WARNING, "failed to set client fd to non-blocking");
  }

  struct lilac_client new_client = {
    .fd = client_fd,
    .devices = chrm_list_new(),
  };
  struct lilac_client *client_cpy = chrm_list_push(serv->clients, &new_client, sizeof(new_client));

  if (chrm_event_loop_add(loop, client_fd, lilac_client_callback, userdata, &client_cpy->res) == -1) {
    chrm_log(CHRM_LOG_ERROR, "chrm_event_loop_add failed");
    chrm_list_remove(serv->clients, client_cpy); 
    return CHRM_EVENT_ERROR_FATAL;
  }

  return CHRM_EVENT_OK;
} 

int main() {
  struct chrm_log_config cfg;
  cfg.level_mask = CHRM_LOG_ERROR | CHRM_LOG_DEBUG | CHRM_LOG_INFO | CHRM_LOG_WARNING;
  cfg.color = 1;
  chrm_log_setup(&cfg);

  struct lilac_server serv;
                                                                  
  serv.clients = chrm_list_new();

  serv.fd = socket(AF_UNIX, LILAC_SOCKET_FLAGS, 0);
  if (serv.fd == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket failed");
    goto error_socket;
  }

  struct sockaddr_un sock_addr = {0};
  sock_addr.sun_family = AF_UNIX;
  snprintf(sock_addr.sun_path, sizeof(sock_addr.sun_path), LILAC_SOCKET_PATH);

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

  if (chmod(LILAC_SOCKET_PATH, 0770) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket chmod failed");
    goto error;
  }
  if (chown(LILAC_SOCKET_PATH, getuid(), grp->gr_gid) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket chown failed");
    goto error;
  }

  chrm_signal_handler_add(SIGUSR1, on_vt_release, &serv);
  chrm_signal_handler_add(SIGUSR2, on_vt_acquire, &serv);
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
