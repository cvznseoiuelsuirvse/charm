#include "wayland/types.h"
#include "wayland/server.h"
#include "wayland/display.h"
#include "wayland/impl/ext-image-capture-source-v1.h"

#include "util/mem.h"

int ext_output_image_capture_source_manager_v1_create_source(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id capture_source_id = args[1].n;
  struct chrm_wl_object *_capture_source;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(capture_source_id, _capture_source);

  struct chrm_wl_object *wl_output;
  CHRM_WL_CHECK_IF_REGISTERED(args[2].o, wl_output);

  struct chrm_ext_image_capture_source *capture_source = chrm_malloc(sizeof(*capture_source));
  if (!capture_source) {
    chrm_wl_error_set_and_return(
        self->id, WL_DISPLAY_ERROR_NO_MEMORY,
        "failed to allocate ext_image_capture_source_v1 object");
  }

  capture_source->output = wl_output->data;
  chrm_ref(wl_output->data);

  capture_source->obj =
      chrm_wl_object_add(conn, capture_source_id, self->version,
                      chrm_wl_interface_get("ext_image_capture_source_v1"), capture_source);
  return 0;
}

int ext_output_image_capture_source_manager_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  CHRM_WL_DESTRUCTOR(conn, args); 
}

int ext_image_capture_source_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { 
  struct chrm_ext_image_capture_source *capture_source = chrm_wl_self(conn, args)->data;

  chrm_unref(capture_source->output);
  capture_source->output = NULL;
  
  chrm_wl_object_del(conn, capture_source->obj->id);
  return 0;
}
