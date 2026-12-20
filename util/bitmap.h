#ifndef CHARM_UTIL_BITMAP_H
#define CHARM_UTIL_BITMAP_H

#include <stdio.h>
#include <stdint.h>

typedef struct chrm_bitmap {
  uint8_t *bytes;
  size_t size;
} chrm_bitmap;

chrm_bitmap *chrm_bitmap_new(size_t size);
void 	  chrm_bitmap_destroy(chrm_bitmap *bm);
int 	  chrm_bitmap_set(chrm_bitmap *bm, uint32_t n);
int 	  chrm_bitmap_get(chrm_bitmap *bm, uint32_t n);
uint32_t  chrm_bitmap_get_free(chrm_bitmap *bm);
int 	  chrm_bitmap_unset(chrm_bitmap *bm, uint32_t n);

#endif
