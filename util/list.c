#include <stdlib.h>
#include <string.h>

#include "list.h"
#include "log.h"

chrm_list *chrm_list_new() {
  chrm_list *l = calloc(1, sizeof(*l));
  if (l == NULL) {
    chrm_log_errno(CHRM_LOG_ERROR, "calloc failed");
    return NULL;
  }
  l->size = 0;
  return l;
}

static chrm_list *chrm_list_new2(void *data, size_t data_size) {
  chrm_list *l = chrm_list_new();
  if (data_size > 0) {
    l->data = calloc(1, data_size);
    if (!l->data) {
      chrm_log_errno(CHRM_LOG_ERROR, "calloc failed");
      return NULL;
    }
    memcpy(l->data, data, data_size);
    l->copied = 1;
  } else 
    l->data = data;

  return l;
}

void chrm_list_destroy(chrm_list *l) {
  while (l) {
    chrm_list *next = l->next;
    if (l->copied)
      free(l->data);
    free(l);
    l = next;
  }
}

void *chrm_list_push(chrm_list *l, void *data, size_t data_size) {
  l->size++;
  for (; l->next; l = l->next);

  l->next = chrm_list_new();
  l->next->prev = l;

  if (data_size > 0) {
    l->data = calloc(1, data_size);
    if (!l->data) {
      chrm_log_errno(CHRM_LOG_ERROR, "calloc failed");
      return NULL;
    }
    memcpy(l->data, data, data_size);
    l->copied = 1;
  } else 
    l->data = data;

  return l->data;
}

void *chrm_list_insert(chrm_list **head, uint32_t i, void *data, size_t data_size) {
  chrm_list *l = *head;
  if (i > l->size) return NULL;

  (*head)->size++;

  for (uint32_t ii = 0; l->next; l = l->next, ii++)
    if (ii == i) break;
    
  if (!l->prev && l->next) {  // first
    chrm_list *new = chrm_list_new2(data, data_size);
    new->size = l->size;
    new->next = l;
    l->prev = new;
    *head = new;
    return new->data;

  } else if (l->prev && l->next) {  // middle
    chrm_list *new = chrm_list_new2(data, data_size);
    new->prev = l->prev;
    new->next = l;
    l->prev->next = new;
    l->prev = new;
    return new->data;
  }

  // last
  (*head)->size--;
  return chrm_list_push(*head, data, data_size);
}

void *chrm_list_insert2(chrm_list **head, chrm_list *node, void *data, size_t data_size) {
  chrm_list *l = node;
  (*head)->size++;
    
  if (!l->prev && l->next) {  // first
    chrm_list *new = chrm_list_new2(data, data_size);
    new->size = l->size;
    new->next = l;
    l->prev = new;
    *head = new;
    return new->data;

  } else if (l->prev && l->next) {  // middle
    chrm_list *new = chrm_list_new2(data, data_size);
    new->prev = l->prev;
    new->next = l;
    l->prev->next = new;
    l->prev = new;
    return new->data;
  }

  // last
  (*head)->size--;
  return chrm_list_push(*head, data, data_size);
}

void chrm_list_remove(chrm_list **head, void *data) {
  chrm_list *l = *head;

  for (; l; l = l->next) {
    if (l->data == data) {
      if (!l->prev && l->next) {
        *head = l->next;
        l->next->size = l->size;
        l->next->prev = NULL;
      }
      else if (l->prev && l->next) {
        l->prev->next = l->next;
        l->next->prev = l->prev;
      }
      else { // l->prev && !l->next
        l->prev->next = NULL;
      }

      if (l->copied)
        free(l->data);

      (*head)->size--;
      free(l);

      break;
    }
  }
}

void *chrm_list_get(chrm_list *l, uint32_t index) {
  for (uint32_t i = 0; l->next; l = l->next, i++) {
    if (i == index) {
      return l->data;
    }
  }

  return NULL;
}

int chrm_list_idx(chrm_list *l, void *data) {
  for (int i = 0; l->next; l = l->next, i++) {
    if (l->data == data) {
      return i;
    }
  }

  return -1;
}

void chrm_list_clear(chrm_list *l) {
  chrm_list *next = l;

  while (next) {
    chrm_list *_next = next->next;

    if (next->copied && next->data)
      free(next->data);

    if (next != l)
      free(next);

    next = _next;
  }

  memset(l, 0, sizeof(*l));
}
