#ifndef CHARM_CURSOR_H
#define CHARM_CURSOR_H

#include <stdint.h>
#include <stdio.h>
#include <gbm.h>

#include "output/output.h"
#include "util/event_loop.h"

#define _CUR_SYS_DIR   0
#define _CUR_LOCAL_DIR 1

enum chrm_cursor_shape {
  CHRM_CURSOR_DEFAULT = 1,
  CHRM_CURSOR_CONTEXT_MENU,
  CHRM_CURSOR_HELP,
  CHRM_CURSOR_POINTER,
  CHRM_CURSOR_PROGRESS,
  CHRM_CURSOR_WAIT,
  CHRM_CURSOR_CELL,
  CHRM_CURSOR_CROSSHAIR,
  CHRM_CURSOR_TEXT,
  CHRM_CURSOR_VERTICAL_TEXT,
  CHRM_CURSOR_ALIAS,
  CHRM_CURSOR_COPY,
  CHRM_CURSOR_MOVE,
  CHRM_CURSOR_NO_DROP,
  CHRM_CURSOR_NOT_ALLOWED,
  CHRM_CURSOR_GRAB,
  CHRM_CURSOR_GRABBING,
  CHRM_CURSOR_E_RESIZE,
  CHRM_CURSOR_N_RESIZE,
  CHRM_CURSOR_NE_RESIZE,
  CHRM_CURSOR_NW_RESIZE,
  CHRM_CURSOR_S_RESIZE,
  CHRM_CURSOR_SE_RESIZE,
  CHRM_CURSOR_SW_RESIZE,
  CHRM_CURSOR_W_RESIZE,
  CHRM_CURSOR_EW_RESIZE,
  CHRM_CURSOR_NS_RESIZE,
  CHRM_CURSOR_NESW_RESIZE,
  CHRM_CURSOR_NWSE_RESIZE,
  CHRM_CURSOR_COL_RESIZE,
  CHRM_CURSOR_ROW_RESIZE,
  CHRM_CURSOR_ALL_SCROLL,
  CHRM_CURSOR_ZOOM_IN,
  CHRM_CURSOR_ZOOM_OUT,
  CHRM_CURSOR_DND_ASK,
  CHRM_CURSOR_ALL_RESIZE,
};

struct chrm_cursor_frame {
  uint32_t hot_x, hot_y;
  uint32_t wait_ms;
  struct chrm_cursor *cur;
  struct chrm_cursor_frame *next;
  uint32_t *image;
};

struct chrm_cursor {
  uint32_t size;
  uint64_t max_size;

  char theme[64];
  char dir[256];

  int timer_fd;
  enum chrm_cursor_shape shape;
  uint64_t shapes;

  struct chrm_cursor_frame *frame;
  size_t frames_n;

  struct chrm_output *output;
  struct chrm_event_loop *loop;
  struct chrm_event_loop_resource *res;

  struct {
    int away;
    struct chrm_session_events events;
  } session;

  struct chrm_cursor_impl *impl;
};

struct chrm_cursor_impl {
  int  (*create)(struct chrm_cursor *cur, void **, void *);
  void (*free)(struct chrm_cursor *cur, void *);
  int  (*move)(struct chrm_cursor *cur, double , double , void *);
  int  (*write)(struct chrm_cursor *cur, void *, size_t , void *);
  int  (*hide)(struct chrm_cursor *cur, void *);

  void  *data;
  void  *userdata;
};

struct chrm_cursor *chrm_cursor_init(struct chrm_output_manager *mgr,
                                     struct chrm_session *session,
                                     struct chrm_event_loop *loop);
int chrm_cursor_load(struct chrm_cursor *cur, const char *theme, size_t size);
int chrm_cursor_set_shape(struct chrm_cursor *cur, enum chrm_cursor_shape shape);
int chrm_cursor_move(struct chrm_cursor *cur, double x, double y);
int chrm_cursor_hide(struct chrm_cursor *cur);
void chrm_cursor_free(struct chrm_cursor *cur);

#endif
