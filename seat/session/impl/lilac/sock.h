#ifndef CHARM_BACKEND_SEAT_SOCK_H
#define CHARM_BACKEND_SEAT_SOCK_H

#define LILAC_SOCKET_FLAGS SOCK_STREAM | SOCK_CLOEXEC
#define LILAC_SOCKET_PATH "/tmp/charm-lilac.sock"

#include <stdint.h>
	
#define LILAC_MSG_ACK 			  	1
#define LILAC_MSG_OPEN_SEAT 		2
#define LILAC_MSG_CLOSE_SEAT 	3
#define LILAC_MSG_OPEN_DEVICE 	4
#define LILAC_MSG_CLOSE_DEVICE	5
#define LILAC_MSG_ENABLE_SEAT 	6
#define LILAC_MSG_DISABLE_SEAT	7
#define LILAC_MSG_SWITCH_TO	  8
#define LILAC_MSG_ERROR 			  0xFF

#define LILAC_HEADER_SIZE		sizeof(struct lilac_msg_header)

struct lilac_msg_header {
	uint16_t op;
	uint16_t body_size;
};

struct lilac_msg {
	struct lilac_msg_header header;
	char body[384];
	int fd;
};

int sock_send(int fd, struct lilac_msg *params);
int sock_recv(int fd, struct lilac_msg *params);
int sock_send_recv(int fd, struct lilac_msg *msg, struct lilac_msg *resp);
int sock_send_error(int fd, const char *fmt, ...);

#endif
