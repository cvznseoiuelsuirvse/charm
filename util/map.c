#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "map.h"
#include "log.h"

c_map *c_map_new(size_t size) {
  c_map *m = calloc(1, sizeof(*m));

  if (m == NULL) {
    c_log_errno(C_LOG_ERROR, "calloc failed");
    return NULL;
  }

  m->size = size;
  m->pairs = calloc(size, sizeof(void *));
  if (m->pairs == NULL) {
    c_log_errno(C_LOG_ERROR, "calloc failed");
    free(m);
    return NULL;
  }

  return m;
}

void c_map_destroy(c_map *m) {
  if (m) {
    for (size_t i = 0; i < m->size; i++) {
      struct c_map_pair *pair = m->pairs[i];
      while (pair) {
        struct c_map_pair *next = pair->next;
        if (pair->copied)
          free(pair->value);

        free(pair);
        pair = next;
      }
    }
  }

  free(m->pairs);
  free(m);
}

int set_value(struct c_map_pair *pair, void *value, size_t value_size) {
  if (value_size > 0) {
    pair->value = calloc(1, value_size);
    if (!pair) {
      c_log_errno(C_LOG_ERROR, "calloc failed");
      return -1;
    }
    memcpy(pair->value, value, value_size);
    pair->copied = 1;

  } else 
    pair->value = value;

  return 0;
}

void *c_map_set(c_map *m, uint64_t key, void *value, size_t value_size) {
  size_t n = key % m->size;

  struct c_map_pair *current_pair = m->pairs[n];

  if (current_pair && !current_pair->value) {
    current_pair->key = key;
    current_pair->next = NULL;
    current_pair->prev = NULL;
    set_value(current_pair, value, value_size);
    return current_pair->value;
  }

  struct c_map_pair *new_pair = calloc(1, sizeof(struct c_map_pair));
  new_pair->key = key;
  new_pair->next = current_pair;

  set_value(new_pair, value, value_size);
  
  if (current_pair) {
    current_pair->prev = new_pair;
  } else {
    new_pair->prev = NULL;
  }

  m->pairs[n] = new_pair;
  return new_pair->value;
};

void c_map_remove(c_map *m, uint64_t key) {
  size_t n = key % m->size;
  struct c_map_pair *pair = m->pairs[n];

  for (; pair && pair->key != key; pair = pair->next);

  if (pair) {
    if (!pair->prev && !pair->next) { // first and only
      m->pairs[n] = NULL;

    } else if (!pair->prev) { // first
      pair->next->prev = NULL;
      m->pairs[n] = pair->next;

    } else if (!pair->next) { // last
      pair->prev->next = NULL;

    } else { // middle
      pair->prev->next = pair->next;
      pair->next->prev = pair->prev;
    }

    free(pair->value);
    free(pair);
  }
}

void *c_map_get(c_map *m, uint64_t key) {
  size_t n = key % m->size;
  struct c_map_pair *pair = m->pairs[n];

  for (; pair && pair->key != key; pair = pair->next);

  if (pair)
    return pair->value;

  return NULL;
};
