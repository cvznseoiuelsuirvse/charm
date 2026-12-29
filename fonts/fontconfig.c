#include <unistd.h>
#include <stdlib.h>
#include <dirent.h>
#include <libgen.h>
#include <assert.h>

#include "fonts/xml-parser.h"
#include "fonts/fontconfig.h"

#include "util/list.h"
#include "util/map.h"
#include "util/log.h"
#include "util/helpers.h"

struct fc_state {
  char *cwf;

  int in_dir;
  int in_include;

  int in_alias;
  int in_family;
  int in_prefer;

  char group[128];

  int is_xdg;

  chrm_map  *aliases;
  chrm_list *dirs;
  chrm_list *includes;
};

static void get_fc_filepath(char *out, size_t out_size) {
  const char *fc_dir = getenv("FONTCONFIG_PATH");
  if (!fc_dir)
    fc_dir = "/etc/fonts";

  snprintf(out, out_size, "%s/fonts.conf", fc_dir);
}

static void xml_handler_start(const char *name, const char **attrs, void *userdata) {
  struct fc_state *state = userdata;

#define set(state, s) (state)->in_##s |= (int)STREQ(name, #s);
  
  set(state, dir);
  set(state, include);
  set(state, alias);
  set(state, family);
  set(state, prefer);

  if (!(state->in_dir || state->in_include)) return;

  for (int i = 0; attrs[i]; i+=2) {
    const char *key = attrs[i];
    const char *val = attrs[i+1];
    if (STREQ(key, "prefix") && STREQ(val, "xdg")) {
      state->is_xdg |= 1 << state->in_include;
      return;
    }
  }
}

static void xml_handler_end(const char *name, void *userdata) {
  struct fc_state *state = userdata;

  if (STREQ(name, "prefer") && state->in_alias) {
    state->group[0] = 0;
  }
  if (!(STREQ(name, "dir") || STREQ(name, "include"))) goto out;
  state->is_xdg &= ~(1 << state->in_include);

out:
#define unset(state, s) (state)->in_##s &= !STREQ(name, #s);

  unset(state, dir);
  unset(state, include);
  unset(state, alias);
  unset(state, family);
  unset(state, prefer);

}

static void xml_handler_content(const char *content, size_t len, void *userdata) {
  struct fc_state *state = userdata;
  if (!(state->in_dir || state->in_include)) {
    if (state->in_alias && state->in_family && !*state->group) {
      snprintf(state->group, sizeof(state->group), "%.*s", (int)len, content);

    } else if (state->in_alias && state->in_family && state->in_prefer && *state->group) {
      chrm_list *fonts = chrm_map_get(state->aliases, hash_string(state->group));
      if (!fonts) {
        fonts = chrm_map_set(state->aliases, hash_string(state->group), chrm_list_new(), 0);
      }
      chrm_list_push(fonts, (void *)content, len + 1);
    }
    return;
  }

  char path[256] = {0};
  int path_len;

  const char *home;
  GET_HOME(home);

  if (state->is_xdg & (1 << state->in_include)) {
    const char *xdg_cfg_home = getenv("XDG_CONFIG_HOME");
    if (!xdg_cfg_home) {
      path_len = snprintf(path, sizeof(path), "%s/.config/%.*s", home, (int)len, content);
    } else {
      path_len = snprintf(path, sizeof(path), "%s/%.*s", xdg_cfg_home, (int)len, content);
    }
  } else if (state->is_xdg & 1) {
    const char *xdg_data_home = getenv("XDG_DATA_HOME");
    if (!xdg_data_home) {
      path_len = snprintf(path, sizeof(path), "%s/.local/share/%.*s", home, (int)len, content);
    } else {
      path_len = snprintf(path, sizeof(path), "%s/%.*s", xdg_data_home, (int)len, content);
    }

  } else if (*content == '~') {
    path_len = snprintf(path, sizeof(path), "%s/%.*s", home, (int)len - 2, content + 2);
    
  } else if (state->in_include) {
    if (*content == '/') goto default_;
    else {
      char *base = strrchr(state->cwf, '/');
      path_len = snprintf(path, sizeof(path), "%.*s/%.*s", (int)(base - state->cwf), state->cwf, (int)len, content);
    }

  } else {
default_:
    path_len = snprintf(path, sizeof(path), "%.*s", (int)len, content);
  }

  if (state->in_dir) {
    chrm_log(CHRM_LOG_DEBUG, "found font directory: %s", path);
    chrm_list_push(state->dirs, path, path_len + 1);
  } else {
    chrm_log(CHRM_LOG_DEBUG, "found additional config file/directory: %s", path);
    chrm_list_push(state->includes, path, path_len + 1);
  }
}

static int handle_config(struct xml_parser *parser, char *path, struct fc_state *state) {
  int ret = 0;
  state->cwf = path;

  FILE *f = fopen(path, "rb");
  if (!f) return 1;

  char buffer[1024 * 32] = {0}; // 32KB
  int read_b = fread(buffer, 1, sizeof(buffer), f);
  if (ferror(f)) {
    chrm_log_errno(CHRM_LOG_ERROR, "failed to read %s", path);
    ret = -1;
    goto out;
  }

  if (xml_parser_parse(parser, buffer, read_b) == -1) {
    chrm_log(CHRM_LOG_ERROR, "failed to parse XML");
    ret = -1;
    goto out;
  }

out:
  fclose(f);
  return ret;
}

static int handle_dir(struct xml_parser *parser, const char *path, struct fc_state *state) {
  int ret = 0;
  DIR *dirp = opendir(path);
  if (!dirp) return 0;

  struct dirent *dir;
  while ((dir = readdir(dirp))) {
    if (STREQ(dir->d_name, ".") || STREQ(dir->d_name, "..")) continue;
    
    if (dir->d_type == DT_REG || dir->d_type == DT_LNK) {
      char fullpath[512];
      assert(strlen(dir->d_name) < 256);
      snprintf(fullpath, sizeof(fullpath), "%s/%s", path, dir->d_name);

      size_t len = strlen(dir->d_name);
      const char *ext = dir->d_name + len - 4;
      if (STREQ(ext, "conf")) {
        if (handle_config(parser, fullpath, state)) {
          chrm_log(CHRM_LOG_ERROR, "failed to handle '%s' config", fullpath);
          ret = 1;
          goto out;
        }
      }

    }
  }

out:
  closedir(dirp);
  return ret;
}

static int walk_includes(struct xml_parser *parser, struct fc_state *state, size_t offset) {
  char *path;
  size_t i = 0;
  chrm_list_for_each(state->includes, path) {
    if (i++ < offset) continue;

    size_t len = strlen(path);
    if (len <= 4) continue;
    char *ext = path + len - 4;
    if (STREQ(ext, "conf")) {
      if (handle_config(parser, path, state) == -1) return -1;
    } else {
      if (handle_dir(parser, path, state)) return -1;
    }
  }

  if (i != offset)
    return walk_includes(parser, state, i);

  return state->dirs->size;
}

int fc_get_config(struct fc_config *cfg) {
  int ret = 0;

  chrm_list *includes = chrm_list_new();
  struct xml_parser parser;
  struct fc_state state = {
    .dirs = cfg->dirs,
    .aliases = cfg->aliases,
    .includes = includes
  };

  xml_parser_set_handlers(&parser, &state, xml_handler_start, xml_handler_end, xml_handler_content);

  char fc_path[256];
  get_fc_filepath(fc_path, sizeof(fc_path));

  int error = handle_config(&parser, fc_path, &state);

  if (error == 1) {
    chrm_log(CHRM_LOG_WARNING, "'%s' not found. using fallback-config.xml", fc_path);
    ret = handle_config(&parser, "fonts/default-config.xml", &state);
    goto out;

  } else if (error == -1) {
    ret = -1;
    chrm_log(CHRM_LOG_ERROR, "failed to parse '%s'", fc_path);
    goto out;
  }

  ret = walk_includes(&parser, &state, 0);

out:
  chrm_list_destroy(includes);
  return ret;
}
