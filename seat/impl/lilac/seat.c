#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "sock.h"
#include "seat/seat.h"

#include "util/log.h"

struct lilac_backend {
  int fd;

  chrm_session_seat_enable seat_enable;
  chrm_session_seat_enable seat_disable;
  void *userdata;
};

static int server_connect() {
  struct sockaddr_un sock_addr;
  int fd = socket(AF_UNIX, LILAC_SOCKET_FLAGS, 0);
  memset(&sock_addr, 0, sizeof(sock_addr));
  sock_addr.sun_family = AF_UNIX;
  snprintf(sock_addr.sun_path, sizeof(sock_addr.sun_path), "%s", LILAC_SOCKET_PATH);

  if (connect(fd, (struct sockaddr *)&sock_addr, sizeof(sock_addr)) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to connect to the socket");
    return -1;
  }
  return fd;
}

static int seat_open(void **backend, chrm_session_seat_enable enable, chrm_session_seat_disable disable, void *data) {
  int fd = server_connect();
  if (fd < 0) return -1;

  struct lilac_backend *lilac = calloc(1, sizeof(*lilac));
  if (!lilac) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return -1;
  }

  lilac->fd = fd;
  lilac->seat_enable = enable;
  lilac->seat_disable = disable;
  lilac->userdata = data;

  struct lilac_msg msg = {0};
  msg.header.op = LILAC_CLNT_OPEN_SEAT;

  if (sock_send(fd, &msg) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open seat");
    goto error_seat;
  }

  *backend = lilac;
  return 0;

error_seat:
  close(fd);
  return -1; 
}

static void seat_close(void *backend) {
  struct lilac_backend *b = backend;

  struct lilac_msg msg = {0};
  msg.header.op = LILAC_CLNT_CLOSE_SEAT;
  sock_send(b->fd, &msg);
  free(backend);
}

static int seat_dispatch(void *backend) {
  struct lilac_backend *b = backend;

  struct lilac_msg msg;
  sock_recv(b->fd, &msg);

  switch (msg.header.op) {
    case LILAC_SERV_ENABLE_SEAT: 
      if (b->seat_enable)
        b->seat_enable(b->userdata);
      chrm_log(CHRM_LOG_DEBUG, "seat enabled");
      return 0;

    case LILAC_SERV_DISABLE_SEAT: 
      if (b->seat_disable)
        b->seat_disable(b->userdata);
      msg.header.op = LILAC_CLNT_DISABLE_SEAT;
      msg.header.body_size = 0;
      sock_send(b->fd, &msg);
      chrm_log(CHRM_LOG_DEBUG, "seat disabled");
      return 0;

    case LILAC_MSG_ERROR: 
      chrm_log(CHRM_LOG_ERROR, "[lilac d] %s", msg.body);
      return -1;

    default: 
      chrm_log(CHRM_LOG_WARNING, "received invalid op: %d", msg.header.op);
      return -1;
  }
}

static int seat_open_device(void *backend, const char *path, int *fd) {
  struct lilac_backend *b = backend;

  struct lilac_msg msg = {0};
  msg.header.op = LILAC_CLNT_OPEN_DEVICE;
  msg.header.body_size = strlen(path) + 1;
  snprintf(msg.body, sizeof(msg.body), "%s", path);

  struct lilac_msg resp;
  if (sock_send_recv(b->fd, &msg, &resp)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open device %s", path);
    return -1;
  }

  *fd = resp.fd;
  return *(int *)resp.body;
}

static int seat_close_device(void *backend, int id) {
  struct lilac_backend *b = backend;

  struct lilac_msg msg = {0};
  msg.header.op = LILAC_CLNT_CLOSE_DEVICE;
  msg.header.body_size = sizeof(id);
  *(int *)msg.body = id;

  struct lilac_msg resp;
  if (sock_send_recv(b->fd, &msg, &resp) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to close device %d", id);
    return -1;
  }

  return 0;
}

static int seat_get_fd(void *backend) {
  struct lilac_backend *b = backend;
  return b->fd;
}

static int seat_switch_vt(void *backend, int vt) {
  struct lilac_backend *b = backend;
  struct lilac_msg msg = {0};

  msg.header.op = LILAC_CLNT_SWITCH_TO;
  msg.header.body_size = sizeof(vt);
  *(int *)msg.body = vt;

  if (sock_send(b->fd, &msg) < 0) {
    chrm_log(CHRM_LOG_ERROR, "failed to switch to fd %d", vt);
    return -1;
  }

  return 0;
}

const struct chrm_session_seat_impl lilac_impl = {
  .open = seat_open,
  .close = seat_close,
  .open_device = seat_open_device,
  .close_device = seat_close_device,
  .dispatch = seat_dispatch,
  .get_fd = seat_get_fd,
  .switch_vt = seat_switch_vt,
};
