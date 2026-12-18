# FossDive -- pure C computer-control framework.
#
# Targets:
#   make            Build the release executable in build/release/fossdive
#   make debug      Build with debug symbols in build/debug/fossdive
#   make release    Build the optimised release executable
#   make test       Build tests and run them in a nested Xephyr display
#   make test-asan  Run the same tests with AddressSanitizer and UBSan
#   make install    Install fossdive and its cursor asset into $(DESTDIR)$(BINDIR) and $(DESTDIR)$(DATADIR)/fossdive
#   make uninstall  Remove the installed executable
#   make clean      Remove all build output

CC ?= cc
PKG_CONFIG ?= pkg-config
INSTALL ?= install

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
DESTDIR ?=

BUILD ?= release

PKGS := x11 xtst xrandr xext xcomposite json-c libpng libjpeg
PKG_CFLAGS := $(shell $(PKG_CONFIG) --cflags $(PKGS))
PKG_LIBS := $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

# Optional Xft support gives the permission dialog UTF-8 text and scalable fonts.
# Xft depends on fontconfig; the dialog calls FcFini() at exit.
XFT_CFLAGS := $(shell $(PKG_CONFIG) --cflags xft 2>/dev/null)
XFT_LIBS := $(shell $(PKG_CONFIG) --libs xft 2>/dev/null)
XFT_DEFINE :=
ifneq ($(strip $(XFT_LIBS)),)
PKG_CFLAGS += $(XFT_CFLAGS)
PKG_LIBS += $(XFT_LIBS) -lfontconfig
XFT_DEFINE := -DSD_HAVE_XFT
endif

# Optional native Wayland backend through xdg-desktop-portal (libdbus-1).
DBUS_CFLAGS := $(shell $(PKG_CONFIG) --cflags dbus-1 2>/dev/null)
DBUS_LIBS := $(shell $(PKG_CONFIG) --libs dbus-1 2>/dev/null)
WAYLAND_DEFINE :=
ifneq ($(strip $(DBUS_LIBS)),)
PKG_CFLAGS += $(DBUS_CFLAGS)
PKG_LIBS += $(DBUS_LIBS)
WAYLAND_DEFINE := -DSD_HAVE_WAYLAND
endif

BASE_CFLAGS := -std=c17 -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes \
	-Wmissing-prototypes -Wformat=2 -Wundef -Wpointer-arith -Wwrite-strings \
	-Wredundant-decls -Wold-style-definition -Werror
ALL_CPPFLAGS := $(CPPFLAGS) -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 $(XFT_DEFINE) $(WAYLAND_DEFINE) -Iinclude -Isrc

ifeq ($(BUILD),debug)
MODE_CFLAGS := -O0 -g3 -DDEBUG -fno-omit-frame-pointer
MODE_LDFLAGS :=
else ifeq ($(BUILD),asan)
MODE_CFLAGS := -O1 -g3 -DDEBUG -fno-omit-frame-pointer -fsanitize=address,undefined
MODE_LDFLAGS := -fsanitize=address,undefined
else ifeq ($(BUILD),release)
MODE_CFLAGS := -O2 -DNDEBUG -fno-common -ffile-prefix-map=$(CURDIR)=. \
	-fdebug-prefix-map=$(CURDIR)=. -frandom-seed=fossdive
MODE_LDFLAGS :=
else
$(error Unknown BUILD '$(BUILD)'. Use release, debug or asan.)
endif

ALL_CFLAGS := $(BASE_CFLAGS) $(MODE_CFLAGS) $(PKG_CFLAGS) $(ALL_CPPFLAGS)
ALL_LDFLAGS := $(MODE_LDFLAGS) $(LDFLAGS)
ALL_LDLIBS := $(PKG_LIBS) $(LDLIBS)

BUILD_DIR := build/$(BUILD)
OBJ_DIR := $(BUILD_DIR)/obj
BIN := $(BUILD_DIR)/fossdive

SRCS := $(sort $(shell find src -type f -name '*.c'))
LIB_SRCS := $(filter-out src/main.c,$(SRCS))
LIB_OBJS := $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LIB_SRCS))
MAIN_OBJ := $(OBJ_DIR)/main.o
BIN_OBJS := $(MAIN_OBJ) $(LIB_OBJS)

TEST_OBJ_DIR := $(BUILD_DIR)/test-obj
TEST_BIN_DIR := $(BUILD_DIR)/tests
TEST_UTIL_OBJ := $(TEST_OBJ_DIR)/test_util.o
TEST_NAMES := test_json test_cli test_screen test_mouse test_keyboard test_window test_session
TEST_BINS := $(addprefix $(TEST_BIN_DIR)/,$(TEST_NAMES))
RECEIVER_BIN := $(TEST_BIN_DIR)/receiver
TEST_OBJS := $(addprefix $(TEST_OBJ_DIR)/,$(addsuffix .o,$(TEST_NAMES))) \
	$(TEST_OBJ_DIR)/receiver.o

.PHONY: all release debug asan test test-run test-asan install uninstall clean

all: $(BIN)

release:
	@$(MAKE) --no-print-directory BUILD=release all

debug:
	@$(MAKE) --no-print-directory BUILD=debug all

asan:
	@$(MAKE) --no-print-directory BUILD=asan all

$(BIN): $(BIN_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(ALL_LDFLAGS) $(BIN_OBJS) $(ALL_LDLIBS) -o $@

$(OBJ_DIR)/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ALL_CFLAGS) -MMD -MP -c $< -o $@

$(TEST_OBJ_DIR)/%.o: tests/%.c
	@mkdir -p $(dir $@)
	$(CC) $(ALL_CFLAGS) -Itests -MMD -MP -c $< -o $@

$(TEST_BIN_DIR)/%: $(TEST_OBJ_DIR)/%.o $(TEST_UTIL_OBJ) $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(ALL_LDFLAGS) $^ $(ALL_LDLIBS) -o $@

$(RECEIVER_BIN): $(TEST_OBJ_DIR)/receiver.o
	@mkdir -p $(dir $@)
	$(CC) $(ALL_LDFLAGS) $^ $(ALL_LDLIBS) -o $@

test-run: $(BIN) $(TEST_BINS) $(RECEIVER_BIN)
	FOSSDIVE_BIN="$(abspath $(BIN))" \
	FOSSDIVE_RECEIVER="$(abspath $(RECEIVER_BIN))" \
	FOSSDIVE_TEST_BUILD="$(BUILD)" \
	sh tests/run_tests.sh $(abspath $(TEST_BINS))

test:
	@$(MAKE) --no-print-directory BUILD=debug test-run

test-asan:
	@$(MAKE) --no-print-directory BUILD=asan test-run

install: $(BIN)
	$(INSTALL) -d "$(DESTDIR)$(BINDIR)"
	$(INSTALL) -m 0755 "$(BIN)" "$(DESTDIR)$(BINDIR)/fossdive"
	$(INSTALL) -d "$(DESTDIR)$(DATADIR)/fossdive"
	$(INSTALL) -m 0644 "assets/cursor.png" "$(DESTDIR)$(DATADIR)/fossdive/cursor.png"

uninstall:
	rm -f "$(DESTDIR)$(BINDIR)/fossdive"
	rm -f "$(DESTDIR)$(DATADIR)/fossdive/cursor.png"

clean:
	rm -rf build

-include $(BIN_OBJS:.o=.d) $(TEST_OBJS:.o=.d)
