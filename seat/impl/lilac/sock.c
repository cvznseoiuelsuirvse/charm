#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <stdio.h>
#include <stdarg.h>
#include <assert.h>
#include <string.h>
#include <unistd.h>

#include "sock.h"
#include "util/log.h"

const char *op_to_string(int op) {
  switch (op) {
  case LILAC_CLNT_OPEN_SEAT:
    return "LILAC_CLNT_OPEN_SEAT";
  case LILAC_CLNT_CLOSE_SEAT:
    return "LILAC_CLNT_CLOSE_SEAT";
  case LILAC_CLNT_OPEN_DEVICE:
    return "LILAC_CLNT_OPEN_DEVICE";
  case LILAC_CLNT_CLOSE_DEVICE:
    return "LILAC_CLNT_CLOSE_DEVICE";
  case LILAC_CLNT_SWITCH_TO:
    return "LILAC_CLNT_SWITCH_TO";
  case LILAC_CLNT_DISABLE_SEAT:
    return "LILAC_CLNT_DISABLE_SEAT";
  case LILAC_SERV_OPEN_DEVICE:
    return "LILAC_SERV_OPEN_DEVICE";
  case LILAC_SERV_CLOSE_DEVICE:
    return "LILAC_SERV_CLOSE_DEVICE";
  case LILAC_SERV_DISABLE_SEAT:
    return "LILAC_SERV_DISABLE_SEAT";
  case LILAC_SERV_ENABLE_SEAT:
    return "LILAC_SERV_ENABLE_SEAT";
  case LILAC_MSG_ERROR:
    return "LILAC_MSG_ERROR";
  default:
    return "UNKNOWN";
  }
}


int sock_send(int fd, struct lilac_msg *msg) {
  struct lilac_msg_header header = msg->header;
  size_t buffer_size = LILAC_HEADER_SIZE + header.body_size;
  chrm_log(CHRM_LOG_DEBUG, "SEND %s", op_to_string(msg->header.op));

  if (msg->fd > 0) {
    struct msghdr m;
    char cmsg[CMSG_SPACE(sizeof(int))];

    memset(cmsg, 0, CMSG_SPACE(sizeof(int)));
    memset(&m, 0, sizeof(struct msghdr));

    struct iovec e = {msg, buffer_size};
    m.msg_iov = &e;
    m.msg_iovlen = 1;
    m.msg_control = cmsg;
    m.msg_controllen = CMSG_SPACE(sizeof(int));

    struct cmsghdr *c = CMSG_FIRSTHDR(&m);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(msg->fd));
    *(int *)CMSG_DATA(c) = msg->fd;

    return sendmsg(fd, &m, MSG_NOSIGNAL);
  }

  return send(fd, msg, buffer_size, MSG_NOSIGNAL);
}

int sock_recv(int fd, struct lilac_msg *msg) {
  char cmsg[CMSG_SPACE(sizeof(int))];

  struct iovec e[1];
  e[0].iov_base = msg;
  e[0].iov_len = sizeof(*msg);

  struct msghdr m = {0};
  m.msg_iov = e; 
  m.msg_iovlen = 1; 
  m.msg_control = cmsg; 
  m.msg_controllen = sizeof(cmsg); 

  ssize_t n = recvmsg(fd, &m, 0);
  if (n <= 0) return n;

  struct cmsghdr *c = CMSG_FIRSTHDR(&m);
  if (c != NULL){
    msg->fd = *(int *)CMSG_DATA(c);
  }

  assert(msg->header.body_size <= sizeof(msg->body));
  chrm_log(CHRM_LOG_DEBUG, "RECV %s", op_to_string(msg->header.op));
  return n;
  
}

int sock_send_error(int fd, const char *fmt, ...) {
  int ret = 0;
  va_list args;
  va_start(args, fmt);

  struct lilac_msg msg = {0};
  msg.header.op = LILAC_MSG_ERROR;
  vsnprintf(msg.body, sizeof(msg.body), fmt, args);
  msg.header.body_size = strlen(msg.body);

  ret = sock_send(fd, &msg);

  return ret;
}

int sock_send_recv(int fd, struct lilac_msg *msg, struct lilac_msg *resp) {
  if (sock_send(fd, msg) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to send %s message", op_to_string(msg->header.op));
    return -1;
  }

  if (sock_recv(fd, resp) < 0) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to receive message");
    return -1;
  }

  if (resp->header.op == LILAC_MSG_ERROR) {
    chrm_log(CHRM_LOG_ERROR, "%s error: %s", op_to_string(msg->header.op), resp->body);
    return -1;
  }

  return 0;
}
