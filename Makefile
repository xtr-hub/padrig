CC ?= cc
AR ?= ar
INSTALL ?= install
VERSION := 0.2.0
PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
LIBDIR ?= $(PREFIX)/lib
INCLUDEDIR ?= $(PREFIX)/include
PKGCONFIGDIR ?= $(LIBDIR)/pkgconfig
UNAME_S := $(shell uname -s)

# Mandatory flags use override so a command-line CFLAGS/LDLIBS cannot drop them
# (which would lose -std=c99, the warning set, -fPIC, or the platform libs).
override CPPFLAGS += -Iinclude -DPADRIG_VERSION='"$(VERSION)"'
CFLAGS ?= -O2
override CFLAGS += -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -fPIC
LDLIBS ?=
override LDLIBS += -lm

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj
STATIC_LIB := $(BUILD_DIR)/libpadrig.a
PC_FILE := $(BUILD_DIR)/padrig.pc
EXEEXT :=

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

# MinGW toolchains report MINGW64_NT; Git's MSYS environment reports MSYS_NT.
ifneq (,$(or $(findstring MINGW,$(UNAME_S)),$(findstring MSYS,$(UNAME_S))))
  # MinGW: Winsock for udp/inject, winmm for playback pacing, SetupAPI for vigem.
  override LDLIBS += -lws2_32 -lwinmm -lsetupapi
  # wmain entry (UTF-8 argv) needs the unicode CRT startup; CLI only, not tests.
  CLI_LDFLAGS := -municode
  PKG_LIBS := -lws2_32 -lwinmm -lsetupapi -lm
  LIB_SRCS += src/backends/backend_vigem.c
  # MinGW ld appends .exe to extensionless outputs; name it so make sees the file.
  EXEEXT := .exe
  # Native Python/Node need Windows paths; MSYS only converts argv, not env.
  PADRIG_BIN_ABS := $(shell cygpath -m "$(CURDIR)")/$(BUILD_DIR)/padrig$(EXEEXT)
  OJD_PY_TEST :=
else
  override CFLAGS += -pthread
  override LDLIBS += -pthread
  CLI_LDFLAGS :=
  PADRIG_BIN_ABS := $(CURDIR)/$(BUILD_DIR)/padrig
  OJD_PY_TEST := tests/test_ojd_backend.py
  ifeq ($(UNAME_S),Darwin)
    override CFLAGS += -DPADRIG_WITH_IOHID=1 -fblocks
    override LDLIBS += -framework IOKit -framework CoreFoundation
    PKG_LIBS := -pthread -lm -framework IOKit -framework CoreFoundation
  else
    PKG_LIBS := -pthread -lm
  endif
endif

LIB_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
CLI_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(CLI_SRCS))
TEST_OBJS := $(patsubst tests/%.c,$(OBJ_DIR)/tests/%.o,$(TEST_SRCS))
CLI_BIN := $(BUILD_DIR)/padrig$(EXEEXT)
TEST_BIN := $(BUILD_DIR)/test_padrig$(EXEEXT)

# Rebuild objects when the Makefile changes (VERSION, flags); .d files track
# headers only. Delete partial targets on error so a failed compile cannot leave
# a truncated .o that looks up to date.
.DELETE_ON_ERROR:
# The objs:Makefile rule below must not become the default goal; bare `make`
# builds the CLI, library and pc file.
.DEFAULT_GOAL := all
$(LIB_OBJS) $(CLI_OBJS) $(TEST_OBJS): Makefile

.PHONY: all lib test test-install test-packages clean install uninstall FORCE

all: $(CLI_BIN) $(STATIC_LIB) $(PC_FILE)

lib: $(STATIC_LIB) $(PC_FILE)

$(CLI_BIN): $(CLI_OBJS) $(STATIC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) $(CLI_LDFLAGS) -o $@ $(CLI_OBJS) $(STATIC_LIB) $(LDLIBS)

# Link everything against the same static archive that `make install` ships.
$(STATIC_LIB): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	rm -f $@
	$(AR) rcs $@ $(LIB_OBJS)

$(TEST_BIN): $(TEST_OBJS) $(STATIC_LIB)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $(TEST_OBJS) $(STATIC_LIB) $(LDLIBS)

$(PC_FILE): packaging/padrig.pc.in Makefile FORCE
	@mkdir -p $(dir $@)
	sed -e 's|@PREFIX@|$(PREFIX)|g' -e 's|@LIBDIR@|$(LIBDIR)|g' \
		-e 's|@INCLUDEDIR@|$(INCLUDEDIR)|g' -e 's|@VERSION@|$(VERSION)|g' \
		-e 's|@LIBS@|$(PKG_LIBS)|g' $< > $@

FORCE:

$(OBJ_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(OBJ_DIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

test: $(CLI_BIN) $(TEST_BIN)
	./$(TEST_BIN)
	./$(CLI_BIN) validate --scenario examples/press_a.jsonl
	./$(CLI_BIN) play --scenario examples/press_a.jsonl --backend dump --quiet
	./$(CLI_BIN) validate --scenario examples/press_a.jsonl --remap 'A=B,B=A,LT=RT,RT=LT' --quiet
	./$(CLI_BIN) validate --scenario examples/press_a.jsonl --remap-file examples/switch_layout.remap --quiet
	./$(CLI_BIN) play --scenario examples/press_a.jsonl --backend jsonl --remap 'A=B,B=A' --quiet | grep -q '"buttons":8192'
	./$(CLI_BIN) play --scenario examples/press_a.jsonl --backend jsonl --remap-file examples/switch_layout.remap --quiet | grep -q '"buttons":8192'
	./$(CLI_BIN) expect --scenario examples/gate_matrix.jsonl --expected tests/golden/gate_matrix.wire.jsonl --quiet
	sh tests/test-cli-expect.sh ./$(CLI_BIN)
	sh tests/test-cli-remap.sh ./$(CLI_BIN)
	sh tests/test-cli-playback.sh ./$(CLI_BIN)
	./$(CLI_BIN) validate --scenario examples/synthetic_gates.jsonl
	./$(CLI_BIN) play --scenario examples/synthetic_gates.jsonl --backend jsonl --quiet > /dev/null
	@if command -v python3 >/dev/null 2>&1 && python3 -c 'pass' >/dev/null 2>&1; then \
		set -e; \
		python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check; \
		python3 tests/test_timeline_replay.py; \
		if [ -n "$(OJD_PY_TEST)" ]; then python3 $(OJD_PY_TEST) ./$(CLI_BIN); fi; \
	else \
		echo "test: python3 unavailable, skipping timeline tests and ojd endpoint tests"; \
	fi
	@if command -v python3 >/dev/null 2>&1 && python3 -c 'pass' >/dev/null 2>&1; then \
		PYTHONPATH=bindings/python PADRIG_BIN="$(PADRIG_BIN_ABS)" \
			python3 -m unittest discover -s bindings/python/tests -q; \
	else \
		echo "test: python3 unavailable, skipping Python binding tests"; \
	fi
	@if command -v node >/dev/null 2>&1; then \
		PADRIG_BIN="$(PADRIG_BIN_ABS)" \
			node --test bindings/node/test/*.test.js; \
	else \
		echo "test: node unavailable, skipping Node binding tests"; \
	fi

test-install:
	sh tests/test-install.sh

test-packages: all
	sh tests/test-packages.sh

install: all
	$(INSTALL) -d "$(DESTDIR)$(BINDIR)" "$(DESTDIR)$(LIBDIR)" \
		"$(DESTDIR)$(INCLUDEDIR)/padrig" "$(DESTDIR)$(PKGCONFIGDIR)"
	$(INSTALL) -m 0755 $(CLI_BIN) "$(DESTDIR)$(BINDIR)/padrig$(EXEEXT)"
	$(INSTALL) -m 0644 $(STATIC_LIB) "$(DESTDIR)$(LIBDIR)/libpadrig.a"
	$(INSTALL) -m 0644 include/padrig/*.h "$(DESTDIR)$(INCLUDEDIR)/padrig/"
	$(INSTALL) -m 0644 $(PC_FILE) "$(DESTDIR)$(PKGCONFIGDIR)/padrig.pc"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/padrig$(EXEEXT)"
	rm -f "$(DESTDIR)$(LIBDIR)/libpadrig.a"
	rm -f "$(DESTDIR)$(PKGCONFIGDIR)/padrig.pc"
	@for h in include/padrig/*.h; do \
		rm -f "$(DESTDIR)$(INCLUDEDIR)/padrig/$$(basename "$$h")"; \
	done

clean:
	rm -rf $(BUILD_DIR)

-include $(LIB_OBJS:.o=.d) $(CLI_OBJS:.o=.d) $(TEST_OBJS:.o=.d)
