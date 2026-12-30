#include "charm.h"
#include "seat/input.h"

#define LEADER CHRM_KEYBOARD_MOD_LOGO

#define TAG(n, shift_key)                                                      \
  {LEADER, XKB_KEY_##n, switch_tag, {.u = 1 << (n - 1)}}, {                    \
    LEADER | CHRM_KEYBOARD_MOD_SHIFT, shift_key, window_move_to_workspace, {      \
      .u = 1 << (n - 1)                                                        \
    }                                                                          \
  }
#define VT(n)                                                                  \
  {CHRM_KEYBOARD_MOD_CTRL | CHRM_KEYBOARD_MOD_ALT, XKB_KEY_XF86Switch_VT_##n, switch_vt, {.i = n}}

#define COLOR_TO_BYTES(n)                                                      \
  {                                                                            \
      ((n >> 24) & 0xff),                                                      \
      ((n >> 16) & 0xff),                                                      \
      ((n >> 8) & 0xff),                                                       \
      ((n >> 0) & 0xff),                                                       \
  }

static const uint32_t tags = 5;
static const char *tag_lables[] = {"1", "2", "3", "4", "5"};

static int gap = 0;
static int border_width = 1;

static const char *cursor_theme = "default";
static const uint32_t cursor_size = 32;

#define BG_UNFOCUS     0x000000ff 
#define BG_FOCUS       0x444444ff 
#define BORDER_UNFOCUS 0x444444ff
#define BORDER_FOCUS   0x777777ff 
#define BORDER_URGENT  0xffffffff 
#define FONT_UNFOCUS   0x999999ff 
#define FONT_FOCUS     0xf5f5f5ff 
#define FONT_URGENT    0x000000ff    

static const struct bar_config bar_cfg = {
  .font = {12, "monospace", NULL},
  .pos = BAR_TOP,

  .tag = {
      .font_active         = COLOR_TO_BYTES(FONT_FOCUS),
      .background_active   = COLOR_TO_BYTES(BG_FOCUS),
      .font_inactive       = COLOR_TO_BYTES(FONT_UNFOCUS),
      .background_inactive = COLOR_TO_BYTES(BG_UNFOCUS),
      .font_urgent         = COLOR_TO_BYTES(FONT_URGENT),
      .background_urgent   = COLOR_TO_BYTES(BG_FOCUS),
  },

  .layout = {
      .font_color          = COLOR_TO_BYTES(FONT_UNFOCUS),
      .background_color    = COLOR_TO_BYTES(BG_UNFOCUS),
  },

  .title = {
      .font_color          = COLOR_TO_BYTES(FONT_FOCUS),
      .background_color    = COLOR_TO_BYTES(BG_FOCUS),
  },

  .text = {
      .font_color          = COLOR_TO_BYTES(FONT_UNFOCUS),
      .background_color    = COLOR_TO_BYTES(BG_UNFOCUS),
  },

};

static const uint32_t background_color[4] = COLOR_TO_BYTES(BG_UNFOCUS);
static const uint32_t border_active[4]    = COLOR_TO_BYTES(BORDER_FOCUS);
static const uint32_t border_inactive[4]  = COLOR_TO_BYTES(BORDER_UNFOCUS);
static const uint32_t border_urgent[4]    = COLOR_TO_BYTES(BORDER_URGENT);

static float mfact      = 0.5f;
static uint32_t nmaster = 1;

// libinput
static enum libinput_config_accel_profile accel_profile = LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT;
static const uint32_t keyboard_repeat_rate =  50;
static const uint32_t keyboard_repeat_delay = 300;

static struct xkb_rule_names xkb_rules = {
    .layout = "us",
    .options = "grp:toggle,caps:escape",
};

static struct monitor_config monitors[] = {
  {NULL,     1.0f, 0, 0, 2560, 1600, 165},
};

static const char *autostart[] = {
  "dunst",
};

static struct layout layouts[] = {
	{tile,    "tile"},
	{monocle, "mono"},
};

#define TERMINAL "alacritty"
#define BROWSER  "librewolf"
#define MENU     "bemenu-run"

static struct key_bind keys[] = {
	{LEADER,                            XKB_KEY_q,                      quit, 			       {}},
	{LEADER,                            XKB_KEY_Return, 	              spawn, 	           {.s = TERMINAL}},
	{LEADER,                            XKB_KEY_b, 	                    spawn, 	           {.s = BROWSER}},
	{LEADER,                            XKB_KEY_p, 	                    spawn, 	           {.s = MENU}},
	{LEADER,                            XKB_KEY_x, 	  	                client_kill,	     {}},
	{LEADER,                            XKB_KEY_j, 	  	                move_focus,        {.i = 1}},
	{LEADER,                            XKB_KEY_k, 	  	                move_focus,        {.i = -1}},
  {LEADER | CHRM_KEYBOARD_MOD_SHIFT,  XKB_KEY_F,                      toggle_floating,   {}},
  {LEADER,                            XKB_KEY_f,                      toggle_fullscreen, {}},
  {0,                                 XKB_KEY_XF86AudioRaiseVolume,   spawn, 				     {.s = "wpctl set-volume -l 1 @DEFAULT_SINK@ 10%+"}},
  {0,                                 XKB_KEY_XF86AudioLowerVolume,   spawn, 				     {.s = "wpctl set-volume -l 1 @DEFAULT_SINK@ 10%-"}},
  {0,                                 XKB_KEY_XF86AudioMute, 			    spawn, 				     {.s = "wpctl set-mute @DEFAULT_SINK@ toggle"}},

  {0, 							                  XKB_KEY_XF86MonBrightnessDown,  spawn, 				     {.s = "brightnessctl set '10%-'"}},
  {0, 							                  XKB_KEY_XF86MonBrightnessUp, 	  spawn, 				     {.s = "brightnessctl set '+10%'"}},
  {LEADER,                            XKB_KEY_h,                      change_mfact,      {.d = -0.05f}},
  {LEADER,                            XKB_KEY_l,                      change_mfact,      {.d = 0.05f}},

  {LEADER,                            XKB_KEY_i,                      change_nmaster,    {.i = -1}},
  {LEADER,                            XKB_KEY_o,                      change_nmaster,    {.i = 1}},

  {LEADER | CHRM_KEYBOARD_MOD_SHIFT,  XKB_KEY_N,                      set_layout,        {.p = &layouts[1]}},
  {LEADER,                            XKB_KEY_n,                      set_layout,        {.p = &layouts[0]}},

  {LEADER,                            XKB_KEY_minus,                  change_gap,        {.i = -10}},
  {LEADER,                            XKB_KEY_equal,                  change_gap,        {.i = 10}},

  {LEADER | CHRM_KEYBOARD_MOD_SHIFT,  XKB_KEY_underscore,             change_border,     {.i = -1}},
  {LEADER | CHRM_KEYBOARD_MOD_SHIFT,  XKB_KEY_plus,                   change_border,     {.i = 1}},

  TAG(1, XKB_KEY_exclam),
  TAG(2, XKB_KEY_at),
  TAG(3, XKB_KEY_numbersign),
  TAG(4, XKB_KEY_dollar),
  TAG(5, XKB_KEY_percent),

  VT(1), VT(2), VT(3), VT(4), VT(5), VT(6), 
  VT(7), VT(8), VT(9), VT(10), VT(11), VT(12),
};

static struct mouse_bind mouse[] = {
	{LEADER, 0, BTN_LEFT,  client_move,   {}},
	{LEADER, 0, BTN_RIGHT, client_resize, {}},
};
