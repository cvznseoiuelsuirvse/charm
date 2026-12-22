PROTO   := ../../protocols
PROTOS  := xdg-shell linux-dmabuf-v1 linux-drm-syncobj-v1
HDRS    := $(PROTOS:%=%-client-protocol.h)
SRCS    := $(PROTOS:%=%-protocol.c)
PKGS    := wayland-client gbm libdrm

CFLAGS  += -O2 -g -Wall -I. $(shell pkg-config --cflags $(PKGS))
LDLIBS  += $(shell pkg-config --libs $(PKGS))

syncobj-client: syncobj-client.c $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $@ syncobj-client.c $(SRCS) $(LDLIBS)

%-client-protocol.h: $(PROTO)/%.xml
	wayland-scanner client-header $< $@

%-protocol.c: $(PROTO)/%.xml
	wayland-scanner private-code $< $@

clean:
	rm -f syncobj-client $(HDRS) $(SRCS)

.PHONY: clean
