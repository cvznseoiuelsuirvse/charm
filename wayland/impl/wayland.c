#include <sys/mman.h>
#include <unistd.h>
#include <assert.h>
#include <stdlib.h>

#include "wayland/proto/wayland.h"
#include "wayland/proto/presentation-time.h"

#include "wayland/impl/wayland.h"
#include "wayland/impl/xdg-shell.h"
#include "wayland/impl/viewporter.h"
#include "wayland/impl/wlr-layer-shell-unstable-v1.h"
#include "wayland/impl/linux-drm-syncobj-v1.h"
#include "wayland/impl/pointer-constraints-unstable-v1.h"
#include "wayland/impl/cursor-shape-v1.h"

#include "wayland/display.h"
#include "wayland/util.h"

#include "output/drm/util.h"

#include "util/log.h"
#include "util/mem.h"
#include "util/helpers.h"
#include "render/types.h"

static int damage_surface(struct chrm_wl_surface *surface, chrm_wl_args args) {
  struct chrm_wl_region_rect rect = {
    .x      = args[1].i,
    .y      = args[2].i,
    .width  = args[3].i,
    .height = args[4].i,
  };
  chrm_list_push(surface->pending.damage, &rect, sizeof(rect));

  surface->pending.commited |= CHRM_WL_SURFACE_STATE_DAMAGE;
  return 0;
}

static void defer_pool(void *data) {
  struct chrm_wl_shm_pool *pool = data;
  munmap(pool->ptr, pool->size);
  close(pool->fd);
}

static int surface_check_mapped(struct chrm_wl_surface *s) {
  if (!s->active.buffer) return 0;
  switch (s->role) {
    case CHRM_WL_SURFACE_ROLE_XDG_TOPLEVEL:
    case CHRM_WL_SURFACE_ROLE_XDG_POPUP:
      return s->xdg_surface && s->xdg_surface->ack_configure;
    case CHRM_WL_SURFACE_ROLE_LAYER_SURFACE:
      return s->zwlr_layer_surface && s->zwlr_layer_surface->ack_configure;
    case CHRM_WL_SURFACE_ROLE_SUBSURFACE:
      return s->wl_subsurface && s->wl_subsurface->parent->mapped;
    default:
      return 0;
  }
}

static void surface_update_mapped(struct chrm_wl_surface *s) {
  s->mapped = surface_check_mapped(s);
  chrm_log(CHRM_LOG_DEBUG, "wl_surface#%d mapped=%d", s->obj->id, s->mapped);

  if (s->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(s->children, ss)
      surface_update_mapped(ss->surface);
  }
}

static void surface_update_size(struct chrm_wl_surface *s) {
  struct chrm_wp_viewport *vp = s->wp_viewport;
  if (!s->active.buffer) return;

  if (vp && vp->active.dst.width > 0) {
    s->width = vp->active.dst.width;
    s->height = vp->active.dst.height;
    return;
  }

  if (vp && vp->active.src.width > 0) {
    s->width = vp->active.src.width;
    s->height = vp->active.src.height;
    return;
  }
  
  s->width = s->active.buffer->dma ? s->active.buffer->dma->width : s->active.buffer->shm->width;
  s->height = s->active.buffer->dma ? s->active.buffer->dma->height : s->active.buffer->shm->height;

  s->width /= s->active.scale;
  s->height /= s->active.scale;
}


void defer_wl_buffer(void *data) {
  struct chrm_wl_buffer *buf = data;
  if (buf->dma)  chrm_unref(buf->dma);
  if (buf->shm)  chrm_unref(buf->shm);
  if (buf->pool) chrm_unref(buf->pool);
}

int chrm_wl_surface_state_apply(struct chrm_wl_surface *surface) {
  struct chrm_wl_surface_state *p = &surface->pending;
  struct chrm_wl_surface_state *a = &surface->active;

  int error = 0;

  if (surface->wp_viewport)
    error = chrm_wp_viewport_state_apply(surface->wp_viewport);
  if (surface->wp_linux_drm_syncobj_surface_v1)
    error = chrm_wp_linux_drm_syncobj_surface_v1_state_apply(surface->wp_linux_drm_syncobj_surface_v1);

  if (error) goto out;

  if (p->commited & CHRM_WL_SURFACE_STATE_BUFFER)   { 
    if (a->buffer != p->buffer) {
      surface->prev_buffer = a->buffer;
    } else if (a->buffer) {
      chrm_unref(a->buffer);
    }

    a->buffer = p->buffer;       
    p->buffer = NULL;

    if (a->buffer && a->buffer->shm) a->buffer->shm->dirty = 1;

  };

  if (p->commited & CHRM_WL_SURFACE_STATE_DAMAGE) {
    chrm_list *l = a->damage;
    a->damage = p->damage;
    chrm_list_clear(l);
    p->damage = l;
  };

  if (p->commited & CHRM_WL_SURFACE_STATE_FEEDBACK) {
    struct chrm_wl_object *o;
    chrm_list_for_each(a->feedbacks, o) {
      wp_presentation_feedback_discarded(o->conn, o->id);
      chrm_wl_object_del(o->conn, o->id);
    }

    chrm_list *l = a->feedbacks;
    a->frames = p->frames;
    chrm_list_clear(l);
    p->frames = l;
  }

  if (p->commited & CHRM_WL_SURFACE_STATE_FRAME) {
    struct chrm_wl_object *o;
    chrm_list_for_each(p->frames, o)
      chrm_list_push(a->frames, o, 0);
    chrm_list_clear(p->frames);
  }

  if (p->commited & CHRM_WL_SURFACE_STATE_INPUT) {
    memcpy(a->input, p->input, sizeof(a->input));
    a->input_count = p->input_count;
  };

  if (p->commited & CHRM_WL_SURFACE_STATE_OPAQUE) {
    memcpy(a->opaque, p->opaque, sizeof(a->opaque));
    a->opaque_count = p->opaque_count;
  };

  if (p->commited & CHRM_WL_SURFACE_STATE_SCALE) {
    a->scale = p->scale;
  };

  if (p->commited & CHRM_WL_SURFACE_STATE_TRANSFORM) {
    a->transform = p->transform;
  };

  if (p->commited & CHRM_WL_SURFACE_STATE_OFFSET) {
    a->off_x = p->off_x;
    a->off_y = p->off_y;
  }

  p->commited = 0;

  surface_update_size(surface);

  if (surface->xdg_surface)       
    chrm_xdg_surface_state_apply(surface->xdg_surface);
  if (surface->zwlr_layer_surface)            
    chrm_zwlr_layer_surface_state_apply(surface->zwlr_layer_surface);
  if(surface->zwp_confined_pointer_v1)
    chrm_zwp_confined_pointer_v1_state_apply(surface->zwp_confined_pointer_v1);
  if(surface->zwp_locked_pointer_v1)
    chrm_zwp_locked_pointer_v1_state_apply(surface->zwp_locked_pointer_v1);

out:
  return error;
};

int wl_display_get_registry(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_new_id object_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(object_id);

  const struct chrm_wl_interface *iface = chrm_wl_interface_get("wl_registry");
  chrm_wl_object_add(conn, object_id, iface->version, iface, 0);

  const struct chrm_wl_interface **interfaces;
  size_t n_interfaces = chrm_wl_interface_get_supported(&interfaces);
  int iface_idx = 1;
  for (size_t i = 0; i < n_interfaces; i++) {
    iface = interfaces[i];
    wl_registry_global(conn, object_id, iface_idx++, iface->name, iface->version);
  }

  return 0;
};

int wl_display_sync(struct chrm_wl_connection *conn, chrm_wl_args args) { return 0; }

int wl_registry_bind(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_string interface_name = args[2].s;
  chrm_wl_uint version          = args[3].u;
  chrm_wl_new_id new_id         = args[4].n;

  CHRM_WL_CHECK_IF_NOT_REGISTERED(new_id);

  const struct chrm_wl_interface *interface = chrm_wl_interface_get(interface_name);
  if (!interface) chrm_wl_error_set_and_return(new_id, WL_DISPLAY_ERROR_IMPLEMENTATION, "interface is not supported");

  struct chrm_wl_object *object = chrm_wl_object_add(conn, new_id, version, interface, NULL);

  if (interface->on_bind) {
    void *bind_data = interface->on_bind(conn, object, interface->on_bind_userdata);
    if (bind_data)
      object->data = bind_data;
  }

  return 0;
}

int wl_shm_create_pool(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_object_id wl_shm_id = args[0].o;
  struct chrm_wl_object *wl_shm = chrm_wl_object_get(conn, wl_shm_id);

  chrm_wl_new_id wl_shm_pool_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_shm_pool_id);

  chrm_wl_fd pool_fd = args[2].F;
  chrm_wl_int buffer_size = args[3].i;

  struct chrm_wl_shm_pool *pool = chrm_malloc(sizeof(*pool));
  if (!pool) chrm_wl_error_set_and_return(wl_shm_id, WL_DISPLAY_ERROR_IMPLEMENTATION, "calloc failed");
  chrm_defer(pool, defer_pool);

  pool->fd = pool_fd;

  uint8_t *buffer = mmap(0, buffer_size, PROT_READ | PROT_WRITE, MAP_SHARED, pool_fd, 0);
  if (buffer == MAP_FAILED) {
    chrm_wl_uint error_code = 0;
    switch (errno) {
      case EBADF:
      case EACCES:    
        error_code = WL_SHM_ERROR_INVALID_FD;
        break;

      case ENOMEM:
        error_code = WL_DISPLAY_ERROR_NO_MEMORY;
        break;

      default:
        error_code = WL_DISPLAY_ERROR_IMPLEMENTATION;
        break;
    }

    chrm_unref(pool);
    chrm_log_errno(CHRM_LOG_ERROR, "mmap() failed");
    chrm_wl_error_set_and_return(wl_shm_id, error_code, "failed to mmap");
  }

  pool->ptr = buffer;
  pool->size = buffer_size;

  pool->obj = chrm_wl_object_add(conn, wl_shm_pool_id, wl_shm->version, chrm_wl_interface_get("wl_shm_pool"), pool);
  return 0;
}

int wl_shm_pool_create_buffer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_object_id wl_shm_pool_id = args[0].o;
  struct chrm_wl_shm_pool *pool = chrm_wl_object_get(conn, wl_shm_pool_id)->data;

  chrm_wl_new_id wl_buffer_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_buffer_id);

  chrm_wl_int offset = args[2].i;
  chrm_wl_int width =  args[3].i;
  chrm_wl_int height = args[4].i;
  chrm_wl_int stride = args[5].i;
  enum wl_shm_format_enum format = args[6].e;

  if (stride % 4 != 0)
    chrm_wl_error_set_and_return(wl_shm_pool_id, WL_SHM_ERROR_INVALID_STRIDE, "invalid offset");
  

  if ((chrm_wl_int)pool->size - offset < height * stride)
    chrm_wl_error_set_and_return(wl_shm_pool_id, WL_SHM_ERROR_INVALID_STRIDE, "invalid offset");


  uint32_t region_size = (uint32_t)stride * height;
  if ((region_size > pool->size) || (offset > (chrm_wl_int)(pool->size - region_size))) {
    chrm_wl_error_set_and_return(wl_shm_pool_id, WL_DISPLAY_ERROR_INVALID_OBJECT, "requested region is too large");
    return -1;
  }

  struct chrm_wl_buffer *buffer = chrm_malloc(sizeof(*buffer));
  chrm_defer(buffer, defer_wl_buffer); 

  struct chrm_rawbuf *buf = chrm_malloc(sizeof(*buf));

  buffer->pool = pool;
  chrm_ref(pool);

  buf->width = width;
  buf->height = height;
  buf->stride = stride;
  buf->format = wl_shm_fmt_to_drm_fmt(format);
  buf->offset = offset;
  buf->base_ptr = pool->ptr;

  buffer->shm = buf;

  const struct chrm_wl_interface *iface = chrm_wl_interface_get("wl_buffer");
  buffer->obj = chrm_wl_object_add(conn, wl_buffer_id, iface->version, iface, buffer);

  return 0;
}

int wl_buffer_destroy(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_buffer *wl_buffer = self->data;

  wl_buffer->obj = NULL;
  chrm_wl_object_del(conn, self->id);
  return 0;
}


int wl_shm_pool_resize(struct chrm_wl_connection *conn, chrm_wl_args args) {
  chrm_wl_object_id wl_shm_pool_id = args[0].o;
  chrm_wl_int new_size = args[1].i;
  struct chrm_wl_shm_pool *pool = chrm_wl_object_get(conn, wl_shm_pool_id)->data;

  uint8_t *new_buffer = mremap(pool->ptr, pool->size, new_size, MREMAP_MAYMOVE);
  if (new_buffer == MAP_FAILED) {
    chrm_wl_error_set_and_return(wl_shm_pool_id, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed to mremap: %s", strerror(errno));
    return -1;
  }

  pool->ptr = new_buffer;
  pool->size = new_size;

  return 0;
}

int wl_shm_pool_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int wl_surface_set_buffer_scale(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;
  chrm_wl_int scale = args[1].i;
  if (scale < 0)
    chrm_wl_error_set_and_return(self->id, WL_SURFACE_ERROR_INVALID_SCALE, "scale must be > 0");

  surface->pending.scale = scale;
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_SCALE;

  return 0;
}

int wl_surface_set_buffer_transform(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;
  chrm_wl_enum transform = args[1].e;

  if (transform > WL_OUTPUT_TRANSFORM_FLIPPED_270)
    chrm_wl_error_set_and_return(self->id, WL_SURFACE_ERROR_INVALID_TRANSFORM, "invalid transform");

  surface->pending.transform = transform;
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_TRANSFORM;

  return 0;
}

// int wl_surface_

int wl_compositor_create_region(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_region_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_region_id);

  struct chrm_wl_region *region = chrm_malloc(sizeof(struct chrm_wl_region));
  if (!region) {
    chrm_log(CHRM_LOG_ERROR, "calloc failed");
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_IMPLEMENTATION, "calloc failed");
  }

  chrm_wl_object_add(conn, wl_region_id, self->version, chrm_wl_interface_get("wl_region"), region);
  region->rects = chrm_list_new();
  return 0;
}

int wl_region_add(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_region *region = self->data;

  struct chrm_wl_region_rect rect = {
    .x =      args[1].i,
    .y =      args[2].i,
    .width =  args[3].i,
    .height = args[4].i,
  };

  chrm_list_push(region->rects, &rect, sizeof(rect));

  return 0;
}

int wl_region_subtract(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_region *region = self->data;

  chrm_wl_int x = args[1].i;
  chrm_wl_int y = args[2].i;
  chrm_wl_int w = args[3].i;
  chrm_wl_int h = args[4].i;

  struct chrm_wl_region_rect *r;
  chrm_list_for_each(region->rects, r) {
    if (x == r->x && y == r->y && w == r->width && h == r->height) {
      chrm_list_remove(&region->rects, r);
    }
  }

  return 0;
}

int wl_region_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_region *region = self->data;
  chrm_list_destroy(region->rects);
  chrm_wl_object_del(conn, self->id);
  return 0;
}

int wl_surface_damage(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  if (damage_surface(surface, args)) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "too many damage rectangles");
  }

  return 0;
}

int wl_surface_damage_buffer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  if (damage_surface(surface, args)) {
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "too many damage rectangles");
  }

  return 0;
}

int wl_surface_frame(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_callback_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_callback_id);

  struct chrm_wl_surface *surface = self->data;
  
  const struct chrm_wl_interface *iface = chrm_wl_interface_get("wl_callback");
  struct chrm_wl_object *frame = chrm_wl_object_add(conn, wl_callback_id, iface->version, iface, NULL);
  chrm_list_push(surface->pending.frames, frame, 0);
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_FRAME;

  return 0;
}

int wl_surface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  struct chrm_wl_object *o;
  if (surface->active.feedbacks) {
    chrm_list_for_each(surface->active.feedbacks, o) {
      wp_presentation_feedback_discarded(conn, o->id);
      chrm_wl_object_del(conn, o->id);
    }
    chrm_list_destroy(surface->pending.feedbacks);
    chrm_list_destroy(surface->active.feedbacks);
  }

  if (surface->active.buffer) {
    chrm_unref(surface->active.buffer);
  }

  if (surface->pending.buffer) {
    chrm_unref(surface->pending.buffer);
  }

  if (surface->prev_buffer) {
    chrm_unref(surface->prev_buffer);
  }

  if (surface->zwlr_layer_surface) {
    surface->zwlr_layer_surface->surface = NULL;
    chrm_unref(surface->zwlr_layer_surface);
    surface->zwlr_layer_surface = NULL;
    chrm_unref(surface);
  }

  if (surface->xdg_surface) {
      surface->xdg_surface->surface = NULL;
      chrm_unref(surface->xdg_surface);
      surface->xdg_surface = NULL;
      chrm_unref(surface);
  }

  if (surface->wl_subsurface) {
      surface->wl_subsurface->surface = NULL;
      chrm_unref(surface->wl_subsurface);
      surface->wl_subsurface = NULL;
      chrm_unref(surface);
  }

  if (surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->children, ss) {
      ss->parent = NULL;
      chrm_unref(ss);
      chrm_unref(surface);
    }

    chrm_list_destroy(surface->children);
    surface->children = NULL;
  }

  if (surface->wp_viewport) {
    surface->wp_viewport->surface = NULL;
    chrm_unref(surface->wp_viewport);
    surface->wp_viewport = NULL;
    chrm_unref(surface);
  }

  if (surface->zwp_confined_pointer_v1) {
    surface->zwp_confined_pointer_v1->wl_surface = NULL;
    chrm_unref(surface->zwp_confined_pointer_v1);
    surface->zwp_confined_pointer_v1 = NULL;
    chrm_unref(surface);
  }

  if (surface->zwp_locked_pointer_v1) {
    surface->zwp_locked_pointer_v1->wl_surface = NULL;
    chrm_unref(surface->zwp_locked_pointer_v1);
    surface->zwp_locked_pointer_v1 = NULL;
    chrm_unref(surface);
  }

  chrm_list_destroy(surface->active.frames);
  chrm_list_destroy(surface->pending.frames);

  chrm_list_destroy(surface->active.damage);
  chrm_list_destroy(surface->pending.damage);

  chrm_wl_object_del(conn, self->id);
  return 0;
}

static int surface_set_region(struct chrm_wl_surface *surface, struct chrm_wl_region *region, int is_input) {
  struct chrm_wl_region_rect *pending;
  enum chrm_wl_surface_state_commited commited;
  size_t *count;

  if (is_input) {
    pending = surface->pending.input;
    commited = CHRM_WL_SURFACE_STATE_INPUT;
    count = &surface->pending.input_count;
  } else {
    pending = surface->pending.opaque;
    commited = CHRM_WL_SURFACE_STATE_OPAQUE;
    count = &surface->pending.opaque_count;
  }

  if (!region) {
    *count = 0;
    surface->pending.commited |= commited;
    return 0;
  }

  if (region->rects->size >
      LENGTH(surface->pending.opaque)) { // doesn't matter .opaque or .input
                                         // since both are the same length
    chrm_wl_error_set_and_return(surface->obj->id, WL_DISPLAY_ERROR_NO_MEMORY, "too many regions");
  }

  struct chrm_wl_region_rect *r;
  size_t i = 0;
  chrm_list_for_each(region->rects, r) {
    memcpy(pending + i++, r, sizeof(*r));
  }

  *count = i;
  surface->pending.commited |= commited;
  return 0;
}

int wl_surface_set_opaque_region(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;
  struct chrm_wl_region *region = NULL;
  chrm_wl_object_id wl_region_id = args[1].o;

  if (wl_region_id) {
    struct chrm_wl_object *chrm_wl_region;
    CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, chrm_wl_region);
    region = chrm_wl_region->data;
  }

  return surface_set_region(surface, region, 0);
}

int wl_surface_set_input_region(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;
  struct chrm_wl_region *region = NULL;
  chrm_wl_object_id wl_region_id = args[1].o;

  if (wl_region_id) {
    struct chrm_wl_object *chrm_wl_region;
    CHRM_WL_CHECK_IF_REGISTERED(wl_region_id, chrm_wl_region);
    region = chrm_wl_region->data;
  }

  return surface_set_region(surface, region, 1);
}

int wl_surface_offset(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  chrm_wl_int x = args[1].i;
  chrm_wl_int y = args[2].i;

  surface->pending.off_x = x;
  surface->pending.off_y = y;
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_OFFSET;

  return 0;
}

int wl_surface_attach(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;

  chrm_wl_object_id buf_id = args[1].o;
  chrm_wl_int x = args[2].i;
  chrm_wl_int y = args[3].i;

  if (self->version >= 5 && (x > 0 || y > 0)) {
    chrm_wl_error_set_and_return(args[0].o, WL_SURFACE_ERROR_INVALID_OFFSET,
                              "invalid x or y", self->version);
  } else {
    surface->pending.off_x = x;
    surface->pending.off_y = y;
    surface->pending.commited |= CHRM_WL_SURFACE_STATE_OFFSET;
  }

  struct chrm_wl_buffer *buffer = NULL;
  if (buf_id > 0) {
    struct chrm_wl_object *wl_buffer;
    CHRM_WL_CHECK_IF_REGISTERED(buf_id, wl_buffer);
    buffer = wl_buffer->data;
  }

  if (surface->pending.commited & CHRM_WL_SURFACE_STATE_BUFFER && surface->pending.buffer) {
    chrm_unref(surface->pending.buffer);
  }

  surface->pending.buffer = buffer;
  if (buffer) chrm_ref(buffer);

  surface->pending.commited |= CHRM_WL_SURFACE_STATE_BUFFER;

  return 0;
}

int wl_surface_commit(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_surface *surface = self->data;
  int error = 0;

  if (surface->wl_subsurface && surface->wl_subsurface->sync) return 0;

  if ((error = chrm_wl_surface_state_apply(surface))) return error;
  
  if (surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->children, ss) {
      if (ss->sync && ((error = chrm_wl_surface_state_apply(ss->surface))))
        return error;
    }
  }

  surface_update_mapped(surface);
  return error;

}

int wl_compositor_create_surface(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_surface_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_surface_id);

  struct chrm_wl_surface *surface = chrm_malloc(sizeof(struct chrm_wl_surface));
  surface->obj = chrm_wl_object_add(conn, wl_surface_id, self->version,
                      chrm_wl_interface_get("wl_surface"), surface);

  surface->pending.scale = 1;
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_SCALE;

  surface->pending.transform = WL_OUTPUT_TRANSFORM_NORMAL;
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_TRANSFORM;

  surface->active.damage = chrm_list_new();
  surface->pending.damage = chrm_list_new();
  surface->pending.commited |= CHRM_WL_SURFACE_STATE_INPUT;

  surface->active.frames = chrm_list_new();
  surface->pending.frames = chrm_list_new();

  return 0;
}


int wl_subcompositor_get_subsurface(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_subsurface_id = args[1].n;
  struct chrm_wl_object *wl_surface;
  struct chrm_wl_object *wl_surface_parent;

  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_subsurface_id);
  CHRM_WL_CHECK_IF_REGISTERED(args[2].o, wl_surface);
  CHRM_WL_CHECK_IF_REGISTERED(args[3].o, wl_surface_parent);

  struct chrm_wl_subsurface *subsurface = chrm_malloc(sizeof(*subsurface));

  if (!subsurface) 
    chrm_wl_error_set_and_return(args[0].o, WL_DISPLAY_ERROR_IMPLEMENTATION, "failed to allocate chrm_wl_subsurface");


  struct chrm_wl_surface *surface = wl_surface->data;
  struct chrm_wl_surface *surface_parent = wl_surface_parent->data;

  if (surface == surface_parent) {
    chrm_unref(subsurface);
    chrm_wl_error_set_and_return(args[0].o, WL_SUBCOMPOSITOR_ERROR_BAD_PARENT,
                              "parent and child cannot be the same objects");
  }

  if (surface->role) {
    chrm_unref(subsurface);
    chrm_wl_error_set_and_return(args[0].o, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
                                 "child surface already has a role (%s)",
                                 role_to_string(surface->role));
  }

  subsurface->sync = 1;
  subsurface->parent = surface_parent;
  chrm_ref(surface_parent);

  surface->wl_subsurface = subsurface;
  chrm_ref(subsurface);

  subsurface->surface = surface;
  chrm_ref(surface);

  subsurface->surface->role = CHRM_WL_SURFACE_ROLE_SUBSURFACE;

  if (surface->children && chrm_list_idx(surface->children, surface_parent) != -1)
    chrm_wl_error_set_and_return(
        args[0].o, WL_SUBCOMPOSITOR_ERROR_BAD_SURFACE,
        "parent surface is one of the child's descendants");

  if (!surface_parent->children)
    surface_parent->children = chrm_list_new();

  chrm_list_push(surface_parent->children, subsurface, 0);
  chrm_ref(subsurface);

  subsurface->obj = chrm_wl_object_add(conn, wl_subsurface_id, self->version, chrm_wl_interface_get("wl_subsurface"), subsurface);

  return 0;
}

int wl_subcompositor_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args) };

int wl_subsurface_set_position(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_subsurface *surface = chrm_wl_self(conn, args)->data;
  surface->x = args[1].i;
  surface->y = args[2].i;
  return 0;
}

int wl_subsurface_set_sync(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_subsurface *surface = chrm_wl_self(conn, args)->data;
  surface->sync = 1;

  if (surface->surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->surface->children, ss) {
      chrm_wl_arg arg = {.o = ss->obj->id};
      wl_subsurface_set_sync(conn, &arg);
    }
  }

  return 0;
}

int wl_subsurface_set_desync(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_subsurface *surface = chrm_wl_self(conn, args)->data;
  surface->sync = 0;

  if (surface->surface->children) {
    struct chrm_wl_subsurface *ss;
    chrm_list_for_each(surface->surface->children, ss) {
      chrm_wl_arg arg = {.o = ss->obj->id};
      wl_subsurface_set_desync(conn, &arg);
    }
  }

  return 0;
}

int wl_subsurface_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_subsurface *subsurface     = chrm_wl_self(conn, args)->data;
  struct chrm_wl_surface    *surface        = subsurface->surface;
  struct chrm_wl_surface    *surface_parent = subsurface->parent;

  if (surface_parent) {
    chrm_list_remove(&surface_parent->children, subsurface);
    chrm_unref(subsurface);
    chrm_unref(surface_parent);
  }

  if (surface) {
    surface->role = 0;
    surface->wl_subsurface = NULL;
    chrm_unref(surface);
    chrm_unref(subsurface);
  }

  chrm_wl_object_del(conn, args[0].o);
  return 0;
}

int wl_subsurface_place_above(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *wl_surface_sibling;
  CHRM_WL_CHECK_IF_REGISTERED(args[1].o, wl_surface_sibling);

  struct chrm_wl_subsurface *surface = chrm_wl_self(conn, args)->data;
  struct chrm_wl_surface    *sibling = wl_surface_sibling->data;
  struct chrm_wl_surface    *parent = surface->parent;

  chrm_list_remove(&parent->children, surface);
  int sibling_idx = chrm_list_idx(parent->children, sibling);
  assert(sibling_idx != -1);

  chrm_list_insert(&parent->children, sibling_idx, surface, 0);
  return 0;
};

int wl_subsurface_place_below(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *wl_surface_sibling;
  CHRM_WL_CHECK_IF_REGISTERED(args[1].o, wl_surface_sibling);

  struct chrm_wl_subsurface *surface = chrm_wl_self(conn, args)->data;
  struct chrm_wl_surface    *sibling = wl_surface_sibling->data;
  struct chrm_wl_surface    *parent = surface->parent;

  chrm_list_remove(&parent->children, surface);
  int sibling_idx = chrm_list_idx(parent->children, sibling);
  assert(sibling_idx != -1);

  chrm_list_insert(&parent->children, sibling_idx+1, surface, 0);
  return 0;
};

int wl_seat_release(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int wl_seat_get_pointer(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_pointer_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_pointer_id);


  struct chrm_wl_pointer *pointer = chrm_malloc(sizeof(*pointer));
  pointer->seat = self;
  pointer->image = NULL;
  pointer->obj = chrm_wl_object_add(conn, wl_pointer_id, self->version, chrm_wl_interface_get("wl_pointer"), pointer);
  return 0;
}

int wl_pointer_set_cursor(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_pointer *ptr = self->data;

  chrm_wl_object_id wl_surface_id = args[2].o;
  struct chrm_wl_object *wl_surface;
  struct chrm_wl_surface *surface;

  if (ptr->image) chrm_unref(ptr->image);

  if (!wl_surface_id) {
    ptr->image = NULL;
  } else {
    CHRM_WL_CHECK_IF_REGISTERED(wl_surface_id, wl_surface);
    surface = wl_surface->data;

    if (surface->role)
      chrm_wl_error_set_and_return(self->id, WL_POINTER_ERROR_ROLE,
                                   "provided surface already has a role (%s)",
                                   role_to_string(surface->role));

    ptr->image = surface;
    chrm_ref(surface);
  }

  return 0;
}

int wl_pointer_release(struct chrm_wl_connection *conn, chrm_wl_args args) { 
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_pointer *ptr = self->data;

  if (ptr->image) chrm_unref(ptr->image);

  if (ptr->zwp_confined_pointer_v1) {
    ptr->zwp_confined_pointer_v1->wl_pointer = NULL;
    chrm_unref(ptr->zwp_confined_pointer_v1);
    ptr->zwp_confined_pointer_v1 = NULL;
    chrm_unref(ptr);
  }

  if (ptr->zwp_locked_pointer_v1) {
    ptr->zwp_locked_pointer_v1->wl_pointer = NULL;
    chrm_unref(ptr->zwp_locked_pointer_v1);
    ptr->zwp_locked_pointer_v1 = NULL;
    chrm_unref(ptr);
  }
  
  if (ptr->wp_cursor_shape_device_v1) {
    ptr->wp_cursor_shape_device_v1->wl_pointer = NULL;
    chrm_unref(ptr->wp_cursor_shape_device_v1);
    ptr->wp_cursor_shape_device_v1 = NULL;
    chrm_unref(ptr);
  }

  chrm_wl_object_del(conn, self->id);
  return 0;
}

int wl_seat_get_keyboard(struct chrm_wl_connection *conn, union chrm_wl_arg *args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_keyboard_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_keyboard_id);

  chrm_wl_object_add(conn, wl_keyboard_id, self->version, chrm_wl_interface_get("wl_keyboard"), NULL);

  return 0;

}

int wl_keyboard_release(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }

int wl_data_device_manager_get_data_device(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_data_device_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_data_device_id);

  struct chrm_wl_object *wl_seat;
  CHRM_WL_CHECK_IF_REGISTERED(args[2].o, wl_seat);

  struct chrm_wl_data_device *data_device = chrm_malloc(sizeof(*data_device));
  if (!data_device)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate a new data device");

  data_device->obj = chrm_wl_object_add(conn, wl_data_device_id, self->version, chrm_wl_interface_get("wl_data_device"), data_device);
  return 0;
}

int wl_data_device_set_data_source(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_device *data_device = self->data;

  chrm_wl_object_id wl_data_source_id = args[1].o;
  if (!wl_data_source_id && data_device->data_source) {
    chrm_unref(data_device->data_source);
    data_device->data_source = NULL;
    return 0;
  }

  struct chrm_wl_object *wl_data_source;
  CHRM_WL_CHECK_IF_REGISTERED(wl_data_source_id, wl_data_source);

  struct chrm_wl_data_source *data_source = wl_data_source->data;

  if (data_device->data_source)
    chrm_unref(data_device->data_source);

  data_device->data_source = data_source;
  chrm_ref(data_source);

  return 0;
}

int wl_data_device_start_drag(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_device *data_device = self->data;

  chrm_wl_object_id source_id = args[1].o;
  struct chrm_wl_object *wl_data_source;

  chrm_wl_object_id origin_id = args[2].o;
  struct chrm_wl_object *origin_wl_surface;

  chrm_wl_object_id icon_id   = args[3].o;
  struct chrm_wl_object *icon_wl_surface;

  if (source_id) {
    CHRM_WL_CHECK_IF_REGISTERED(source_id, wl_data_source);
    data_device->dnd.data_source = wl_data_source->data;
    chrm_ref(data_device->dnd.data_source);
  }

  CHRM_WL_CHECK_IF_REGISTERED(origin_id, origin_wl_surface);
  data_device->dnd.origin = origin_wl_surface->data;
  chrm_ref(data_device->dnd.origin);

  if (icon_id) {
    CHRM_WL_CHECK_IF_REGISTERED(icon_id, icon_wl_surface);
    struct chrm_wl_surface *surface = icon_wl_surface->data;

    if (surface->role)
      chrm_wl_error_set_and_return(self->id, WL_DATA_DEVICE_ERROR_ROLE, "specified surface already has a role");

    data_device->dnd.icon = surface;
    surface->role = CHRM_WL_SURFACE_ROLE_DND_ICON;
    chrm_ref(surface);
  }

  return 0;
}

int wl_data_device_release(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_device *data_device = self->data;

  if (data_device->data_source) chrm_unref(data_device->data_source);

  if (data_device->dnd.origin) chrm_unref(data_device->dnd.origin);
  if (data_device->dnd.data_source) chrm_unref(data_device->dnd.data_source);

  if (data_device->dnd.icon)   {
    data_device->dnd.icon->role = 0;
    chrm_unref(data_device->dnd.icon);
  }

  chrm_wl_object_del(conn, self->id);
  return 0;
}

int wl_data_device_manager_create_data_source(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);

  chrm_wl_new_id wl_data_source_id = args[1].n;
  CHRM_WL_CHECK_IF_NOT_REGISTERED(wl_data_source_id);

  struct chrm_wl_data_source *data_source = chrm_malloc(sizeof(*data_source));
  if (!data_source)
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_NO_MEMORY, "failed to allocate a new data source");

  data_source->obj =
      chrm_wl_object_add(conn, wl_data_source_id, self->version,
                      chrm_wl_interface_get("wl_data_source"), data_source);

  return 0;
}

int wl_data_source_offer(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_source *data_source = self->data;

  chrm_wl_string mime_type = args[1].s;

  if (data_source->mimes >= LENGTH(data_source->mimetypes))
    chrm_wl_error_set_and_return(self->id, WL_DISPLAY_ERROR_IMPLEMENTATION, "too many mime types");

  data_source->mimetypes[data_source->mimes++] = strdup(mime_type);
  return 0;
}

int wl_data_source_set_actions(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_source *data_source = self->data;

  chrm_wl_enum dnd_actions = args[1].e;
  if (dnd_actions > 0b111)
    chrm_wl_error_set_and_return(self->id, WL_DATA_SOURCE_ERROR_INVALID_ACTION_MASK, "invalid mask");

  if (data_source->actions)
    chrm_wl_error_set_and_return(self->id, WL_DATA_SOURCE_ERROR_INVALID_SOURCE,
                              "this data source already has assigned actions");

  data_source->actions = dnd_actions;
  return 0;
}

int wl_data_offer_accept(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *data_offer = self->data;

  chrm_wl_string mimetype = args[2].s;
  if (data_offer->mimetype)
    free(data_offer->mimetype);

  if (mimetype)
    data_offer->mimetype = strdup(mimetype);
  else
    data_offer->mimetype = NULL;

  return 0;
}

int wl_data_offer_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) { 
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *data_offer = self->data;

  if (data_offer->mimetype)
    free(data_offer->mimetype);

  CHRM_WL_DESTRUCTOR(conn, args); 
}

int wl_data_offer_set_actions(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_offer *data_offer = self->data;
  
  chrm_wl_enum dnd_actions = args[1].e;
  chrm_wl_enum preferred_action = args[2].e;

  if (dnd_actions > 0b111)
    chrm_wl_error_set_and_return(self->id, WL_DATA_OFFER_ERROR_INVALID_ACTION, "invalid dnd_actions");


  if (preferred_action & (preferred_action - 1))
    chrm_wl_error_set_and_return(self->id, WL_DATA_OFFER_ERROR_INVALID_ACTION_MASK, "invalid preferred_action");

  assert(data_offer->data_device);
  if (!data_offer->data_device->dnd.origin)
    chrm_wl_error_set_and_return(
        self->id, WL_DATA_OFFER_ERROR_INVALID_ACTION,
        "this data offer isn't associated with drag-and-drop");

  data_offer->actions = dnd_actions;
  data_offer->preferred = preferred_action;

  return 0;
}

int wl_data_source_destroy(struct chrm_wl_connection *conn, chrm_wl_args args) {
  struct chrm_wl_object *self = chrm_wl_self(conn, args);
  struct chrm_wl_data_source *data_source = self->data;

  for (size_t i = 0; i < data_source->mimes; i++)
    free((char *)data_source->mimetypes[i]);

  chrm_wl_object_del(conn, args[0].o);
  return 0;
}

int wl_output_release(struct chrm_wl_connection *conn, chrm_wl_args args) { CHRM_WL_DESTRUCTOR(conn, args); }
