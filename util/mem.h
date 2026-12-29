#ifndef CHRM_UTIL_MALLOC_H
#define CHRM_UTIL_MALLOC_H

#include <stdio.h>

#define chrm_malloc(size) _c_malloc(size, (const char *)__FILE__ + 3, __LINE__)

void *_c_malloc(size_t size, const char *file, int line);
void chrm_defer(void *data, void (*func)(void *, void *), void *userdata);
void chrm_ref(void *data);
void chrm_unref(void *data);
int chrm_get_refcount(void *data);

#endif
