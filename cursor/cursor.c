#include <assert.h>
#include <dirent.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "seat/session.h"

#include "cursor/cursor.h"
#include "cursor/xcursor.h"
#include "cursor/fallback-cursor.h"

#include "util/helpers.h"
#include "util/log.h"
#include "util/helpers.h"

extern struct chrm_cursor_impl hw_impl;
extern struct chrm_cursor_impl sw_impl;

static int readline(FILE *f, char *buf, size_t size) {
  size_t i = 0;
  while ((buf[i++] = getc(f)) != '\n' && i < size)
    ;
  buf[i - 1] = 0;
  return i - 1;
}

static uint32_t read_cursor_dir(struct chrm_cursor *cur, const char *path, const char *name) {
  uint32_t shapes = 0;
  char cursors_dir[256];

  char index_path[256];
  snprintf(index_path, sizeof(index_path), "%s/%s/index.theme", path, name);

  FILE *f = fopen(index_path, "r");
  if (!f) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to open %s", index_path);
    return 0;
  }

  char line[1024];
  int len = readline(f, line, sizeof(line));

  if (STREQ(line, "[Icon Theme]")) {
    len = readline(f, line, sizeof(line));
    if (len > 9) {
      line[8] = 0;
      char *key = line;
      char *value = line + 9;

      if (STREQ(key, "Inherits")) {
        chrm_log(CHRM_LOG_DEBUG, "%s/%s inherits from %s/%s", path, name, path, value);
        shapes = read_cursor_dir(cur, path, value);
        if (!shapes) goto get_shapes;

        fclose(f);
        return shapes;
      }
    }
  }

  chrm_log(CHRM_LOG_DEBUG, "%s/%s doesn't inherit", path, name);

 
get_shapes:
  fclose(f);

  snprintf(cursors_dir, sizeof(cursors_dir), "%s/%s/cursors", path, name);

  DIR *dir = opendir(cursors_dir);
  if (!dir) return 0;

  struct dirent *d;
  while ((d = readdir(dir))) {
    for (int i = 0; i <= CHRM_CURSOR_ALL_RESIZE; i++) {
      if (STREQ(d->d_name, str_cursor_shape(i))) {
        shapes |= ENUM_FLAG(i);
      }
    }
  }

  closedir(dir);
  return shapes;
}

static uint32_t read_dir(struct chrm_cursor *cur, const char *path, const char *target) {
  uint32_t shapes = 0;

  DIR *dir = opendir(path);
  if (!dir) return 0;

  struct dirent *d;
  while ((d = readdir(dir))) {
    if (STREQ(d->d_name, target)) {
      shapes = read_cursor_dir(cur, path, target);
      if (shapes) break;
    }
  }

  closedir(dir);
  return shapes;
}

static int load_cursor_theme(struct chrm_cursor *cur, const char *theme) {
  uint32_t shapes = 0;

  const char *default_dir = "/usr/share/icons";
  char user_dir[256];

  const char *home;
  GET_HOME(home);

  char *xcursor_path = getenv("XCURSOR_PATH");
  char *xdg_data_path = getenv("XDG_DATA_DIRS");

  char *token;

  if (xcursor_path) {
    while((token = strsep(&xcursor_path, ":")))
      if ((shapes = read_dir(cur, token, theme))) { 
        snprintf(cur->dir, sizeof(cur->dir), "%s", token);
        goto out; 
      }
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' was not found in XCURSOR_PATH", theme);

  if (xdg_data_path) {
    char p[256];
    while((token = strsep(&xdg_data_path, ":"))) {
      snprintf(p, sizeof(p), "%s/icons", token);
      if ((shapes = read_dir(cur, p, theme))) { 
        snprintf(cur->dir, sizeof(cur->dir), "%s", p);
        goto out; 
      }
    }
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' was not found in XDG_DATA_DIRS", theme);

  snprintf(user_dir, sizeof(user_dir), "%s/.local/share/icons", home);
  if ((shapes = read_dir(cur, user_dir, theme))) { 
    snprintf(cur->dir, sizeof(cur->dir), "%s/.local/share/icons", home);
    goto out; 
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' was not found in %s", theme, user_dir);

  if ((shapes = read_dir(cur, default_dir, theme))) { 
    snprintf(cur->dir, sizeof(cur->dir), "%s", default_dir);
    goto out; 
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' was not found in %s", theme, default_dir);

  chrm_log(CHRM_LOG_WARNING, "'%s' cursor theme was not found anywhere. fallback cursor will be used instead", theme);
  cur->shapes |= ENUM_FLAG(CHRM_CURSOR_DEFAULT);
  cur->size = FALLBACK_CURSOR_WIDTH;
  return 0;

out:
  chrm_log(CHRM_LOG_DEBUG, "'%s' was found in %s", theme, cur->dir);
  snprintf(cur->theme, sizeof(cur->theme), "%s", theme);
  cur->shapes = shapes;
  return 0;
}

static int set_timer(int fd, uint32_t wait_ms) {
  struct itimerspec t;
  t.it_value.tv_sec    = wait_ms / 1000;
  t.it_value.tv_nsec    = (wait_ms % 1000) * 1000000LL;
  t.it_interval.tv_sec = t.it_value.tv_sec;
  t.it_interval.tv_nsec = t.it_value.tv_nsec;
  return timerfd_settime(fd, 0, &t, NULL);
}

static void unset_timer(int fd) {
  struct itimerspec t;
  t.it_value.tv_sec     = 0;
  t.it_value.tv_nsec    = 0;
  t.it_interval.tv_sec  = 0;
  t.it_interval.tv_nsec = 0;
  timerfd_settime(fd, 0, &t, NULL);
}

static int load_fallback_cursor(struct chrm_cursor *cur) {
  cur->frame = calloc(1, sizeof(*cur->frame));

  if (!cur->frame) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_cursor_frame");
    return 1;
  }
  cur->frame->hot_x = FALLBACK_CURSOR_HOT_X;
  cur->frame->hot_y = FALLBACK_CURSOR_HOT_Y;

  cur->frame->image = calloc(cur->max_size * cur->max_size, 4);
  if (!cur->frame->image) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_cursor_frame->image");
    free(cur->frame);
    return 1;
  }

  uint32_t w = MIN(FALLBACK_CURSOR_WIDTH,  cur->max_size);
  uint32_t h = MIN(FALLBACK_CURSOR_HEIGHT, cur->max_size);
  for (uint32_t y = 0; y < h; y++)
    for (uint32_t x = 0; x < w; x++)
      cur->frame->image[y * cur->max_size + x] = fallback_cursor[y * FALLBACK_CURSOR_WIDTH + x];

  cur->frames_n = 1;
  cur->frame->cur = cur;
  cur->frame->next = NULL;
  return 0;
}

static int cursor_write(struct chrm_cursor *cur, void *buffer, size_t size) {
  return cur->impl->write(cur, buffer, size, cur->impl->data);
}

CHRM_EVENT_CALLBACK on_frame_swap(struct chrm_event_loop *loop, int fd, void *userdata) {
  struct chrm_cursor *cur = userdata;
  cur->frame = cur->frame->next;
  
  uint64_t expiry_c;
  if (read(fd, &expiry_c, sizeof(expiry_c)) == -1) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to read");
  }

  if (cursor_write(cur, cur->frame->image, cur->max_size * cur->max_size * 4)) {
    chrm_log(CHRM_LOG_ERROR, "failed to write frame");
  }
  return CHRM_EVENT_OK;
}

int chrm_cursor_load(struct chrm_cursor *cur, const char *theme, size_t size) {
  cur->size = size;
  
  if (cur->max_size < cur->size) {
    chrm_log(CHRM_LOG_WARNING, "requested cursor size is too big. using %d", cur->max_size);
    cur->size = cur->max_size;
  }

  if (cur->impl->create(cur, &cur->impl->data, cur->impl->userdata)) {
    chrm_log(CHRM_LOG_ERROR, "failed to create cursor");
    goto error;
  }

  if (load_cursor_theme(cur, theme)) {
    chrm_log(CHRM_LOG_ERROR, "failed to load cursor theme");
    goto load_error;
  }

  chrm_log(CHRM_LOG_INFO, "cursor: %s. size: %d", cur->theme, cur->size);
  for (int i = 0; i <= CHRM_CURSOR_ALL_RESIZE; i++) {
    if (cur->shapes & ENUM_FLAG(i)) {
      chrm_log(CHRM_LOG_INFO, "  shape %s (%d)", str_cursor_shape(i), i);
    }
  }

  return 0;

load_error:
  cur->impl->free(cur, cur->impl->data);
  cur->impl->data = NULL;

error:
  return 1;
}


int chrm_cursor_set_shape(struct chrm_cursor *cur, enum chrm_cursor_shape shape) {
  if (!(ENUM_FLAG(shape) & cur->shapes)) {
    chrm_log(CHRM_LOG_WARNING, "can't set specified shape. '%s' shape isn't available", str_cursor_shape(shape));
    return 0;
  }

  cur->shape = shape;

  if (cur->frame) {
    unset_timer(cur->timer_fd);
    chrm_xcursor_unload_shape(cur);
  }

  if (*cur->dir) {
    if (chrm_xcursor_load_shape(cur)) return 1;
  } else {
    chrm_log(CHRM_LOG_DEBUG, "loading fallback cursor");
    if (load_fallback_cursor(cur)) return 1;
  }

  if (cursor_write(cur, cur->frame->image, cur->max_size * cur->max_size * 4)) goto error;

  if (cur->frames_n > 1) {
    if (!cur->timer_fd) {
      int timer_fd = timerfd_create(CLOCK_MONOTONIC, 0);
      if (timer_fd == -1) {
        chrm_log_errno(CHRM_LOG_ERROR, "failed to create timerfd");
        goto error;
      }

      if (chrm_event_loop_add(cur->loop, timer_fd, on_frame_swap, cur, &cur->res) == -1) {
        chrm_log(CHRM_LOG_ERROR, "failed to add frame swap callback to the event loop");
        goto error;
      }

      cur->timer_fd = timer_fd;
    }

    if (set_timer(cur->timer_fd, cur->frame->wait_ms)) {
      chrm_log_errno(CHRM_LOG_ERROR, "failed to set timer");
      goto error;
    }
  }

  return 0;

error:
  chrm_xcursor_unload_shape(cur);
  return 1;
}

int chrm_cursor_move(struct chrm_cursor *cur, double x, double y) {
  return cur->impl->move(cur, x, y, cur->impl->data);
}

int chrm_cursor_hide(struct chrm_cursor *cur) {
  if (cur->res) { 
    chrm_event_loop_del(cur->loop, cur->res);
    cur->res = NULL;
    cur->timer_fd = 0;
  }
  return cur->impl->hide(cur, cur->impl->data);
}

struct chrm_cursor *chrm_cursor_init(struct chrm_output_manager *mgr,
                                     struct chrm_scene *scene,
                                     struct chrm_event_loop *loop) {
  struct chrm_cursor *cur = calloc(1, sizeof(*cur));
  if (!cur) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_cursor");
    return NULL;
  }

  if (drmGetCap(mgr->primary->fd, DRM_CAP_CURSOR_WIDTH, &cur->max_size) != 0) cur->max_size = cur->size;
  if (drmGetCap(mgr->primary->fd, DRM_CAP_CURSOR_HEIGHT, &cur->max_size) != 0) cur->max_size = cur->size;

  cur->output = chrm_list_get(mgr->outputs, 0);
  assert(cur->output);

  cur->loop = loop;
  cur->mgr = mgr;

	char *cursor_type = getenv("CHARM_HARDWARE_CURSOR");
    if (!cursor_type || *cursor_type == '1') {
      if (!cur->output->cursor_plane.props_info) {
        chrm_log(CHRM_LOG_WARNING, "hardware cursor is not supported on this machine");
        goto sw;
      }

      cur->impl = &hw_impl;
      cur->impl->userdata = mgr;
      chrm_log(CHRM_LOG_INFO, "hardware cursor is used");

    } else {
sw:
      cur->impl = &sw_impl;
      cur->impl->userdata = scene;
      chrm_log(CHRM_LOG_INFO, "software cursor is used");
    }

  return cur;
}

void chrm_cursor_free(struct chrm_cursor *cur) {
  if (cur->frame) {
    if (*cur->dir) chrm_xcursor_unload_shape(cur);
    else {
      free(cur->frame->image);
      free(cur->frame);
    }

    cur->frames_n = 0;
    cur->frame = NULL;
  }

  if (cur->impl->data) cur->impl->free(cur, cur->impl->data);
  free(cur);
}
