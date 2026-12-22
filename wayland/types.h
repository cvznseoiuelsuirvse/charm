#ifndef CHARM_WAYLAND_TYPES_H
#define CHARM_WAYLAND_TYPES_H

#include <stdint.h>
#include <sys/types.h>

#define CHRM_WL_REQUEST __attribute__((weak)) int
#define CHRM_WL_EVENT   int
#define CHRM_WL_BASE                                                              \
  struct chrm_wl_object *obj;                                                     \
  struct chrm_callback *cb;

#define BUFFER_SIZE (1024 * 16)
#define HEADER_SIZE 8
#define STRING_SIZE (BUFFER_SIZE - HEADER_SIZE - 4) // 4 (string prefix)

#define chrm_wl_fixed_to_double(v) (double)((v) / 256.0f)
#define chrm_wl_fixed_from_double(v) (chrm_wl_fixed)((v) * 256.0f)

#define chrm_wl_objects_for_each(conn, obj) \
	__attribute__((unused)) uint64_t __key; \
	chrm_map_for_each(chrm_wl_connection_get_objects(conn), __key, obj) \

typedef int32_t 		chrm_wl_int;
typedef uint32_t		chrm_wl_uint;
typedef int32_t	    chrm_wl_fixed;
typedef uint32_t		chrm_wl_object_id;
typedef uint32_t		chrm_wl_new_id;
typedef const char  *chrm_wl_string;
typedef int     	 	chrm_wl_fd;
typedef uint32_t 		chrm_wl_enum;

typedef struct chrm_wl_array {
	chrm_wl_uint  size;
	void      *data;
} chrm_wl_array;

struct chrm_wl_object {
	chrm_wl_object_id id;
  uint32_t version;
  struct chrm_wl_connection *conn;
	const struct chrm_wl_interface *iface;
  struct chrm_callback *cb;
  void *data;
};

typedef union chrm_wl_arg {
	chrm_wl_int 	  i;
	chrm_wl_uint   u;
	chrm_wl_fixed  f;
	chrm_wl_new_id n;
	chrm_wl_array  *a;
	chrm_wl_fd     F;
	chrm_wl_enum   e;
	chrm_wl_object_id o;
	char      s[STRING_SIZE];
} chrm_wl_arg, *chrm_wl_args;

#endif
