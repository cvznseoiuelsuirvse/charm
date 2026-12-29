#include <drm_fourcc.h>
#include <stdint.h>
#include <xf86drmMode.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "output/drm/util.h"

#include "wayland/proto/wayland.h"

const char *drm_connector_str(uint32_t conn_type) {
	switch (conn_type) {
	case DRM_MODE_CONNECTOR_Unknown:     return "Unknown";
	case DRM_MODE_CONNECTOR_VGA:         return "VGA";
	case DRM_MODE_CONNECTOR_DVII:        return "DVI-I";
	case DRM_MODE_CONNECTOR_DVID:        return "DVI-D";
	case DRM_MODE_CONNECTOR_DVIA:        return "DVI-A";
	case DRM_MODE_CONNECTOR_Composite:   return "Composite";
	case DRM_MODE_CONNECTOR_SVIDEO:      return "SVIDEO";
	case DRM_MODE_CONNECTOR_LVDS:        return "LVDS";
	case DRM_MODE_CONNECTOR_Component:   return "Component";
	case DRM_MODE_CONNECTOR_9PinDIN:     return "DIN";
	case DRM_MODE_CONNECTOR_DisplayPort: return "DP";
	case DRM_MODE_CONNECTOR_HDMIA:       return "HDMI-A";
	case DRM_MODE_CONNECTOR_HDMIB:       return "HDMI-B";
	case DRM_MODE_CONNECTOR_TV:          return "TV";
	case DRM_MODE_CONNECTOR_eDP:         return "eDP";
	case DRM_MODE_CONNECTOR_VIRTUAL:     return "Virtual";
	case DRM_MODE_CONNECTOR_DSI:         return "DSI";
	default:                             return "Unknown";
	}
}

int drm_format_num_planes(uint32_t format) {
    switch (format) {
    case DRM_FORMAT_C8:
    case DRM_FORMAT_RGB332:
    case DRM_FORMAT_BGR233:
    case DRM_FORMAT_XRGB4444:
    case DRM_FORMAT_ARGB4444:
    case DRM_FORMAT_XRGB1555:
    case DRM_FORMAT_ARGB1555:
    case DRM_FORMAT_RGB565:
    case DRM_FORMAT_BGR565:
    case DRM_FORMAT_RGB888:
    case DRM_FORMAT_BGR888:
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_ARGB8888:
    case DRM_FORMAT_XBGR8888:
    case DRM_FORMAT_ABGR8888:
    case DRM_FORMAT_XRGB2101010:
    case DRM_FORMAT_ARGB2101010:
        return 1;
    
    case DRM_FORMAT_NV12:
    case DRM_FORMAT_NV21:
    case DRM_FORMAT_NV16:
    case DRM_FORMAT_NV61:
    case DRM_FORMAT_NV24:
    case DRM_FORMAT_NV42:
    case DRM_FORMAT_P010:
    case DRM_FORMAT_P012:
    case DRM_FORMAT_P016:
        return 2;

    case DRM_FORMAT_YUV410:
    case DRM_FORMAT_YVU410:
    case DRM_FORMAT_YUV411:
    case DRM_FORMAT_YVU411:
    case DRM_FORMAT_YUV420:
    case DRM_FORMAT_YVU420:
    case DRM_FORMAT_YUV422:
    case DRM_FORMAT_YVU422:
    case DRM_FORMAT_YUV444:
    case DRM_FORMAT_YVU444:
        return 3;

    default:
        return 0; 
    }
}

double drm_refresh_rate(drmModeModeInfo *mode) {
	int res = (mode->clock * 1000000LL / mode->htotal + mode->vtotal / 2) / mode->vtotal;

	if (mode->flags & DRM_MODE_FLAG_INTERLACE)
		res *= 2;

	if (mode->flags & DRM_MODE_FLAG_DBLSCAN)
		res /= 2;

	if (mode->vscan > 1)
		res /= mode->vscan;

	return (double)res / 1000.0f;
}

enum wl_shm_format_enum drm_fmt_to_wl_shm_fmt(uint32_t format) {
	switch (format) {
		case DRM_FORMAT_ARGB8888: return WL_SHM_FORMAT_ARGB8888;
		case DRM_FORMAT_XRGB8888: return WL_SHM_FORMAT_XRGB8888;
		default:				  return format;
	}
}

uint32_t wl_shm_fmt_to_drm_fmt(enum wl_shm_format_enum format) {
	switch (format) {
		case WL_SHM_FORMAT_ARGB8888: return DRM_FORMAT_ARGB8888;
		case WL_SHM_FORMAT_XRGB8888: return DRM_FORMAT_XRGB8888;
		default:				  return format;
	}
}

int drm_fmt_to_gl_fmt(uint32_t drm_format, int *internal_format,
                        int *format, int *type, int bgra_support) {
	GLenum ifmt, fmt, t;

	switch (drm_format) {
    case DRM_FORMAT_BGR888:   ifmt = GL_RGB;  fmt = GL_RGB;      t = GL_UNSIGNED_BYTE;           goto out;
    case DRM_FORMAT_RGB888:   ifmt = GL_RGB;  fmt = GL_RGB;      t = GL_UNSIGNED_BYTE;           goto out;
    case DRM_FORMAT_RGB565:   ifmt = GL_RGB;  fmt = GL_RGB;      t = GL_UNSIGNED_SHORT_5_6_5;    goto out;
    case DRM_FORMAT_BGR565:   ifmt = GL_RGB;  fmt = GL_RGB;      t = GL_UNSIGNED_SHORT_5_6_5;    goto out;

    case DRM_FORMAT_ABGR8888: ifmt = GL_RGBA; fmt = GL_RGBA;     t = GL_UNSIGNED_BYTE;           goto out;
    case DRM_FORMAT_XBGR8888: ifmt = GL_RGBA; fmt = GL_RGBA;     t = GL_UNSIGNED_BYTE;           goto out;
    case DRM_FORMAT_ABGR4444: ifmt = GL_RGBA; fmt = GL_RGBA;     t = GL_UNSIGNED_SHORT_4_4_4_4;  goto out;
    case DRM_FORMAT_ABGR1555: ifmt = GL_RGBA; fmt = GL_RGBA;     t = GL_UNSIGNED_SHORT_5_5_5_1;  goto out;

    case DRM_FORMAT_ARGB8888:
    case DRM_FORMAT_XRGB8888:
    case DRM_FORMAT_ARGB4444:
    case DRM_FORMAT_ARGB1555:
      if (!bgra_support) return -1;
      break;

    default: return -1;
	}

  switch (drm_format) {
    case DRM_FORMAT_ARGB8888: ifmt = GL_BGRA_EXT; fmt = GL_BGRA_EXT; t = GL_UNSIGNED_BYTE;           break;
    case DRM_FORMAT_XRGB8888: ifmt = GL_BGRA_EXT; fmt = GL_BGRA_EXT; t = GL_UNSIGNED_BYTE;           break;
    case DRM_FORMAT_ARGB4444: ifmt = GL_BGRA_EXT; fmt = GL_BGRA_EXT; t = GL_UNSIGNED_SHORT_4_4_4_4;  break;
    case DRM_FORMAT_ARGB1555: ifmt = GL_BGRA_EXT; fmt = GL_BGRA_EXT; t = GL_UNSIGNED_SHORT_5_5_5_1;  break;
  }

out:
	*internal_format = ifmt;
	*format = fmt;
	*type = t;
	return 0;
}
