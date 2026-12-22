/*
 * syncobj-client: minimal wp_linux_drm_syncobj_v1 test client.
 *
 * Draws into GBM dmabufs with the CPU and drives acquire/release timeline
 * points by hand (drmSyncobjTimelineSignal / drmSyncobjTimelineWait), so no
 * GPU driver support (Mesa EGL/Vulkan WSI) is needed. Only the kernel DRM
 * driver must support timeline syncobjs.
 *
 * Usage: syncobj-client [-D /dev/dri/renderD128] [-n frames] [-d delay_ms] [-e error]
 *   -d N   signal the acquire point N ms AFTER the commit (wait-before-submit).
 *          0 (default) = signal before commit, like a normal driver.
 *   -e X   on frame 3 trigger a protocol error, X is one of:
 *          no-acquire, no-release, no-buffer, conflict, exists
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <drm_fourcc.h>
#include <gbm.h>
#include <wayland-client.h>
#include <xf86drm.h>

#include "linux-dmabuf-v1-client-protocol.h"
#include "linux-drm-syncobj-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define NBUF 2
#define W 256
#define H 256

struct buf {
  int idx;
  struct gbm_bo *bo;
  struct wl_buffer *wl;
  uint64_t release_pt;   /* release point to wait on before reuse, 0 = never used */
  double replaced_at;    /* when a newer commit replaced this buffer, 0 = still current */
};

static struct {
  struct wl_display *dpy;
  struct wl_compositor *comp;
  struct xdg_wm_base *wm;
  struct zwp_linux_dmabuf_v1 *dmabuf;
  struct wp_linux_drm_syncobj_manager_v1 *sync_mgr;

  struct wl_surface *surf;
  struct xdg_surface *xs;
  struct xdg_toplevel *top;
  struct wp_linux_drm_syncobj_surface_v1 *sync_surf;
  struct wp_linux_drm_syncobj_timeline_v1 *acq_tl, *rel_tl;

  int drm_fd;
  struct gbm_device *gbm;
  uint32_t acq_h, rel_h;
  uint64_t acq_pt, rel_pt;

  struct buf bufs[NBUF];
  struct buf *current;
  int configured, frame_done, closed;
} st;

static double now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

static int64_t deadline_ns(int ms) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec + (int64_t)ms * 1000000ll;
}

static void die(const char *msg) {
  fprintf(stderr, "fatal: %s (%s)\n", msg, strerror(errno));
  exit(1);
}

/* ---------------- wayland listeners ---------------- */

static void wm_ping(void *d, struct xdg_wm_base *wm, uint32_t serial) {
  xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = { .ping = wm_ping };

static void xs_configure(void *d, struct xdg_surface *xs, uint32_t serial) {
  xdg_surface_ack_configure(xs, serial);
  if (!st.configured) st.frame_done = 1; /* allow the first frame */
  st.configured = 1;
}
static const struct xdg_surface_listener xs_listener = { .configure = xs_configure };

static void top_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s) {}
static void top_close(void *d, struct xdg_toplevel *t) { st.closed = 1; }
static const struct xdg_toplevel_listener top_listener = {
  .configure = top_configure,
  .close = top_close,
};

static void buf_release(void *data, struct wl_buffer *wl) {
  struct buf *b = data;
  if (b->replaced_at)
    printf("    wl_buffer.release buf%d  %.2f ms after replace\n", b->idx, now_ms() - b->replaced_at);
  else
    printf("    wl_buffer.release buf%d  (while still current!)\n", b->idx);
}
static const struct wl_buffer_listener buf_listener = { .release = buf_release };

static void frame_done(void *data, struct wl_callback *cb, uint32_t t) {
  wl_callback_destroy(cb);
  st.frame_done = 1;
}
static const struct wl_callback_listener frame_listener = { .done = frame_done };

static void reg_global(void *d, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver) {
  if (!strcmp(iface, wl_compositor_interface.name))
    st.comp = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
  else if (!strcmp(iface, xdg_wm_base_interface.name))
    st.wm = wl_registry_bind(reg, name, &xdg_wm_base_interface, 1);
  else if (!strcmp(iface, zwp_linux_dmabuf_v1_interface.name))
    st.dmabuf = wl_registry_bind(reg, name, &zwp_linux_dmabuf_v1_interface, 3);
  else if (!strcmp(iface, wp_linux_drm_syncobj_manager_v1_interface.name))
    st.sync_mgr = wl_registry_bind(reg, name, &wp_linux_drm_syncobj_manager_v1_interface, 1);
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t name) {}
static const struct wl_registry_listener reg_listener = { reg_global, reg_remove };

/* ---------------- helpers ---------------- */

static struct wp_linux_drm_syncobj_timeline_v1 *make_timeline(uint32_t *handle) {
  int fd;
  if (drmSyncobjCreate(st.drm_fd, 0, handle)) die("drmSyncobjCreate");
  if (drmSyncobjHandleToFD(st.drm_fd, *handle, &fd)) die("drmSyncobjHandleToFD");
  struct wp_linux_drm_syncobj_timeline_v1 *tl =
    wp_linux_drm_syncobj_manager_v1_import_timeline(st.sync_mgr, fd);
  close(fd); /* libwayland dups fds at marshal time */
  return tl;
}

static void make_buffer(struct buf *b, int idx) {
  b->idx = idx;
  b->bo = gbm_bo_create(st.gbm, W, H, GBM_FORMAT_XRGB8888, GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
  if (!b->bo) die("gbm_bo_create");

  uint64_t mod = gbm_bo_get_modifier(b->bo);
  if (mod == DRM_FORMAT_MOD_INVALID) mod = DRM_FORMAT_MOD_LINEAR;

  int fd = gbm_bo_get_fd(b->bo);
  if (fd < 0) die("gbm_bo_get_fd");

  struct zwp_linux_buffer_params_v1 *p = zwp_linux_dmabuf_v1_create_params(st.dmabuf);
  zwp_linux_buffer_params_v1_add(p, fd, 0, gbm_bo_get_offset(b->bo, 0),
                                 gbm_bo_get_stride_for_plane(b->bo, 0), mod >> 32, mod & 0xffffffff);
  b->wl = zwp_linux_buffer_params_v1_create_immed(p, W, H, DRM_FORMAT_XRGB8888, 0);
  zwp_linux_buffer_params_v1_destroy(p);
  close(fd);

  wl_buffer_add_listener(b->wl, &buf_listener, b);
}

static void fill(struct buf *b, int frame) {
  uint32_t stride;
  void *map_data = NULL;
  uint32_t *px = gbm_bo_map(b->bo, 0, 0, W, H, GBM_BO_TRANSFER_WRITE, &stride, &map_data);
  if (!px) die("gbm_bo_map");

  /* moving vertical bar on a buffer-coloured background, easy to see stalls */
  uint32_t bg = b->idx ? 0xff203060 : 0xff602030;
  int bar = (frame * 4) % W;
  for (int y = 0; y < H; y++) {
    uint32_t *row = (uint32_t *)((char *)px + y * stride);
    for (int x = 0; x < W; x++)
      row[x] = (x >= bar && x < bar + 16) ? 0xffffffff : bg;
  }
  gbm_bo_unmap(b->bo, map_data);
}

/* wait until the compositor signalled b's release point; report the latency */
static int wait_release(struct buf *b) {
  if (!b->release_pt) return 0; /* never committed */

  uint64_t pt = b->release_pt;
  double t0 = now_ms();

  /* already signalled? (deadline in the past = just check) */
  if (!drmSyncobjTimelineWait(st.drm_fd, &st.rel_h, &pt, 1, 0,
                              DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL)) {
    printf("    release pt %lu (buf%d) already signalled, <= %.2f ms after replace\n",
           pt, b->idx, t0 - b->replaced_at);
    return 0;
  }

  /* WAIT_FOR_SUBMIT: also wait for the point to materialize, the compositor
   * may not have attached a fence yet */
  int ret = drmSyncobjTimelineWait(st.drm_fd, &st.rel_h, &pt, 1, deadline_ns(1000),
                                   DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL);
  double t1 = now_ms();
  if (ret) {
    printf("!!  release pt %lu (buf%d) NOT signalled 1 s after reuse request (%s)\n",
           pt, b->idx, strerror(-ret));
    return -1;
  }
  printf("    release pt %lu (buf%d) signalled %.2f ms after replace (blocked %.2f ms)\n",
         pt, b->idx, t1 - b->replaced_at, t1 - t0);
  return 0;
}

static void signal_acquire(uint64_t pt) {
  if (drmSyncobjTimelineSignal(st.drm_fd, &st.acq_h, &pt, 1)) die("drmSyncobjTimelineSignal");
}

static void set_points(uint64_t acq, uint64_t rel) {
  wp_linux_drm_syncobj_surface_v1_set_acquire_point(st.sync_surf, st.acq_tl, acq >> 32, acq & 0xffffffff);
  wp_linux_drm_syncobj_surface_v1_set_release_point(st.sync_surf, st.rel_tl, rel >> 32, rel & 0xffffffff);
}

/* returns 1 if an error case was sent instead of a normal frame */
static int send_error_case(const char *err) {
  uint64_t acq = ++st.acq_pt, rel = ++st.rel_pt;
  struct buf *b = st.current == &st.bufs[0] ? &st.bufs[1] : &st.bufs[0];

  printf(">>  sending error case '%s'\n", err);
  if (!strcmp(err, "no-acquire")) {
    wp_linux_drm_syncobj_surface_v1_set_release_point(st.sync_surf, st.rel_tl, rel >> 32, rel & 0xffffffff);
    wl_surface_attach(st.surf, b->wl, 0, 0);
  } else if (!strcmp(err, "no-release")) {
    wp_linux_drm_syncobj_surface_v1_set_acquire_point(st.sync_surf, st.acq_tl, acq >> 32, acq & 0xffffffff);
    wl_surface_attach(st.surf, b->wl, 0, 0);
  } else if (!strcmp(err, "no-buffer")) {
    set_points(acq, rel);
    wl_surface_attach(st.surf, NULL, 0, 0);
  } else if (!strcmp(err, "conflict")) {
    /* same timeline, release <= acquire */
    wp_linux_drm_syncobj_surface_v1_set_acquire_point(st.sync_surf, st.acq_tl, 0, 100);
    wp_linux_drm_syncobj_surface_v1_set_release_point(st.sync_surf, st.acq_tl, 0, 50);
    wl_surface_attach(st.surf, b->wl, 0, 0);
  } else if (!strcmp(err, "exists")) {
    wp_linux_drm_syncobj_manager_v1_get_surface(st.sync_mgr, st.surf);
  } else {
    fprintf(stderr, "unknown error case '%s'\n", err);
    exit(1);
  }
  wl_surface_commit(st.surf);
  if (wl_display_roundtrip(st.dpy) == -1) {
    printf("ok  compositor raised an error for '%s':\n    ", err);
    return 1;
  }
  printf("!!  compositor did NOT raise a protocol error for '%s'\n", err);
  return 1;
}

static int draw_frame(int frame, int delay_ms) {
  struct buf *b = &st.bufs[frame % NBUF];

  if (wait_release(b)) return -1;
  fill(b, frame);

  uint64_t acq = ++st.acq_pt, rel = ++st.rel_pt;
  set_points(acq, rel);

  if (delay_ms == 0) signal_acquire(acq); /* normal: content ready before commit */

  wl_surface_attach(st.surf, b->wl, 0, 0);
  wl_surface_damage_buffer(st.surf, 0, 0, W, H);
  wl_callback_add_listener(wl_surface_frame(st.surf), &frame_listener, NULL);
  wl_surface_commit(st.surf);
  double t = now_ms();

  if (st.current) st.current->replaced_at = t;
  b->replaced_at = 0;
  b->release_pt = rel;
  st.current = b;

  printf("frame %d: buf%d acquire=%lu release=%lu\n", frame, b->idx, acq, rel);

  if (wl_display_flush(st.dpy) < 0) return -1;

  if (delay_ms > 0) {
    /* wait-before-submit: compositor must keep showing the old buffer
     * (and must not sample this one) until we signal */
    usleep(delay_ms * 1000);
    signal_acquire(acq);
    printf("    acquire %lu signalled %d ms after commit\n", acq, delay_ms);
  }
  return 0;
}

static void report_wl_error(void) {
  int err = wl_display_get_error(st.dpy);
  if (err == EPROTO) {
    const struct wl_interface *iface = NULL;
    uint32_t id = 0;
    uint32_t code = wl_display_get_protocol_error(st.dpy, &iface, &id);
    printf("protocol error %u on %s#%u\n", code, iface ? iface->name : "?", id);
  } else {
    printf("display error: %s\n", strerror(err));
  }
}

int main(int argc, char **argv) {
  const char *dev = "/dev/dri/renderD128";
  const char *err_case = NULL;
  int nframes = 300, delay_ms = 0, opt;

  while ((opt = getopt(argc, argv, "D:n:d:e:")) != -1) {
    switch (opt) {
      case 'D': dev = optarg; break;
      case 'n': nframes = atoi(optarg); break;
      case 'd': delay_ms = atoi(optarg); break;
      case 'e': err_case = optarg; break;
      default:
        fprintf(stderr, "usage: %s [-D dev] [-n frames] [-d delay_ms] "
                        "[-e no-acquire|no-release|no-buffer|conflict|exists]\n", argv[0]);
        return 1;
    }
  }

  st.drm_fd = open(dev, O_RDWR | O_CLOEXEC);
  if (st.drm_fd < 0) die("open drm device");

  uint64_t cap = 0;
  if (drmGetCap(st.drm_fd, DRM_CAP_SYNCOBJ_TIMELINE, &cap) || !cap) {
    fprintf(stderr, "%s has no DRM_CAP_SYNCOBJ_TIMELINE\n", dev);
    return 1;
  }

  st.gbm = gbm_create_device(st.drm_fd);
  if (!st.gbm) die("gbm_create_device");

  st.dpy = wl_display_connect(NULL);
  if (!st.dpy) die("wl_display_connect");

  struct wl_registry *reg = wl_display_get_registry(st.dpy);
  wl_registry_add_listener(reg, &reg_listener, NULL);
  wl_display_roundtrip(st.dpy);

  if (!st.comp || !st.wm || !st.dmabuf) { fprintf(stderr, "missing core globals\n"); return 1; }
  if (!st.sync_mgr) { fprintf(stderr, "wp_linux_drm_syncobj_manager_v1 not advertised\n"); return 1; }

  xdg_wm_base_add_listener(st.wm, &wm_listener, NULL);

  st.surf = wl_compositor_create_surface(st.comp);
  st.sync_surf = wp_linux_drm_syncobj_manager_v1_get_surface(st.sync_mgr, st.surf);
  st.acq_tl = make_timeline(&st.acq_h);
  st.rel_tl = make_timeline(&st.rel_h);

  for (int i = 0; i < NBUF; i++) make_buffer(&st.bufs[i], i);

  st.xs = xdg_wm_base_get_xdg_surface(st.wm, st.surf);
  xdg_surface_add_listener(st.xs, &xs_listener, NULL);
  st.top = xdg_surface_get_toplevel(st.xs);
  xdg_toplevel_add_listener(st.top, &top_listener, NULL);
  xdg_toplevel_set_title(st.top, "syncobj-client");
  wl_surface_commit(st.surf); /* initial commit, no buffer */

  int frame = 0;
  while (!st.closed && frame < nframes) {
    while (!st.frame_done)
      if (wl_display_dispatch(st.dpy) == -1) goto error;
    st.frame_done = 0;

    if (err_case && frame == 3) {
      send_error_case(err_case);
      if (wl_display_get_error(st.dpy)) goto error;
      return 1;
    }

    if (draw_frame(frame++, delay_ms)) goto error;
  }

  /* collect the last releases */
  wl_display_roundtrip(st.dpy);
  printf("done, %d frames\n", frame);
  return 0;

error:
  if (wl_display_get_error(st.dpy)) report_wl_error();
  return 1;
}
