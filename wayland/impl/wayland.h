#ifndef CHARM_WAYLAND_IMPL_WAYLAND_H
#define CHARM_WAYLAND_IMPL_WAYLAND_H

#include "wayland/types.h"
#include "wayland/proto/wayland.h"
#include "util/list.h"

#define MAX_REGION_RECTS 16

#define CHRM_WL_POINTER_SERIAL_ENTER  0
#define CHRM_WL_POINTER_SERIAL_LEAVE  1
#define CHRM_WL_POINTER_SERIAL_MOTION 2
#define CHRM_WL_POINTER_SERIAL_BUTTON 3

#define CHRM_WL_KEYBOARD_SERIAL_ENTER     0
#define CHRM_WL_KEYBOARD_SERIAL_LEAVE     1
#define CHRM_WL_KEYBOARD_SERIAL_KEY       2
#define CHRM_WL_KEYBOARD_SERIAL_MODIFIERS 3

enum chrm_wl_surface_roles {
	CHRM_WL_SURFACE_ROLE_XDG_TOPLEVEL = 1,
	CHRM_WL_SURFACE_ROLE_XDG_POPUP,
	CHRM_WL_SURFACE_ROLE_SUBSURFACE,
	CHRM_WL_SURFACE_ROLE_DND_ICON,
	CHRM_WL_SURFACE_ROLE_LAYER_SURFACE,
};

enum chrm_wl_surface_state_commited {
  CHRM_WL_SURFACE_STATE_DAMAGE    = 1 << 0,
  CHRM_WL_SURFACE_STATE_INPUT     = 1 << 1,
  CHRM_WL_SURFACE_STATE_OPAQUE    = 1 << 2,
  CHRM_WL_SURFACE_STATE_BUFFER    = 1 << 3,
  CHRM_WL_SURFACE_STATE_SCALE     = 1 << 4,
  CHRM_WL_SURFACE_STATE_TRANSFORM = 1 << 5,
  CHRM_WL_SURFACE_STATE_OFFSET    = 1 << 6,
  CHRM_WL_SURFACE_STATE_FRAME     = 1 << 7,
  CHRM_WL_SURFACE_STATE_FEEDBACK  = 1 << 8,
};

struct chrm_wl_region_rect {
	chrm_wl_int width,  x;
	chrm_wl_int height, y;
};

struct chrm_wl_region {
  CHRM_WL_BASE;
  chrm_list *rects;
};

struct chrm_wl_output {
  CHRM_WL_BASE;
  struct chrm_output *output;
};

struct chrm_wl_shm_pool {
  CHRM_WL_BASE;
	int 	     fd;
	uint8_t	  *ptr;
	uint32_t   size;
};

struct chrm_wl_buffer {
  CHRM_WL_BASE;

  struct chrm_wl_shm_pool *pool;

  struct chrm_dmabuf *dma;
  struct chrm_rawbuf *shm;
};

struct chrm_wl_surface_state {
  uint32_t commited;

  chrm_wl_int off_x, off_y;
  chrm_wl_int scale;
  enum wl_output_transform_enum transform;

  chrm_list *damage;
  struct chrm_wl_region_rect input[MAX_REGION_RECTS], opaque[MAX_REGION_RECTS];
  size_t                     input_count,             opaque_count;

  struct chrm_wl_buffer *buffer;

  chrm_list *frames;
  chrm_list *feedbacks;
};

struct chrm_wl_surface {
  CHRM_WL_BASE;

  int mapped;

  uint32_t width, height;

  struct chrm_wl_surface_state pending, active;
  struct chrm_wl_buffer *prev_buffer;

	enum chrm_wl_surface_roles role;
  chrm_wl_int fscale;

  struct chrm_xdg_surface                     *xdg_surface;
  struct chrm_zwlr_layer_surface              *zwlr_layer_surface;
  struct chrm_wp_viewport                     *wp_viewport;
  struct chrm_wl_subsurface                   *wl_subsurface;
  struct chrm_wp_linux_drm_syncobj_surface_v1 *wp_linux_drm_syncobj_surface_v1;
  struct chrm_zwp_confined_pointer_v1         *zwp_confined_pointer_v1;
  struct chrm_zwp_locked_pointer_v1           *zwp_locked_pointer_v1;

  chrm_list *children;

  struct chrm_callback *frame_cb;
  struct chrm_callback *feedback_cb;

  struct chrm_output *output;
  chrm_wl_object_id wl_output;
};

struct chrm_wl_subsurface {
  CHRM_WL_BASE;
  chrm_wl_int x, y;
  int sync;

  struct chrm_wl_surface *surface;
  struct chrm_wl_surface *parent;
};

struct chrm_wl_data_offer {
  CHRM_WL_BASE;

  char *mimetype;

  enum wl_data_device_manager_dnd_action_enum actions;
  enum wl_data_device_manager_dnd_action_enum preferred;

  struct chrm_wl_data_source *data_source;
};

struct chrm_wl_data_source {
  CHRM_WL_BASE;

  const char *mimetypes[64];
  size_t mimes;

  enum wl_data_device_manager_dnd_action_enum actions;
  struct chrm_wl_data_device *data_device;
};

struct chrm_wl_data_device {
  CHRM_WL_BASE;

  struct chrm_wl_data_source *data_source;
  struct chrm_wl_data_offer *data_offer;

  struct {
    struct chrm_wl_data_source *data_source;
    struct chrm_wl_surface *origin;
    struct chrm_wl_surface *icon;
  } dnd;
};

struct chrm_wl_seat {
  CHRM_WL_BASE;

  chrm_wl_uint last_serial;

  struct chrm_wl_pointer *wl_pointer;
  struct chrm_wl_keyboard *wl_keyboard;
};

struct chrm_wl_pointer {
  CHRM_WL_BASE;

  chrm_wl_uint serials[3];

  struct chrm_wl_surface *image;
  struct chrm_wl_seat *seat;
  
  struct chrm_zwp_confined_pointer_v1   *zwp_confined_pointer_v1;
  struct chrm_zwp_locked_pointer_v1     *zwp_locked_pointer_v1;
  struct chrm_wp_cursor_shape_device_v1 *wp_cursor_shape_device_v1;

  struct chrm_wl_object *zwp_relative_pointer_v1;
};

struct chrm_wl_keyboard {
  CHRM_WL_BASE;

  chrm_wl_uint serials[4];
  struct chrm_wl_seat *seat;
};

#endif
