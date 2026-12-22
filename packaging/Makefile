# Makefile - the port's own C components and their tests.
#
# Run from the repository's root (the paths below are relative to it):
#
#   make -f packaging/Makefile          build the libraries and programs below into $(OUT)
#   make -f packaging/Makefile test     build and run every unit test (no Xerox media needed)
#   make -f packaging/Makefile clean
#
# build.sh drives the whole build (CDs, mock install, translation) and is what builds
# GlobalView; this file covers what can be built and tested without the media.  Objects go to $(OUT) (under the ignored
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

TESTS := $(OUT)/tests/test_harness $(OUT)/tests/test_nofile $(OUT)/tests/test_stdout $(OUT)/tests/test_expose $(OUT)/tests/test_resize $(OUT)/tests/test_vfs $(OUT)/tests/test_exec \
         $(OUT)/tests/test_pidreg $(OUT)/tests/test_rtfs \
         $(OUT)/tests/test_attrs $(OUT)/tests/test_config $(OUT)/tests/test_shm $(OUT)/tests/test_applets $(OUT)/tests/test_gvsh $(OUT)/tests/test_nethub \
         $(OUT)/tests/test_gvxtranslate $(OUT)/tests/test_printd $(OUT)/tests/test_keyboard $(OUT)/tests/test_release $(OUT)/tests/test_x8proxy
PROGS := $(OUT)/bin/gvxidx $(OUT)/tests/vfs-fuzz $(OUT)/bin/gvxctl $(OUT)/bin/gvsh $(OUT)/bin/nethub $(OUT)/bin/gvxtranslate \
         $(OUT)/bin/gvxprintd $(OUT)/bin/x8proxy

# gvxctl: the session supervisor
GVXCTL_SRC := gvxctl/gvxctl.c gvxctl/config.c gvxctl/keyboard.c gvxctl/release.c
GVXCTL_HDR := gvxctl/gvxctl.h gvxctl/xkbtables.h nethub/probe.h

all: $(LIBVFS) $(PROGS)

include gvsh/gvsh.mk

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

$(OUT)/tests/test_keyboard: tests/unit/test_keyboard.c gvxctl/keyboard.c $(GVXCTL_HDR) tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvxctl $(CFLAGS) $(WFLAGS) -o $@ $< gvxctl/keyboard.c

$(OUT)/tests/test_release: tests/unit/test_release.c gvxctl/release.c gvxctl/config.c $(GVXCTL_HDR) tests/unit/harness.h $(LIBVFS) $(OUT)/bin/gvxidx
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvxctl $(CFLAGS) $(WFLAGS) -DGVXIDX_BIN='"$(OUT)/bin/gvxidx"' -o $@ $< gvxctl/release.c gvxctl/config.c $(LIBVFS)

$(OUT)/tests/test_attrs: tests/unit/test_attrs.c tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

$(OUT)/tests/test_pidreg: tests/unit/test_pidreg.c tests/unit/harness.h $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $< $(LIBVFS)

# gvxtranslate: the SPARC to native translator (the build's, and the run-time fallback);
# GVXT_ID names the translator's version in the stamps of generated code
GVXT_SRC := translator/gvxtranslate.c translator/sparc2c.c vfs/sha1.c
GVXT_HDR := translator/sparc2c.h
GVXT_ID  := $(shell cat translator/sparc2c.c translator/sparc2c.h | cksum | cut -d' ' -f1)
$(OUT)/bin/gvxtranslate: $(GVXT_SRC) $(GVXT_HDR) vfs/exec.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Itranslator $(CFLAGS) $(WFLAGS) -DGVXT_ID='"$(GVXT_ID)"' -o $@ $(GVXT_SRC)

$(OUT)/tests/test_gvxtranslate: tests/unit/test_gvxtranslate.c translator/sparc2c.c $(GVXT_HDR) tests/unit/harness.h $(OUT)/bin/gvxtranslate
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Itranslator $(CFLAGS) $(WFLAGS) -DGVXTRANSLATE_BIN='"$(OUT)/bin/gvxtranslate"' -o $@ $< translator/sparc2c.c

# gvxprintd: the virtual LaserJet (PCL to PDF) and UNIX Printing's lp
PRINTD_SRC := printd/gvxprintd.c printd/pcl.c printd/psfont.c
PRINTD_HDR := printd/pcl.h printd/psfont.h
$(OUT)/bin/gvxprintd: $(PRINTD_SRC) $(PRINTD_HDR) $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Iprintd $(CFLAGS) $(WFLAGS) -o $@ $(PRINTD_SRC) $(LIBVFS) -lpthread -lm

$(OUT)/tests/test_printd: tests/unit/test_printd.c printd/pcl.c printd/psfont.c $(PRINTD_HDR) tests/unit/harness.h $(OUT)/bin/gvxprintd
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Iprintd $(CFLAGS) $(WFLAGS) -DGVXPRINTD_BIN='"$(OUT)/bin/gvxprintd"' -o $@ $< printd/pcl.c printd/psfont.c -lm

# x8proxy: the 8-bit display (its test needs an Xvfb, and is skipped without one)
$(OUT)/bin/x8proxy: x8proxy/x8proxy.c $(OUT)/bin/gvxtranslate
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WFLAGS) -o $@ $< $$($(OUT)/bin/gvxtranslate flags x11) $$($(OUT)/bin/gvxtranslate flags xau)

$(OUT)/tests/test_x8proxy: tests/unit/test_x8proxy.c tests/unit/harness.h $(OUT)/bin/x8proxy
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -DX8PROXY_BIN='"$(OUT)/bin/x8proxy"' -o $@ $< $$($(OUT)/bin/gvxtranslate flags x11)

# nethub: the virtual Ethernet segment between installs
$(OUT)/bin/nethub: nethub/nethub.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_nethub: tests/unit/test_nethub.c tests/unit/harness.h nethub/probe.h xnskernel/nethub_frame.h $(OUT)/bin/nethub
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -DNETHUB_BIN='"$(OUT)/bin/nethub"' -o $@ $<

$(OUT)/tests/test_gvsh: tests/unit/test_gvsh.c tests/unit/layout_fixture.h tests/unit/vfs_fixture.h tests/unit/harness.h $(LIBVFS) $(GVSH)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -DGVSH_BIN='"$(GVSH)"' -DLF_GVSH='"$(GVSH)"' -o $@ $< $(LIBVFS)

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

# the test target runs a short fuzz in both case modes; fuzz the long one (plan: 1e6 steps)
FUZZ_SHORT ?= 20000
FUZZ_STEPS ?= 1000000
fuzz: $(OUT)/tests/vfs-fuzz
	@mkdir -p $(TEST_TMP)
	TMPDIR=$(TEST_TMP) $< --steps $(FUZZ_STEPS) --seed 11 --casefold off
	TMPDIR=$(TEST_TMP) $< --steps $(FUZZ_STEPS) --seed 12 --casefold on

# the whole tree compared after every step (slow: FUZZ_EVERY_STEPS steps per case mode)
FUZZ_EVERY_STEPS ?= 20000
fuzz-every: $(OUT)/tests/vfs-fuzz
	@mkdir -p $(TEST_TMP)
	TMPDIR=$(TEST_TMP) $< --steps $(FUZZ_EVERY_STEPS) --seed 21 --casefold off --every 1
	TMPDIR=$(TEST_TMP) $< --steps $(FUZZ_EVERY_STEPS) --seed 22 --casefold on --every 1

$(OUT)/tests/test_nofile: tests/unit/test_nofile.c runtime/rt_nofile.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_expose: tests/unit/test_expose.c runtime/rt_expose.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_resize: tests/unit/test_resize.c runtime/rt_resize.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_stdout: tests/unit/test_stdout.c runtime/rt_stdout.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_harness: tests/unit/test_harness.c tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

# the tests' scratch directories: under $(OUT)/tmp, never the host's /tmp (a test that fails
# may leave its directory there to be looked at; the next run starts afresh)
TEST_TMP := $(abspath $(OUT))/tmp

test: $(TESTS) $(OUT)/tests/vfs-fuzz $(GVSH)
	@rm -rf $(TEST_TMP); mkdir -p $(TEST_TMP)
	@export TMPDIR=$(TEST_TMP); bad=; for t in $(TESTS); do echo "== $$t"; $$t || bad="$$bad $$t"; done; \
	[ -z "$$bad" ] || { echo "== FAILED:$$bad"; exit 1; }; set -e; \
	echo "== environment variables"; sh tests/check-env.sh; \
	echo "== repository checks"; sh tests/check-repo.sh; \
	echo "== gvsh: vendored sources"; sh tests/gvsh/check-vendor.sh gvsh/vendor/dash gvsh/vendor/toybox; \
	echo "== gvsh: redirections"; sh tests/gvsh/check-redirect.sh vfs/redirect.h $(GVSH_OBJS); \
	echo "== vfs-fuzz ($(FUZZ_SHORT) steps per case mode)"; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 1 --casefold off; \
	$(OUT)/tests/vfs-fuzz --steps $(FUZZ_SHORT) --seed 2 --casefold on; \
	rm -rf $(TEST_TMP); echo "== all unit tests passed"

clean:
	rm -rf $(OUT)

.PHONY: all test clean fuzz fuzz-every
