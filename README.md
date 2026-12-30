## About
**charm** - a wayland window manager + compositor from scratch (no libwayland; no wlroots)
dwm/dwl-like tiling: tags, layouts, borders, bar

## Written from scratch

### Wayland
- **Wayland server**: wire protocol, object/id management, client connections.
- **Protocol code generator** (`scripts/wayland_codegen.py`): wayland-scanner replacement.
- **Protocols** (`protocols/`): 
  - wayland (core)
  - xdg-shell
  - xdg-decoration-unstable-v1
  - xdg-output-unstable-v1
  - wlr-layer-shell-unstable-v1
  - linux-dmabuf-v1
  - linux-drm-syncobj-v1
  - wayland-drm
  - presentation-time
  - viewporter
  - fractional-scale-v1
  - cursor-shape-v1
  - pointer-constraints-unstable-v1
  - relative-pointer-unstable-v1
  - ext-data-control-v1
  - ext-image-capture-source-v1
  - ext-image-copy-capture-v1

### Compositor
- **Scene graph**: nodes for windows, rects, and layer surfaces.
- **Direct scanout**
- **Explicit sync**

### Output (DRM/KMS)
- Atomic modesetting, page flipping, double-buffered swapchain.
- Hardware cursor plane.
- DRM syncobj timelines, sync_file import/export for explicit and implicit sync.

### Renderer
- Backend-agnostic renderer interface. EGL/GLES2 backend (Vulkan backend in progress).
- dmabuf import, gbm buffer allocation

### Session / seat
- **lilac**: seat daemon and client. VT handling, DRM master handoff, device open/close and revoke. libseat is supported as an alternative backend

### Cursor
- XCursor theme loader and parser.

### Fonts
- fontconfig replacement: XML parser for fonts.conf, font lookup and matching (FreeType is used only for rasterizing).

## Preview
![preview1](screen.png)
![preview2](screen2.png)
