#ifndef CHARM_CURSOR_XCURSOR_H
#define CHARM_CURSOR_XCURSOR_H

#include "cursor/cursor.h"

const char *str_cursor_shape(enum chrm_cursor_shape shape);
void chrm_xcursor_unload_image(struct chrm_cursor *cur);
int chrm_xcursor_load_image(struct chrm_cursor *cur);

#endif
