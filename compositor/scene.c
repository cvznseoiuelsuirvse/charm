#include <stdlib.h>
#include <drm_fourcc.h>
#include <assert.h>

#include "compositor/matrix.h"
#include "compositor/scene.h"
#include "compositor/util.h"
#include "compositor/window.h"

#include "output/output.h"
#include "render/renderer.h"

#include "wayland/impl/wayland.h"
#include "wayland/impl/xdg-shell.h"
#include "wayland/impl/viewporter.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/helpers.h"

struct chrm_scene {
	chrm_list *nodes; // struct chrm_scene_node *
  uint64_t z_state[CHRM_SCENE_LAYERS_COUNT];
  struct chrm_output_manager *mgr;
  struct chrm_output_events output_events;
};

struct chrm_node_dims {
  double x, y;
  uint32_t width, height;
};

static void unref_window_quads(struct chrm_scene_node *node) {
  struct chrm_quad *quad;
  chrm_list_for_each(node->quads, quad)
    chrm_unref(quad->buffer);
}

static void ref_window_quads(struct chrm_scene_node *node) {
  struct chrm_quad *quad;
  chrm_list_for_each(node->quads, quad)
    chrm_ref(quad->buffer);
}

static void create_surface_quad(struct chrm_scene_surface *surface, struct chrm_quad *quad) {
  quad->type = CHRM_QUAD_BUFFER;

  quad->x = surface->x;
  quad->y = surface->y;

  quad->buffer = NULL;
  
  matrix3_new(quad->transform);
}

static void create_buffer_quad(struct chrm_scene_buffer *buffer,
                               struct chrm_quad *quad,
                               struct chrm_renderer *renderer) {
  struct chrm_rawbuf_params params;
  params.width  = buffer->width;
  params.height = buffer->height;
  params.stride = buffer->width * 4;
  params.format = buffer->format;
  params.base_ptr = buffer->buffer;
  params.offset = 0;

  struct chrm_rawbuf *rawbuf;
  if (quad->buffer) {
    rawbuf = quad->buffer;
  } else {
    rawbuf = chrm_renderer_texture_from_rawbuf(renderer, &params);
    if (!rawbuf) {
      chrm_log(CHRM_LOG_ERROR, "failed to import buffer node as texture");
      return;
    }
  }

  quad->type = CHRM_QUAD_BUFFER;
  quad->buffer = rawbuf;
  quad->buffer_type = CHRM_QUAD_BUFFER_RAW;

  quad->x = buffer->x;
  quad->y = buffer->y;

  quad->width = buffer->width;
  quad->height = buffer->height;

  matrix3_new(quad->transform);
}

static void create_rect_quad(struct chrm_scene_rect *rect, struct chrm_quad *quad) {
  quad->type = CHRM_QUAD_SOLID;
  quad->x = rect->x;
  quad->y = rect->y;
  quad->width = rect->width;
  quad->height = rect->height;

  quad->color[0] = rect->color[0] / 255.0f;
  quad->color[1] = rect->color[1] / 255.0f;
  quad->color[2] = rect->color[2] / 255.0f;
  quad->color[3] = rect->color[3] / 255.0f;
}

static void collect_window_tree(struct chrm_window *window, struct chrm_wl_surface *surface,
                        double scale, double x, double y,
                        chrm_list *quads) {
  if (!surface || !surface->active.buffer) return;
  struct chrm_wl_buffer *buffer = surface->active.buffer;

  struct chrm_quad q = {
    .type = CHRM_QUAD_BUFFER
  };

  if (buffer->dma) {
    q.buffer = buffer->dma;
    q.buffer_type = CHRM_QUAD_BUFFER_DMA;
  } else {
    q.buffer = buffer->shm;
    q.buffer_type = CHRM_QUAD_BUFFER_RAW;
  }
  q.x = x;
  q.y = y;

  int32_t b_w, b_h;
  get_surface_raw_buf_size(surface, &b_w, &b_h);

  double s_x = 0;
  double s_y = 0;
  double s_w = b_w;
  double s_h = b_h;

  double S_x = 0;
  double S_y = 0;

  double S_w = surface->width;
  double S_h = surface->height;

  if (surface->wp_viewport) {
    struct chrm_wp_viewport_state *vp = &surface->wp_viewport->active;
    if (vp->src.width > 0 && vp->src.height > 0) {
      s_x = vp->src.x;
      s_y = vp->src.y;
      s_w = vp->src.width;
      s_h = vp->src.height;
    }
  }

  matrix3_new(q.transform);

  matrix3_translate(q.transform, 0.5f, 0.5f);
  matrix3_rotate(q.transform, surface->active.transform);
  matrix3_translate(q.transform, -0.5f, -0.5f);

  matrix3_translate(q.transform, s_x / b_w, s_y / b_h);
  matrix3_scale(q.transform, s_w / b_w, s_h / b_h);

  if (window && surface->xdg_surface) {
    double g_w = surface->xdg_surface->active.geo.width;
    double g_h = surface->xdg_surface->active.geo.height;

    if (!g_w && !g_h) goto final;

    double g_x = surface->xdg_surface->active.geo.x;
    double g_y = surface->xdg_surface->active.geo.y;

    matrix3_translate(q.transform, g_x / S_w, g_y / S_h);
    matrix3_scale(q.transform, g_w / S_w, g_h / S_h);

    S_x = g_x;
    S_y = g_y;
    S_w = g_w;
    S_h = g_h;
  }

final:
  q.width = S_w * scale;
  q.height = S_h * scale;

  chrm_log(CHRM_LOG_DEBUG, "parent=%d surface#%d (%d) w:%d h:%d x:%f y:%f", window ? 1 : 0, surface->obj->id,
        surface->role, q.width, q.height, q.x, q.y);

  chrm_list_push(quads, &q, sizeof(q));

  if (surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->children, ss) {
      collect_window_tree(NULL, ss->surface, scale,
                          q.x + (ss->x - S_x) * scale,
                          q.y + (ss->y - S_y) * scale, quads);
    }
  }

  if (surface->xdg_surface && surface->xdg_surface->children) {
    struct chrm_xdg_popup *popup;
    chrm_list_for_each(surface->xdg_surface->children, popup) {
      struct chrm_xdg_surface *xs = popup->xdg_surface;
      if (!xs || !xs->surface) continue;

      collect_window_tree(NULL, xs->surface, scale,
                           q.x + (popup->x - xs->active.geo.x) * scale,
                           q.y + (popup->y - xs->active.geo.y) * scale,
                           quads);
    }
  }
}


static int on_redraw(struct chrm_output_manager *mgr, struct chrm_output *output, void *userdata) {
  struct chrm_scene *scene = userdata;

  if (scene->nodes->size == 0) goto compositing;

  struct chrm_scene_node *topmost_node = NULL;
  struct chrm_scene_node *node;
  chrm_list_for_each_rev(scene->nodes, node) {
    if (!node->is_visible) continue;
    topmost_node = node;
    break;
  }

  struct chrm_quad *topmost_quad;
  if (topmost_node->type == CHRM_SCENE_NODE_WINDOW && topmost_node->quads->tail) {
      // TODO: allow up to AVAILABLE_PLANES quads so we can put them into different
      // planes to allow direct scanout with multiple surfaces
    topmost_quad = topmost_node->quads->tail->data;
  } else if (topmost_node->type == CHRM_SCENE_NODE_SURFACE) {
    topmost_quad = topmost_node->quad;
  } else goto compositing;

  if (topmost_quad->buffer_type != CHRM_QUAD_BUFFER_DMA) goto compositing;

  uint32_t output_w = output->current_mode->width; 
  uint32_t output_h = output->current_mode->height;

  struct chrm_dmabuf *dma = topmost_quad->buffer;

  if ((uint32_t)dma->params.width != output_w || (uint32_t)dma->params.height != output_h)
    goto compositing;

  if (chrm_output_try_scanout(mgr, output, topmost_quad->buffer)) goto compositing;
  return 0;

compositing:
  chrm_renderer_frame_begin(mgr->renderer, output);
  chrm_list_for_each(scene->nodes, node) {
    if (!node->is_visible) continue;

    if (node->type == CHRM_SCENE_NODE_WINDOW) {
      struct chrm_quad *quad;
      chrm_list_for_each(node->quads, quad) {
        chrm_renderer_frame_draw(mgr->renderer, output, quad);
      }

    } else if (node->type == CHRM_SCENE_NODE_SURFACE) {
      struct chrm_quad *quad = node->quad;
      struct chrm_scene_surface *surf = node->data;
      if (quad->buffer) {
        quad->buffer = NULL;
      }

      struct chrm_wl_buffer *buffer = surf->surface->active.buffer;
      if (!buffer) continue;

      double w, h;
      get_surface_logical_buf_size(surf->surface, &w, &h);

      if (surf->width)  w = surf->width;
      if (surf->height) h = surf->height;

      if (buffer->shm) {
        quad->buffer = buffer->shm;
        quad->buffer_type = CHRM_QUAD_BUFFER_RAW;
      } else {
        quad->buffer = buffer->dma;
        quad->buffer_type = CHRM_QUAD_BUFFER_DMA;
      }

      quad->width = w;
      quad->height = h;

      quad->x = surf->x;
      quad->y = surf->y;

      chrm_renderer_frame_draw(mgr->renderer, output, node->quad);

    } else {
      chrm_renderer_frame_draw(mgr->renderer, output, node->quad);
    }

  }

  return chrm_renderer_frame_commit(mgr->renderer, output);
}

static struct chrm_scene_node *node_create(enum chrm_scene_node_types type, void *data) {
  struct chrm_scene_node *node = calloc(1, sizeof(*node));
  node->type = type;
  node->data = data;
  node->is_visible = 1;

  if (node->type == CHRM_SCENE_NODE_WINDOW)
    node->quads = chrm_list_new();

  return node;
}

static void node_insert(struct chrm_scene *scene, struct chrm_scene_node *node) {
  struct chrm_list_node *ln = scene->nodes->head;
  for (; ln; ln = ln->next) {
     struct chrm_scene_node *sn = ln->data;
     if (sn->z > node->z) break;
  }
  chrm_list_insert_after(scene->nodes, ln, node, 0);
}

static void node_remove(struct chrm_scene *scene, struct chrm_scene_node *node) {
  if (node->type == CHRM_SCENE_NODE_WINDOW) {
    unref_window_quads(node);
    chrm_list_destroy(node->quads);

  } else if (node->type == CHRM_SCENE_NODE_SURFACE) {
    free(node->quad);

  } else if (node->type == CHRM_SCENE_NODE_RECT) {
    free(node->quad);

  } else if (node->type == CHRM_SCENE_NODE_BUFFER) {
    chrm_renderer_destroy_texture_rawbuf(scene->mgr->renderer, node->quad->buffer);
    chrm_unref(node->quad->buffer);
    free(node->quad);
  }

  free(node);
}

struct chrm_scene *chrm_scene_init(struct chrm_output_manager *mgr) {
  struct chrm_scene *scene = calloc(1, sizeof(*scene));
  if (!scene) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_scene");
    return NULL;
  }

  scene->mgr = mgr;
  scene->output_events.schedule = on_redraw;
  struct chrm_output *o;
  chrm_list_for_each(mgr->outputs, o)
    chrm_output_listen(o, &scene->output_events, scene);

  scene->nodes = chrm_list_new();

  int t = sizeof(*scene->z_state) * 8 - 2;
  uint64_t slice = (1 << t) / LENGTH(scene->z_state);
  for (size_t i = 0; i < LENGTH(scene->z_state); i++)
    scene->z_state[i] = slice * i + 1;

  return scene;
}

void chrm_scene_free(struct chrm_scene *scene) {
	if (scene->nodes) {
    struct chrm_scene_node *node;
    chrm_list_for_each(scene->nodes, node) {
      node_remove(scene, node);
    }
    chrm_list_destroy(scene->nodes);
  }
  free(scene);
}

struct chrm_scene_node *chrm_scene_add_window(struct chrm_scene *scene, struct chrm_window *window) {
  struct chrm_scene_node *node = node_create(CHRM_SCENE_NODE_WINDOW, window);
  node->z = scene->z_state[CHRM_SCENE_LAYER_NORMAL]++;
  node->layer = CHRM_SCENE_LAYER_NORMAL;
  node_insert(scene, node);
  return node;
}

struct chrm_scene_node *chrm_scene_add_rect(struct chrm_scene *scene, struct chrm_scene_rect *rect) {
  struct chrm_quad *quad = calloc(1, sizeof(*quad));
  create_rect_quad(rect, quad);

  struct chrm_scene_node *node = node_create(CHRM_SCENE_NODE_RECT, rect);
  node->quad = quad;
  node->z = scene->z_state[rect->layer]++;
  node->layer = rect->layer;

  node_insert(scene, node);
  return node;
}

struct chrm_scene_node *chrm_scene_add_buffer(struct chrm_scene *scene, struct chrm_scene_buffer *buf) {
  struct chrm_quad *quad = calloc(1, sizeof(*quad));
  create_buffer_quad(buf, quad, scene->mgr->renderer);

  struct chrm_scene_node *node = node_create(CHRM_SCENE_NODE_BUFFER, buf);

  node->quad = quad;
  node->z = scene->z_state[buf->layer]++;
  node->layer = buf->layer;

  node_insert(scene, node);
  return node;
}

struct chrm_scene_node *chrm_scene_add_surface(struct chrm_scene *scene, struct chrm_scene_surface *surface) {
  struct chrm_quad *quad = calloc(1, sizeof(*quad));
  create_surface_quad(surface, quad);

  struct chrm_scene_node *node = node_create(CHRM_SCENE_NODE_SURFACE, surface);
  node->quad = quad;
  node->z = scene->z_state[surface->layer]++;
  node->layer = surface->layer;

  node_insert(scene, node);
  return node;
}

void chrm_scene_node_update(struct chrm_scene_node *node) {
  if (node->type == CHRM_SCENE_NODE_WINDOW) {
    unref_window_quads(node);
    chrm_list_clear(node->quads);

    struct chrm_window *window = node->data;
    collect_window_tree(window, window->toplevel->xdg_surface->surface,
                        window->scale, window->x, window->y, node->quads);
    ref_window_quads(node);

  } else if (node->type == CHRM_SCENE_NODE_RECT) {
    create_rect_quad(node->data, node->quad);

  } else if (node->type == CHRM_SCENE_NODE_BUFFER) {
    struct chrm_rawbuf *raw = node->quad->buffer; 
    raw->dirty = 1;
    create_buffer_quad(node->data, node->quad, NULL);

  } else if (node->type == CHRM_SCENE_NODE_SURFACE) {
    struct chrm_quad *quad = node->quad;
    struct chrm_scene_surface *surf = node->data;
    create_surface_quad(surf, quad);
  }
}

void chrm_scene_node_move(struct chrm_scene_node *node, double x, double y) {
  if (node->type == CHRM_SCENE_NODE_WINDOW) {
    struct chrm_quad *topmost = node->quads->head->data;
    double dx = x - topmost->x;
    double dy = y - topmost->y;
    
    struct chrm_quad *quad;
    chrm_list_for_each(node->quads, quad) {
      quad->x += dx; 
      quad->y += dy;
    }

  } else {
    ((struct chrm_node_dims *)node->data)->x = x;
    ((struct chrm_node_dims *)node->data)->y = y;
  }

}

void chrm_scene_node_remove(struct chrm_scene *scene, struct chrm_scene_node *node) {
  node_remove(scene, node);
  chrm_list_remove(scene->nodes, node);
}

void chrm_scene_node_raise(struct chrm_scene *scene, struct chrm_scene_node *node) {
  node->z = scene->z_state[node->layer]++;
  chrm_list_remove(scene->nodes, node);
  node_insert(scene, node);
}
