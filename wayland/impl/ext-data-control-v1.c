#include <stdlib.h>

#include "wayland/display.h"
#include "wayland/proto/wayland.h"
#include "wayland/proto/ext-data-control-v1.h"
#include "wayland/impl/ext-data-control-v1.h"
#include "wayland/server.h"
#include "util/mem.h"
#include "util/helpers.h"

int ext_data_control_manager_v1_get_data_device(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wlr_data_device_id = args[1].n;
  struct chrm_wl_object *wlr_data_device;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wlr_data_device_id, wlr_data_device);

  struct chrm_wl_object *wl_seat;
  CHRM_WL_CHECK_IF_REGISTERED(args[2].o, wl_seat);

  struct chrm_ext_data_control_device *data_device = chrm_malloc(sizeof(*data_device));
  if (!data_device)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate a new data device");

  data_device->obj =
      chrm_wl_object_add(conn, wlr_data_device_id, self->version,
                      chrm_wl_interface_get("ext_data_control_device_v1"), data_device);
  return 0;
}

int ext_data_control_device_v1_set_primary_selection(struct chrm_wl_connection *conn, chrm_wl_args args) { return 0;}

int ext_data_control_device_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_data_control_device *data_device = self->data;

  if (data_device->selection) chrm_unref(data_device->selection);
  if (data_device->primary_selection) chrm_unref(data_device->primary_selection);

  chrm_wl_object_del(conn, self->id);
  return 0;
}

int ext_data_control_manager_v1_create_data_source(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wlr_data_source_id = args[1].n;
  struct chrm_wl_object *wlr_data_source;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wlr_data_source_id, wlr_data_source);

  struct chrm_ext_data_control_source *data_source = chrm_malloc(sizeof(*data_source));
  if (!data_source)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate a new data source");

  data_source->obj =
      chrm_wl_object_add(conn, wlr_data_source_id, self->version,
                      chrm_wl_interface_get("ext_data_control_source_v1"), data_source);

  return 0;
}

int ext_data_control_source_v1_offer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_data_control_source *data_source = self->data;

  chrm_wl_string mime_type = args[1].s;

  if (data_source->mimes >= LENGTH(data_source->mimetypes))
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION, "too many mime types");

  data_source->mimetypes[data_source->mimes++] = strdup(mime_type);
  return 0;

}

int ext_data_control_source_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_data_control_source *data_source = self->data;

  for (size_t i = 0; i < data_source->mimes; i++)
    free((char *)data_source->mimetypes[i]);

  chrm_wl_object_del(conn, args[0].o);
  return 0;
}


int ext_data_control_offer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
