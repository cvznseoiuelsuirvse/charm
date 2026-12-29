#include <stdlib.h>
#include <string.h>

#include "util/list.h"
#include "util/log.h"

chrm_list *chrm_list_new() {
  chrm_list *l = calloc(1, sizeof(*l));
  if (l == NULL) {
    chrm_log_errno(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }
  return l;
}

void chrm_list_destroy(chrm_list *l) {
  struct chrm_list_node *n = l->head;
  while (n) {
    struct chrm_list_node *next = n->next;
    if (n->copied) free(n->data);
    free(n);
    n = next;
  }
  free(l);
}

void *chrm_list_push(chrm_list *l, void *data, size_t data_size) {
  struct chrm_list_node *n = calloc(1, sizeof(*n));
  if (!n) {
    chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (node)");
    return NULL;
  }

  if (data_size > 0) {
    n->data = calloc(1, data_size);
    if (!n->data) {
      chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (data)");
      return NULL;
    }
    memcpy(n->data, data, data_size);
    n->copied = 1;
  } else {
    n->data = data;
  }

  n->prev = l->tail;
  if (l->tail) {
    l->tail->next = n;
  } else {
    l->head = n;
  }

  l->tail = n;

  l->size++;
  return n->data;
}

void *chrm_list_insert(chrm_list *l, uint32_t i, void *data, size_t data_size) {
  if (i > l->size) return NULL;

  struct chrm_list_node *n = l->head;
  for (uint32_t j = 0; n; n = n->next, j++)
    if (i == j) break;

  struct chrm_list_node *new_n = calloc(1, sizeof(*new_n));
  if (!new_n) {
    chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (node)");
    return NULL;
  }

  if (data_size > 0) {
    new_n->data = calloc(1, data_size);
    if (!new_n->data) {
      chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (data)");
      return NULL;
    }
    memcpy(new_n->data, data, data_size);
    new_n->copied = 1;
  } else {
    new_n->data = data;
  }

  if (!n) {
    new_n->prev = l->tail;

    if (l->tail) 
      l->tail->next = new_n;
    else         
      l->head = new_n;

    l->tail = new_n;
    goto out;
  }

  new_n->next = n;

  if (n->prev) {
    n->prev->next = new_n;
    new_n->prev = n->prev;
  } else {
    l->head = new_n;
  }
  n->prev = new_n;

out:
  l->size++;
  return new_n->data;
}

void *chrm_list_insert_after(chrm_list *l, struct chrm_list_node *n, void *data, size_t data_size) {
  struct chrm_list_node *new_n = calloc(1, sizeof(*new_n));
  if (!new_n) {
    chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (node)");
    return NULL;
  }

  if (data_size > 0) {
    new_n->data = calloc(1, data_size);
    if (!new_n->data) {
      chrm_log_errno(CHRM_LOG_ERROR, "calloc failed (data)");
      return NULL;
    }
    memcpy(new_n->data, data, data_size);
    new_n->copied = 1;
  } else {
    new_n->data = data;
  }

  if (!n) {
    new_n->prev = l->tail;

    if (l->tail) 
      l->tail->next = new_n;
    else         
      l->head = new_n;

    l->tail = new_n;
    goto out;
  }

  new_n->next = n;

  if (n->prev) {
    n->prev->next = new_n;
    new_n->prev = n->prev;
  } else {
    l->head = new_n;
  }
  n->prev = new_n;

out:
  l->size++;
  return new_n->data;

  return NULL;
}

void chrm_list_remove(chrm_list *l, void *data) {
  for (struct chrm_list_node *n = l->head; n; n = n->next) {
    if (n->data == data) {
      if (n->prev) {
        n->prev->next = n->next;
      } else {
        l->head = n->next;
      }

      if (n->next) {
        n->next->prev = n->prev;
      } else {
        l->tail = n->prev;
      }

      if (n->copied)
        free(n->data);

      l->size--;
      free(n);
      break;
    }
  }
}

void *chrm_list_get(chrm_list *l, uint32_t index) {
  struct chrm_list_node *n = l->head;
  for (uint32_t i = 0; n; n = n->next, i++) {
    if (i == index) {
      return n->data;
    }
  }
  return NULL;
}

int chrm_list_idx(chrm_list *l, void *data) {
  struct chrm_list_node *n = l->head;
  for (uint32_t i = 0; n; n = n->next, i++) {
    if (n->data == data) {
      return i;
    }
  }

  return -1;
}

void chrm_list_clear(chrm_list *l) {
  struct chrm_list_node *next = l->head;

  while (next) {
    struct chrm_list_node *_next = next->next;

    if (next->copied && next->data)
      free(next->data);

    free(next);
    next = _next;
  }

  memset(l, 0, sizeof(*l));
}
