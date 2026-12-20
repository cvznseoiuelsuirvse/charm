#include "wayland/types.h"
#include "wayland/server.h"
#include "wayland/display.h"
#include "wayland/impl/ext-image-copy-capture-v1.h"
#include "wayland/impl/ext-image-capture-source-v1.h"

#include "wayland/proto/ext-image-copy-capture-v1.h"
#include "wayland/proto/wayland.h"

#include "util/mem.h"

int ext_image_copy_capture_manager_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { 
  CHRM_WL_DESTRUCTOR(conn, args); 
}

int ext_image_copy_capture_manager_v1_create_session(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id session_id = args[1].n;
  struct chrm_wl_object *ext_session;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(session_id, ext_session);

  chrm_wl_object_id capture_source_id = args[2].o;
  struct chrm_wl_object *_capture_source;
  CHRM_WL_CHECK_IF_REGISTERED(capture_source_id, _capture_source);

  enum ext_image_copy_capture_manager_v1_options_enum opts = args[3].e;
  if (opts > EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS)
    chrm_wl_error_set_and_return(self->id, EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_ERROR_INVALID_OPTION, "invalid options");

  struct chrm_ext_image_copy_capture_session *session = chrm_malloc(sizeof(*session));
  if (!session)
    chrm_wl_error_set_and_return(
        self->id, WL_DISPLAY_ERROR_NO_MEMORY,
        "failed to allocate ext_image_copy_capture_session object");

  struct chrm_ext_image_capture_source *capture_source = _capture_source->data;

  session->options = args[3].e;
  session->output = capture_source->output;
  chrm_ref(session->output);

  session->obj = chrm_wl_object_add(
      conn, session_id, self->version,
      chrm_wl_interface_get("ext_image_copy_capture_session_v1"), session);

  return 0;
}

int ext_image_copy_capture_session_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_ext_image_copy_capture_session *session = chrm_wl_self(conn, args)->data;

  chrm_unref(session->output);
  session->output = NULL;
  
  chrm_wl_object_del(conn, session->obj->id);
  return 0;
}

int ext_image_copy_capture_session_v1_create_frame(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id frame_id = args[1].n;
  struct chrm_wl_object *f;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(frame_id, f);

  struct chrm_ext_image_copy_capture_frame *frame = chrm_malloc(sizeof(*frame));
  frame->obj = chrm_wl_object_add(
      conn, frame_id, self->version,
      chrm_wl_interface_get("ext_image_copy_capture_frame_v1"), frame);

  frame->session = self->data;
  chrm_ref(self->data);
  return 0;
}

int ext_image_copy_capture_frame_v1_attach_buffer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_image_copy_capture_frame *frame = self->data;

  struct chrm_wl_object *wl_buffer;
  CHRM_WL_CHECK_IF_REGISTERED(args[1].o, wl_buffer);

  if (frame->buffer) chrm_unref(frame->buffer);

  frame->buffer = wl_buffer->data;
  chrm_ref(frame->buffer);

  return 0;
}

int ext_image_copy_capture_frame_v1_damage_buffer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_image_copy_capture_frame *frame = self->data;
  frame->damage.x      = args[1].i;
  frame->damage.y      = args[2].i;
  frame->damage.width  = args[3].i;
  frame->damage.height = args[4].i;
  return 0;
}

int ext_image_copy_capture_frame_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_ext_image_copy_capture_frame *frame = self->data;
  if (frame->buffer) {
    chrm_unref(frame->buffer);
    frame->buffer = NULL;
  }

  chrm_unref(frame->session);
  frame->session = NULL;

  chrm_wl_object_del(conn, self->id);
  return 0;
}
