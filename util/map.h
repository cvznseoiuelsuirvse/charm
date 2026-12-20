#ifndef CHARM_UTIL_MAP_H
#define CHARM_UTIL_MAP_H

#include <stdio.h>
#include <stdint.h>

struct chrm_map_pair {
	int copied;
	uint64_t key;
	void *value;
	struct chrm_map_pair *next;
	struct chrm_map_pair *prev;
};

typedef struct chrm_map {
	struct chrm_map_pair **pairs;
	size_t size;
} chrm_map;

#define chrm_map_for_each(m, k, v)                                                \
  for (size_t __i = 0; __i < m->size; __i++)                                   \
    for (struct chrm_map_pair *p = m->pairs[__i];                                 \
         p && ((k = p->key), 1) && ((v = p->value), 1); p = p->next)

#define chrm_map_for_each_values(m, v)                                            \
  __attribute__((unused)) size_t __key;                                        \
  for (size_t __i = 0; __i < m->size; __i++)                                   \
    for (struct chrm_map_pair *p = m->pairs[__i];                                 \
         p && ((__key = p->key), 1) && ((v = p->value), 1); p = p->next)

#define chrm_map_for_each_keys(m, k)                                              \
  __attribute__((unused)) size_t __value;                                      \
  for (size_t __i = 0; __i < m->size; __i++)                                   \
    for (struct chrm_map_pair *p = m->pairs[__i];                                 \
         p && ((k = p->key), 1) && ((__value = p->value), 1); p = p->next)

chrm_map *chrm_map_new(size_t size);
void   chrm_map_destroy(chrm_map *m);
void  *chrm_map_set(chrm_map *m, uint64_t key, void *value, size_t value_size);
void   chrm_map_remove(chrm_map *m, uint64_t key);
void  *chrm_map_get(chrm_map *m, uint64_t key);

#endif
