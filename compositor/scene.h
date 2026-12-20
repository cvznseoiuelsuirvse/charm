#ifndef CHARM_COMPOSITOR_SCENE_H
#define CHARM_COMPOSITOR_SCENE_H

#include <stdint.h>

#include "compositor/window.h"
#include "render/types.h"
#include "output/output.h"

#define MAX_QUADS 1024

#define CHRM_SCENE_CLIENT_BUFFER_RAW 1
#define CHRM_SCENE_CLIENT_BUFFER_DMA 2


#define CHRM_SCENE_LAYER_SLICE 0x33333333

enum chrm_scene_layers {
  CHRM_SCENE_LAYER_BACKGROUND,
  CHRM_SCENE_LAYER_BOTTOM,
  CHRM_SCENE_LAYER_NORMAL,
  CHRM_SCENE_LAYER_TOP,
  CHRM_SCENE_LAYER_OVERLAY,
};

enum chrm_scene_node_types {
  CHRM_SCENE_NODE_WINDOW,
  CHRM_SCENE_NODE_RECT,
  CHRM_SCENE_NODE_BUFFER,
  CHRM_SCENE_NODE_SURFACE,
};

struct chrm_scene_buffer {
  enum chrm_scene_layers layer;
  double x, y;
  uint32_t width, height;
  uint8_t *buffer;
};

struct chrm_scene_surface {
  struct chrm_wl_object *obj;
  enum chrm_scene_layers layer;
  double x, y;
  uint32_t width, height;

  struct chrm_wl_surface *surface;
};

struct chrm_scene_rect {
  enum chrm_scene_layers layer;

  float color[4];
  double x, y;
  uint32_t width, height;
};

struct chrm_scene_node {
  enum chrm_scene_node_types type;
  enum chrm_scene_layers layer;
  union {
    chrm_list *quads; // struct chrm_renderer_quad *
    struct chrm_renderer_quad *quad;
  };
  void *data;
  int is_visible;
  uint64_t z;
};


struct chrm_scene;
struct chrm_scene *chrm_scene_init(struct chrm_output_manager *mgr);
void chrm_scene_free(struct chrm_scene *scene);

struct chrm_scene_node *chrm_scene_add_window(struct chrm_scene *scene, struct chrm_window *window);
struct chrm_scene_node *chrm_scene_add_rect(struct chrm_scene *scene, struct chrm_scene_rect *rect);
struct chrm_scene_node *chrm_scene_add_buffer(struct chrm_scene *scene, struct chrm_scene_buffer *buffer);
struct chrm_scene_node *chrm_scene_add_surface(struct chrm_scene *scene, struct chrm_scene_surface *surface);

struct chrm_scene_node;
void chrm_scene_node_update(struct chrm_scene_node *node);
void chrm_scene_node_move(struct chrm_scene_node *node, double dx, double dy);
void chrm_scene_node_remove(struct chrm_scene *scene, struct chrm_scene_node *node);
void chrm_scene_node_raise(struct chrm_scene *scene, struct chrm_scene_node *node);

#endif
