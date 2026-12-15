PREFIX ?= /usr
DESTDIR ?=
#OPENWRT_STAGING_ROOT ?= /opt/intership/toolchains/staging_dir
OPENWRT_STAGING_ROOT ?= $(HOME)/Documents
OPENWRT_TARGET_DIR ?= $(OPENWRT_STAGING_ROOT)/target-aarch64_cortex-a53_musl
OPENWRT_TOOLCHAIN_DIR ?= $(OPENWRT_STAGING_ROOT)/toolchain-aarch64_cortex-a53_gcc-8.4.0_musl
OPENWRT_CROSS_PREFIX ?= $(OPENWRT_TOOLCHAIN_DIR)/bin/aarch64-openwrt-linux-musl-
CC ?= $(OPENWRT_CROSS_PREFIX)gcc
CPPFLAGS ?=
CFLAGS ?= -Os
LDFLAGS ?=
LDLIBS ?=
HOST_CC ?= cc

ifeq ($(origin CC),default)
CC := $(OPENWRT_CROSS_PREFIX)gcc
endif

export STAGING_DIR := $(OPENWRT_STAGING_ROOT)

SRC_DIR := src
TOOLS_DIR := $(SRC_DIR)/tools
COMMON_DIR := $(TOOLS_DIR)/common
ROLLBACK_DIR := $(TOOLS_DIR)/rollback
BUILD_DIR := build
INSTALL_DIR := $(DESTDIR)$(PREFIX)/libexec/router-agent

WARNINGS := -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion
HARDENING := -fstack-protector-strong -D_FORTIFY_SOURCE=2
ALL_CPPFLAGS := -isystem $(OPENWRT_TARGET_DIR)/usr/include $(CPPFLAGS)
ALL_CFLAGS := -std=c11 $(WARNINGS) $(HARDENING) $(CFLAGS)
ALL_LDFLAGS := -L$(OPENWRT_TARGET_DIR)/usr/lib -Wl,-rpath-link,$(OPENWRT_TARGET_DIR)/usr/lib $(LDFLAGS)
INCLUDES := -I$(TOOLS_DIR) -I$(COMMON_DIR) -I$(ROLLBACK_DIR)
UCI_LIBS := -luci
UBUS_LIBS := -lubus -lblobmsg_json -lubox
JSON_LIBS := -ljson-c

TOOL_NAMES := traffic_stats network_get network_list wifi_get route_info network_set_preview wifi_set
ROLLBACK_NAMES := rollback network_plan native_apply network_uci wifi_backend wifi_uci wifi_plan
COMMON_NAMES := tool_common validator log uc_conf_min
TOOL_OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(TOOL_NAMES)))
ROLLBACK_OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(ROLLBACK_NAMES)))
COMMON_OBJECTS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(COMMON_NAMES)))
LIB_OBJECTS := $(TOOL_OBJECTS) $(ROLLBACK_OBJECTS) $(COMMON_OBJECTS)

.PHONY: all clean test run-mcp install install-probe install-rollback-guard network-transaction-runner-aarch64

all: $(BUILD_DIR)/mcp_stdio_server $(BUILD_DIR)/runtime_probe $(BUILD_DIR)/rollback_guard

test: all
	HOST_CC="$(HOST_CC)" OPENWRT_TARGET_DIR="$(OPENWRT_TARGET_DIR)" sh tests/test_tools.sh

run-mcp: $(BUILD_DIR)/mcp_stdio_server
	./$<

clean:
	$(RM) -r $(BUILD_DIR)

install: all
	install -d "$(INSTALL_DIR)"
	install -m 0755 $(BUILD_DIR)/mcp_stdio_server $(BUILD_DIR)/runtime_probe "$(INSTALL_DIR)/"

install-probe: $(BUILD_DIR)/runtime_probe
	install -d "$(INSTALL_DIR)"
	install -m 0755 $< "$(INSTALL_DIR)/runtime_probe"

install-rollback-guard: $(BUILD_DIR)/rollback_guard
	install -d "$(INSTALL_DIR)" "$(DESTDIR)/etc/init.d"
	install -m 0755 $< "$(INSTALL_DIR)/rollback_guard"
	install -m 0755 files/init.d/router-agent-rollback-guard "$(DESTDIR)/etc/init.d/router-agent-rollback-guard"

network-transaction-runner-aarch64: $(BUILD_DIR)/network_transaction_runner

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/librouter_tools.a: $(LIB_OBJECTS)
	ar rcs $@ $^

$(BUILD_DIR)/mcp_stdio_server: $(SRC_DIR)/mcp_stdio_server.c $(BUILD_DIR)/librouter_tools.a
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) -DROUTER_AGENT_EMBEDDED $< \
		$(ALL_LDFLAGS) $(BUILD_DIR)/librouter_tools.a $(JSON_LIBS) $(UCI_LIBS) $(UBUS_LIBS) $(LDLIBS) -o $@

$(BUILD_DIR)/runtime_probe: $(TOOLS_DIR)/runtime_probe.c $(COMMON_DIR)/tool_common.c $(COMMON_DIR)/validator.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) $^ $(ALL_LDFLAGS) $(UBUS_LIBS) $(LDLIBS) -o $@

$(BUILD_DIR)/rollback_guard: $(TOOLS_DIR)/rollback_guard.c $(addprefix $(ROLLBACK_DIR)/,$(addsuffix .c,$(ROLLBACK_NAMES))) $(COMMON_DIR)/validator.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) $^ $(ALL_LDFLAGS) $(UBUS_LIBS) $(UCI_LIBS) $(LDLIBS) -o $@

$(BUILD_DIR)/network_transaction_runner: $(TOOLS_DIR)/network_transaction_runner.c $(addprefix $(ROLLBACK_DIR)/,$(addsuffix .c,$(ROLLBACK_NAMES))) $(COMMON_DIR)/validator.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) $^ $(ALL_LDFLAGS) $(UBUS_LIBS) $(UCI_LIBS) $(LDLIBS) -o $@

$(BUILD_DIR)/%.o: $(TOOLS_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) -DROUTER_AGENT_EMBEDDED -c $< -o $@

$(BUILD_DIR)/%.o: $(ROLLBACK_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) -DROUTER_AGENT_EMBEDDED -c $< -o $@

$(BUILD_DIR)/%.o: $(COMMON_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(ALL_CPPFLAGS) $(ALL_CFLAGS) $(INCLUDES) -DROUTER_AGENT_EMBEDDED -c $< -o $@
