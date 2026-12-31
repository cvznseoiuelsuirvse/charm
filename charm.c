#include <signal.h>
#include <assert.h>
#include <fcntl.h>
#include <ft2build.h>
#include <drm_fourcc.h>
#include FT_FREETYPE_H

#include "wayland/proto/wayland.h"
#include "wayland/proto/xdg-shell.h"
#include "wayland/proto/xdg-decoration-unstable-v1.h"
#include "wayland/proto/cursor-shape-v1.h"
#include "wayland/proto/fractional-scale-v1.h"
#include "wayland/proto/ext-data-control-v1.h"
#include "wayland/proto/wlr-layer-shell-unstable-v1.h"
#include "wayland/proto/ext-image-copy-capture-v1.h"
#include "wayland/proto/ext-image-capture-source-v1.h"
#include "wayland/proto/xdg-output-unstable-v1.h"
#include "wayland/proto/pointer-constraints-unstable-v1.h"

#include "wayland/display.h"
#include "wayland/impl/wayland.h"
#include "wayland/impl/xdg-shell.h"
#include "wayland/impl/ext-data-control-v1.h"
#include "wayland/impl/wlr-layer-shell-unstable-v1.h"
#include "wayland/impl/ext-image-copy-capture-v1.h"
#include "wayland/impl/cursor-shape-v1.h"
#include "wayland/impl/pointer-constraints-unstable-v1.h"

#include "compositor/window.h"
#include "compositor/seat.h"
#include "compositor/scene.h"

#include "output/output.h"

#include "cursor/cursor.h"

#include "render/renderer.h"

#include "seat/session.h"

#include "util/event_loop.h"
#include "util/helpers.h"
#include "util/signal.h"
#include "util/log.h"
#include "util/mem.h"

#include "fonts/fonts.h"

#include "config.h"

#define MIN_WINDOW_SIZE_PX 2
#define MAX_STDIN_CHARS 128

#define BAR_LAYOUT_BLOCK  tags
#define BAR_TITLE_BLOCK   tags + 1
#define BAR_TEXT_BLOCK    tags + 2
#define BAR_BLOCKS_COUNT  tags + 3 // tags + layout indicator + title + text

#define LAYOUT(mon)                                                            \
  {                                                                            \
    charm.layout.func();                                                        \
    output_commit(mon->output);                                                \
  }

#define windows_for_each_in_tag(client, _tag) \
  chrm_list_for_each(charm.clients, (client)) \
    if (is_client(client, CHRM_SCENE_NODE_WINDOW) && client->mapped && (client->tag & _tag))

#define check_init(t, ret, out_label)                                          \
  if ((t) == NULL) {                                                           \
    (ret) = 1;                                                                 \
    chrm_log(CHRM_LOG_ERROR, "failed to initialize " #t);                      \
    goto out_label;                                                            \
  } else                                                                       \
    chrm_log(CHRM_LOG_DEBUG, "initialized " #t);

#define set_color(dst, src)                                                    \
  dst[0] = src[0];                                                             \
  dst[1] = src[1];                                                             \
  dst[2] = src[2];                                                             \
  dst[3] = src[3];

#define pointer_x charm.pointer.x[charm.pointer.coords]
#define pointer_y charm.pointer.y[charm.pointer.coords]
#define pointer_x_prev charm.pointer.x[charm.pointer.coords ^ 1]
#define pointer_y_prev charm.pointer.y[charm.pointer.coords ^ 1]

#define window_area(window) window->x, window->y, window->width, window->height

#define bit_index(n, i)                                                        \
  {                                                                            \
    i = 0;                                                                     \
    uint32_t _n = n;                                                           \
    while ((_n >>= 1))                                                         \
      i++;                                                                     \
  }

#define is_bar_horizontal(bar) ((bar)->cfg->pos == BAR_TOP) || ((bar)->cfg->pos == BAR_BOTTOM)
#define is_bar_vertical(bar) ((bar)->cfg->pos == BAR_RIGHT) || ((bar)->cfg->pos == BAR_LEFT)
#define is_client_fullscreen(client) ((client)->state & CLIENT_FULLSCREEN)
#define is_client_floating(client) ((client)->state & CLIENT_FLOAT)
#define is_client(client, _type) ((client)->node && (client)->node->type == _type)

#define WL_LISTENER(func)     int func(struct chrm_wl_connection *, chrm_wl_args, void *)

#define text_rect_width(text_len, bar)                                         \
  ((text_len * (bar->glyph.width + bar->glyph.spacing)) - bar->glyph.spacing + \
   bar->h_padding * 2)

#define text_rect_height(text_len, bar)                                        \
  ((text_len * (bar->glyph.height + bar->glyph.spacing)) -                     \
   bar->glyph.spacing + bar->v_padding * 2)

struct bar_block {
  struct chrm_scene_rect   rect;
  struct chrm_scene_node   *rect_node;

  struct chrm_scene_buffer text;
  struct chrm_scene_node   *text_node;
};

struct bar {
  const struct bar_config *cfg;

  struct {
    FT_Library library;
    FT_Face face;
  } ft;

  struct {
    uint32_t spacing;
    uint32_t width, height;
  } glyph;

  uint32_t h_padding, v_padding;
  uint32_t width, height;

  struct bar_block blocks[12];
  // size_t block_n;
};

struct monitor {
  struct chrm_output *output;
  double scale;
  uint32_t x, y;
};

struct clipboard_selection {
  CHRM_WL_BASE;
  chrm_wl_string mimetypes[64];
  size_t mimes;
};

enum client_state {
	CLIENT_NORMAL     = 1 << 0,
	CLIENT_FLOAT      = 1 << 1,
	CLIENT_FULLSCREEN = 1 << 2,
};


struct client {
  uint32_t tag;
  enum client_state state;

  uint32_t resize_configure;

  int mapped;

  struct chrm_wl_connection *conn;
  struct monitor *mon;
  struct chrm_scene_node *node;

  // top, right, bottom, left
  struct chrm_scene_node *border[4];
  struct chrm_scene_rect  border_rect[4];
};

struct {
  struct chrm_event_loop *loop;
  struct chrm_wl_display *display;
  struct chrm_session *session;
  struct chrm_input *input;
  struct chrm_output_manager *mgr;
  struct chrm_renderer *renderer;
  struct chrm_scene *scene;
  struct chrm_seat *seat;

  struct {
    struct chrm_cursor *cur;
    double x[2];
    double y[2];
    int coords;

    int dragging;
    int hidden;

    int locked;
    struct chrm_zwp_locked_pointer_v1 *locked_ptr;

    int confined;
    struct chrm_zwp_confined_pointer_v1 *confined_ptr;

    struct chrm_wl_surface *surface;

    int hidden_tags;
    int confined_tags;

  } pointer;
  
  struct {
    struct chrm_wl_connection *src;

    struct clipboard_selection *selection;
    struct clipboard_selection *primary_selection;

    int (*send)(struct chrm_wl_connection *conn, chrm_wl_object_id data_source, chrm_wl_string mime_type, chrm_wl_fd fd);
    int (*cancelled)(struct chrm_wl_connection *conn, chrm_wl_object_id data_source);
  } cb;

  struct {
    struct chrm_wl_connection  *src;
    struct chrm_wl_connection  *dst;
    struct chrm_wl_data_source *data_source;
    struct chrm_wl_data_device *data_device;
    struct chrm_wl_data_offer  *data_offer;
    enum wl_data_device_manager_dnd_action_enum negotiated_actions;

    struct chrm_scene_surface icon;
    struct chrm_scene_node   *icon_node;
  } dnd;

  chrm_list *clients;
  struct client *focused_client;
  struct chrm_xdg_popup *popup_grab;

  chrm_list *monitors;
  struct monitor *focused_mon;

  uint32_t tag;

	struct layout layout;
  struct bar bar;
  struct chrm_scene_rect background;

  uint32_t fullscreen;
  int    pids[64];

  struct wl_seat                                    wl_seat;
  struct wl_compositor                              wl_compositor;
  struct wl_surface                                 wl_surface;
  struct wl_pointer                                 wl_pointer;
  struct xdg_surface                                xdg_surface;
  struct xdg_toplevel                               xdg_toplevel;
  struct xdg_popup                                  xdg_popup;
  struct wl_data_device                             wl_data_device;
  struct wl_data_source                             wl_data_source;
  struct wl_data_offer                              wl_data_offer;
  struct ext_data_control_manager_v1                ext_data_control_manager_v1;
  struct ext_data_control_device_v1                 ext_data_control_device_v1;
  struct ext_data_control_offer_v1                  ext_data_control_offer_v1;
  struct zxdg_toplevel_decoration_v1                zxdg_toplevel_decoration_v1;
  struct zxdg_output_manager_v1                     zxdg_output_manager_v1;
  struct wp_cursor_shape_device_v1                  wp_cursor_shape_device_v1;
  struct wp_fractional_scale_manager_v1             wp_fractional_scale_manager_v1;
  struct zwlr_layer_shell_v1                        zwlr_layer_shell_v1;
  struct zwlr_layer_surface_v1                      zwlr_layer_surface_v1;
  struct ext_image_copy_capture_manager_v1          ext_image_copy_capture_manager_v1;
  struct ext_image_copy_capture_session_v1          ext_image_copy_capture_session_v1;
  struct ext_output_image_capture_source_manager_v1 ext_output_image_capture_source_manager_v1;
  struct zwp_pointer_constraints_v1                 zwp_pointer_constraints_v1;
  struct zwp_locked_pointer_v1                      zwp_locked_pointer_v1;
  struct zwp_confined_pointer_v1                    zwp_confined_pointer_v1;

} charm = {0};

struct tile_layout {
  uint32_t x, y, height, width;

  struct {
    uint32_t x, width;
  } master;

  struct {
    uint32_t x, width;
  } stack;
};

uint32_t utf8_char(const char *s, size_t *i);
size_t utf8_len(const char *s);
void output_commit(struct chrm_output *output);
void assign_wl_output_to_surface(struct chrm_wl_surface *surface);
struct chrm_wl_surface *wl_surface_from_node(struct chrm_scene_node *node);
struct chrm_xdg_popup *xdg_popup_from_surface(struct chrm_wl_surface *surface);
void dismiss_popup_tree(struct chrm_xdg_popup *topmost);
void set_background(struct monitor *mon, struct chrm_output_mode *mode);
void cursor_lock(struct chrm_cursor *cur);
void cursor_unlock(struct chrm_cursor *cur, enum chrm_cursor_shape shape);
void cursor_move(struct chrm_cursor *cur, double x, double y);
int count_in_tag(uint32_t tag);
int count_tiled();
void calc_tile_layout(struct monitor *mon, struct tile_layout *layout);
int input_open_restricted(const char *path, int flags, void *userdata);
void input_close_restricted(int fd, void *userdata);
struct chrm_wl_data_offer *advertise_drag(struct chrm_window *window, struct chrm_wl_object *data_device);
void advertise_selection(struct chrm_wl_object *data_device);
void advertise_selection_ext(struct chrm_wl_object *data_control_device);
void broadcast_selection();
void clear_cb(struct chrm_wl_connection *conn);
void clear_dnd(struct chrm_wl_connection *conn);
int spawn_proc(const char *s);

struct client *tag_select_client(int direction);
struct client *client_from_connection(struct chrm_wl_connection *connection);
struct client *client_from_surface(struct chrm_wl_surface *surface, struct chrm_wl_surface **root);
struct client *client_new(struct chrm_wl_connection *connection);
void client_unfocus(struct client *client);
void client_focus(struct client *client, double hotspot_x, double hotspot_y);
void client_change_focus(struct client *client, double hotspot_x, double hotspot_y);
void client_pointer_move(struct client *client, double hotspot_x, double hotspot_y);
void client_close(struct client *client);
void client_border_create(struct client *client);
void client_border_delete(struct client *client);
void client_border_set_color(struct client *client, const uint32_t color[4]);
void client_border_sync(struct client *client);
void client_border_set_visibility(struct client *client, int is_visible);
void client_border_raise(struct client *client);
void client_raise(struct client *client);
void client_set_fullscreen(struct client *client, struct monitor *mon);
void client_unset_fullscreen(struct client *client);
void client_set_visibility(struct client *client, int is_visible);
void client_toggle_floating(struct client *client);

void on_mouse_motion(struct chrm_input_mouse_event *event, void *userdata);
void on_mouse_scroll(struct chrm_input_mouse_event *event, void *userdata);
void on_mouse_button(struct chrm_input_mouse_event *event, void *userdata);
void on_keyboard_key(struct chrm_input_keyboard_event *event, void *userdata);

void *on_wl_output_bind(struct chrm_wl_connection *conn,
                        struct chrm_wl_object *wl_output, void *userdata);
void *on_wl_seat_bind(struct chrm_wl_connection *conn,
                      struct chrm_wl_object *wl_seat, void *userdata);

WL_LISTENER(on_wl_seat_get_keyboard);
WL_LISTENER(on_wl_seat_get_pointer);
WL_LISTENER(on_wl_compositor_surface_create);
WL_LISTENER(on_wl_surface_commit);
WL_LISTENER(on_wl_surface_destroy);
WL_LISTENER(on_wl_pointer_set_cursor);
WL_LISTENER(on_xdg_surface_get_toplevel);
WL_LISTENER(on_xdg_surface_get_popup);
WL_LISTENER(on_xdg_surface_ack_configure);
WL_LISTENER(on_xdg_toplevel_set_title);
WL_LISTENER(on_xdg_toplevel_unset_fullscreen);
WL_LISTENER(on_xdg_toplevel_set_fullscreen);
WL_LISTENER(on_xdg_toplevel_move);
WL_LISTENER(on_xdg_toplevel_resize);
WL_LISTENER(on_xdg_toplevel_destroy);
WL_LISTENER(on_xdg_popup_reposition);
WL_LISTENER(on_wl_data_source_destroy);
WL_LISTENER(on_clipboard_offer_receive);
WL_LISTENER(on_wl_data_offer_set_actions);
WL_LISTENER(on_wl_data_offer_accept);
WL_LISTENER(on_wl_data_offer_finish);
WL_LISTENER(on_zxdg_toplevel_decoration_v1_set_mode);
WL_LISTENER(ox_zxdg_output_manager_v1_get_xdg_output);
WL_LISTENER(on_wl_data_device_start_drag);
WL_LISTENER(on_wl_data_device_set_selection);
WL_LISTENER(on_ext_data_control_device_v1_set_selection);
WL_LISTENER(on_ext_data_control_manager_v1_get_data_device);
WL_LISTENER(on_wp_cursor_shape_device_v1_set_shape);
WL_LISTENER(on_wp_fractional_scale_manager_v1_get_fractional_scale);
WL_LISTENER(on_zwlr_layer_shell_v1_get_layer_surface);
WL_LISTENER(on_zwlr_layer_surface_v1_set_size);
WL_LISTENER(on_zwlr_layer_surface_v1_destroy);
WL_LISTENER(on_ext_image_copy_capture_manager_v1_create_session);
WL_LISTENER(on_zwp_pointer_constraints_v1_confine_pointer);
WL_LISTENER(on_zwp_pointer_constraints_v1_lock_pointer);
WL_LISTENER(on_zwp_confined_pointer_v1_destroy);
WL_LISTENER(on_zwp_locked_pointer_v1_destroy);

void bar_destroy();
void bar_set_title(const char *title);
void bar_clear_title();
void bar_set_layout(struct layout *layout);
void bar_switch_tag(uint32_t current, uint32_t next);
void bar_block_init(struct bar *bar, struct bar_block *block);
void bar_block_update(struct bar_block *block);
void bar_block_clear_text(struct bar *bar, struct bar_block *block);
void bar_block_write_text(struct bar *bar, struct bar_block *block, const char *text, const uint32_t color[4]);
int bar_create(struct chrm_output_mode *mode, double scale);

CHRM_EVENT_CALLBACK stdin_text(struct chrm_event_loop *loop, int fd, void *userdata);
void signal_handler(int signal, void *userdata);
void cleanup();

uint32_t utf8_char(const char *s, size_t *i) {
  const unsigned char *c = (const unsigned char *)s;
  uint32_t u = c[*i];
  size_t bytes = 0;

  (*i)++;

  if (u < 0x80) return u;
  else if ((u & 0xE0) == 0xC0) { u &= 0x3F; bytes = 1; }
  else if ((u & 0xF0) == 0xE0) { u &= 0x1F; bytes = 2; }
  else if ((u & 0xF8) == 0xF0) { u &= 0xF;  bytes = 3; }
  else return 0xFFFD;

  for (size_t j = 1; j <= bytes; j++, ++(*i)) {
    if (!((c[*i]) & 0x80)) return 0xFFFD;
    u = (u << 6) | (c[*i] & 0x3f);
  }

  return u;
}

size_t utf8_len(const char *s) {
 size_t i = 0, n = 0;
 while (s[i]) { utf8_char(s, &i); n++; }
 return n;
}

void output_commit(struct chrm_output *output) {
  if (chrm_output_commit(charm.mgr, output))
    chrm_event_loop_stop(charm.loop);
}

void assign_wl_output_to_surface(struct chrm_wl_surface *surface) {
  if (surface->output) return;

  struct chrm_wl_object *o;
  struct chrm_wl_output *output;

  chrm_wl_objects_for_each(surface->obj->conn, o) {
    if (STREQ(o->iface->name, "wl_output") &&
        (output = o->data)->output == charm.focused_mon->output) {
      surface->wl_output = o->id;
      return;
    }
  }
}

struct chrm_wl_surface *wl_surface_from_node(struct chrm_scene_node *node) {
  void *data = node->data;
  if (!data) return NULL;

  switch (node->type) {
    case CHRM_SCENE_NODE_SURFACE:
      return ((struct chrm_scene_surface *)data)->surface;
    case CHRM_SCENE_NODE_WINDOW:
      return ((struct chrm_window *)data)->toplevel->xdg_surface->surface;
    default:
      return NULL;
  }
}

struct chrm_xdg_popup *xdg_popup_from_surface(struct chrm_wl_surface *surface) {
  if (surface && surface->role == CHRM_WL_SURFACE_ROLE_XDG_POPUP)
    return surface->xdg_surface->xdg_popup;
  return NULL;
}

void dismiss_popup_tree(struct chrm_xdg_popup *topmost) {
  for (struct chrm_xdg_popup *p = topmost; p; p = xdg_popup_from_surface(p->parent)) {
    xdg_popup_popup_done(p->obj->conn, p->obj->id);
  }
}

void set_background(struct monitor *mon, struct chrm_output_mode *mode) {
  struct chrm_scene_rect *background = &charm.background;

  double x = mon->x;
  double y = mon->y;

  uint32_t width = mode->width;
  uint32_t height = mode->height;

  set_color(background->color, background_color);

  background->x = x;
  background->y = y;

  background->width = width;
  background->height = height;

  background->layer = CHRM_SCENE_LAYER_BACKGROUND;
  chrm_scene_add_rect(charm.scene, background);
}

void cursor_lock(struct chrm_cursor *cur) {
  charm.pointer.locked = 1;
  charm.pointer.hidden = 1;
  chrm_cursor_hide(cur);
  zwp_locked_pointer_v1_locked(charm.pointer.locked_ptr->obj->conn, charm.pointer.locked_ptr->obj->id);
}

void cursor_unlock(struct chrm_cursor *cur, enum chrm_cursor_shape shape) {
  chrm_log(CHRM_LOG_INFO, "cursor unlocked");
  charm.pointer.hidden = 0;
  chrm_cursor_set_shape(cur, shape);

  cursor_move(cur, (double)charm.focused_mon->output->current_mode->width / 2,
              (double)charm.focused_mon->output->current_mode->height / 2);

  charm.pointer.locked = 0;

  if (charm.pointer.locked_ptr->lifeteime == ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT)
    charm.pointer.locked_ptr = NULL;

}

void cursor_move(struct chrm_cursor *cur, double x, double y) {
  chrm_cursor_move(cur, x, y);
  charm.pointer.coords ^= 1;
  pointer_x = x;
  pointer_y = y;
}

int count_in_tag(uint32_t tag) {
  int count = 0;
  struct client *c;
  windows_for_each_in_tag(c, tag) {
    chrm_log_value(c, "%p");
    count++;
  }
  chrm_log_value(count, "%d");
  return count;
}

int count_tiled() {
  struct client *client;
  int i = 0;
  windows_for_each_in_tag(client, charm.tag) {
    if (is_client(client, CHRM_SCENE_NODE_WINDOW) && !client->state) i++;
  }
  return i;
}

void calc_popup_coords(struct chrm_xdg_popup *popup) {
  struct chrm_xdg_positioner *positioner = popup->positioner;

  int32_t anchor_x, anchor_y;
  int32_t dx, dy;

  switch (positioner->anchor) {
    case XDG_POSITIONER_ANCHOR_RIGHT:
    case XDG_POSITIONER_ANCHOR_TOP_RIGHT:
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
      anchor_x = positioner->anchor_rect.width;
      break;

    case XDG_POSITIONER_ANCHOR_TOP:
    case XDG_POSITIONER_ANCHOR_BOTTOM:
      anchor_x = positioner->anchor_rect.width / 2;
      break;

    default:
      anchor_x = 0;
      break;
  }

  switch (positioner->anchor) {
    case XDG_POSITIONER_ANCHOR_BOTTOM:
    case XDG_POSITIONER_ANCHOR_BOTTOM_LEFT:
    case XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT:
      anchor_y = positioner->anchor_rect.height;
      break;

    case XDG_POSITIONER_ANCHOR_LEFT:
    case XDG_POSITIONER_ANCHOR_RIGHT:
      anchor_y = positioner->anchor_rect.height / 2;
      break;

    default:
      anchor_y = 0;
      break;
  }

  switch (positioner->gravity) {
    case XDG_POSITIONER_GRAVITY_LEFT:
    case XDG_POSITIONER_GRAVITY_TOP_LEFT:
    case XDG_POSITIONER_GRAVITY_BOTTOM_LEFT:
      dx = -positioner->width;
      break;

    case XDG_POSITIONER_GRAVITY_TOP:
    case XDG_POSITIONER_GRAVITY_BOTTOM:
      dx = -positioner->width / 2;
      break;

    default:
      dx = 0;
      break;
  }

  switch (positioner->gravity) {
    case XDG_POSITIONER_GRAVITY_TOP:
    case XDG_POSITIONER_GRAVITY_TOP_LEFT:
    case XDG_POSITIONER_GRAVITY_TOP_RIGHT:
      dy = -positioner->height;
      break;

    case XDG_POSITIONER_GRAVITY_LEFT:
    case XDG_POSITIONER_GRAVITY_RIGHT:
      dy = -positioner->height / 2;
      break;

    default:
      dy = 0;
      break;
  }

  popup->x = positioner->anchor_rect.x + anchor_x + dx;
  popup->y = positioner->anchor_rect.y + anchor_y + dy;
}

void calc_tile_layout(struct monitor *mon, struct tile_layout *layout) {
  struct chrm_output_mode *mode = charm.focused_mon->output->current_mode;
  struct bar *bar = &charm.bar;

  uint32_t width = mode->width;
  uint32_t height = mode->height;

  layout->width = width - gap * 2;
  layout->height = height - gap * 2;

  layout->y = layout->x = gap;

  if (bar->cfg->pos == BAR_TOP) {
    layout->height -= charm.bar.height;
    layout->y += charm.bar.height;
  }

  if (bar->cfg->pos == BAR_BOTTOM) {
    layout->height -= charm.bar.height;
  }

  if (bar->cfg->pos == BAR_RIGHT) {
    layout->width -= charm.bar.width;
  }

  if (bar->cfg->pos == BAR_LEFT) {
    layout->width -= charm.bar.width;
    layout->x += charm.bar.width;
  }

  layout->master.x = layout->x;
  layout->master.width = layout->width * mfact - (uint32_t)(gap / 2);

  layout->stack.x = layout->master.x + layout->master.width + gap;
  layout->stack.width = layout->width - layout->master.width - gap;
}

int input_open_restricted(const char *path, int flags, void *userdata) {
  struct chrm_session *session = userdata;
  struct chrm_session_device *dev = chrm_session_device_open(session, path);
  if (!dev) return -1;
  return dev->fd;
}

void input_close_restricted(int fd, void *userdata) {
  struct chrm_session *session = userdata;
  struct chrm_session_device *dev;
  chrm_list_for_each(session->devices, dev) {
    if (dev->fd == fd) {
      chrm_session_device_close(session, dev);
      break;
    }
  }
}

struct chrm_wl_data_offer *advertise_drag(struct chrm_window *window, struct chrm_wl_object *wl_data_device) {
  struct chrm_wl_connection *conn = wl_data_device->conn;
  struct chrm_wl_data_source *data_source = charm.dnd.data_source;
  struct chrm_wl_data_offer *data_offer = chrm_malloc(sizeof(*data_offer));

  data_offer->obj =
      chrm_wl_object_add(conn, CHRM_WL_OBJECT_NEW_SERVER_ID, wl_data_device->version,
                      chrm_wl_interface_get("wl_data_offer"), data_offer);

  wl_data_device_data_offer(conn, wl_data_device->id, data_offer->obj->id);
  for (size_t i = 0; i < charm.dnd.data_source->mimes; i++)
    wl_data_offer_offer(conn, data_offer->obj->id, data_source->mimetypes[i]);

  double lx, ly;
  struct chrm_wl_surface *target = chrm_window_surface_at(window, pointer_x, pointer_y, &lx, &ly);
  wl_data_device_enter(conn, wl_data_device->id, chrm_wl_serial(), target->obj->id,
                       chrm_wl_fixed_from_double(lx),
                       chrm_wl_fixed_from_double(ly), data_offer->obj->id);
  wl_data_offer_source_actions(conn, data_offer->obj->id, data_source->actions);

  return data_offer;
}

void advertise_selection(struct chrm_wl_object *data_device) {
  struct chrm_wl_connection *conn = data_device->conn;

  if (!charm.cb.selection) {
    wl_data_device_selection(conn, data_device->id, 0);
    return;
  }
  struct chrm_wl_data_offer *data_offer = chrm_malloc(sizeof(*data_offer));
  data_offer->obj =
      chrm_wl_object_add(conn, CHRM_WL_OBJECT_NEW_SERVER_ID, data_device->version,
                      chrm_wl_interface_get("wl_data_offer"), data_offer);
  wl_data_device_data_offer(conn, data_device->id, data_offer->obj->id);

  for (size_t i = 0; i < charm.cb.selection->mimes; i++)
    wl_data_offer_offer(conn, data_offer->obj->id, charm.cb.selection->mimetypes[i]);

  wl_data_device_selection(conn, data_device->id, data_offer->obj->id);
}

void advertise_selection_ext(struct chrm_wl_object *data_control_device) {
  struct chrm_wl_connection *conn = data_control_device->conn;

  if (!charm.cb.selection) {
    ext_data_control_device_v1_selection(conn, data_control_device->id, 0);
    return;
  }

  struct chrm_wl_object *data_offer =
      chrm_wl_object_add(conn, CHRM_WL_OBJECT_NEW_SERVER_ID, data_control_device->version,
                      chrm_wl_interface_get("ext_data_control_offer_v1"), NULL);
  ext_data_control_device_v1_data_offer(conn, data_control_device->id, data_offer->id);

  for (size_t i = 0; i < charm.cb.selection->mimes; i++)
    ext_data_control_offer_v1_offer(conn, data_offer->id, charm.cb.selection->mimetypes[i]);

  ext_data_control_device_v1_selection(conn, data_control_device->id, data_offer->id);
}

void broadcast_selection() {
  if (charm.focused_client) {
    struct client *client = charm.focused_client;
    struct chrm_wl_connection *conn = client->conn;
    struct chrm_wl_object *o;
    chrm_wl_objects_for_each(conn, o) {
      if (STREQ(o->iface->name, "wl_data_device"))
        advertise_selection(o);
    }
  }

  struct client *client;
  chrm_list_for_each(charm.clients, client) {
    struct chrm_wl_connection *conn = client->conn;
    struct chrm_wl_object *o;
    chrm_wl_objects_for_each(conn, o) {
      if (STREQ(o->iface->name, "ext_data_control_device_v1"))
        advertise_selection_ext(o);
    }
  }

}

void clear_cb(struct chrm_wl_connection *conn) {
  if (conn == charm.cb.src) {
    charm.cb.src = NULL;
    charm.cb.selection = NULL;
    charm.cb.cancelled = NULL;
    charm.cb.send  = NULL;
  }
}

void clear_dnd(struct chrm_wl_connection *conn) {
  if (conn == charm.dnd.dst) {
    charm.dnd.dst = NULL;
  } else if (conn == charm.dnd.src) {
    charm.dnd.src = NULL;
    charm.dnd.data_device = NULL;
    charm.dnd.data_source = NULL;
    charm.dnd.data_offer = NULL;

    if (charm.dnd.icon_node) {
      chrm_scene_node_remove(charm.scene, charm.dnd.icon_node);

      charm.dnd.icon_node = NULL;
    }
  }

}

int spawn_proc(const char *s) {
  int pid;
  if ((pid = fork()) == 0) {
    close(STDIN_FILENO);
    open("/dev/null", O_RDWR);
    dup2(STDERR_FILENO, STDOUT_FILENO);
    setsid();
    execvp("/bin/sh", (char *const []){"/bin/sh", "-c", (char *const)s, NULL});
  }
  return pid;
}

struct client *tag_select_client(int direction) {
  if (!charm.focused_client) return NULL;
  
  int64_t focused_z = charm.focused_client->node->z;

  int64_t n = 1ULL << 62;
  int64_t d = n;
  struct client *target = NULL;

  struct client *c;
  windows_for_each_in_tag(c, charm.tag) {
    int64_t dif = ((((int64_t)c->node->z - (int64_t)focused_z) * direction) % n + n) % n;
    if (0 < dif && dif < d) {
      d = dif;
      target = c;
    }
  }

  return target;
}

struct client *tag_select_topmost() {
  struct client *target = NULL;

  struct client *c;
  windows_for_each_in_tag(c, charm.tag) {
    if (!target || c->node->z > target->node->z) target = c;
  }

  return target;
}

struct client *client_from_connection(struct chrm_wl_connection *connection) {
  struct client *client;
  chrm_list_for_each(charm.clients, client) {
    if (client->conn == connection)
      return client;
  }

  return NULL;
}

struct client *client_from_surface(struct chrm_wl_surface *surface, struct chrm_wl_surface **root) {
  if (!surface) return NULL;

  for (;;) {
    if (surface->wl_subsurface && surface->wl_subsurface->parent) {
      surface = surface->wl_subsurface->parent;
      continue;
    }
    if (surface->xdg_surface && surface->xdg_surface->xdg_popup &&
        surface->xdg_surface->xdg_popup->parent) {
      surface = surface->xdg_surface->xdg_popup->parent;
      continue;
    }
    break;
  }

  struct client *client;
  chrm_list_for_each(charm.clients, client) {
    if (!client->node) return NULL;

    struct chrm_wl_surface *r = wl_surface_from_node(client->node);

    if (r == surface) {
      if (root) *root = r;
      return client;
    }
  }

  return NULL;
}

struct client *client_new(struct chrm_wl_connection *connection) {
  struct client client = {
    .conn = connection,
    .tag = charm.tag,
    .mon = charm.focused_mon,
  };

  // return chrm_list_insert(&charm.clients, 0, &client, sizeof(client));
  return chrm_list_push(charm.clients, &client, sizeof(client));
}

void client_map(struct client *client, struct chrm_wl_surface *surface) {
  if (client->mapped) return;

  client->mapped = 1;
  client->node->is_visible = 1;

  if (is_client(client, CHRM_SCENE_NODE_WINDOW)) {
    client_border_set_visibility(client, 1);
  } else if (is_client(client, CHRM_SCENE_NODE_SURFACE)) {
    if (surface->role == CHRM_WL_SURFACE_ROLE_LAYER_SURFACE) {
      struct chrm_zwlr_layer_surface *layer_surface = surface->zwlr_layer_surface;

      struct chrm_output *output = charm.focused_mon->output;
      struct chrm_output_mode *mode = output->current_mode;

      uint32_t layer_w = layer_surface->active.width ? layer_surface->active.width : mode->width;
      uint32_t layer_h = layer_surface->active.height ? layer_surface->active.height : mode->height;

      double layer_x = (double)mode->width / 2 - (double)layer_w / 2;
      double layer_y = (double)mode->height / 2 - (double)layer_h / 2;

      double shift_x = layer_x;
      double shift_y = layer_y;

      if (layer_surface->active.anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT)
        layer_x -= shift_x;

      if (layer_surface->active.anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT)
        layer_x += shift_x;

      if (layer_surface->active.anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP)
        layer_y -= shift_y;

      if (layer_surface->active.anchor & ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM)
        layer_y += shift_y;

      layer_surface->active.width = layer_w;
      layer_surface->active.height = layer_h;

      struct chrm_scene_surface *scene_surface = client->node->data;

      scene_surface->x = layer_x;
      scene_surface->y = layer_y;
      scene_surface->width = layer_w;
      scene_surface->height = layer_h;

      chrm_wl_enum ki = layer_surface->active.keyboard_interactivity;
      if (ki == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
        chrm_seat_keyboard_focus(charm.seat, layer_surface->surface);
      }
    }
  }

  if (surface->xdg_surface && surface->xdg_surface->xdg_popup) {
    struct chrm_xdg_surface *xdg_s = surface->xdg_surface;
    struct chrm_xdg_popup *popup = xdg_s->xdg_popup;

    struct chrm_wl_surface *parent_surface = popup->parent;
    struct chrm_xdg_popup *parent_popup =
        (parent_surface &&
         parent_surface->role == CHRM_WL_SURFACE_ROLE_XDG_POPUP)
            ? parent_surface->xdg_surface->xdg_popup
            : NULL;

    if (!parent_popup) {
      if (charm.popup_grab) dismiss_popup_tree(charm.popup_grab);

      charm.popup_grab = popup;
      chrm_seat_keyboard_focus(charm.seat, popup->xdg_surface->surface);
    } else if (parent_popup == charm.popup_grab) {
      charm.popup_grab = popup;
      chrm_seat_keyboard_focus(charm.seat, popup->xdg_surface->surface);
    } else {
      xdg_popup_popup_done(popup->obj->conn, popup->obj->id);
    }
  }

  surface->output = client->mon->output;
  assign_wl_output_to_surface(surface);

  bar_set_layout(&charm.layout);

  if (!(charm.fullscreen & charm.tag) && is_client(client, CHRM_SCENE_NODE_WINDOW)) {
    client_change_focus(client, pointer_x, pointer_y);
    LAYOUT(client->mon);
  }

  chrm_log(CHRM_LOG_INFO, "client %p was mapped", client);
}

void client_unmap(struct client *client, struct chrm_wl_surface *surface) {
  if (!client->mapped) return;

  client->mapped = 0;

  if (client == charm.focused_client) {
    struct client *prev = tag_select_client(-1);
    charm.focused_client = NULL;

    if (prev) {
      client_change_focus(prev, pointer_x, pointer_y);
    } else {
      bar_clear_title();
    }

  } if (charm.seat->keyboard_focus == surface && charm.focused_client) {
    chrm_window_focus(charm.focused_client->node->data, pointer_x, pointer_y, 1);
  }

  client->node->is_visible = 0;

  if (is_client(client, CHRM_SCENE_NODE_WINDOW))
    client_border_set_visibility(client, 0);


  if (surface) surface->output = NULL;

  bar_set_layout(&charm.layout);
  chrm_log(CHRM_LOG_INFO, "client %p was unmapped", client);
}

void client_unfocus(struct client *client) {
  if (!client) return;

  chrm_log(CHRM_LOG_INFO, "client unfocus");
  struct chrm_wl_object *o;
  struct chrm_wl_connection *conn = client->conn;
  struct chrm_window *window = client->node->data;

  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_data_device") && charm.dnd.dst) {
      wl_data_device_leave(charm.dnd.dst, o->id);
    }
  }

  if (charm.popup_grab) {
    dismiss_popup_tree(charm.popup_grab);
    charm.popup_grab = NULL;
  }
  chrm_window_unfocus(window, window->toplevel->xdg_surface->surface == charm.seat->keyboard_focus);
  client_border_set_color(charm.focused_client, border_inactive);

  if (charm.pointer.confined_ptr && client->conn == charm.pointer.confined_ptr->obj->conn) {
    zwp_confined_pointer_v1_unconfined(client->conn, charm.pointer.confined_ptr->obj->id);
    if (charm.pointer.confined_ptr->lifeteime == ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_ONESHOT)
      charm.pointer.confined_ptr = NULL;
  }

  if (charm.pointer.locked_ptr && client->conn == charm.pointer.locked_ptr->obj->conn) {
    cursor_unlock(charm.pointer.cur, charm.pointer.cur->shape);
    zwp_locked_pointer_v1_unlocked(charm.pointer.locked_ptr->obj->conn,
                                   charm.pointer.locked_ptr->obj->id);
  }

  charm.focused_client = NULL;
}

void client_focus(struct client *client, double hotspot_x, double hotspot_y) {
  if (!client) return;

  chrm_log(CHRM_LOG_INFO, "client focus");
  struct chrm_wl_connection *conn = client->conn;
  struct chrm_window *window = client->node->data;

  if (*window->title) bar_set_title(*window->title);

  client_border_set_color(client, border_active);

  struct chrm_wl_object *o;
  chrm_wl_objects_for_each(conn, o) {
    if (STREQ(o->iface->name, "wl_data_device")) {
      if (charm.cb.src) {
        advertise_selection(o);
      } else if (charm.dnd.src && charm.dnd.data_device->dnd.data_source) {
        advertise_drag(window, o);
        charm.dnd.dst = conn;
      }

      break;
    }
  }

  int layer_surf_has_focus =
      charm.seat->keyboard_focus &&
      charm.seat->keyboard_focus->role == CHRM_WL_SURFACE_ROLE_LAYER_SURFACE;

  chrm_window_focus(window, hotspot_x, hotspot_y,  !layer_surf_has_focus);

  charm.focused_client = client;
}

void client_change_focus(struct client *client, double hotspot_x, double hotspot_y) {
  if (charm.focused_client)
    client_unfocus(charm.focused_client);

  client_focus(client, hotspot_x, hotspot_y);
}

void client_pointer_move(struct client *client, double hotspot_x, double hotspot_y) {
  if (is_client(client, CHRM_SCENE_NODE_WINDOW)) {
    chrm_window_pointer_move(client->node->data, hotspot_x, hotspot_y);
  } else if (is_client(client, CHRM_SCENE_NODE_SURFACE)) {
    struct chrm_scene_surface *surf = client->node->data;
    chrm_seat_pointer_focus(charm.seat, surf->surface, hotspot_x, hotspot_y);
  }
}

void client_close(struct client *client) {
  if (is_client(client, CHRM_SCENE_NODE_WINDOW)) {
    struct chrm_window *window = client->node->data;
    chrm_window_free(window);
    client_border_delete(client);
  }

  if (client->node) chrm_scene_node_remove(charm.scene, client->node);

  chrm_list_remove(charm.clients, client);
}

void client_border_create(struct client *client) {
  client->border_rect[0].layer = CHRM_SCENE_LAYER_NORMAL;
  client->border[0] = chrm_scene_add_rect(charm.scene, &client->border_rect[0]);

  client->border_rect[1].layer = CHRM_SCENE_LAYER_NORMAL;
  client->border[1] = chrm_scene_add_rect(charm.scene, &client->border_rect[1]);

  client->border_rect[2].layer = CHRM_SCENE_LAYER_NORMAL;
  client->border[2] = chrm_scene_add_rect(charm.scene, &client->border_rect[2]);

  client->border_rect[3].layer = CHRM_SCENE_LAYER_NORMAL;
  client->border[3] = chrm_scene_add_rect(charm.scene, &client->border_rect[3]);

  client_border_set_color(client, border_inactive);
}

void client_border_delete(struct client *client) {
  chrm_scene_node_remove(charm.scene, client->border[0]);
  chrm_scene_node_remove(charm.scene, client->border[1]);
  chrm_scene_node_remove(charm.scene, client->border[2]);
  chrm_scene_node_remove(charm.scene, client->border[3]);
}

void client_border_set_color(struct client *client, const uint32_t color[4]) {
  set_color(client->border_rect[0].color, color);
  chrm_scene_node_update(client->border[0]);

  set_color(client->border_rect[1].color, color);
  chrm_scene_node_update(client->border[1]);

  set_color(client->border_rect[2].color, color);
  chrm_scene_node_update(client->border[2]);
   
  set_color(client->border_rect[3].color, color);
  chrm_scene_node_update(client->border[3]);
}

void client_border_sync(struct client *client) {
#define set_geom(dst, _x, _y, _width, _height)                                 \
  {                                                                            \
    (dst).x = (_x);                                                            \
    (dst).y = (_y);                                                            \
    (dst).width = (_width);                                                    \
    (dst).height = (_height);                                                  \
  }

  struct chrm_window *window = client->node->data;

  double x, y;
  uint32_t width, height;

  x = window->x;
  y = window->y;
  width = window->width;
  height = window->height;

  // top
  set_geom(client->border_rect[0], x - border_width, y - border_width,
           width + border_width * 2, border_width);
  chrm_scene_node_update(client->border[0]);

  // right
  set_geom(client->border_rect[1], x + width, y - border_width,
           border_width, height + border_width * 2);
  chrm_scene_node_update(client->border[1]);

  // bottom
  set_geom(client->border_rect[2], x - border_width, y + height,
           width + border_width * 2, border_width);
  chrm_scene_node_update(client->border[2]);
   
  // left
  set_geom(client->border_rect[3], x - border_width, y - border_width,
           border_width, height + border_width * 2);
  chrm_scene_node_update(client->border[3]);
}

void client_border_set_visibility(struct client *client, int is_visible) {
  client->border[0]->is_visible = is_visible;
  client->border[1]->is_visible = is_visible;
  client->border[2]->is_visible = is_visible;
  client->border[3]->is_visible = is_visible;

}

void client_border_raise(struct client *client) {
  chrm_scene_node_raise(charm.scene, client->border[0]);
  chrm_scene_node_raise(charm.scene, client->border[1]);
  chrm_scene_node_raise(charm.scene, client->border[2]);
  chrm_scene_node_raise(charm.scene, client->border[3]);
}

void client_raise(struct client *client) {
  if (!client) return;

  client_border_raise(client);
  chrm_scene_node_raise(charm.scene, client->node);
}

void client_set_fullscreen(struct client *client, struct monitor *mon) {
  struct chrm_window *window = client->node->data;
  struct chrm_output *output = mon->output;

  window->width = output->current_mode->width;
  window->height = output->current_mode->height;

  window->x = mon->x;
  window->y = mon->y;

  client->state = (client->state & ~CLIENT_FLOAT) | CLIENT_FULLSCREEN;
  window->states |= ENUM_FLAG(XDG_TOPLEVEL_STATE_FULLSCREEN);

  charm.fullscreen |= client->tag;
  client->node->layer = CHRM_SCENE_LAYER_OVERLAY;

  client_raise(client);
  client_border_set_visibility(client, 0);
  LAYOUT(mon);
}

void client_unset_fullscreen(struct client *client) {
  struct chrm_window *window = client->node->data;
  charm.fullscreen &= ~client->tag;

  client->state &= ~CLIENT_FULLSCREEN;
  client->node->layer = CHRM_SCENE_LAYER_NORMAL;
  client_border_set_visibility(client, 1);

  window->states &= ~ENUM_FLAG(XDG_TOPLEVEL_STATE_FULLSCREEN);

  LAYOUT(client->mon);
}

void client_set_visibility(struct client *client, int is_visible) {
  client->node->is_visible = is_visible;

  if (is_client(client, CHRM_SCENE_NODE_WINDOW)) {
    client_border_set_visibility(client, is_visible && (client->state ^ CLIENT_FULLSCREEN));
  }
}

void client_toggle_floating(struct client *client) {
  client->state ^= CLIENT_FLOAT;
  LAYOUT(client->mon);
}

void on_mouse_motion(struct chrm_input_mouse_event *event, void *userdata) {
  struct chrm_cursor *cur = charm.pointer.cur;
  struct chrm_output *output = cur->output;
  struct chrm_output_mode *mode = output->current_mode;

  uint32_t width = mode->width;
  uint32_t height = mode->height;

  double new_x, new_y;
  double rel_x, rel_y;
  double rel_x_unaccel, rel_y_unaccel;

  if (event->abs) {
    new_x = libinput_event_pointer_get_absolute_x_transformed(event->libinput_event, width);
    new_y = libinput_event_pointer_get_absolute_y_transformed(event->libinput_event, height);

    rel_x = rel_x_unaccel = new_x - pointer_x;
    rel_y = rel_y_unaccel = new_y - pointer_y;

  } else {
    rel_x = libinput_event_pointer_get_dx(event->libinput_event);
    rel_y = libinput_event_pointer_get_dy(event->libinput_event);

    rel_x_unaccel = libinput_event_pointer_get_dx_unaccelerated(event->libinput_event);
    rel_y_unaccel = libinput_event_pointer_get_dy_unaccelerated(event->libinput_event);

    new_x = rel_x + pointer_x;
    new_y = rel_y + pointer_y;

  }

  chrm_seat_pointer_relative_motion(charm.seat, rel_x, rel_y, rel_x_unaccel, rel_y_unaccel);

  if (charm.pointer.locked) return;

  struct chrm_zwp_confined_pointer_v1 *confined_ptr = charm.pointer.confined_ptr;
  struct chrm_zwp_locked_pointer_v1 *locked_ptr = charm.pointer.locked_ptr;

  struct chrm_wl_region_rect confine_rect = {
    .x = 0, 
    .y = 0, 
    .width = mode->width - 1, 
    .height = mode->height - 1
  };

  if (confined_ptr) {
    confine_rect.x = charm.pointer.confined_ptr->active.region.x;
    confine_rect.y = charm.pointer.confined_ptr->active.region.y;
    confine_rect.width = charm.pointer.confined_ptr->active.region.width;
    confine_rect.height = charm.pointer.confined_ptr->active.region.height;

    if (!charm.pointer.confined &&
        CURSOR_INSIDE(new_x, new_y, confine_rect.x, confine_rect.y,
                      confine_rect.width, confine_rect.height)) {
      charm.pointer.confined = 1;
      zwp_confined_pointer_v1_confined(confined_ptr->obj->conn, confined_ptr->obj->id);
    }
  }

  new_x = CLAMP(new_x, confine_rect.x, confine_rect.x + confine_rect.width);
  new_y = CLAMP(new_y, confine_rect.y, confine_rect.y + confine_rect.height);

  double hot_x = new_x + cur->frame->hot_x;
  double hot_y = new_y + cur->frame->hot_y;

  if (locked_ptr && !charm.pointer.locked) {
    struct chrm_wl_region_rect *lock_rect = &charm.pointer.locked_ptr->active.region;
    chrm_log(CHRM_LOG_INFO, "LOCKED : x=%d y=%d w=%d h=%d", lock_rect->x,
             lock_rect->y, lock_rect->width, lock_rect->height);

    if (CURSOR_INSIDE(new_x, new_y, lock_rect->x, lock_rect->y,
                                  lock_rect->width, lock_rect->height)) {
      cursor_lock(charm.pointer.cur);
      return;
    }
  }

  cursor_move(cur, new_x, new_y);

  if (charm.pointer.dragging || !charm.focused_client) return;

  if (charm.dnd.icon_node) {
    charm.dnd.icon.x = hot_x;
    charm.dnd.icon.y = hot_y;
    chrm_scene_node_update(charm.dnd.icon_node);
  }

  struct client *hit = NULL;

  struct client *c;
  windows_for_each_in_tag(c, charm.tag) {
    if (!(is_client(c, CHRM_SCENE_NODE_WINDOW) || is_client(c, CHRM_SCENE_NODE_SURFACE))) continue;

    struct chrm_scene_node_dims *rect = c->node->data;

    if (CURSOR_INSIDE(hot_x, hot_y, rect->x, rect->y, rect->width, rect->height) &&
        (!hit || c->node->z >= hit->node->z)) {
      hit = c;
    }
  }

  if (hit == charm.focused_client) {
    if (charm.dnd.dst) {
      struct chrm_window *window = hit->node->data;

      // ideally we need to cache it
      struct chrm_wl_object *o;
      chrm_wl_objects_for_each(hit->conn, o) {
        if (STREQ(o->iface->name, "wl_data_device")) {
          double lx, ly;
          chrm_window_surface_at(window, hot_x, hot_y, &lx, &ly);
          wl_data_device_motion(charm.dnd.dst, o->id, now_ms(),
                                chrm_wl_fixed_from_double(lx),
                                chrm_wl_fixed_from_double(ly));
        }
      }
    } else
      client_pointer_move(hit, hot_x, hot_y);

  } else if (hit)
    client_change_focus(hit, hot_x, hot_y);

}

void on_mouse_scroll(struct chrm_input_mouse_event *event, void *userdata) {
  if (!charm.focused_client) return;
  chrm_seat_pointer_scroll(
      charm.seat, event->axis, event->axis120,
      (enum wl_pointer_axis_source_enum)event->axis_source,
      WL_POINTER_AXIS_VERTICAL_SCROLL, event->axis_discrete);
}

void on_mouse_button(struct chrm_input_mouse_event *event, void *userdata) {
  if (charm.dnd.src && !event->is_pressed) {
    struct client *client = charm.focused_client;

    struct chrm_wl_object *o;
    chrm_wl_objects_for_each(client->conn, o) {
      if (STREQ(o->iface->name, "wl_data_device") && charm.dnd.dst) {
        wl_data_device_drop(charm.dnd.dst, o->id);
      }
    }

    wl_data_source_dnd_drop_performed(charm.dnd.src, charm.dnd.data_source->obj->id);
    if (charm.dnd.icon_node) {
      chrm_scene_node_remove(charm.scene, charm.dnd.icon_node);
      charm.dnd.icon_node = NULL;

    }
  }

  if (charm.focused_client)
    chrm_seat_pointer_button(charm.seat, event->button, event->is_pressed);
}

void on_keyboard_key(struct chrm_input_keyboard_event *event, void *userdata) {
  chrm_seat_keyboard_key(charm.seat, event->key, event->pressed,
                        event->mods_depressed, event->mods_latched,
                        event->mods_locked, event->group, event->changed);
}

void *on_wl_output_bind(struct chrm_wl_connection *conn, struct chrm_wl_object *wl_output, void *userdata) {
  struct monitor *monitor = userdata;
  struct chrm_output *output = monitor->output;

  struct chrm_wl_output *_output = chrm_malloc(sizeof(*_output));
  _output->obj = wl_output;
  _output->output = output;

  wl_output->data = _output;

  if (wl_output->version >= WL_OUTPUT_NAME_SINCE)
    wl_output_name(conn, wl_output->id, output->name);

  char model[5];
  snprintf(model, sizeof(model), "%04X", output->model);

  if (wl_output->version >= WL_OUTPUT_SCALE_SINCE)
    wl_output_scale(conn, wl_output->id, (chrm_wl_int)monitor->scale);

  wl_output_geometry(conn, wl_output->id, 0, 0, output->mm_width,
                     output->mm_height, output->subpixel - 1, output->make,
                     model, WL_OUTPUT_TRANSFORM_NORMAL);

  if (wl_output->version >= WL_OUTPUT_DESCRIPTION_SINCE) {
    char desc[64];
    snprintf(desc, sizeof(desc), "%s %s %04X %d", output->manufacturer_name,
             output->make, output->model, output->serial);
    wl_output_description(conn, wl_output->id, desc);
  }

  struct chrm_output_mode *mode;
  chrm_list_for_each(output->modes, mode) {
    int flags = 0;
    if (mode->preferred)
      flags |= WL_OUTPUT_MODE_PREFERRED;

    if (mode == output->current_mode)
      flags |= WL_OUTPUT_MODE_CURRENT;

    wl_output_mode(conn, wl_output->id, flags, mode->width, mode->height, mode->refresh_rate * 1000);

  }

  if (wl_output->version >= WL_OUTPUT_DONE_SINCE)
    wl_output_done(conn, wl_output->id);

  return _output;
}


int on_wl_seat_get_keyboard(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  chrm_wl_new_id wl_keyboard_id = args[1].n;

  struct chrm_input *input = userdata;

  if (!(input->capabilities & WL_SEAT_CAPABILITY_KEYBOARD))
    chrm_wl_error_set_and_return(args[0].o, WL_SEAT_ERROR_MISSING_CAPABILITY, "pointer device not supported");

  int keymap_fd;
  int keymap_len = chrm_input_get_xkb_keymap_fd(input, &keymap_fd);
  if (keymap_len < 0)
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed ot get xkb_keymap");

  wl_keyboard_keymap(conn, wl_keyboard_id, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, keymap_fd, keymap_len);
  if (self->version >= WL_KEYBOARD_REPEAT_INFO_SINCE)
    wl_keyboard_repeat_info(conn, wl_keyboard_id, keyboard_repeat_rate, keyboard_repeat_delay);

  return 0;
}

int on_wl_seat_get_pointer(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_input *input = userdata;

  if (!(input->capabilities & WL_SEAT_CAPABILITY_POINTER))
    chrm_wl_error_set_and_return(args[0].o, WL_SEAT_ERROR_MISSING_CAPABILITY, "pointer device not supported");

  return 0;
}

int on_wl_compositor_surface_create(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *wl_surface = chrm_wl_object_get(conn, args[1].n);
  struct chrm_wl_surface *surface = wl_surface->data;
  surface->output = charm.focused_mon->output;
  return 0;
}

int on_wl_surface_commit(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *wl_surface = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = wl_surface->data;

  struct chrm_wl_surface *root;
  struct client *client = client_from_surface(surface, &root);

  if (client) {
    if (surface == root) {
      if (surface->mapped)        client_map(client, surface);
      else if (!surface->mapped)  client_unmap(client, surface);

      if (surface->xdg_surface && surface->xdg_surface->init_pending)
        chrm_window_activate(client->node->data);
    }

    if (client->node) chrm_scene_node_update(client->node);
  }

  if (surface == charm.pointer.surface) {
    if (surface->active.buffer && charm.pointer.hidden) {
      chrm_cursor_set_shape(charm.pointer.cur, charm.pointer.cur->shape);
      charm.pointer.hidden = 0;
    } else if (!charm.pointer.hidden) {
      chrm_cursor_hide(charm.pointer.cur);
      charm.pointer.hidden = 1;
    }
  }

  if (surface->output) output_commit(surface->output);
  return 0;
}

int on_wl_surface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *wl_surface = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = wl_surface->data;

  struct client *client = client_from_surface(surface, NULL);

  if (client) client_unmap(client, surface);
  if (surface == charm.pointer.surface) {
    if (charm.pointer.hidden) {
      chrm_cursor_set_shape(charm.pointer.cur, charm.pointer.cur->shape);
      charm.pointer.hidden = 0;
    }
    charm.pointer.surface = NULL;
  }

  struct chrm_output *output = surface->output;
  if (output) {
    output_commit(output);
  }
  return 0;
}

int on_wl_pointer_set_cursor(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_pointer *ptr = self->data;
  struct chrm_wl_surface *image = ptr->image;

  chrm_wl_uint serial = args[1].i;
  chrm_wl_uint last_enter_serial = ptr->serials[CHRM_WL_POINTER_SERIAL_ENTER];

  if (serial == last_enter_serial) 
    charm.pointer.surface = image;

  return 0;
}

int on_xdg_surface_get_toplevel(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_surface *surface = chrm_wl_self(conn, args)->data;
  struct chrm_xdg_toplevel *toplevel = surface->xdg_toplevel;
  struct client *client = client_new(conn);

  struct chrm_window *window = chrm_window_new(charm.seat, toplevel);
  window->states = (1 << XDG_TOPLEVEL_STATE_TILED_TOP)       |
                   (1 << XDG_TOPLEVEL_STATE_TILED_RIGHT)     |
                   (1 << XDG_TOPLEVEL_STATE_TILED_BOTTOM)    |
                   (1 << XDG_TOPLEVEL_STATE_TILED_LEFT)      ;
  window->scale = charm.focused_mon->scale;

  client->node = chrm_scene_add_window(charm.scene, window);
  client->node->is_visible = 0;

  client_border_create(client);
  client_border_set_visibility(client, 0);

  chrm_wl_enum wm_caps[1] = {XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN};
  chrm_wl_array arr = {
    .size = sizeof(wm_caps),
    .data = wm_caps,
  };

  if (toplevel->obj->version >= XDG_TOPLEVEL_WM_CAPABILITIES_SINCE)
    xdg_toplevel_wm_capabilities(conn, toplevel->obj->id, &arr);

  return 0;
}

int on_xdg_surface_get_popup(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_surface *surface = chrm_wl_self(conn, args)->data;
  struct chrm_xdg_popup *popup = surface->xdg_popup;
  struct chrm_xdg_positioner *positioner = popup->positioner;
  chrm_wl_uint serial = chrm_wl_serial();

  calc_popup_coords(popup);
  xdg_popup_configure(conn, popup->obj->id, popup->x, popup->y, positioner->width, positioner->height);
  surface->configures[CHRM_XDG_SURFACE_CONFIGURE_CONFIGURE] = serial;
  xdg_surface_configure(conn, surface->obj->id, serial);

  return 0;
}

int on_xdg_surface_ack_configure(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_surface *surface = chrm_wl_self(conn, args)->data;
  struct client *client = client_from_surface(surface->surface, NULL);
  chrm_wl_uint serial = args[1].u;

  if (client->resize_configure == serial) {
    chrm_scene_node_update(client->node);
    client_border_sync(client);
    client->resize_configure = 0;
  }

  return 0;
}

int on_xdg_toplevel_set_title(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  struct client *client = client_from_surface(toplevel->xdg_surface->surface, NULL);
  assert(client);

  if (client == charm.focused_client) bar_set_title(toplevel->title);

  return 0;
}

int on_xdg_toplevel_unset_fullscreen(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  struct client *client = client_from_surface(toplevel->xdg_surface->surface, NULL);
  client_unset_fullscreen(client);
  return 0;
}

int on_xdg_toplevel_set_fullscreen(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  struct client *client = client_from_surface(toplevel->xdg_surface->surface, NULL);

  struct chrm_wl_object *wl_output = chrm_wl_object_get(conn, args[1].o);

  struct monitor *mon;
  if (wl_output) {
    struct chrm_output *output = ((struct chrm_wl_output *)wl_output->data)->output;
    chrm_list_for_each(charm.monitors, mon)
      if (mon->output == output) break;
  } else {
    mon = client->mon;
  }

  client_set_fullscreen(client, mon);
  // chrm_window_activate(struct chrm_window *window)
  return 0;
}

int on_xdg_toplevel_move(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  chrm_input_add_combo(charm.input, 0, 0,
                            charm.seat->ptr_state.button,
                            (chrm_input_combo_handler)window_move, NULL);
  return 0;
}
int on_xdg_toplevel_resize(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  chrm_input_add_combo(charm.input, 0, 0,
                            charm.seat->ptr_state.button,
                            (chrm_input_combo_handler)window_resize, NULL);
  return 0;
}

int on_xdg_toplevel_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_toplevel *toplevel = chrm_wl_self(conn, args)->data;
  struct client *client = client_from_surface(toplevel->xdg_surface->surface, NULL);

  if (!client) {
    client = client_from_connection(conn);
    if (!client) return 0;
  }

  int is_visible = client->tag & charm.tag;
  struct monitor *mon = client->mon;

  charm.fullscreen &= ~client->tag;
  client_unmap(client, toplevel->xdg_surface->surface);
  client_close(client);

  if (is_visible) LAYOUT(mon)

  return 0;
}

int on_xdg_popup_reposition(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_xdg_popup *popup = chrm_wl_self(conn, args)->data;
  struct chrm_xdg_surface *surface = popup->xdg_surface;
  struct chrm_xdg_positioner *positioner = popup->positioner;

  chrm_wl_uint serial = chrm_wl_serial();
  chrm_wl_uint token = args[2].u;

  calc_popup_coords(popup);
  xdg_popup_configure(conn, popup->obj->id, popup->x, popup->y, positioner->width, positioner->height);
  xdg_popup_repositioned(conn, popup->obj->id, token);
  surface->configures[CHRM_XDG_SURFACE_CONFIGURE_CONFIGURE] = serial;
  xdg_surface_configure(conn, surface->obj->id, serial);

  return 0;
}

int on_wl_data_source_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  clear_cb(conn);
  clear_dnd(conn);
  return 0;
}

int on_clipboard_offer_receive(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  chrm_wl_string mimetype = args[1].s;
  chrm_wl_fd fd = args[2].F;

  if (self->data && charm.dnd.data_offer == self->data) {
    struct chrm_wl_data_source *data_source = charm.dnd.data_source;
    struct chrm_wl_connection  *src = charm.dnd.src;

    for (size_t i = 0; i < data_source->mimes; i++) {
      if (STREQ(data_source->mimetypes[i], mimetype)) {
        wl_data_source_send(src, data_source->obj->id, mimetype, fd);
        chrm_wl_connection_flush(src);
        goto out;
      }
    }
  }
  struct clipboard_selection *selection = charm.cb.selection;
  if (!selection) goto out;

  for (size_t i = 0; i < selection->mimes; i++) {
    if (STREQ(selection->mimetypes[i], mimetype)) {
      charm.cb.send(charm.cb.src, selection->obj->id, mimetype, fd);
      chrm_wl_connection_flush(charm.cb.src);
      goto out;
    }
  }

out:
  return 0;
}

int on_wl_data_offer_set_actions(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *data_offer = self->data;
  struct chrm_wl_data_source *data_source = charm.dnd.data_source;

  chrm_wl_enum dnd_actions = args[1].e;
  chrm_wl_enum preferred_action = args[2].e;

  data_offer->actions = dnd_actions;
  data_offer->preferred = preferred_action;

  enum wl_data_device_manager_dnd_action_enum available = dnd_actions & data_source->actions;
  enum wl_data_device_manager_dnd_action_enum selected = available & preferred_action;

  if (selected != charm.dnd.negotiated_actions) {
    wl_data_source_action(charm.dnd.src, data_source->obj->id, selected);
    wl_data_offer_action(conn, self->id, selected);
    charm.dnd.negotiated_actions = selected;
  }

  return 0;
}

int on_wl_data_offer_accept(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *offer = self->data;

  if (offer == charm.dnd.data_offer)
    wl_data_source_target(charm.dnd.src, charm.dnd.data_source->obj->id, offer->mimetype);
  return 0;
}

int on_wl_data_offer_finish(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *offer = self->data;

  if (offer != charm.dnd.data_offer)
    chrm_wl_error_set_and_return(self->id, WL_DATA_OFFER_ERROR_INVALID_FINISH,
                              "this wl_data_offer isn't associated with dnd");

  wl_data_source_dnd_finished(charm.dnd.src, charm.dnd.data_source->obj->id);
  clear_dnd(conn);
  clear_dnd(charm.dnd.src);
  return 0;
}

int on_zxdg_toplevel_decoration_v1_set_mode(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_xdg_toplevel *toplevel = self->data;
  struct chrm_xdg_surface *surface = toplevel->xdg_surface;
  if (!surface) return 0;

  zxdg_toplevel_decoration_v1_configure(conn, self->id, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
  xdg_surface_configure(conn, surface->obj->id, chrm_wl_serial());
  return 0;
}

int ox_zxdg_output_manager_v1_get_xdg_output(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *xdg_output = chrm_wl_object_get(conn, args[1].n);
  struct chrm_wl_output *wl_output = chrm_wl_object_get(conn, args[2].o)->data;
  struct chrm_output *output = wl_output->output;

  struct chrm_output *o;
  chrm_list_for_each(charm.mgr->outputs, o) {
    if (STREQ(output->name, o->name)) {
      struct chrm_output_mode *mode = output->current_mode;

      for (size_t i = 0; i < LENGTH(monitors); i++) {
        struct monitor_config *cfg = &monitors[i];
        if (STREQ(cfg->name, output->name) ||
            (cfg->width == mode->width && cfg->height == mode->height)) {
          char desc[64];
          snprintf(desc, sizeof(desc), "%s %s %04X %d", output->manufacturer_name,
                   output->make, output->model, output->serial);

          zxdg_output_v1_logical_size(conn, xdg_output->id, mode->width / cfg->scale, mode->height / cfg->scale);
          zxdg_output_v1_logical_position(conn, xdg_output->id, cfg->x, cfg->y);

          zxdg_output_v1_name(conn, xdg_output->id, output->name);
          zxdg_output_v1_description(conn, xdg_output->id, desc);

          if (xdg_output->version >= ZXDG_OUTPUT_V1_DONE_DEPRECATED_SINCE) {
            wl_output_done(conn, wl_output->obj->id);
          } else {
            zxdg_output_v1_done(conn, xdg_output->id);
          }

          goto out;
        }
      }
    }
  }

out:
  return 0;
}

int on_wl_data_device_start_drag(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *wl_data_device = chrm_wl_self(conn, args);
  struct chrm_wl_data_device *data_device = wl_data_device->data;
  struct chrm_wl_data_source *data_source = data_device->dnd.data_source;

  struct client *client = client_from_surface(data_device->dnd.origin, NULL);

  assert(is_client(client, CHRM_SCENE_NODE_WINDOW));
  struct chrm_window *window = client->node->data;

  charm.dnd.src = conn;
  charm.dnd.data_device = data_device;
  charm.dnd.data_source = data_source;

  struct chrm_wl_data_offer *data_offer = advertise_drag(window, wl_data_device);
  charm.dnd.data_offer = data_offer;

  if (data_device->dnd.icon) {
    charm.dnd.icon.surface = data_device->dnd.icon;

    charm.dnd.icon.x = pointer_x;
    charm.dnd.icon.y = pointer_y;
    charm.dnd.icon.layer = CHRM_SCENE_LAYER_NORMAL;
    charm.dnd.icon.width = 0;
    charm.dnd.icon.height = 0;
    charm.dnd.icon_node = chrm_scene_add_surface(charm.scene, &charm.dnd.icon);
  }

  charm.dnd.dst = conn;
  return 0;
}

int on_wl_data_device_set_selection(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_data_source *data_source = chrm_wl_object_get(conn, args[1].o)->data;

  if (charm.cb.src == conn) {
    if (!args[1].o) {
      charm.cb.src = NULL;
      charm.cb.selection = NULL;
    } else {
      return 1;
    }
  } else if (charm.cb.src)
    charm.cb.cancelled(charm.cb.src, charm.cb.selection->obj->id);

  charm.cb.src = conn;
  charm.cb.selection = (struct clipboard_selection *)data_source;
  charm.cb.send = wl_data_source_send;
  charm.cb.cancelled = wl_data_source_cancelled;

  broadcast_selection();
  return 0;
}

int on_ext_data_control_device_v1_set_selection(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_ext_data_control_source *data_source = chrm_wl_object_get(conn, args[1].o)->data;

  if (charm.cb.src)
    charm.cb.cancelled(charm.cb.src, charm.cb.selection->obj->id);

  charm.cb.src = conn;
  charm.cb.selection = (struct clipboard_selection *)data_source;
  charm.cb.send = ext_data_control_source_v1_send;
  charm.cb.cancelled = ext_data_control_source_v1_cancelled;

  broadcast_selection();
  return 0;
}


int on_ext_data_control_manager_v1_get_data_device(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *data_device = chrm_wl_object_get(conn, args[1].o);
  advertise_selection_ext(data_device);
  return 0;
}

int on_wp_cursor_shape_device_v1_set_shape(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wp_cursor_shape_device_v1 *shape_dev = chrm_wl_self(conn, args)->data;
  chrm_wl_uint serial = args[1].u;
  chrm_wl_uint last_enter_serial = shape_dev->wl_pointer->serials[CHRM_WL_POINTER_SERIAL_ENTER];

  if (serial == last_enter_serial) {
    charm.pointer.hidden = 0;
    chrm_cursor_set_shape(charm.pointer.cur, (enum chrm_cursor_shape)shape_dev->shape);
  }

  return 0;
}

int on_wp_fractional_scale_manager_v1_get_fractional_scale(
    struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  chrm_wl_new_id wp_fractional_scale_id = args[1].n;
  struct chrm_wl_surface *surface = chrm_wl_object_get(conn, args[2].o)->data;
  struct monitor *mon = charm.focused_mon;

  surface->fscale = mon->scale * 120;
  wp_fractional_scale_v1_preferred_scale(conn, wp_fractional_scale_id, surface->fscale);

  return 0;
}

int on_zwlr_layer_shell_v1_get_layer_surface(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  enum chrm_scene_layers layer_map[4] = {
    CHRM_SCENE_LAYER_BACKGROUND,
    CHRM_SCENE_LAYER_BOTTOM,
    CHRM_SCENE_LAYER_TOP,
    CHRM_SCENE_LAYER_OVERLAY,
  };

  struct chrm_zwlr_layer_surface *layer_surface = chrm_wl_object_get(conn, args[1].o)->data;

  struct client *client = client_new(conn);
  client->tag = 0xffffffff;

  struct chrm_scene_surface *surface = calloc(1, sizeof(*surface));

  surface->surface = layer_surface->surface;
  surface->layer = layer_map[layer_surface->pending.layer];
  surface->obj = layer_surface->obj;

  client->node = chrm_scene_add_surface(charm.scene, surface);
  return 0;
}

int on_zwlr_layer_surface_v1_set_size(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;
  struct chrm_output *output = charm.focused_mon->output;
  struct chrm_output_mode *mode = output->current_mode;

  uint32_t layer_w = layer_surface->pending.width ? layer_surface->pending.width : mode->width;
  uint32_t layer_h = layer_surface->pending.height ? layer_surface->pending.height : mode->height;

  chrm_wl_uint serial = chrm_wl_serial();

  layer_surface->configures[CHRM_ZWLR_LAYER_SURFACE_CONFIGURE_CONFIGURE] = serial;
  zwlr_layer_surface_v1_configure(conn, self->id, serial, layer_w, layer_h);

  layer_surface->pending.width = layer_w;
  layer_surface->pending.height = layer_h;

  return 0;
}

int on_zwlr_layer_surface_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_zwlr_layer_surface *layer_surface = self->data;

  struct client *client = client_from_surface(layer_surface->surface, NULL);

  struct chrm_scene_surface *scene_surface = client->node->data;
  client_unmap(client, layer_surface->surface);
  client_close(client);
  free(scene_surface);
  return 0;
}

int on_ext_image_copy_capture_manager_v1_create_session(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_ext_image_copy_capture_session *session = chrm_wl_object_get(conn, args[1].n)->data;
  struct chrm_output *output = session->output->output;

  uint32_t wl_format  = WL_SHM_FORMAT_XRGB8888;
  uint32_t drm_format = DRM_FORMAT_XBGR8888;

  ext_image_copy_capture_session_v1_buffer_size(conn, session->obj->id,
                                                output->current_mode->width,
                                                output->current_mode->height);

  ext_image_copy_capture_session_v1_shm_format(conn, session->obj->id, wl_format);

  dev_t drm_dev_id;
  if (get_rdev(charm.renderer->render_fd, &drm_dev_id) == -1)  {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to get drm rdev"); 
    return 1;
  }
  chrm_wl_array device = {
    sizeof(drm_dev_id), 
    &drm_dev_id,
  };

  ext_image_copy_capture_session_v1_dmabuf_device(conn, session->obj->id, &device);

  uint64_t *modifiers;
  size_t n_modifers = 0;

  size_t entries = chrm_renderer_query_formats(charm.renderer, NULL);
  struct chrm_format formats[entries];
  entries = chrm_renderer_query_formats(charm.renderer, formats);
  
  for (size_t i = 0; i < entries; i++) {
    struct chrm_format format = formats[i];
    if (format.drm_format == drm_format) {
      modifiers = malloc(format.n_modifiers * sizeof(*modifiers));
      assert(modifiers);
      for (size_t j = 0; j < format.n_modifiers; j++)
        modifiers[j] = format.modifiers[j].modifier;
    }
  }

  chrm_wl_array arr = {
    .size = n_modifers * sizeof(*modifiers),
    .data = modifiers,
  };

  ext_image_copy_capture_session_v1_dmabuf_format(conn, session->obj->id, drm_format, &arr);
  ext_image_copy_capture_session_v1_done(conn, session->obj->id);
  return 0;
}

int on_zwp_pointer_constraints_v1_confine_pointer(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  charm.pointer.confined_ptr = chrm_wl_object_get(conn, args[1].n)->data;
  return 0;
}

int on_zwp_pointer_constraints_v1_lock_pointer(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  charm.pointer.locked_ptr = chrm_wl_object_get(conn, args[1].n)->data;
  return 0;
}

int on_zwp_confined_pointer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  if (charm.pointer.confined_ptr == self->data)
    charm.pointer.confined_ptr = NULL;
  return 0;
}

int on_zwp_locked_pointer_v1_destroy(struct chrm_wl_connection *conn, chrm_wl_args args, void *userdata) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  if (charm.pointer.locked_ptr == self->data) {
    cursor_unlock(charm.pointer.cur, charm.pointer.cur->shape);
    charm.pointer.locked_ptr = NULL;
  }
  return 0;
}

void quit(void *cl, int done, bind_args *args) {
  chrm_event_loop_stop(charm.loop);
}

void spawn(void *cl, int done, bind_args *args) {
  spawn_proc(args->s);
}

void window_kill(void *cl, int done, bind_args *args) {
  if (!charm.focused_client) return;
  chrm_window_close(charm.focused_client->node->data);
}

void set_layout(void *cl, int done, bind_args *args) {
  charm.layout = *(struct layout *)args->p;
  bar_set_layout(&charm.layout);

  client_raise(charm.focused_client);

  struct monitor *mon;
  chrm_list_for_each(charm.monitors, mon)
    LAYOUT(mon);
}

void toggle_fullscreen(void *cl, int done, bind_args *args) {
  struct client *client = charm.focused_client;
  if (!client) return;

  if (is_client_fullscreen(client))
    client_unset_fullscreen(client);
  else
    client_set_fullscreen(client, client->mon);
}

void move_focus(void *cl, int done, bind_args *args) {
  if (charm.fullscreen & charm.tag) return;

  struct client *next = tag_select_client(args->i);
  if (next && next != charm.focused_client) {
    client_change_focus(next, pointer_x, pointer_y);
    if (charm.layout.func == monocle) {
      client_raise(next);
    }
  }
}

void switch_tag(void *cl, int done, bind_args *args) {
  if (charm.tag == args->u) return;

  bar_switch_tag(charm.tag, args->u);
  client_unfocus(charm.focused_client);

  charm.tag = args->u;

  struct client *c;
  chrm_list_for_each(charm.clients, c) {
    client_set_visibility(c, c->tag & charm.tag);
  }
  
  struct client *topmost = tag_select_topmost();
  client_focus(topmost, pointer_x, pointer_y);

  if (!topmost)
    bar_clear_title();

  bar_set_layout(&charm.layout);

  LAYOUT(charm.focused_mon);
}

void toggle_floating(void *cl, int done, bind_args *args) {
  if (!charm.focused_client || (charm.fullscreen & charm.tag)) return;

  client_raise(charm.focused_client);
  client_toggle_floating(charm.focused_client);
}

void change_mfact(void *cl, int done, bind_args *args) {
  mfact += args->d;
  mfact = CLAMP(mfact, 0.05f, 0.95f);
  
  struct monitor *mon;
  chrm_list_for_each(charm.monitors, mon)
    LAYOUT(mon);
}

void change_nmaster(void *cl, int done, bind_args *args) {
  nmaster += args->i;
  nmaster = CLAMP(nmaster, 1, 10);
  
  bar_set_layout(&charm.layout);
  struct monitor *mon;
  chrm_list_for_each(charm.monitors, mon)
    LAYOUT(mon);
}

void window_move_to_workspace(void *cl, int done, bind_args *args) {
  if (!charm.focused_client || charm.tag == args->u) return;

  charm.focused_client->tag = args->u;
  client_set_visibility(charm.focused_client, 0);
  client_raise(charm.focused_client);

  struct client *next;
  if ((next = tag_select_client(1)))
    client_change_focus(next, pointer_x, pointer_y);
  else
    bar_clear_title();
  LAYOUT(charm.focused_mon);
}

void change_border(void *cl, int done, bind_args *args) {
  border_width = CLAMP(border_width + args->i, 0, 50);

  struct monitor *mon;
  chrm_list_for_each(charm.monitors, mon)
    LAYOUT(mon);
}

void change_gap(void *cl, int done, bind_args *args) {
  gap = CLAMP(gap + args->i, 0, 150);

  struct monitor *mon;
  chrm_list_for_each(charm.monitors, mon)
    LAYOUT(mon);
}

void switch_vt(void *cl, int done, bind_args *args) {
  chrm_session_switch_vt(charm.session, args->i);
}

void window_move(void *cl, int done, bind_args *args) {
  if (!charm.focused_client || (charm.fullscreen & charm.tag))
    return;

  struct client *client = charm.focused_client;
  struct chrm_window *window = client->node->data;

  if (!charm.pointer.dragging)
    client_raise(client);

  if (!(client->state & CLIENT_FLOAT))
    client_toggle_floating(client);

  if (done) {
    pointer_x_prev = pointer_x;
    pointer_y_prev = pointer_y;
  }
    
  double dist_x = pointer_x - pointer_x_prev;
  double dist_y = pointer_y - pointer_y_prev;

  window->x+=dist_x;
  window->y+=dist_y;

  if (!charm.pointer.dragging && !done) {
    chrm_cursor_set_shape(charm.pointer.cur, CHRM_CURSOR_GRAB);
  } else if (done) {
    chrm_cursor_set_shape(charm.pointer.cur, CHRM_CURSOR_DEFAULT);
    if (!args) chrm_input_del_combo(charm.input, cl);
  }

  charm.pointer.dragging = !done;

  chrm_scene_node_move(client->node, window->x, window->y);
  client_border_sync(client);
  output_commit(client->mon->output);
}

void window_resize(void *cl, int done, bind_args *args) {
  if (!charm.focused_client || (charm.fullscreen & charm.tag))
    return;

  struct client *client = charm.focused_client;
  struct chrm_window *window = client->node->data;

  if (!charm.pointer.dragging)
    client_raise(client);

  if (!(client->state & CLIENT_FLOAT))
    client_toggle_floating(client);

  if (done) {
    pointer_x_prev = pointer_x;
    pointer_y_prev = pointer_y;
  }
    
  float dist_x = pointer_x - pointer_x_prev;
  float dist_y = pointer_y - pointer_y_prev;

  window->width = CLAMP(window->width + dist_x, MIN_WINDOW_SIZE_PX, UINT32_MAX);
  window->height = CLAMP(window->height + dist_y, MIN_WINDOW_SIZE_PX, UINT32_MAX);

  if (!charm.pointer.dragging && !done) {
    chrm_cursor_set_shape(charm.pointer.cur, CHRM_CURSOR_NWSE_RESIZE);
  } else if (done) {
    chrm_cursor_set_shape(charm.pointer.cur, CHRM_CURSOR_DEFAULT);
    if (!args) chrm_input_del_combo(charm.input, cl);
  }
  
  client_border_sync(client);
  if (!client->resize_configure) chrm_window_activate(window);

  charm.pointer.dragging = !done;
}


void monocle() {
  struct tile_layout layout;
  calc_tile_layout(charm.focused_mon, &layout);

  if (charm.clients->size == 0) return;

  struct client *client;
  windows_for_each_in_tag(client, charm.tag) {
    if (!is_client(client, CHRM_SCENE_NODE_WINDOW)) continue;

    struct chrm_window *window = client->node->data;
    if (is_client_floating(client)) goto floating;
    if (is_client_fullscreen(client)) goto fullscreen;

    window->width = layout.width - border_width * 2;
    window->height = layout.height - border_width * 2;
    window->x = layout.x + border_width;
    window->y = layout.y + border_width;

floating:
    client_border_sync(client);

fullscreen:
    if (charm.focused_client == client) {
      chrm_window_activate(window);
    } else {
      chrm_window_deactivate(window);
    }
  }
}

void tile() {
  // FIXME: map tags to outputs and get output from current tag or something
  struct tile_layout layout;
  calc_tile_layout(charm.focused_mon, &layout);

  if (charm.clients->size == 0) return;

  uint32_t tiled_clients = count_tiled();
  uint32_t stack_clients, master_clients, master_client_height, stack_client_height;

  if (tiled_clients) {
    stack_clients = (tiled_clients - nmaster) & -(tiled_clients >= nmaster);
    master_clients = tiled_clients - stack_clients;

    master_client_height = (layout.height - gap * (master_clients -1)) / master_clients;
    stack_client_height = stack_clients ? (layout.height - gap * (stack_clients - 1)) / stack_clients : 0;

  } else {
    stack_clients = master_clients = master_client_height = stack_client_height = 0;
  }

  struct client *client;
  size_t i = 0;
  windows_for_each_in_tag(client, charm.tag) {
    if (!is_client(client, CHRM_SCENE_NODE_WINDOW)) continue;

    struct chrm_window *window = client->node->data;
    if (is_client_fullscreen(client)) goto skip_tiling_and_border;
    if (is_client_floating(client)) goto skip_tiling;

    if (i < nmaster) {
      window->x = layout.master.x;
      window->width = stack_clients > 0 ? layout.master.width : layout.width;

      window->height = master_client_height;
      window->y = layout.y + master_client_height * i + gap * i;
        
    } else {
      window->x = layout.stack.x;
      window->width = layout.stack.width;

      window->height = stack_client_height;
      window->y = layout.y + stack_client_height * (i - master_clients) + gap * (i - master_clients);
    }

    window->x += border_width;
    window->y += border_width;
    window->width -= border_width * 2;
    window->height -= border_width * 2;
    i++;

    chrm_log(CHRM_LOG_INFO, "window [%s] %s w:%d h:%d x:%f y:%f", *window->app_id, *window->title, window->width, window->height, window->x, window->y);

skip_tiling:
    client_border_sync(client);

skip_tiling_and_border:
    if (charm.focused_client == client) {
      chrm_window_activate(window);
    } else
      chrm_window_deactivate(window);

  }
}

void bar_destroy() {
  struct bar *bar = &charm.bar;
  for (size_t i = 0; i < BAR_BLOCKS_COUNT; i++) {
    struct bar_block block = bar->blocks[i];
    free(block.text.buffer);
  }

  if (bar->ft.face)    FT_Done_Face(bar->ft.face);
  if (bar->ft.library) FT_Done_FreeType(bar->ft.library);
}

void bar_set_title(const char *title) {
  struct bar *bar = &charm.bar;
  struct bar_block *block = &charm.bar.blocks[BAR_TITLE_BLOCK];

  bar_block_write_text(bar, block, title, bar->cfg->title.font_color);
  bar_block_update(block);
}

void bar_clear_title() {
  struct bar *bar = &charm.bar;
  struct bar_block *block = &bar->blocks[BAR_TITLE_BLOCK];

  bar_block_clear_text(bar, block);
  bar_block_update(block);
}

void bar_set_layout(struct layout *layout) {
  struct bar *bar = &charm.bar;
  struct bar_block *block = &bar->blocks[BAR_LAYOUT_BLOCK];

  char text[16];
  int arg = 0;

  if (layout->func == tile) {
    arg = nmaster;
  } else if (layout->func == monocle) {
    arg = count_in_tag(charm.tag);
  }
  snprintf(text, sizeof(text), layout->repr, arg);

  bar_block_write_text(bar, block, text, bar->cfg->layout.font_color);
  bar_block_update(block);
}

void bar_switch_tag(uint32_t current, uint32_t next) {
  struct bar *bar = &charm.bar;

#define update_block(block, text, color1, color2)                              \
  {                                                                            \
    char label[16];                                                            \
    set_color((block)->rect.color, color1);                                    \
    snprintf(label, sizeof(label), "%s", text);                                \
    bar_block_write_text(bar, block, label, color2);                           \
  }

  int current_tag_idx;
  bit_index(current, current_tag_idx);
  struct bar_block *current_block = &bar->blocks[current_tag_idx];

  int next_tag_idx;
  bit_index(next, next_tag_idx);
  struct bar_block *next_block  = &bar->blocks[next_tag_idx];

  update_block(current_block, tag_lables[current_tag_idx],
               bar->cfg->tag.background_inactive, bar->cfg->tag.font_inactive);

  update_block(next_block, tag_lables[next_tag_idx],
               bar->cfg->tag.background_active, bar->cfg->tag.font_active);

  bar_block_update(current_block);
  bar_block_update(next_block);
}

void bar_block_init(struct bar *bar, struct bar_block *block) {
  struct chrm_scene_rect *rect = &block->rect;
  struct chrm_scene_buffer *text = &block->text;

  rect->layer = CHRM_SCENE_LAYER_TOP;
  block->rect_node = chrm_scene_add_rect(charm.scene, &block->rect);

  text->width = rect->width;
  text->height = rect->height;

  uint32_t buffer_size = text->width * 4 * text->height;
  uint8_t *buffer = calloc(buffer_size, 1);
  if (!buffer)
    chrm_log(CHRM_LOG_ERROR, "failed to allocate a text buffer");

  text->buffer = buffer;

  text->x = block->rect.x + bar->h_padding;
  text->y = block->rect.y + bar->v_padding;

  text->layer = CHRM_SCENE_LAYER_TOP;
  text->format = DRM_FORMAT_ABGR8888;
  block->text_node = chrm_scene_add_buffer(charm.scene, text);
}

void bar_block_update(struct bar_block *block) {
  chrm_scene_node_update(block->rect_node);
  chrm_scene_node_update(block->text_node);

  output_commit(charm.focused_mon->output);
}

void bar_block_clear_text(struct bar *bar, struct bar_block *block) {
  uint8_t *buffer = block->text.buffer;
  uint32_t buffer_size = block->text.width * 4 * block->text.height;
  memset(buffer, 0, buffer_size);
}

void bar_block_write_text(struct bar *bar, struct bar_block *block, const char *text, const uint32_t color[4]) {
  FT_Face face = bar->ft.face;
  FT_GlyphSlot slot = bar->ft.face->glyph;

  bar_block_clear_text(bar, block);

  uint8_t *buffer = block->text.buffer;
  uint32_t width = block->text.width;

  int ascent = bar->ft.face->size->metrics.ascender >> 6;
  uint32_t baseline = ascent;

  uint32_t pos_x = 0;
  uint32_t pos_y = 0;

  FT_Int32 load_flags;
  if (is_bar_horizontal(bar))
    load_flags = FT_LOAD_DEFAULT;
  else
    load_flags = FT_LOAD_VERTICAL_LAYOUT;

  size_t n = 0, len = strlen(text);

  while (n < len) {
    uint32_t charcode = utf8_char(text, &n);
    FT_UInt glyph_index = FT_Get_Char_Index(face, charcode);

    FT_Load_Glyph(face, glyph_index, load_flags);
    FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL);

    for (size_t g_y = 0; g_y < slot->bitmap.rows; g_y++) {
      for (size_t g_x = 0; g_x < slot->bitmap.width; g_x++) {
        int buffer_i;

        if (is_bar_horizontal(bar))
          buffer_i = (baseline - slot->bitmap_top + g_y) * width + pos_x + g_x + slot->bitmap_left;

        else
          buffer_i = (pos_y + baseline - slot->bitmap_top + g_y) * width + g_x + slot->bitmap_left;

        uint8_t coverage = slot->bitmap.buffer[g_y * slot->bitmap.width + g_x];
        uint8_t r = (color[0] * coverage) / 255;
        uint8_t g = (color[1] * coverage) / 255;
        uint8_t b = (color[2] * coverage) / 255;
        uint32_t color_u32 = coverage << 24 | b << 16 | g << 8 | r;
        *((uint32_t *)buffer + buffer_i) = color_u32;
      }
    }

    pos_x += (slot->advance.x >> 6) + bar->glyph.spacing;
    pos_y += (slot->advance.y >> 6) + bar->glyph.spacing;
  }

}

int bar_create(struct chrm_output_mode *mode, double scale) {
  struct bar *bar = &charm.bar;
  FT_Error error = 0;

  bar->cfg = &bar_cfg;

  if ((error = FT_Init_FreeType(&bar->ft.library))) {
    chrm_log(CHRM_LOG_ERROR, "failed to initialize freetype: %s", FT_Error_String(error));
    return -1;
  }

  char font[512];
  const char *default_font = "monospace";
  const char *subfamily = bar->cfg->font.subfamily ? bar->cfg->font.subfamily : "Regular";

  int font_status = 0;
  if ((font_status = fonts_find_fontpath(bar->cfg->font.family, subfamily, font, 512)) != 0) {
    chrm_log(CHRM_LOG_WARNING, "couldn't find '%s %s' font. falling back to '%s %s'",
          bar->cfg->font.family,
          subfamily,
          default_font, "Regular");
  }

  if ((error = FT_New_Face(bar->ft.library, font_status == 0 ? font : default_font, 0, &bar->ft.face))) {
    chrm_log(CHRM_LOG_ERROR, "failed to create new face: %s", FT_Error_String(error));
    return -1;
  }

  if ((error = FT_Set_Char_Size(bar->ft.face, 0, bar->cfg->font.size * 64, 96 * scale, 96 * scale))) {
    chrm_log(CHRM_LOG_ERROR, "failed to set pixel sizes: %s" , FT_Error_String(error));
    return -1;
  }

  FT_UInt glyph_index = FT_Get_Char_Index(bar->ft.face, 'a');
  FT_Load_Glyph(bar->ft.face, glyph_index, FT_LOAD_DEFAULT);
  FT_Render_Glyph(bar->ft.face->glyph, FT_RENDER_MODE_NORMAL);

  bar->glyph.spacing = 1;

  int ascent  = bar->ft.face->size->metrics.ascender  >> 6;
  int descent = -(bar->ft.face->size->metrics.descender >> 6);
  bar->glyph.height = ascent + descent;
  bar->glyph.width = (bar->ft.face->glyph->advance.x) >> 6;

  // uint32_t pad       = bar->glyph.height / 8;
  uint32_t thickness = bar->glyph.height;

  if (is_bar_horizontal(bar)) {
   bar->width  = mode->width;
   bar->height = thickness;
  } else {
   bar->height = mode->height;
   bar->width  = thickness;
  }

  bar->h_padding = (MIN(bar->width, bar->height) - bar->glyph.width) / 2;
  bar->v_padding = (MIN(bar->width, bar->height) - bar->glyph.height) / 2;

  uint32_t pen = 0;

  for (size_t i = 0; i < BAR_BLOCKS_COUNT; i++) {
    struct bar_block *block = &bar->blocks[i];
    struct chrm_scene_rect *rect = &block->rect;
    rect->layer = CHRM_SCENE_LAYER_NORMAL;

    if (is_bar_vertical(bar)) {
      rect->x = bar->cfg->pos == BAR_RIGHT ? mode->width - bar->width : 0;
      rect->y = pen;
    } else if (is_bar_horizontal(bar)) {
      rect->x = pen;
      rect->y = bar->cfg->pos == BAR_TOP ? 0 : mode->height - bar->height;
    }

    rect->height = bar->height;
    rect->width = bar->width;

    if (i < BAR_LAYOUT_BLOCK) { // tag blocks
      char label[16];
      snprintf(label, sizeof(label), "%s", tag_lables[i]);

      if (is_bar_horizontal(bar))
        rect->width = text_rect_width(utf8_len(label), bar);
      else
        rect->height = text_rect_width(utf8_len(label), bar);;

      set_color(rect->color, (!i ? bar->cfg->tag.background_active : bar->cfg->tag.background_inactive)); 
      bar_block_init(bar, block);
      bar_block_write_text(bar, block, label, (!i ? bar->cfg->tag.font_active : bar->cfg->tag.font_inactive));
      bar_block_update(block);

    } else if (i == BAR_LAYOUT_BLOCK) {
      if (is_bar_horizontal(bar))
        rect->width = text_rect_width(strlen(charm.layout.repr), bar);
      else
        rect->height = text_rect_height(strlen(charm.layout.repr), bar);

      set_color(rect->color, bar->cfg->layout.background_color);
      bar_block_init(bar, block);
      bar_set_layout(&charm.layout);

    } else if (i == BAR_TITLE_BLOCK) {
      if (is_bar_horizontal(bar))
        rect->width = mode->width - pen;
      else
        rect->height = mode->height - pen;

      set_color(rect->color, bar->cfg->title.background_color);
      bar_block_init(bar, block);
                                  
    } else if (i == BAR_TEXT_BLOCK) {
      const char *label = "charm o_0";

      if (is_bar_horizontal(bar)) {
        rect->width = text_rect_width(MAX_STDIN_CHARS, bar);
        rect->x = pen - text_rect_width(strlen(label), bar);
      } else {
        rect->height = text_rect_height(MAX_STDIN_CHARS, bar);
        rect->y = pen - text_rect_height(strlen(label), bar);
      }

      set_color(rect->color, bar->cfg->text.background_color);
      bar_block_init(bar, block);
      bar_block_write_text(bar, block, label, bar->cfg->text.font_color);
      bar_block_update(block);
    }

    pen += is_bar_horizontal(bar) ? rect->width : rect->height;
  } 

  return 0;
}

CHRM_EVENT_CALLBACK stdin_text(struct chrm_event_loop *loop, int fd, void *userdata) {
  char buffer[MAX_STDIN_CHARS] = {0};

  int read_b;
  if (!(read_b = read(STDIN_FILENO, buffer, sizeof(buffer) - 1))) {
    chrm_log(CHRM_LOG_WARNING, "failed to read stdin");
    goto out;
  } 

  if (buffer[read_b-1] == '\n')
    buffer[read_b-1] = 0;

  buffer[read_b] = 0;

  struct bar *bar = &charm.bar;
  struct bar_block *block = &charm.bar.blocks[tags + 2];

  struct chrm_output *output = charm.focused_mon->output;
  struct chrm_output_mode *mode = output->current_mode;
  
  if (is_bar_horizontal(bar)) {
    uint32_t text_width = text_rect_width(utf8_len(buffer), bar);
    block->rect.x = mode->width - text_width;
    block->text.x = block->rect.x + bar->h_padding;

  } else {
    uint32_t text_height = text_rect_height(utf8_len(buffer), bar);
    
    block->rect.y = mode->height - text_height;
    block->text.y = block->rect.y + bar->v_padding;

  }

  bar_block_write_text(bar, block, buffer, bar->cfg->text.font_color);
  bar_block_update(block);

out:
  return CHRM_EVENT_OK;
}

void signal_handler(int signal, void *userdata) {
  chrm_event_loop_stop(charm.loop);
}

void cleanup() {
  for (size_t i = 0; i < LENGTH(autostart); i++) 
    if (charm.pids[i] > 0) kill(charm.pids[i], SIGTERM);

  if (charm.pointer.cur) chrm_cursor_free(charm.pointer.cur);
  if (charm.display)     chrm_wl_display_free(charm.display);
  bar_destroy();

  if (charm.seat)     chrm_seat_free(charm.seat);
  if (charm.scene)    chrm_scene_free(charm.scene);
  if (charm.mgr)      chrm_output_manager_free(charm.mgr);
  if (charm.session)  chrm_session_free(charm.session);
  if (charm.monitors) chrm_list_destroy(charm.monitors);
  if (charm.loop)     chrm_event_loop_free(charm.loop);
}

int main() {
  int ret = 1;
  charm.tag = 1 << 0;
  charm.dnd.negotiated_actions = 0xff;

  chrm_signal_handler_add(SIGTERM, signal_handler, NULL);
  chrm_signal_handler_add(SIGINT, signal_handler, NULL);

  struct chrm_log_config cfg;
  cfg.level_mask = CHRM_LOG_INFO | CHRM_LOG_ERROR | CHRM_LOG_WARNING;
  cfg.level_mask |= CHRM_LOG_DEBUG;
  cfg.level_mask |= CHRM_LOG_WAYLAND;
  cfg.color = 1;
  chrm_log_setup(&cfg);

  struct chrm_event_loop *loop = chrm_event_loop_init();
  check_init(loop, ret, out);
  charm.loop = loop;

  struct chrm_wl_display *display = chrm_wl_display_init(loop);
  check_init(display, ret, out);
  charm.display = display;

  struct chrm_session *session = chrm_session_init(loop);
  check_init(session, ret, out);
  charm.session = session;

  struct chrm_input_config input_config = {
    .accel_profile = accel_profile,
  };

  struct chrm_input_interface input_interface = {
    .open_restricted = input_open_restricted,
    .close_restricted = input_close_restricted,
    .userdata = session,
  };

  struct chrm_input *input = chrm_input_init(session, &input_interface, &input_config);
  check_init(input, ret, out);
  charm.input = input;

  struct chrm_output_manager *mgr = chrm_output_manager_init(session, loop);
  check_init(mgr, ret, out);
  charm.mgr = mgr;
  charm.renderer = mgr->renderer;

  struct chrm_scene *scene = chrm_scene_init(mgr);
  check_init(scene, ret, out);
  charm.scene = scene;

  struct chrm_seat *seat = chrm_seat_init();
  check_init(seat, ret, out);
  charm.seat = seat;

  charm.clients = chrm_list_new();
  charm.monitors = chrm_list_new();
  charm.layout = layouts[0];

  struct chrm_output *output;
  chrm_list_for_each(mgr->outputs, output) {
    chrm_log(CHRM_LOG_INFO, "Monitor %s:", output->name);

    struct monitor mon = {output, 1.0f, 0, 0};
    struct monitor *mon_cpy;

    struct chrm_output_mode *preferred = NULL;
    struct chrm_output_mode *mode;

    chrm_list_for_each(output->modes, mode) {
      chrm_log(CHRM_LOG_INFO, "   %s%dx%d@%.3fHz", mode->preferred ? "*" : " ",
            mode->width, mode->height, mode->refresh_rate);
    }

    chrm_list_for_each(output->modes, mode) {
      if (mode->preferred)
        preferred = mode;

      for (size_t i = 0; i < LENGTH(monitors); i++) {
        struct monitor_config *cfg = &monitors[i];

        int same_output = cfg->name ? STREQ(cfg->name, output->name) : 1;
        int same_mode = cfg->width == mode->width &&
                        cfg->height == mode->height &&
                        cfg->refresh_rate == (uint32_t)mode->refresh_rate;

        if (same_output && same_mode) {
          double frac120f = cfg->scale * 120;
          int32_t frac120 = frac120f;

          if (frac120 != frac120f) {
            chrm_log(CHRM_LOG_WARNING, "can't use fraction scale of %f. using %f", cfg->scale, frac120 / 120.f);
            mon.scale = frac120 / 120.0f;

          } else {
            mon.scale = cfg->scale;
          }

          mon.x = cfg->x;
          mon.y = cfg->y;

          chrm_log(CHRM_LOG_DEBUG, "config selected: %s x%.02f %dx%d@%.3fHz",
                cfg->name, mon.scale, mode->width, mode->height,
                mode->refresh_rate);

          if (chrm_output_set_mode(mgr, output, mode)) {
            chrm_log(CHRM_LOG_ERROR, "failed to set mode to %dx%d@%.3fHz",
                     mode->width, mode->height, mode->refresh_rate);
            goto out;
          }

          goto mode_iter_end;
        }
      }
    }

    assert(preferred);
    if (chrm_output_set_mode(mgr, output, preferred)) {
      chrm_log(CHRM_LOG_ERROR, "failed to set mode to %dx%d@%.3fHz",
               preferred->width, preferred->height, preferred->refresh_rate);
      goto out;
    }

mode_iter_end:
    mon_cpy = chrm_list_push(charm.monitors, &mon, sizeof(mon));

    chrm_wl_interface_support("wl_output", on_wl_output_bind, mon_cpy);

    if (!charm.focused_mon) charm.focused_mon = mon_cpy;
  }

  struct monitor *m;
  chrm_list_for_each(charm.monitors, m) {
    set_background(m, m->output->current_mode);
    if (bar_create(m->output->current_mode, m->scale)) goto out;
  }

  if (chrm_input_init_xkb_state(input, &xkb_rules) < 0) goto out;

  struct chrm_input_events input_listener = {
    .mouse_motion = on_mouse_motion,
    .mouse_button = on_mouse_button,
    .mouse_scroll = on_mouse_scroll,
    .keyboard_key = on_keyboard_key,
  };
  chrm_input_add_event_listener(input, &input_listener, NULL);

  for (size_t i = 0; i < LENGTH(keys); i++) {
    struct key_bind *b = &keys[i];
    chrm_input_add_combo(input, b->modmask, b->keysym, 0, (chrm_input_combo_handler)b->handler, &b->args);
  }

  for (size_t i = 0; i < LENGTH(mouse); i++) {
    struct mouse_bind *b = &mouse[i];
    chrm_input_add_combo(input, b->modmask, b->keysym, b->btn,
                         (chrm_input_combo_handler)b->handler, &b->args);
  }

  struct chrm_cursor *cur = chrm_cursor_init(mgr, scene, loop);
  check_init(cur, ret, out);
  charm.pointer.cur = cur;

  if (chrm_cursor_load(cur, cursor_theme, cursor_size)) {
    chrm_log(CHRM_LOG_ERROR, "failed to load cursor");
    ret = 1;
    goto out;
  }

  if (chrm_cursor_set_shape(cur, CHRM_CURSOR_DEFAULT)) {
    chrm_log(CHRM_LOG_ERROR, "failed to set shape");
  }


  charm.wl_seat.get_keyboard = on_wl_seat_get_keyboard;
  charm.wl_seat.get_pointer = on_wl_seat_get_pointer;
  wl_seat_listen(&charm.wl_seat, input);

  charm.wl_compositor.create_surface = on_wl_compositor_surface_create;
  wl_compositor_listen(&charm.wl_compositor, NULL);

  charm.wl_surface.commit = on_wl_surface_commit;
  charm.wl_surface.destroy = on_wl_surface_destroy;
  wl_surface_listen(&charm.wl_surface, NULL);

  charm.wl_pointer.set_cursor = on_wl_pointer_set_cursor;
  wl_pointer_listen(&charm.wl_pointer, NULL);

  charm.xdg_surface.get_toplevel = on_xdg_surface_get_toplevel;
  charm.xdg_surface.get_popup = on_xdg_surface_get_popup;
  charm.xdg_surface.ack_configure = NULL;
  xdg_surface_listen(&charm.xdg_surface, NULL);

  charm.xdg_toplevel.destroy = on_xdg_toplevel_destroy;
  charm.xdg_toplevel.set_title = on_xdg_toplevel_set_title;
  charm.xdg_toplevel.set_fullscreen = on_xdg_toplevel_set_fullscreen;
  charm.xdg_toplevel.unset_fullscreen = on_xdg_toplevel_unset_fullscreen;
  charm.xdg_toplevel.move = on_xdg_toplevel_move; 
  charm.xdg_toplevel.resize = on_xdg_toplevel_resize; 
  xdg_toplevel_listen(&charm.xdg_toplevel, NULL);

  charm.xdg_popup.reposition = on_xdg_popup_reposition;
  xdg_popup_listen(&charm.xdg_popup, NULL);

  charm.wl_data_device.start_drag = on_wl_data_device_start_drag;
  charm.wl_data_device.set_selection = on_wl_data_device_set_selection;
  wl_data_device_listen(&charm.wl_data_device, NULL);

  charm.wl_data_source.destroy = on_wl_data_source_destroy;
  wl_data_source_listen(&charm.wl_data_source, NULL);

  charm.wl_data_offer.receive = on_clipboard_offer_receive;
  charm.wl_data_offer.set_actions = on_wl_data_offer_set_actions;
  charm.wl_data_offer.accept = on_wl_data_offer_accept;
  charm.wl_data_offer.finish = on_wl_data_offer_finish;
  wl_data_offer_listen(&charm.wl_data_offer, NULL);

  charm.ext_data_control_manager_v1.get_data_device = on_ext_data_control_manager_v1_get_data_device;
  ext_data_control_manager_v1_listen(&charm.ext_data_control_manager_v1, NULL);

  charm.ext_data_control_device_v1.set_selection = on_ext_data_control_device_v1_set_selection;
  ext_data_control_device_v1_listen(&charm.ext_data_control_device_v1, NULL);

  charm.ext_data_control_offer_v1.receive = on_clipboard_offer_receive;
  ext_data_control_offer_v1_listen(&charm.ext_data_control_offer_v1, NULL);

  charm.zxdg_toplevel_decoration_v1.set_mode = on_zxdg_toplevel_decoration_v1_set_mode;
  zxdg_toplevel_decoration_v1_listen(&charm.zxdg_toplevel_decoration_v1, NULL);

  charm.zxdg_output_manager_v1.get_xdg_output = ox_zxdg_output_manager_v1_get_xdg_output;
  zxdg_output_manager_v1_listen(&charm.zxdg_output_manager_v1, NULL);

  charm.wp_cursor_shape_device_v1.set_shape = on_wp_cursor_shape_device_v1_set_shape;
  wp_cursor_shape_device_v1_listen(&charm.wp_cursor_shape_device_v1, NULL);

  charm.wp_fractional_scale_manager_v1.get_fractional_scale = on_wp_fractional_scale_manager_v1_get_fractional_scale;
  wp_fractional_scale_manager_v1_listen(&charm.wp_fractional_scale_manager_v1, NULL);

  charm.zwlr_layer_shell_v1.get_layer_surface = on_zwlr_layer_shell_v1_get_layer_surface;
  zwlr_layer_shell_v1_listen(&charm.zwlr_layer_shell_v1, NULL);

  charm.zwlr_layer_surface_v1.set_size = on_zwlr_layer_surface_v1_set_size;
  charm.zwlr_layer_surface_v1.destroy = on_zwlr_layer_surface_v1_destroy;
  zwlr_layer_surface_v1_listen(&charm.zwlr_layer_surface_v1, NULL);

  charm.ext_image_copy_capture_manager_v1.create_session = on_ext_image_copy_capture_manager_v1_create_session;
  ext_image_copy_capture_manager_v1_listen(&charm.ext_image_copy_capture_manager_v1, NULL);

  charm.zwp_pointer_constraints_v1.confine_pointer = on_zwp_pointer_constraints_v1_confine_pointer;
  charm.zwp_pointer_constraints_v1.lock_pointer = on_zwp_pointer_constraints_v1_lock_pointer;
  zwp_pointer_constraints_v1_listen(&charm.zwp_pointer_constraints_v1, NULL);

  charm.zwp_confined_pointer_v1.destroy = on_zwp_confined_pointer_v1_destroy;
  zwp_confined_pointer_v1_listen(&charm.zwp_confined_pointer_v1, NULL);

  charm.zwp_locked_pointer_v1.destroy = on_zwp_locked_pointer_v1_destroy;
  zwp_locked_pointer_v1_listen(&charm.zwp_locked_pointer_v1, NULL);

  chrm_wl_interface_support("wl_data_device_manager", NULL, NULL);

  chrm_wl_interface_support("zxdg_decoration_manager_v1", NULL, NULL);
  chrm_wl_interface_support("zxdg_output_manager_v1", NULL, NULL);

  chrm_wl_interface_support("wp_cursor_shape_manager_v1", NULL, NULL);
  chrm_wl_interface_support("wp_fractional_scale_manager_v1", NULL, NULL);
  chrm_wl_interface_support("wp_viewporter", NULL, NULL);

  chrm_wl_interface_support("ext_data_control_manager_v1", NULL, NULL);
  chrm_wl_interface_support("ext_image_copy_capture_manager_v1", NULL, NULL);
  chrm_wl_interface_support("ext_output_image_capture_source_manager_v1", NULL, NULL);

  chrm_wl_interface_support("zwlr_layer_shell_v1", NULL, NULL);

  chrm_wl_interface_support("zwp_pointer_constraints_v1", NULL, NULL);
  chrm_wl_interface_support("zwp_relative_pointer_manager_v1", NULL, NULL);

  for (size_t i = 0; i < LENGTH(autostart); i++) {
    charm.pids[i] = spawn_proc(autostart[i]);;
  }

  cursor_move(cur, (double)charm.focused_mon->output->current_mode->width / 2,
              (double)charm.focused_mon->output->current_mode->height / 2);

  chrm_event_loop_add(loop, STDIN_FILENO, stdin_text, NULL, NULL);

  ret = chrm_event_loop_run(loop);

out:
  cleanup();
  return ret;
}
