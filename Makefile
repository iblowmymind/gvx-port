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
VFS_SRC := vfs/vfs.c vfs/vfs_index.c vfs/vfs_disk.c vfs/sha256.c vfs/sha1.c vfs/layout.c vfs/exec.c vfs/pidreg.c
VFS_HDR := vfs/vfs.h vfs/vfs_internal.h vfs/sha256.h vfs/layout.h vfs/exec.h vfs/pidreg.h
VFS_OBJ := $(VFS_SRC:%.c=$(OUT)/%.o)
LIBVFS  := $(OUT)/vfs/libgvxvfs.a

TESTS := $(OUT)/tests/test_harness $(OUT)/tests/test_nofile $(OUT)/tests/test_vfs $(OUT)/tests/test_exec \
         $(OUT)/tests/test_pidreg
PROGS := $(OUT)/bin/gvxidx $(OUT)/tests/vfs-fuzz

all: $(LIBVFS) $(PROGS)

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

$(OUT)/tests/test_pidreg: tests/unit/test_pidreg.c tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/vfs-fuzz: tests/vfs-fuzz/fuzz.c tests/unit/vfs_fixture.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

# make test runs a short fuzz in both case modes; make fuzz the long one (plan: 1e6 steps)
FUZZ_SHORT ?= 20000
FUZZ_STEPS ?= 1000000
fuzz: $(OUT)/tests/vfs-fuzz
	$< --steps $(FUZZ_STEPS) --seed 11 --casefold off
	$< --steps $(FUZZ_STEPS) --seed 12 --casefold on

$(OUT)/tests/test_nofile: tests/unit/test_nofile.c runtime/rt_nofile.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_harness: tests/unit/test_harness.c tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

test: $(TESTS) $(OUT)/tests/vfs-fuzz
	@set -e; for t in $(TESTS); do echo "== $$t"; $$t; done; \
	echo "== vfs-fuzz ($(FUZZ_SHORT) steps per case mode)"; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 1 --casefold off; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 2 --casefold on; \
	echo "== all unit tests passed"

clean:
	rm -rf $(OUT)

.PHONY: all test clean fuzz
