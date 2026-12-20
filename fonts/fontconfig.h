#ifndef CHARM_FONTS_FONTCONFIG_H
#define CHARM_FONTS_FONTCONFIG_H

#include "util/list.h"
#include "util/map.h"

struct fc_config {
  chrm_map  *aliases; // hash(char *) -> chrm_list *
  chrm_list *dirs;
};

int fc_get_config(struct fc_config *cfg);

#endif
