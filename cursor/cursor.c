#include <stdint.h>
#include <stdlib.h>
#include <assert.h>
#include <dirent.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include "util/helpers.h"
#include "cursor/cursor.h"
#include "cursor/xcursor.h"
#include "util/log.h"
#include "util/helpers.h"

extern struct chrm_cursor_impl hw_impl;

static int cursor_write(struct chrm_cursor *cur, void *buffer, size_t size) {
  return cur->impl->write(cur, buffer, size, cur->impl->data);
}

static int readline(FILE *f, char *buf, size_t size) {
  size_t i = 0;
  while ((buf[i++] = getc(f)) != '\n' && i < size)
    ;
  buf[i - 1] = 0;
  return i - 1;
}

static uint32_t read_cursor_dir(struct chrm_cursor *cur, const char *path, const char *name) {
  chrm_log(CHRM_LOG_DEBUG, "reading %s/%s", path, name);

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

  snprintf(cur->theme, sizeof(cur->theme), "%s", name);
  closedir(dir);
  return shapes;
}

static uint32_t read_dir(struct chrm_cursor *cur, const char *path, const char *target) {
  chrm_log(CHRM_LOG_DEBUG, "reading %s to find '%s'", path, target);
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
  const char *sys_icons_dir = "/usr/share/icons";
  char local_icons_dir[256];

  const char *homepath = getenv("HOME");
  if (!homepath) {
    chrm_log(CHRM_LOG_ERROR, "couldn't get 'HOME' env var");
    return 1;
  }
  snprintf(local_icons_dir, sizeof(local_icons_dir), "%s/.local/share/icons", homepath);

  uint32_t shapes;
  if ((shapes = read_dir(cur, local_icons_dir, theme))) { 
    cur->dir = _CUR_LOCAL_DIR;
    goto out; 
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' not found in %s", theme, local_icons_dir);

  if ((shapes = read_dir(cur, sys_icons_dir, theme))) {
    cur->dir = _CUR_SYS_DIR;
    goto out;
  }
  chrm_log(CHRM_LOG_DEBUG, "'%s' not found in %s", theme, sys_icons_dir);

  chrm_log(CHRM_LOG_INFO, "couldn't find '%s' cursor theme. loading default");
  shapes = read_cursor_dir(cur, sys_icons_dir, "default");
  if (!shapes)
    return 1;

  cur->dir = _CUR_SYS_DIR;

out:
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
  cur->impl->free(cur, cur->impl->userdata);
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
    chrm_xcursor_unload_image(cur);
  }

  if (chrm_xcursor_load_image(cur)) return 1;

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
  chrm_xcursor_unload_image(cur);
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

struct chrm_cursor *chrm_cursor_init(struct chrm_output_manager *mgr, struct chrm_event_loop *loop) {
  struct chrm_cursor *cur = calloc(1, sizeof(*cur));
  if (!cur) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to allocate chrm_cursor");
    return NULL;
  }

  cur->output = chrm_list_get(mgr->outputs, 0);
  assert(cur->output);

  cur->loop = loop;

	char *cursor_type = getenv("CHARM_HARDWARE_CURSOR");
  if (cursor_type) {
    if (*cursor_type == '1') goto hw;
    else {
      chrm_log(CHRM_LOG_WARNING, "software cursor isn't implemented yet. using hardware cursor");
      goto hw;
    }

  } else {
hw:
    cur->impl = &hw_impl;
    cur->impl->userdata = mgr;
  }

  return cur;
}

void chrm_cursor_free(struct chrm_cursor *cur) {
  if (cur->frame) chrm_xcursor_unload_image(cur);
  if (cur->impl->data) cur->impl->free(cur, cur->impl->data);
  free(cur);
}
