# gvsh.mk - gvsh: dash, toybox's commands and the port's Solaris commands, one program whose
# file system calls go to the guest's view (vfs/redirect.h).  Included by packaging/Makefile.
#
# The vendored sources (gvsh/vendor, see the VENDOR files) are compiled as they are; what
# configure and toybox's kconfig would make is in gvsh/dash-config.h, gvsh/dash-builtins.def.in
# (cd is a special built-in, as in the Bourne shell) and gvsh/toybox-gen.
GVSH       := $(OUT)/bin/gvsh
GVSH_GEN   := $(OUT)/gvsh/gen
DASH_SRC   := gvsh/vendor/dash/src
DASH_C     := alias.c arith_yacc.c arith_yylex.c cd.c error.c eval.c exec.c expand.c histedit.c input.c jobs.c \
              mail.c main.c memalloc.c miscbltin.c mystring.c options.c parser.c redir.c show.c trap.c output.c \
              bltin/printf.c system.c bltin/test.c bltin/times.c var.c
DASH_GENC  := builtins.c init.c nodes.c signames.c syntax.c
DASH_OBJ   := $(DASH_C:%.c=$(OUT)/gvsh/dash/%.o) $(DASH_GENC:%.c=$(OUT)/gvsh/dash/gen/%.o)
DASH_FLAGS := -D_GNU_SOURCE -include vfs/redirect.h -include gvsh/dash-config.h -DBSD=1 -DSHELL -I$(GVSH_GEN) -I$(DASH_SRC) -Ivfs \
              -Dxwrite=gvsh_dash_xwrite -U_FORTIFY_SOURCE -w
TOYBOX_DIR := gvsh/vendor/toybox
TOYBOX_C   := main.c $(sort $(wildcard $(TOYBOX_DIR)/lib/*.c $(TOYBOX_DIR)/toys/*/*.c))
TOYBOX_C   := $(patsubst $(TOYBOX_DIR)/%,%,$(TOYBOX_C))
# a few vendored files take a path function's address; gvsh/patches/<file>.sed makes those
# calls direct (applied to a copy in $(OUT)/gvsh/patched; the build fails if one changes nothing)
TOYBOX_PATCHED := $(patsubst gvsh/patches/%.c.sed,%.c,$(sort $(wildcard gvsh/patches/toys/*/*.c.sed)))
TOYBOX_PLAIN := $(filter-out $(TOYBOX_PATCHED),$(TOYBOX_C))
TOYBOX_OBJ := $(TOYBOX_C:%.c=$(OUT)/gvsh/toybox/%.o)
TOYBOX_FLAGS := -include vfs/redirect.h -Igvsh/toybox-gen -I$(TOYBOX_DIR) -Ivfs -U_FORTIFY_SOURCE -funsigned-char \
              -fno-strict-aliasing -w
GVSH_OWN   := gvsh/gvsh.c gvsh/solaris.c gvsh/applets.c vfs/redirect.c
GVSH_HDR   := gvsh/gvsh.h gvsh/applets.h vfs/redirect.h

# dash's generators (built and run on the build machine)
GVSH_HELPERS := $(addprefix $(GVSH_GEN)/,mkinit mksyntax mknodes mksignames)
$(GVSH_HELPERS): $(GVSH_GEN)/%: $(DASH_SRC)/%.c
	@mkdir -p $(dir $@)
	$(CC) -DBSD=1 -DSHELL -include gvsh/dash-config.h -I$(GVSH_GEN) -I$(DASH_SRC) -O1 -w -o $@ $<
$(GVSH_GEN)/token.h: $(DASH_SRC)/mktokens
	@mkdir -p $(dir $@)
	cd $(GVSH_GEN) && sh $(CURDIR)/$<
$(GVSH_GEN)/mksyntax: $(GVSH_GEN)/token.h
$(GVSH_GEN)/builtins.def: gvsh/dash-builtins.def.in gvsh/dash-config.h
	@mkdir -p $(dir $@)
	$(CC) -E -P -x c -include gvsh/dash-config.h -o $@ $<
$(GVSH_GEN)/builtins.c: $(DASH_SRC)/mkbuiltins $(GVSH_GEN)/builtins.def
	cd $(GVSH_GEN) && TMPDIR=. sh $(CURDIR)/$(DASH_SRC)/mkbuiltins builtins.def
$(GVSH_GEN)/builtins.h: $(GVSH_GEN)/builtins.c
$(GVSH_GEN)/nodes.c: $(GVSH_GEN)/mknodes $(DASH_SRC)/nodetypes $(DASH_SRC)/nodes.c.pat
	cd $(GVSH_GEN) && ./mknodes $(CURDIR)/$(DASH_SRC)/nodetypes $(CURDIR)/$(DASH_SRC)/nodes.c.pat
$(GVSH_GEN)/nodes.h: $(GVSH_GEN)/nodes.c
$(GVSH_GEN)/syntax.c: $(GVSH_GEN)/mksyntax
	cd $(GVSH_GEN) && ./mksyntax
$(GVSH_GEN)/syntax.h: $(GVSH_GEN)/syntax.c
$(GVSH_GEN)/signames.c: $(GVSH_GEN)/mksignames
	cd $(GVSH_GEN) && ./mksignames
$(GVSH_GEN)/init.c: $(GVSH_GEN)/mkinit $(addprefix $(DASH_SRC)/,$(DASH_C))
	cd $(GVSH_GEN) && ./mkinit $(addprefix $(CURDIR)/$(DASH_SRC)/,$(DASH_C))
DASH_GENH  := $(GVSH_GEN)/token.h $(GVSH_GEN)/builtins.h $(GVSH_GEN)/nodes.h $(GVSH_GEN)/syntax.h

$(OUT)/gvsh/dash/%.o: $(DASH_SRC)/%.c $(DASH_GENH) gvsh/dash-config.h vfs/redirect.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(DASH_FLAGS) $(if $(filter main.c,$*.c),-Dmain=gvsh_dash_main) -c -o $@ $<
$(OUT)/gvsh/dash/gen/%.o: $(GVSH_GEN)/%.c $(DASH_GENH) gvsh/dash-config.h vfs/redirect.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(DASH_FLAGS) -c -o $@ $<

# (on macOS toybox's portability.c defines a mknodat of its own, which redirect.h would turn
# into a second gvx_r_mknodat: there it gets a name nothing calls)
TOYBOX_DEPS := $(wildcard $(TOYBOX_DIR)/lib/*.h) $(TOYBOX_DIR)/toys.h vfs/redirect.h $(wildcard gvsh/toybox-gen/generated/*.h)
$(TOYBOX_PLAIN:%.c=$(OUT)/gvsh/toybox/%.o): $(OUT)/gvsh/toybox/%.o: $(TOYBOX_DIR)/%.c $(TOYBOX_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(TOYBOX_FLAGS) $(if $(filter main.c,$*.c),-Dmain=gvsh_toybox_main) \
	    $(if $(filter lib/portability.c,$*.c),-Dgvx_r_mknodat=gvsh_toybox_own_mknodat) -c -o $@ $<
$(TOYBOX_PATCHED:%.c=$(OUT)/gvsh/patched/%.c): $(OUT)/gvsh/patched/%.c: $(TOYBOX_DIR)/%.c gvsh/patches/%.c.sed
	@mkdir -p $(dir $@)
	sed -f gvsh/patches/$*.c.sed $< > $@.tmp
	@if cmp -s $< $@.tmp; then echo "gvsh/patches/$*.c.sed changes nothing in $<" >&2; rm -f $@.tmp; exit 1; fi
	mv $@.tmp $@
$(TOYBOX_PATCHED:%.c=$(OUT)/gvsh/toybox/%.o): $(OUT)/gvsh/toybox/%.o: $(OUT)/gvsh/patched/%.c $(TOYBOX_DEPS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(TOYBOX_FLAGS) -c -o $@ $<

$(GVSH): $(GVSH_OWN) $(GVSH_HDR) $(DASH_OBJ) $(TOYBOX_OBJ) $(LIBVFS)
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) -Igvsh $(CFLAGS) $(WFLAGS) -o $@ $(GVSH_OWN) $(DASH_OBJ) $(TOYBOX_OBJ) $(LIBVFS) -lm

# every call of the vendored code that takes a path or runs a program goes to the view: none
# of the C library's own is referenced by their objects (tests/gvsh/check-redirect.sh)
GVSH_OBJS := $(DASH_OBJ) $(TOYBOX_OBJ)
