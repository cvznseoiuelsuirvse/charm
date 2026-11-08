#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <assert.h>

#include "wayland/display.h"

#include "util/event_loop.h"
#include "util/helpers.h"
#include "util/log.h"
#include "util/callback.h"

#define MAX_INTERFACES 2048
static const struct c_wl_interface *interfaces[MAX_INTERFACES];
static size_t                       n_interfaces = 0;

static const struct c_wl_interface *supported_interfaces[MAX_INTERFACES];
static size_t                       n_supported_interfaces = 0;

struct c_wl_display {
	char 	 socket_path[108];

	struct c_wl_interface *interfaces;
  c_list *cb;
  c_list *connections;
};

static int create_socket(struct c_wl_display *display) {
  int fd;
  const char *xdg_runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (!xdg_runtime_dir)
    xdg_runtime_dir = "/tmp";

  fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd == -1) {
    c_log_errno(C_LOG_ERROR, "socket failed");
    return -1;
  }

  struct sockaddr_un addr;
  addr.sun_family = AF_UNIX;

  for(size_t i = 0; i < 1000; i++) {
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/wayland-%ld", xdg_runtime_dir, i);
    if (access(addr.sun_path, F_OK) == -1) {
      char env_value[16];
      snprintf(env_value, sizeof(env_value), "wayland-%ld", i);

      if (setenv("WAYLAND_DISPLAY", env_value, 1) < 0) {
        c_log_errno(C_LOG_ERROR, "failed to set WAYLAND_DISPLAY env");
        goto error;
      }
      break;
    }
    addr.sun_path[0] = 0;
    
  }

  if (!*addr.sun_path) {
    c_log(C_LOG_ERROR, "all sockets are taken\n");
    goto error;
  }

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
    c_log_errno(C_LOG_ERROR, "bind failed");
    goto error;
  }

  if (listen(fd, 16) == -1) {
    c_log_errno(C_LOG_ERROR, "listen failed");
    goto error;
  }

  snprintf(display->socket_path, sizeof(display->socket_path), "%s", addr.sun_path);
  c_log(C_LOG_INFO, "created wayland socket at %s", display->socket_path);
  return fd;

error:
  unsetenv("WAYLAND_DISPLAY");
  close(fd);
  return -1;
}

inline void c_wl_interface_add(const struct c_wl_interface *interface) {
  assert(n_interfaces < MAX_INTERFACES);
  interfaces[n_interfaces++] = interface; 
}

inline const struct c_wl_interface *c_wl_interface_get(const char *interface_name) {
  for (size_t i = 0; i < n_interfaces; i++) {
    const struct c_wl_interface *interface = interfaces[i];
    if (STREQ(interface_name, interface->name)) return interface;
  }
  return NULL;
}

void c_wl_interface_support(const char *name, c_wl_interface_on_bind on_bind,
                            void *userdata) {
  assert(n_supported_interfaces < MAX_INTERFACES);

  struct c_wl_interface *iface = (struct c_wl_interface *)c_wl_interface_get(name);
  if (!iface) {
    c_log(C_LOG_ERROR, "%s interface not found", name);
    return;
  }

  iface->on_bind = on_bind;
  iface->on_bind_userdata = userdata;
  supported_interfaces[n_supported_interfaces++] = iface;
}

size_t c_wl_interface_get_all(const struct c_wl_interface ***ifaces) {
  *ifaces = interfaces;
  return n_interfaces;
};

size_t c_wl_interface_get_supported(const struct c_wl_interface ***ifaces) {
  *ifaces = supported_interfaces;
  return n_supported_interfaces;
};

void c_wl_interface_add_listener(const char *name, void *l, void *userdata) {
  struct c_wl_interface *iface = (struct c_wl_interface *)c_wl_interface_get(name);
  assert(iface);

  if (!iface->cb)
    iface->cb = c_list_new();
  c_callback_add(iface->cb, l, userdata);
}

C_EVENT_CALLBACK client_epoll_callback(struct c_event_loop *loop, int fd, void *data) {
  struct c_wl_connection *conn = data;
  struct c_wl_display *display = c_wl_connection_get_display(conn);
  int ret;

  ret = c_wl_connection_dispatch(conn);
  if (ret) goto out;

  ret = c_wl_connection_flush(conn);
  if (ret == -1) {
    ret = DISPATCH_CLIENT_ERR;
  }

out:
  switch (ret) {
    case DISPATCH_FATAL_ERR:
      c_callback_notify_all(display->cb, c_wl_display_events, connection_gone, conn);
      c_list_remove(&display->connections, conn);
      c_wl_connection_free(conn);
      return C_EVENT_ERROR_FATAL;

    case DISPATCH_PROTO_ERR:
      c_wl_error_send(conn);
      return C_EVENT_OK;

    case DISPATCH_CLIENT_ERR:
      c_callback_notify_all(display->cb, c_wl_display_events, connection_gone, conn);
      c_list_remove(&display->connections, conn);
      c_wl_connection_free(conn);
      return C_EVENT_ERROR_FD_GONE;

    default:
      return C_EVENT_OK;
  }
}

C_EVENT_CALLBACK server_epoll_callback(struct c_event_loop *loop, int fd, void *data) {
  struct c_wl_display *display = data;
  int client_fd = accept(fd, NULL, NULL);

  if (set_nonblocking(client_fd) == -1) {
    c_log(C_LOG_WARNING, "failed to set client fd to non-blocking");
  }
  
  struct c_wl_connection *connection = c_wl_connection_init(client_fd, display);
  if (!connection) {
    c_log(C_LOG_ERROR, "c_wl_connection_init failed");
    return C_EVENT_ERROR_FATAL;
  }
  

  if (c_event_loop_add(loop, client_fd, client_epoll_callback, connection) == -1) {
    c_log(C_LOG_ERROR, "c_event_loop_add failed");
    return C_EVENT_ERROR_FATAL;
  }

  c_list_push(display->connections, connection, 0);
  c_callback_notify_all(display->cb, c_wl_display_events, connection_new, connection);

  return C_EVENT_OK;
}

void c_wl_display_listen(struct c_wl_display *display, struct c_wl_display_events *listeners, void *userdata) {
  c_callback_add(display->cb, listeners, userdata);
}

struct c_wl_display *c_wl_display_init(struct c_event_loop *loop) {
  struct c_wl_display *display = calloc(1, sizeof(*display));
  if (!display) {
    c_log(C_LOG_ERROR, "failed to calloc");
    return NULL;
  }

  int fd = create_socket(display);
  if (fd == -1) {
    c_log(C_LOG_ERROR, "failed to set client fd to non-blocking");
    free(display);
    return NULL;
  }

  c_event_loop_add(loop, fd, server_epoll_callback, display);

  display->connections = c_list_new();

  c_wl_interface_support("wl_compositor", NULL, NULL);
  c_wl_interface_support("wl_subcompositor", NULL, NULL);
  c_wl_interface_support("xdg_wm_base", NULL, NULL);

  return display;

}

void c_wl_display_free(struct c_wl_display *display) {
  if (*display->socket_path) unlink(display->socket_path);

  if (display->connections) {
    struct c_wl_connection *conn;
    c_list_for_each(display->connections, conn) {
      c_wl_connection_free(conn);
    }
    c_list_destroy(display->connections);
  }

  for (size_t i = 0; i < n_interfaces; i++) {
    const struct c_wl_interface *interface = interfaces[i];
    if (interface->cb) c_list_destroy(interface->cb);
  }
    
  unsetenv("WAYLAND_DISPLAY");
  free(display);
}
