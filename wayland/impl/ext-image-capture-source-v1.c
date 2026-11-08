#include "wayland/types.h"
#include "wayland/server.h"
#include "wayland/display.h"
#include "wayland/impl/ext-image-capture-source-v1.h"

#include "util/mem.h"

int ext_output_image_capture_source_manager_v1_create_source(struct c_wl_connection *conn, c_wl_args args) {
  struct c_wl_object *self = c_wl_self(conn, args);

  c_wl_new_id capture_source_id = args[1].n;
  struct c_wl_object *_capture_source;
  C_WL_CHECK_IF_NOT_REGISTERED(capture_source_id, _capture_source);

  struct c_wl_object *wl_output;
  C_WL_CHECK_IF_REGISTERED(args[2].o, wl_output);

  struct c_ext_image_capture_source *capture_source = c_malloc(sizeof(*capture_source));
  if (!capture_source) {
    c_wl_error_set_and_return(
        self->id, WL_DISPLAY_ERROR_NO_MEMORY,
        "failed to allocate ext_image_capture_source_v1 object");
  }

  capture_source->output = wl_output->data;
  c_ref(wl_output->data);

  capture_source->obj =
      c_wl_object_add(conn, capture_source_id, self->version,
                      c_wl_interface_get("ext_image_capture_source_v1"), capture_source);
  return 0;
}

int ext_output_image_capture_source_manager_v1_destroy(struct c_wl_connection *conn, c_wl_args args) {
  C_WL_DESTRUCTOR(conn, args); 
}

int ext_image_capture_source_v1_destroy(struct c_wl_connection *conn, c_wl_args args) { 
  struct c_ext_image_capture_source *capture_source = c_wl_self(conn, args)->data;

  c_unref(capture_source->output);
  capture_source->output = NULL;
  
  c_wl_object_del(conn, capture_source->obj->id);
  return 0;
}
