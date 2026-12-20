#ifndef CHARM_WAYLAND_DISPLAY_H
#define CHARM_WAYLAND_DISPLAY_H

#include "wayland/server.h"
#include "util/event_loop.h"

#define CHRM_WL_INTERFACE_REGISTER(interface, version, n_requests, destructor,    \
                                ...)                                           \
  struct chrm_wl_interface interface##_interface = {                              \
      #interface, version,    NULL,       NULL,                                \
      NULL,       destructor, n_requests, {__VA_ARGS__}};                      \
  __attribute__((constructor)) static void interface##_register(void) {        \
    chrm_wl_interface_add(&interface##_interface);                                \
  }

typedef void*(*chrm_wl_interface_on_bind)(struct chrm_wl_connection *, struct chrm_wl_object *, void *);
struct chrm_wl_interface {
	char name[256];
	chrm_wl_uint version;

  chrm_wl_interface_on_bind on_bind;
  void *on_bind_userdata;
  chrm_list *cb; // struct chrm_callback *

  int destructor_request;
	size_t 	n_requests;
	struct chrm_wl_request requests[];
};

void chrm_wl_interface_add(const struct chrm_wl_interface *interface);
void chrm_wl_interface_add_listener(const char *, void *, void *);
const struct chrm_wl_interface *chrm_wl_interface_get(const char *interface_name);
void chrm_wl_interface_support(const char *name, chrm_wl_interface_on_bind on_bind, void *userdata);

size_t chrm_wl_interface_get_all(const struct chrm_wl_interface ***ifaces);
size_t chrm_wl_interface_get_supported(const struct chrm_wl_interface ***ifaces);

// may be useful may be not
struct chrm_wl_display_events {
  void (*connection_new)(struct chrm_wl_connection *conn, void *userdata);
  void (*connection_gone)(struct chrm_wl_connection *conn, void *userdata);
};

struct chrm_wl_display;
struct chrm_wl_display *chrm_wl_display_init(struct chrm_event_loop *loop);
void chrm_wl_display_free(struct chrm_wl_display *display);
void chrm_wl_display_listen(struct chrm_wl_display *display, struct chrm_wl_display_events *listeners, void *userdata);
#endif
