CC ?= cc
AR ?= ar
INSTALL ?= install
VERSION := 0.1.0
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
PKGCONFIGDIR ?= $(LIBDIR)/pkgconfig
UNAME_S := $(shell uname -s)

CPPFLAGS += -Iinclude
CFLAGS ?= -O2
CFLAGS += -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -pthread -fPIC
LDLIBS ?=
LDLIBS += -pthread -lm

ifeq ($(UNAME_S),Darwin)
  CFLAGS += -DPADRIG_WITH_IOHID=1 -fblocks
  LDLIBS += -framework IOKit -framework CoreFoundation
  PKG_LIBS := -pthread -lm -framework IOKit -framework CoreFoundation
else
  PKG_LIBS := -pthread -lm
endif

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
STATIC_LIB := $(BUILD_DIR)/libpadrig.a
PC_FILE := $(BUILD_DIR)/padrig.pc

LIB_SRCS := \
	src/core/gamepad.c \
	src/core/remap.c \
	src/core/scenario.c \
	src/backends/backend.c \
	src/backends/backend_null.c \
	src/backends/backend_dump.c \
	src/backends/backend_jsonl.c \
	src/backends/backend_udp.c \
	src/backends/backend_inject.c \
	src/backends/backend_ojd.c \
	src/backends/backend_iohid.c

CLI_SRCS := src/cli/main.c
TEST_SRCS := tests/test_padrig.c

LIB_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
CLI_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(CLI_SRCS))
TEST_OBJS := $(patsubst tests/%.c,$(OBJ_DIR)/tests/%.o,$(TEST_SRCS))

.PHONY: all lib test test-install test-packages clean install uninstall FORCE

all: $(BUILD_DIR)/padrig $(STATIC_LIB) $(PC_FILE)

lib: $(STATIC_LIB) $(PC_FILE)

$(BUILD_DIR)/padrig: $(CLI_OBJS) $(STATIC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $(CLI_OBJS) $(STATIC_LIB) $(LDLIBS)

# The CLI and every test link the same static archive, so `make install` ships
# one implementation of the core/backends plus a pkg-config file for consumers.
$(STATIC_LIB): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(LIB_OBJS)

$(BUILD_DIR)/test_padrig: $(TEST_OBJS) $(STATIC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $(TEST_OBJS) $(STATIC_LIB) $(LDLIBS)

$(PC_FILE): packaging/padrig.pc.in Makefile FORCE
	@mkdir -p $(dir $@)
	sed -e 's|@PREFIX@|$(PREFIX)|g' -e 's|@VERSION@|$(VERSION)|g' \
		-e 's|@LIBS@|$(PKG_LIBS)|g' $< > $@

FORCE:

$(OBJ_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(OBJ_DIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

test: $(BUILD_DIR)/padrig $(BUILD_DIR)/test_padrig
	./$(BUILD_DIR)/test_padrig
	./$(BUILD_DIR)/padrig validate --scenario examples/press_a.jsonl
	./$(BUILD_DIR)/padrig play --scenario examples/press_a.jsonl --backend dump --quiet
	./$(BUILD_DIR)/padrig validate --scenario examples/press_a.jsonl --remap 'A=B,B=A,LT=RT,RT=LT' --quiet
	./$(BUILD_DIR)/padrig validate --scenario examples/press_a.jsonl --remap-file examples/switch_layout.remap --quiet
	./$(BUILD_DIR)/padrig play --scenario examples/press_a.jsonl --backend jsonl --remap 'A=B,B=A' --quiet | grep -q '"buttons":8192'
	./$(BUILD_DIR)/padrig play --scenario examples/press_a.jsonl --backend jsonl --remap-file examples/switch_layout.remap --quiet | grep -q '"buttons":8192'
	./$(BUILD_DIR)/padrig expect --scenario examples/gate_matrix.jsonl --expected tests/golden/gate_matrix.wire.jsonl --quiet
	sh tests/test_cli_expect.sh ./$(BUILD_DIR)/padrig
	sh tests/test_cli_remap.sh ./$(BUILD_DIR)/padrig
	sh tests/test_cli_playback.sh ./$(BUILD_DIR)/padrig
	./$(BUILD_DIR)/padrig validate --scenario examples/synthetic_gates.jsonl
	./$(BUILD_DIR)/padrig play --scenario examples/synthetic_gates.jsonl --backend jsonl --quiet > /dev/null
	@if command -v python3 >/dev/null 2>&1; then \
		python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check; \
		python3 tests/test_ojd_backend.py ./build/padrig; \
	fi
	# The bindings are thin wrappers around the CLI; if Python or Node is not
	# installed on a dev box, the C/CLI tests above still stand on their own.
	@if command -v python3 >/dev/null 2>&1; then \
		PYTHONPATH=bindings/python PADRIG_BIN="$(CURDIR)/$(BUILD_DIR)/padrig" \
			python3 -m unittest discover -s bindings/python/tests -q; \
	fi
	@if command -v node >/dev/null 2>&1; then \
		PADRIG_BIN="$(CURDIR)/$(BUILD_DIR)/padrig" \
			node --test bindings/node/test/*.test.js; \
	fi

# These two checks install/package into throwaway directories; the normal
# build tree keeps its default PREFIX. Run them before cutting a release.
test-install:
	sh tests/test_install.sh

test-packages: all
	sh tests/test_packages.sh

install: all
	$(INSTALL) -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBDIR) \
		$(DESTDIR)$(INCLUDEDIR)/padrig $(DESTDIR)$(PKGCONFIGDIR)
	$(INSTALL) -m 0755 $(BUILD_DIR)/padrig $(DESTDIR)$(BINDIR)/padrig
	$(INSTALL) -m 0644 $(STATIC_LIB) $(DESTDIR)$(LIBDIR)/libpadrig.a
	$(INSTALL) -m 0644 include/padrig/*.h $(DESTDIR)$(INCLUDEDIR)/padrig/
	$(INSTALL) -m 0644 $(PC_FILE) $(DESTDIR)$(PKGCONFIGDIR)/padrig.pc

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/padrig
	rm -f $(DESTDIR)$(LIBDIR)/libpadrig.a
	rm -f $(DESTDIR)$(PKGCONFIGDIR)/padrig.pc
	@for h in include/padrig/*.h; do \
		rm -f "$(DESTDIR)$(INCLUDEDIR)/padrig/$$(basename "$$h")"; \
	done

clean:
	rm -rf $(BUILD_DIR)

-include $(LIB_OBJS:.o=.d) $(CLI_OBJS:.o=.d) $(TEST_OBJS:.o=.d)
