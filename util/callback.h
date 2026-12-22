#ifndef CHARM_UTIL_CALLBACK_H
#define CHARM_UTIL_CALLBACK_H

#include "util/list.h"

#define chrm_callback_notify_all(cb_list, st, func, ...)                          \
  {                                                                            \
    chrm_list *l = cb_list;                                                       \
    while (l && l->next) {                                                     \
      chrm_list *next = l->next;                                                  \
      struct chrm_callback *cb = l->data;                                         \
      if (((struct st *)cb->listeners)->func)                                  \
        ((struct st *)cb->listeners)                                           \
            ->func(__VA_ARGS__ __VA_OPT__(, ) cb->userdata);                   \
      l = next;                                                                \
    }                                                                          \
  }

struct chrm_callback {
  void *listeners;
  void *userdata;
  chrm_list **storage;
};

struct chrm_callback *chrm_callback_add(chrm_list **cb_list, void *listeners, void *userdata);
void chrm_callback_remove(struct chrm_callback *cb);

#endif
