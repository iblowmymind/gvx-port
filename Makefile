# Makefile - the port's own C components and their tests.
#
#   make            build the libraries and programs below into $(OUT)
#   make test       build and run every unit test (no Xerox media needed)
#   make clean
#
# build.sh drives the whole build (CDs, mock install, translation); this file covers what
# can be built and tested without the media.  Objects go to $(OUT) (under the ignored
# build/ directory), never next to the sources.
OUT     ?= build/make
CC      ?= cc
CFLAGS  ?= -O2 -g
WFLAGS  := -Wall -Wextra -Wno-unused-parameter
CPPFLAGS += -Itests/unit -Ivfs -D_GNU_SOURCE
UNAME_S := $(shell uname -s)

# libgvxvfs: the guest's view of the file system (vfs/vfs.h)
VFS_SRC := vfs/vfs.c vfs/vfs_index.c vfs/vfs_disk.c vfs/sha256.c vfs/sha1.c vfs/layout.c vfs/exec.c vfs/pidreg.c vfs/accounts.c vfs/attrs.c
VFS_HDR := vfs/vfs.h vfs/vfs_internal.h vfs/sha256.h vfs/layout.h vfs/exec.h vfs/pidreg.h vfs/accounts.h
VFS_OBJ := $(VFS_SRC:%.c=$(OUT)/%.o)
LIBVFS  := $(OUT)/vfs/libgvxvfs.a

# the shell bridge (bridge/gvxbridge.c): a shared library with its own position-independent
# copy of libgvxvfs; Linux (LD_PRELOAD)
BRIDGE  := $(OUT)/lib/gvxbridge.so
ifeq ($(UNAME_S),Darwin)
BRIDGE_LDFLAGS := -dynamiclib
else
BRIDGE_LDFLAGS := -shared -ldl
endif

TESTS := $(OUT)/tests/test_harness $(OUT)/tests/test_nofile $(OUT)/tests/test_vfs $(OUT)/tests/test_exec \
         $(OUT)/tests/test_pidreg $(OUT)/tests/test_bridge $(OUT)/tests/test_rtfs \
         $(OUT)/tests/test_attrs $(OUT)/tests/test_config $(OUT)/tests/test_shm $(OUT)/tests/test_applets $(OUT)/tests/test_gvsh
PROGS := $(OUT)/bin/gvxidx $(OUT)/tests/vfs-fuzz $(BRIDGE) $(OUT)/bin/gvxctl $(OUT)/bin/gvsh

# gvxctl: the session supervisor
GVXCTL_SRC := gvxctl/gvxctl.c gvxctl/config.c
GVXCTL_HDR := gvxctl/gvxctl.h

all: $(LIBVFS) $(PROGS)

include gvsh/gvsh.mk

$(BRIDGE): bridge/gvxbridge.c $(VFS_SRC) $(VFS_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -fPIC -fno-delete-null-pointer-checks -o $@ bridge/gvxbridge.c $(VFS_SRC) $(BRIDGE_LDFLAGS)

$(OUT)/vfs/%.o: vfs/%.c $(VFS_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -c -o $@ $<

$(LIBVFS): $(VFS_OBJ)
	rm -f $@
	$(AR) rcs $@ $^

$(OUT)/bin/gvxidx: vfs/gvxidx.c $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/test_vfs: tests/unit/test_vfs.c tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/test_exec: tests/unit/test_exec.c tests/unit/layout_fixture.h tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/bin/gvxctl: $(GVXCTL_SRC) $(GVXCTL_HDR) $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvxctl $(CFLAGS) $(WFLAGS) -o $@ $(GVXCTL_SRC) $(LIBVFS)

$(OUT)/tests/test_applets: tests/unit/test_applets.c gvsh/applets.c gvsh/applets.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvsh $(CFLAGS) $(WFLAGS) -o $@ $< gvsh/applets.c

$(OUT)/tests/test_config: tests/unit/test_config.c gvxctl/config.c $(GVXCTL_HDR) tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvxctl $(CFLAGS) $(WFLAGS) -o $@ $< gvxctl/config.c

$(OUT)/tests/test_attrs: tests/unit/test_attrs.c tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/test_pidreg: tests/unit/test_pidreg.c tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/test_bridge: tests/unit/test_bridge.c tests/unit/layout_fixture.h tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS) $(BRIDGE)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -DBRIDGE_SO='"$(BRIDGE)"' -o $@ $< $(LIBVFS)

$(OUT)/tests/test_gvsh: tests/unit/test_gvsh.c tests/unit/layout_fixture.h tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS) $(GVSH)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -DGVSH_BIN='"$(GVSH)"' -o $@ $< $(LIBVFS)

# the runtime's file layer, compiled alone with the few runtime symbols it uses stubbed
$(OUT)/tests/test_rtfs: tests/unit/test_rtfs.c runtime/rt_fs.c runtime/rt_fs.h runtime/host.h tests/unit/layout_fixture.h tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Iruntime $(CFLAGS) $(WFLAGS) -o $@ $< runtime/rt_fs.c $(LIBVFS)

# the runtime's shared memory, compiled alone over a small guest window
$(OUT)/tests/test_shm: tests/unit/test_shm.c runtime/rt_shm.c runtime/rt.h runtime/rt_fs.h runtime/host.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Iruntime $(CFLAGS) $(WFLAGS) -o $@ $< runtime/rt_shm.c

$(OUT)/tests/vfs-fuzz: tests/vfs-fuzz/fuzz.c tests/unit/vfs_fixture.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

# make test runs a short fuzz in both case modes; make fuzz the long one (plan: 1e6 steps)
FUZZ_SHORT ?= 20000
FUZZ_STEPS ?= 1000000
fuzz: $(OUT)/tests/vfs-fuzz
	$< --steps $(FUZZ_STEPS) --seed 11 --casefold off
	$< --steps $(FUZZ_STEPS) --seed 12 --casefold on

# the whole tree compared after every step (slow: FUZZ_EVERY_STEPS steps per case mode)
FUZZ_EVERY_STEPS ?= 20000
fuzz-every: $(OUT)/tests/vfs-fuzz
	$< --steps $(FUZZ_EVERY_STEPS) --seed 21 --casefold off --every 1
	$< --steps $(FUZZ_EVERY_STEPS) --seed 22 --casefold on --every 1

$(OUT)/tests/test_nofile: tests/unit/test_nofile.c runtime/rt_nofile.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_harness: tests/unit/test_harness.c tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

test: $(TESTS) $(OUT)/tests/vfs-fuzz $(GVSH)
	@set -e; for t in $(TESTS); do echo "== $$t"; $$t; done; \
	echo "== environment variables"; sh tests/check-env.sh; \
	echo "== gvsh: vendored sources"; sh tests/gvsh/check-vendor.sh gvsh/vendor/dash gvsh/vendor/toybox; \
	echo "== gvsh: redirections"; sh tests/gvsh/check-redirect.sh vfs/redirect.h $(GVSH_OBJS); \
	echo "== vfs-fuzz ($(FUZZ_SHORT) steps per case mode)"; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 1 --casefold off; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 2 --casefold on; \
	echo "== all unit tests passed"

clean:
	rm -rf $(OUT)

.PHONY: all test clean fuzz fuzz-every
