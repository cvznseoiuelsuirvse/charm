#include "bitmap.h"

#include <stdlib.h>
#include <string.h>
#include <stdlib.h>

#define byte_index(n) ((n) / 8)
#define bit_index(n) ((n) % 8)


inline int chrm_bitmap_set(chrm_bitmap *bm, uint32_t n) {
  if (n > bm->size) return -1;
  bm->bytes[byte_index(n)] |= (1 << bit_index(n));
  return 0;
}

inline int chrm_bitmap_get(chrm_bitmap *bm, uint32_t n) {
  if (n > bm->size) return -1;
  return (bm->bytes[byte_index(n)] & (1 << bit_index(n))) != 0;
}

uint32_t chrm_bitmap_get_free(chrm_bitmap *bm) {
  for (size_t byte_i = 0; byte_i < bm->size / 8; byte_i++) {
    uint8_t byte = bm->bytes[byte_i];
    if ((byte & 0xff) != 0xff) {
      for (size_t bit_i = 0; bit_i < 8; bit_i++)
        if (!(byte & (1 << bit_i))) return byte_i * 8 + bit_i;
    }
  }

  return 0;
}

inline int chrm_bitmap_unset(chrm_bitmap *bm, uint32_t n) {
  if (n > bm->size) return -1;
  bm->bytes[byte_index(n)] &= ~(1 << bit_index(n));
  return 0;
}

chrm_bitmap *chrm_bitmap_new(size_t size) {
  chrm_bitmap *bm = calloc(1, sizeof(chrm_bitmap));
  if (bm == NULL) {
    perror("malloc");
    return NULL;
  }

  bm->bytes = calloc(1, size / 8);
  if (!bm->bytes) {
    perror("chrm_bitmap_new: calloc(): ");
    return NULL;
  }
  bm->size = size;

  return bm;
}

inline void chrm_bitmap_destroy(chrm_bitmap *bm) {
  if (!bm) return;
  free(bm->bytes);
  free(bm);
}
