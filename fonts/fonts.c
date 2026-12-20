#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <assert.h>
#include <dirent.h>

#include "util/log.h"
#include "util/helpers.h"

#include "fonts/fontconfig.h"

struct font {
  char family[128];
  char subfamily[128];
  char path[256];
};

struct font_dir {
  uint32_t scaler_type;
  uint16_t num_tables;
  uint16_t search_range;
  uint16_t entry_selector;
  uint16_t range_shift;
};

struct font_table_dir {
  char tag[4];
  uint32_t checksum;
  uint32_t offset;
  uint32_t length;
};

struct font_name_table_header {
  uint16_t format;
  uint16_t count;
  uint16_t string_offset;
};

enum FONT_NAME_RECORD_PLATOFORM_ID {
  FONT_PLATFORM_UNICODE,
  FONT_PLATFORM_MACINTOSH,
  FONT_PLATFORM_RESERVED,
  FONT_PLATFORM_MICROSOFT,
};

enum FONT_NAME_RECORD_NAME_ID {
  FONT_NAME_COPYRIGHT,
  FONT_NAME_FONT_FAMILY,
  FONT_NAME_FONT_SUBFAMILY,
  FONT_NAME_SUBFAMILY_ID,
  FONT_NAME_FULLNAME,
  FONT_NAME_RECORD_NAME_ID_LENGTH,
};

struct font_name_record {
  uint16_t platform_id;          // enum FONT_NAME_RECORD_PLATFORM_ID
  uint16_t platform_specific_id;
  uint16_t language_id;
  uint16_t name_id;              // enum FONT_NAME_RECORD_NAME_ID
  uint16_t length;
  uint16_t offset;
};

#define to_var16(s, var) uint16_t var = swap_16(s.var)
#define to_var32(s, var) uint32_t var = swap_32(s.var)

static void b_to_string(char *in, char *out, size_t length) {
  memcpy(out, in, length);
  out[length] = 0;
}

static void u16_to_string(char *in, char *out, size_t length) {
  for (size_t i = *in ? 0 : 1; i < length; i+=2) {
    out[i/2] = in[i];
  }
  out[length/2] = 0;
}

static const char *name_id_to_string(enum FONT_NAME_RECORD_NAME_ID id) {
  switch (id) {
    case FONT_NAME_COPYRIGHT:      return "copyright";
    case FONT_NAME_FONT_FAMILY:    return "font family";
    case FONT_NAME_FONT_SUBFAMILY: return "font subfamily";
    case FONT_NAME_SUBFAMILY_ID:   return "subfamily ID";
    case FONT_NAME_FULLNAME:       return "full name";
    default:                       return "other";
  }
}

static int read_font(FILE *f, size_t table_offset, size_t length, struct font *font) {
  struct font_name_table_header header;
  assert(length > sizeof(header));

  if (!read_at(&header, sizeof(header), 1, table_offset, f)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to read name table header");
    return 1;
  }

  to_var16(header, count);
  to_var16(header, string_offset);

  for (size_t i = 0; i < count; i++) {
    struct font_name_record record;
    if (!read_at(&record, sizeof(record), 1, table_offset + sizeof(header) + i * sizeof(record), f)) {
      chrm_log_errno(CHRM_LOG_ERROR, "failed to read name record %zu", i);
      return 1;
    }

    to_var16(record, platform_id);
    to_var16(record, name_id);
    to_var16(record, length);
    to_var16(record, offset);

    if (name_id != FONT_NAME_FONT_FAMILY && name_id != FONT_NAME_FONT_SUBFAMILY) continue;

    char buf[512];
    assert(length <= sizeof(buf));

    if (!read_at(buf, 1, length, table_offset + string_offset + offset, f)) {
      chrm_log_errno(CHRM_LOG_ERROR, "failed to read '%s' name string", name_id_to_string(name_id));
      return 1;
    }


    char *dst;
    switch (name_id) {
      case FONT_NAME_FONT_FAMILY:    
        if (*font->family) continue;
        dst = font->family;
        break;

      case FONT_NAME_FONT_SUBFAMILY: 
        if (*font->subfamily) continue;
        dst = font->subfamily;
        break;
    }

    if (platform_id == FONT_PLATFORM_MICROSOFT)
      u16_to_string(buf, dst, length);
    else
      b_to_string(buf, dst, length);
  }

  return 0;
}

static int get_font(const char *path, struct font *font) {
  FILE *f = fopen(path, "rb");
  if (!f) {
    chrm_log(CHRM_LOG_ERROR, "failed to open %s\n", path);
    return 1;
  }

  int ret = 0;
  struct font_dir font_dir;
  size_t read_items = fread(&font_dir, sizeof(font_dir), 1, f);

  if (read_items < 1) {
    chrm_log(CHRM_LOG_ERROR, "failed to read font directory\n");
    ret = 1;
    goto out;
  }

  to_var32(font_dir, num_tables);
  struct font_table_dir table;
  for (size_t i = 0; i < num_tables; i++) {
    if (!read_at(&table, sizeof(table), 1, sizeof(struct font_dir) + i * sizeof(table), f)) {
      chrm_log_errno(CHRM_LOG_ERROR, "failed to read table %zu", i);
      ret = 1;
      goto out;
    }

    char tag[5];
    b_to_string(table.tag, tag, 4);

    to_var32(table, offset);
    to_var32(table, length);

    if (STREQ(tag, "name")) {
      ret = read_font(f, offset, length, font);
      snprintf(font->path, sizeof(font->path), "%s", path);
      goto out;
    }
  }

out:
  fclose(f);
  return ret;
}

static int walk_dir(const char *path, chrm_list *fonts) {
  int ret = 0;
  DIR *dirp = opendir(path);
  if (!dirp) return ret;

  errno = 0;
  struct dirent *dir;
  while ((dir = readdir(dirp))) {
    if (STREQ(dir->d_name, ".") || STREQ(dir->d_name, "..")) continue;
    char fullpath[256] = {0};
    int fullpath_len = snprintf(fullpath, sizeof(fullpath), "%s/%s", path, dir->d_name);

    if (dir->d_type == DT_DIR) {
      if ((ret = walk_dir(fullpath, fonts))) goto out;

    } else if (dir->d_type == DT_REG) {
      char *ext = fullpath + fullpath_len - 3;

      if (STREQ(ext, "ttf") || STREQ(ext, "otf")) {
        struct font font = {0};
        if (get_font(fullpath, &font)) {
          chrm_log(CHRM_LOG_ERROR, "failed to get '%s' font", fullpath);
          ret = 1;
          goto out;
        }

        chrm_list_push(fonts, &font, sizeof(font));
      }
    }
  }

  if (errno) {
    ret = 1;
    chrm_log_errno(CHRM_LOG_ERROR, "failed to read %s", path);
  }

out:
  closedir(dirp);
  return ret;
}

int fonts_find_fontpath(const char *family, const char *subfamily, char *out, size_t out_size) {
  int ret = 1;

  struct fc_config cfg = {
    .dirs = chrm_list_new(),
    .aliases = chrm_map_new(32),
  };

  int error = fc_get_config(&cfg);
  if (error == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to get font config (%d)", error);
    goto out;
  }

  chrm_list *fonts = chrm_list_new();
  char *dir;
  chrm_list_for_each(cfg.dirs, dir) {
    if (walk_dir(dir, fonts)) {
      chrm_log(CHRM_LOG_ERROR, "failed to walk '%s' directory", dir);
      ret = 1;
      goto out_no_selected;
    }
  }

  chrm_list *selected_group = NULL;

  uint64_t k;
  chrm_list *l;
  chrm_map_for_each(cfg.aliases, k, l) {
    if (hash_string(family) == k) {
      chrm_log(CHRM_LOG_DEBUG, "'%s' font group:", family);
      char *name;
      chrm_list_for_each(l, name) {
        chrm_log(CHRM_LOG_DEBUG, "  %s", name);
      }
      selected_group = l;
      break;

    } else {
      chrm_list_destroy(l);
    }
  }

  struct font *f;
  if (selected_group) {
    char *font;
    chrm_list_for_each(selected_group, font) {
      chrm_list_for_each(fonts, f) {
        if (STREQ(f->family, font) && STREQ(f->subfamily, subfamily)) {
          ret = 0;
          snprintf(out, out_size, "%s", f->path);
          chrm_log(CHRM_LOG_INFO, "font selected: %s (%s)", f->family, f->subfamily);
          goto out_with_selected;
        }
      }
    }

  } else {
    chrm_list_for_each(fonts, f) {
      if (STREQ(f->family, family) && STREQ(f->subfamily, subfamily)) {
        ret = 0;
        snprintf(out, out_size, "%s", f->path);
        chrm_log(CHRM_LOG_INFO, "font selected: %s (%s)", f->family, f->subfamily);
        goto out_no_selected;
      }
    }
  }

out_with_selected:
  chrm_list_destroy(selected_group);

out_no_selected:
  chrm_list_destroy(fonts);

out:
  chrm_list_destroy(cfg.dirs);
  chrm_map_destroy(cfg.aliases);
  return ret;
}
