#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <assert.h>

#include "wayland/display.h"
#include "wayland/server.h"

#include "util/event_loop.h"
#include "util/helpers.h"
#include "util/log.h"
#include "util/callback.h"

#define MAX_INTERFACES 2048
static const struct chrm_wl_interface *interfaces[MAX_INTERFACES];
static size_t                       n_interfaces = 0;

static const struct chrm_wl_interface *supported_interfaces[MAX_INTERFACES];
static size_t                       n_supported_interfaces = 0;

struct chrm_wl_display {
	char 	 socket_path[108];

	struct chrm_wl_interface *interfaces;
  chrm_list *cb;
  chrm_list *connections;
};

static int create_socket(struct chrm_wl_display *display) {
  int fd;
  const char *xdg_runtime_dir = getenv("XDG_RUNTIME_DIR");
  if (!xdg_runtime_dir)
    xdg_runtime_dir = "/tmp";

  fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "socket failed");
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
        chrm_log_errno(CHRM_LOG_ERROR, "failed to set WAYLAND_DISPLAY env");
        goto error;
      }
      break;
    }
    addr.sun_path[0] = 0;
    
  }

  if (!*addr.sun_path) {
    chrm_log(CHRM_LOG_ERROR, "all sockets are taken\n");
    goto error;
  }

  if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "bind failed");
    goto error;
  }

  if (listen(fd, 16) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "listen failed");
    goto error;
  }

  snprintf(display->socket_path, sizeof(display->socket_path), "%s", addr.sun_path);
  chrm_log(CHRM_LOG_INFO, "created wayland socket at %s", display->socket_path);
  return fd;

error:
  unsetenv("WAYLAND_DISPLAY");
  close(fd);
  return -1;
}

inline void chrm_wl_interface_add(const struct chrm_wl_interface *interface) {
  assert(n_interfaces < MAX_INTERFACES);
  interfaces[n_interfaces++] = interface; 
}

inline const struct chrm_wl_interface *chrm_wl_interface_get(const char *interface_name) {
  for (size_t i = 0; i < n_interfaces; i++) {
    const struct chrm_wl_interface *interface = interfaces[i];
    if (STREQ(interface_name, interface->name)) return interface;
  }
  return NULL;
}

void chrm_wl_interface_support(const char *name, chrm_wl_interface_on_bind on_bind,
                            void *userdata) {
  assert(n_supported_interfaces < MAX_INTERFACES);

  struct chrm_wl_interface *iface = (struct chrm_wl_interface *)chrm_wl_interface_get(name);
  if (!iface) {
    chrm_log(CHRM_LOG_ERROR, "%s interface not found", name);
    return;
  }

  iface->on_bind = on_bind;
  iface->on_bind_userdata = userdata;
  supported_interfaces[n_supported_interfaces++] = iface;
}

size_t chrm_wl_interface_get_all(const struct chrm_wl_interface ***ifaces) {
  *ifaces = interfaces;
  return n_interfaces;
};

size_t chrm_wl_interface_get_supported(const struct chrm_wl_interface ***ifaces) {
  *ifaces = supported_interfaces;
  return n_supported_interfaces;
};

void chrm_wl_interface_add_listener(const char *name, void *l, void *userdata) {
  struct chrm_wl_interface *iface = (struct chrm_wl_interface *)chrm_wl_interface_get(name);
  assert(iface);

  if (!iface->cb)
    iface->cb = chrm_list_new();
  chrm_callback_add(iface->cb, l, userdata);
}

CHRM_EVENT_CALLBACK client_epoll_callback(struct chrm_event_loop *loop, int fd, void *data) {
  struct chrm_wl_connection *conn = data;
  struct chrm_event_loop_resource *res = conn->res;
  struct chrm_wl_display *display = chrm_wl_connection_get_display(conn);
  int ret;

  ret = chrm_wl_connection_dispatch(conn);
  if (ret) goto out;

  ret = chrm_wl_connection_flush(conn);
  if (ret == -1) {
    ret = DISPATCH_CLIENT_ERR;
  }

out:
  switch (ret) {
    case DISPATCH_FATAL_ERR:
      chrm_callback_notify_all(display->cb, chrm_wl_display_events, connection_gone, conn);
      chrm_list_remove(display->connections, conn);
      chrm_wl_connection_free(conn);
      chrm_event_loop_del(loop, res);
      return CHRM_EVENT_ERROR_FATAL;

    case DISPATCH_PROTO_ERR:
      chrm_wl_error_send(conn);
    case DISPATCH_CLIENT_ERR:
      chrm_callback_notify_all(display->cb, chrm_wl_display_events, connection_gone, conn);
      chrm_list_remove(display->connections, conn);
      chrm_wl_connection_free(conn);
      return CHRM_EVENT_ERROR_FD_GONE;

    default:
      return CHRM_EVENT_OK;
  }
}

CHRM_EVENT_CALLBACK server_epoll_callback(struct chrm_event_loop *loop, int fd, void *data) {
  struct chrm_wl_display *display = data;
  int client_fd = accept(fd, NULL, NULL);

  if (set_nonblocking(client_fd) == -1) {
    chrm_log(CHRM_LOG_WARNING, "failed to set client fd to non-blocking");
  }
  
  struct chrm_wl_connection *connection = chrm_wl_connection_init(client_fd, display);
  if (!connection) {
    chrm_log(CHRM_LOG_ERROR, "chrm_wl_connection_init failed");
    return CHRM_EVENT_ERROR_FATAL;
  }
  

  if (chrm_event_loop_add(loop, client_fd, client_epoll_callback, connection, &connection->res) == -1) {
    chrm_log(CHRM_LOG_ERROR, "chrm_event_loop_add failed");
    return CHRM_EVENT_ERROR_FATAL;
  }

  chrm_list_push(display->connections, connection, 0);
  chrm_callback_notify_all(display->cb, chrm_wl_display_events, connection_new, connection);

  return CHRM_EVENT_OK;
}

void chrm_wl_display_listen(struct chrm_wl_display *display, struct chrm_wl_display_events *listeners, void *userdata) {
  chrm_callback_add(display->cb, listeners, userdata);
}

struct chrm_wl_display *chrm_wl_display_init(struct chrm_event_loop *loop) {
  struct chrm_wl_display *display = calloc(1, sizeof(*display));
  if (!display) {
    chrm_log(CHRM_LOG_ERROR, "failed to calloc");
    return NULL;
  }

  int fd = create_socket(display);
  if (fd == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to set client fd to non-blocking");
    free(display);
    return NULL;
  }

  chrm_event_loop_add(loop, fd, server_epoll_callback, display, NULL);

  display->connections = chrm_list_new();
  display->cb = chrm_list_new();

  chrm_wl_interface_support("wl_compositor", NULL, NULL);
  chrm_wl_interface_support("wl_subcompositor", NULL, NULL);
  chrm_wl_interface_support("xdg_wm_base", NULL, NULL);
  return display;

}

void chrm_wl_display_free(struct chrm_wl_display *display) {
  if (*display->socket_path) unlink(display->socket_path);

  if (display->connections) {
    struct chrm_wl_connection *conn;
    chrm_list_for_each(display->connections, conn) {
      chrm_wl_connection_free(conn);
    }
    chrm_list_destroy(display->connections);
  }

  for (size_t i = 0; i < n_interfaces; i++) {
    const struct chrm_wl_interface *interface = interfaces[i];
    if (interface->cb) chrm_list_destroy(interface->cb);
  }
  
  chrm_list_destroy(display->cb);
    
  unsetenv("WAYLAND_DISPLAY");
  free(display);
}
