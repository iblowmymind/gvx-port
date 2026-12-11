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
CPPFLAGS += -Itests/unit
UNAME_S := $(shell uname -s)

TESTS := $(OUT)/tests/test_harness $(OUT)/tests/test_nofile

all:

$(OUT)/tests/test_nofile: tests/unit/test_nofile.c runtime/rt_nofile.h tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

$(OUT)/tests/test_harness: tests/unit/test_harness.c tests/unit/harness.h
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(WFLAGS) -o $@ $<

test: $(TESTS)
	@set -e; for t in $(TESTS); do echo "== $$t"; $$t; done; echo "== all unit tests passed"

clean:
	rm -rf $(OUT)

.PHONY: all test clean
