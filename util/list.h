#ifndef CHARM_UTIL_LIST_H
#define CHARM_UTIL_LIST_H

#include <stdio.h>
#include <stdint.h>

typedef struct chrm_list {
  void *data;
  int copied;
  struct chrm_list *prev;
  struct chrm_list *next;

  size_t size;
} chrm_list;

#define chrm_list_for_each(pos, member)                                           \
  for (chrm_list *__pos = pos; __pos->next && ((member = __pos->data), 1);        \
       __pos = __pos->next)

chrm_list *chrm_list_new();
void    chrm_list_destroy(chrm_list *l);
void   *chrm_list_push(chrm_list *l, void *data, size_t data_size);
void 	  chrm_list_remove(chrm_list **head, void *data);
void   *chrm_list_get(chrm_list *l, uint32_t i);
int     chrm_list_idx(chrm_list *l, void *data);
void   *chrm_list_insert(chrm_list **head, uint32_t i, void *data, size_t data_size);
void   *chrm_list_insert2(chrm_list **head, chrm_list *node, void *data, size_t data_size);
void    chrm_list_clear(chrm_list *l);

#endif
