#ifndef CHARM_H
#define CHARM_H

#include <stdint.h>
#include <xkbcommon/xkbcommon.h>
#include <linux/input-event-codes.h>

#define COMBO_HANDLER(func)   void func(void *, int, bind_args *)
#define LAYOUT_FUNC(func)     void func()

struct monitor_config {
  const char *name;
  double scale;
  uint32_t x, y;
  uint32_t width, height;
  uint32_t refresh_rate;
};


enum bar_position {
  BAR_TOP    ,
  BAR_BOTTOM ,
  BAR_RIGHT  ,
  BAR_LEFT   ,
};

struct bar_config {
  struct {
    int size;
    const char *family;
    const char *subfamily;
  } font;

  struct {
    uint32_t font_active[4];
    uint32_t font_inactive[4];
    uint32_t font_urgent[4];

    uint32_t background_active[4];
    uint32_t background_inactive[4];
    uint32_t background_urgent[4];
  } tag;

  struct {
    uint32_t font_color[4];
    uint32_t background_color[4];
  } layout;

  struct {
    uint32_t font_color[4];
    uint32_t background_color[4];
  } title;

  struct {
    uint32_t font_color[4];
    uint32_t background_color[4];
  } text;

  enum bar_position pos;

};

typedef union {
	const char  *s;
	int32_t      i;
	uint32_t     u;
  double       d;
  void        *p;
} bind_args;

typedef void(*bind_handler)(void *, int, bind_args *);

struct key_bind {
  uint32_t 	   	modmask;
  xkb_keysym_t 	keysym;

  bind_handler  handler;
  bind_args     args;
};

struct mouse_bind {
  uint32_t 	   	modmask;
  xkb_keysym_t 	keysym;
  uint32_t      btn;
  bind_handler  handler;
  bind_args     args;
};

struct layout {
	void (*func)();
	const char *repr;
};

COMBO_HANDLER(quit);
COMBO_HANDLER(spawn);
COMBO_HANDLER(client_kill);
COMBO_HANDLER(move_focus);
COMBO_HANDLER(switch_tag);
COMBO_HANDLER(toggle_floating);
COMBO_HANDLER(window_move_to_workspace);
COMBO_HANDLER(change_mfact);
COMBO_HANDLER(change_nmaster);
COMBO_HANDLER(set_layout);
COMBO_HANDLER(toggle_fullscreen);
COMBO_HANDLER(change_border);
COMBO_HANDLER(change_gap);
COMBO_HANDLER(switch_vt);
COMBO_HANDLER(client_move);
COMBO_HANDLER(client_resize);
LAYOUT_FUNC(tile);
LAYOUT_FUNC(monocle);

#endif
