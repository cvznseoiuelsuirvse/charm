#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "sock.h"
#include "seat/session/seat.h"

#include "util/log.h"

struct diazepam_backend {
  int fd;
  struct chrm_session_seat_listener *listener;
  void *listener_data;
};

static int server_connect() {
  struct sockaddr_un sock_addr;
  int fd = socket(AF_UNIX, DIAZEPAM_SOCKET_FLAGS, 0);
  memset(&sock_addr, 0, sizeof(sock_addr));
  sock_addr.sun_family = AF_UNIX;
  snprintf(sock_addr.sun_path, sizeof(sock_addr.sun_path), "%s", DIAZEPAM_SOCKET_PATH);

  if (connect(fd, (struct sockaddr *)&sock_addr, sizeof(sock_addr)) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to connect to the socket");
    return -1;
  }
  return fd;
}

static int seat_open(void **backend, struct chrm_session_seat_listener *listener, void *listener_data) {
  int fd = server_connect();
  if (fd < 0) return -1;

  struct diazepam_backend *_backend = calloc(1, sizeof(*_backend));
  if (!_backend) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    return -1;
  }

  _backend->fd = fd;
  _backend->listener = listener;
  _backend->listener_data = listener_data;

  struct diazepam_msg msg = {0};
  msg.header.op = DIAZEPAM_MSG_OPEN_SEAT;

  if (sock_send(fd, &msg) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open seat");
    goto error_seat;
  }

  *backend = _backend;
  return 0;

error_seat:
  free(_backend);
  close(fd);
  return -1; 
}

static void seat_close(void *backend) {
  struct diazepam_backend *b = backend;

  struct diazepam_msg msg = {0};
  msg.header.op = DIAZEPAM_MSG_CLOSE_SEAT;
  sock_send(b->fd, &msg);
  free(backend);
}

static int seat_dispatch(void *backend) {
  struct diazepam_backend *b = backend;

  struct diazepam_msg msg;
  sock_recv(b->fd, &msg);

  switch (msg.header.op) {
    case DIAZEPAM_MSG_ENABLE_SEAT: 
      if (b->listener->seat_enable)
        b->listener->seat_enable(NULL, b->listener_data);
      chrm_log(CHRM_LOG_DEBUG, "seat enabled");
      return 0;

    case DIAZEPAM_MSG_DISABLE_SEAT: 
      if (b->listener->seat_disable)
        b->listener->seat_disable(NULL, b->listener_data);
      chrm_log(CHRM_LOG_DEBUG, "seat disabled");
      return 0;

    case DIAZEPAM_MSG_ERROR: 
      chrm_log(CHRM_LOG_ERROR, "%s", msg.body);
      return -1;

    default: 
      chrm_log(CHRM_LOG_WARNING, "received invalid op: %d", msg.header.op);
      return -1;
  }
}

static int seat_open_device(void *backend, const char *path, int *fd) {
  struct diazepam_backend *b = backend;

  struct diazepam_msg msg = {0};
  msg.header.op = DIAZEPAM_MSG_OPEN_DEVICE;
  msg.header.body_size = strlen(path) + 1;
  snprintf(msg.body, sizeof(msg.body), "%s", path);

  struct diazepam_msg resp;
  if (sock_send_recv(b->fd, &msg, &resp)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open device %s", path);
    return -1;
  }

  *fd = resp.fd;
  return *(int *)resp.body;
}

static int seat_close_device(void *backend, int id) {
  struct diazepam_backend *b = backend;

  struct diazepam_msg msg = {0};
  msg.header.op = DIAZEPAM_MSG_CLOSE_DEVICE;
  msg.header.body_size = sizeof(id);
  *(int *)msg.body = id;

  struct diazepam_msg resp;
  if (sock_send_recv(b->fd, &msg, &resp)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to close device %d", id);
    return -1;
  }

  return 0;
}


static int seat_get_fd(void *backend) {
  struct diazepam_backend *b = backend;
  return b->fd;
}

static int seat_switch_vt(void *backend, int vt) {
  struct diazepam_backend *b = backend;
  struct diazepam_msg msg = {0};

  msg.header.op = DIAZEPAM_MSG_SWITCH_TO;
  msg.header.body_size = sizeof(vt);
  *(int *)msg.body = vt;

  struct diazepam_msg resp;
  if (sock_send_recv(b->fd, &msg, &resp)) {
    chrm_log(CHRM_LOG_ERROR, "failed to switch to fd %d", vt);
    return -1;
  }

  return 0;
}

const struct chrm_session_seat_impl diazepam_impl = {
  .open = seat_open,
  .close = seat_close,
  .open_device = seat_open_device,
  .close_device = seat_close_device,
  .dispatch = seat_dispatch,
  .get_fd = seat_get_fd,
  .switch_vt = seat_switch_vt,
};
