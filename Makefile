CC ?= cc
PREFIX ?= /usr/local
UNAME_S := $(shell uname -s)

CPPFLAGS += -Iinclude
CFLAGS ?= -O2
CFLAGS += -std=c99 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -pthread
LDLIBS ?=
LDLIBS += -pthread

ifeq ($(UNAME_S),Darwin)
  CFLAGS += -DVPAD_WITH_IOHID=1 -fblocks
  LDLIBS += -framework IOKit -framework CoreFoundation
endif

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj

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
TEST_SRCS := tests/test_vpad.c

LIB_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
CLI_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(CLI_SRCS))
TEST_OBJS := $(patsubst tests/%.c,$(OBJ_DIR)/tests/%.o,$(TEST_SRCS))

.PHONY: all test clean install uninstall

all: $(BUILD_DIR)/vpad

$(BUILD_DIR)/vpad: $(LIB_OBJS) $(CLI_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/test_vpad: $(LIB_OBJS) $(TEST_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJ_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

$(OBJ_DIR)/tests/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c -o $@ $<

test: $(BUILD_DIR)/vpad $(BUILD_DIR)/test_vpad
	./$(BUILD_DIR)/test_vpad
	./$(BUILD_DIR)/vpad validate --scenario examples/press_a.jsonl
	./$(BUILD_DIR)/vpad play --scenario examples/press_a.jsonl --backend dump --quiet
	./$(BUILD_DIR)/vpad validate --scenario examples/press_a.jsonl --remap 'A=B,B=A,LT=RT,RT=LT' --quiet
	./$(BUILD_DIR)/vpad validate --scenario examples/press_a.jsonl --remap-file examples/switch_layout.remap --quiet
	./$(BUILD_DIR)/vpad play --scenario examples/press_a.jsonl --backend jsonl --remap 'A=B,B=A' --quiet | grep -q '"buttons":8192'
	./$(BUILD_DIR)/vpad play --scenario examples/press_a.jsonl --backend jsonl --remap-file examples/switch_layout.remap --quiet | grep -q '"buttons":8192'
	./$(BUILD_DIR)/vpad expect --scenario examples/gate_matrix.jsonl --expected tests/golden/gate_matrix.wire.jsonl --quiet
	sh tests/test_cli_expect.sh ./$(BUILD_DIR)/vpad
	sh tests/test_cli_remap.sh ./$(BUILD_DIR)/vpad
	sh tests/test_cli_playback.sh ./$(BUILD_DIR)/vpad
	./$(BUILD_DIR)/vpad validate --scenario examples/synthetic_gates.jsonl
	./$(BUILD_DIR)/vpad play --scenario examples/synthetic_gates.jsonl --backend jsonl --quiet > /dev/null
	@if command -v python3 >/dev/null 2>&1; then \
		python3 scripts/timeline_replay.py --scenario examples/synthetic_gates.jsonl --check; \
		python3 tests/test_ojd_backend.py ./build/vpad; \
	fi

install: $(BUILD_DIR)/vpad
	install -d $(DESTDIR)$(PREFIX)/bin
	install -m 0755 $(BUILD_DIR)/vpad $(DESTDIR)$(PREFIX)/bin/vpad

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/vpad

clean:
	rm -rf $(BUILD_DIR)

-include $(LIB_OBJS:.o=.d) $(CLI_OBJS:.o=.d) $(TEST_OBJS:.o=.d)
