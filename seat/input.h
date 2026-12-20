#ifndef CHARM_BACKEND_INPUT_H
#define CHARM_BACKEND_INPUT_H

#include <libinput.h>
#include <xkbcommon/xkbcommon.h>

#include "util/event_loop.h"

enum chrm_input_keyboard_mods {
	CHRM_KEYBOARD_MOD_SHIFT = 1 << 0,
	CHRM_KEYBOARD_MOD_CTRL =  1 << 2,
	CHRM_KEYBOARD_MOD_ALT  =  1 << 3,
	CHRM_KEYBOARD_MOD_LOGO =  1 << 6,
};

enum chrm_input_mouse_axis_source {
	CHRM_MOUSE_AXIS_SOURCE_WHEEL,
	CHRM_MOUSE_AXIS_SOURCE_FINGER,
	CHRM_MOUSE_AXIS_SOURCE_CONTINUOUS,
	CHRM_MOUSE_AXIS_SOURCE_WHEEL_TILT,
};

struct chrm_input_mouse_event {
	struct libinput_event_pointer *libinput_event;
	double x, y;
  int abs;

	uint32_t button;
	int      is_pressed;

	double axis;
	double axis120;
	double axis_discrete;
	enum chrm_input_mouse_axis_source axis_source;
};

struct chrm_input_keyboard_event {
	struct libinput_event_keyboard *libinput_event;
	int32_t  key;
	int 	 pressed;
	int 	 changed;

	xkb_mod_mask_t 	   mods_depressed;
	xkb_mod_mask_t 	   mods_latched;
	xkb_mod_mask_t 	   mods_locked;
	xkb_layout_index_t group;
};

struct chrm_input_events {
	void (*mouse_movement)(struct chrm_input_mouse_event *event, void *userdata);
	void (*mouse_scroll)  (struct chrm_input_mouse_event *event, void *userdata);
	void (*mouse_button)  (struct chrm_input_mouse_event *event, void *userdata);
	void (*keyboard_key)  (struct chrm_input_keyboard_event *event, void *userdata);
};

struct chrm_input_libinput_interface {
	void *userdata;
	int (*open_restricted)(const char *path, int flags, void *userdata);
	void (*close_restricted)(int fd, void *userdata);
};

struct chrm_input_config {
  enum libinput_config_accel_profile accel_profile;
};

struct chrm_input {
	struct libinput *libinput;
  struct chrm_input_config *config;

	struct {
		struct xkb_context    *ctx;
		struct xkb_keymap 	  *keymap;
		struct xkb_state	    *state;
		struct xkb_rule_names *rule_names;
	} xkb;

	uint8_t capabilities;

	chrm_list *event_cb;
	chrm_list *combo_cb;

  struct {
    uint32_t mod_mask;
    uint32_t button;

    void    (*drag_handler)(int, void *);
    void     *drag_handler_userdata;
  } state;
};

struct chrm_input_combo {
  struct {
  } keyboard;

  struct {
    uint32_t btn;
    int      drag;
  } mouse;
};

struct chrm_input *
chrm_input_init(struct chrm_event_loop *loop,
             struct chrm_input_libinput_interface *libinput_interface,
             struct chrm_input_config *config);
void chrm_input_free(struct chrm_input *input);

int chrm_input_init_xkb_state(struct chrm_input *input, struct xkb_rule_names *rule_names);
int chrm_input_get_xkb_keymap_fd(struct chrm_input *input, int *fd);

void chrm_input_add_event_listener(struct chrm_input *input, struct chrm_input_events *subs, void *userdata);
void chrm_input_add_combo(struct chrm_input *input, uint32_t mod_mask,
                       xkb_keysym_t keysym, uint32_t btn,
                       void (*handler)(void *userdata), void *userdata);
void chrm_input_add_drag_combo(struct chrm_input *input, uint32_t mod_mask,
                            xkb_keysym_t keysym, uint32_t btn,
                            void (*handler)(int done, void *userdata),
                            void *userdata);
#endif
