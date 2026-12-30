#ifndef CHARM_BACKEND_SEAT_SOCK_H
#define CHARM_BACKEND_SEAT_SOCK_H

#define LILAC_SOCKET_FLAGS SOCK_STREAM | SOCK_CLOEXEC
#define LILAC_SOCKET_PATH "/tmp/charm-lilac.sock"

#include <stdint.h>
	
#define LILAC_CLNT_OPEN_SEAT 		    1
#define LILAC_CLNT_CLOSE_SEAT 	    2
#define LILAC_CLNT_OPEN_DEVICE 	    3
#define LILAC_CLNT_CLOSE_DEVICE	    4
#define LILAC_CLNT_SWITCH_TO	      5
#define LILAC_CLNT_DISABLE_SEAT     6
#define LILAC_SERV_OPEN_DEVICE 	    3 << 2
#define LILAC_SERV_CLOSE_DEVICE	    4 << 2
#define LILAC_SERV_DISABLE_SEAT	    6 << 2
#define LILAC_SERV_ENABLE_SEAT 	    7 << 2
#define LILAC_MSG_ERROR 			      1 << 8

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

const char *op_to_string(int op);
int sock_send(int fd, struct lilac_msg *params);
int sock_recv(int fd, struct lilac_msg *params);
int sock_send_recv(int fd, struct lilac_msg *msg, struct lilac_msg *resp);
int sock_send_error(int fd, const char *fmt, ...);

#endif
