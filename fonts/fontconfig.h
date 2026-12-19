#ifndef CUTS_FONTS_FONTCONFIG_H
#define CUTS_FONTS_FONTCONFIG_H

#include "util/list.h"
#include "util/map.h"

struct fc_config {
  c_map  *aliases; // hash(char *) -> c_list *
  c_list *dirs;
};

int fc_get_config(struct fc_config *cfg);

#endif
