#ifndef CHARM_UTIL_LOG_H
#define CHARM_UTIL_LOG_H

#include <stdint.h>
#include <string.h>
#include <errno.h>

#include "wayland/server.h"

enum chrm_log_level {
	CHRM_LOG_ERROR   = 1 << 0,
	CHRM_LOG_INFO 	 = 1 << 1,
	CHRM_LOG_DEBUG   = 1 << 2,
	CHRM_LOG_WARNING = 1 << 3,
	CHRM_LOG_WAYLAND = 1 << 4,
};

struct chrm_log_config {
  uint32_t level_mask;
  int      color;
};


#define chrm_log_errno(level, format, ...) _c_log((level), (const char *)__FILE__ + 3, __LINE__, 1, format ": %s" __VA_OPT__(,) __VA_ARGS__, strerror(errno))
#define chrm_log(level, format, ...) _c_log((level), (const char *)__FILE__ + 3, __LINE__, 1, format __VA_OPT__(,) __VA_ARGS__)
#define chrm_log2(level, format, ...) _c_log((level), (const char *)__FILE__ + 3, __LINE__, 0, format __VA_OPT__(,) __VA_ARGS__)

#define chrm_log_value(var, fmt) chrm_log(CHRM_LOG_DEBUG, #var "=" fmt, var)

void chrm_log_setup(struct chrm_log_config *cfg);
void chrm_log_wl_request(struct chrm_wl_connection *conn, struct chrm_wl_object *object, struct chrm_wl_request *request, union chrm_wl_arg *args);
void chrm_log_wl_event(struct chrm_wl_connection *conn, struct chrm_wl_object *object, const char *event_name, union chrm_wl_arg *args, size_t nargs, const char *signature);

void _c_log(enum chrm_log_level level, const char *file, int line, int insert_nl, const char *format, ...);
int chrm_since_start_ms();

#endif
