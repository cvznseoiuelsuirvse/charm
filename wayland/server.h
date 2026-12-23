#ifndef CHARM_WAYLAND_SERVER_H
#define CHARM_WAYLAND_SERVER_H

#include "wayland/types.h"
#include "util/map.h"
#include "util/bitmap.h"

#define DISPATCH_PROTO_ERR  -1
#define DISPATCH_FATAL_ERR  -2
#define DISPATCH_CLIENT_ERR -3
#define MAX_CMSG_FDS 256

#define CHRM_WL_OBJECT_NEW_SERVER_ID 0

#define CHRM_WL_CHECK_IF_REGISTERED(id, object)                                \
  (object) = chrm_wl_object_get(conn, (id));                                   \
  if (!(object))                                                               \
  chrm_wl_error_set_and_return(args[0].u, 0, "object %d is not registered",    \
                               (id))

#define CHRM_WL_CHECK_IF_NOT_REGISTERED(id)                                    \
  if (chrm_wl_object_get(conn, (id)))                                          \
  chrm_wl_error_set_and_return(args[0].u, 0,                                   \
                               "object %d is already registered", (id))

#define chrm_wl_error_set_and_return(object_id, code, msg, ...)                \
  do {                                                                         \
    _c_wl_error_set(object_id, code, "%s#%d: " msg, __func__,                  \
                    object_id __VA_OPT__(, ) __VA_ARGS__);                     \
    return DISPATCH_PROTO_ERR;                                                 \
  } while (0);

#define chrm_wl_self(conn, args) chrm_wl_object_get(conn, args[0].o)

#define CHRM_WL_DESTRUCTOR(conn, args)                                         \
  do {                                                                         \
    chrm_wl_object_del(conn, args[0].o);                                       \
    return 0;                                                                  \
  } while (0);

struct chrm_wl_display;

struct chrm_wl_connection {
  struct chrm_event_loop_resource *res;

	struct chrm_wl_display *display;
	int 	     client_fd;
	chrm_map     *objects;
	chrm_bitmap 	*client_id_pool;
	chrm_bitmap 	*server_id_pool;
  struct chrm_wl_connection_event_listener *listener;
  void *listener_data;

  uint8_t buffer[BUFFER_SIZE];
  size_t buffer_size;

  int send_fds[MAX_CMSG_FDS];
  size_t send_fd_n;
};

struct chrm_wl_message {
	chrm_wl_object_id id;
	uint32_t op;
	const char signature[16];
	const char event_name[128];
};

struct chrm_wl_request {
	char    name[256];
	int   (*impl)(struct chrm_wl_connection *, chrm_wl_args);
	size_t  nargs;
	char    signature[16];
};

struct chrm_wl_object *chrm_wl_object_add(struct chrm_wl_connection *conn,
                                    chrm_wl_new_id id, uint32_t version,
                                    const struct chrm_wl_interface *interface,
                                    void *data);
struct chrm_wl_object *chrm_wl_object_get(struct chrm_wl_connection *conn,
                                    chrm_wl_object_id id);
int chrm_wl_object_del(struct chrm_wl_connection *conn, chrm_wl_object_id id);

struct chrm_wl_connection *chrm_wl_connection_init(int client_fd,
                                             struct chrm_wl_display *display);
int chrm_wl_connection_free(struct chrm_wl_connection * conn);
int chrm_wl_connection_post(struct chrm_wl_connection * conn, struct chrm_wl_message * msg, size_t nargs, ...);
int chrm_wl_connection_flush(struct chrm_wl_connection *conn);
int chrm_wl_connection_dispatch(struct chrm_wl_connection * conn);
struct chrm_wl_display *chrm_wl_connection_get_display(struct chrm_wl_connection *
                                                 conn);
struct chrm_map *chrm_wl_connection_get_objects(struct chrm_wl_connection * conn);

int _c_wl_error_set(chrm_wl_object_id object_id, chrm_wl_int code, chrm_wl_string msg,
                    ...);
void chrm_wl_error_send(struct chrm_wl_connection * conn);

int chrm_wl_serial();

#endif
