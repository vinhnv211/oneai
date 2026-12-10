#!/bin/sh
set -eu

WD=$(cd "$(dirname "$0")" && pwd)
BUILD_DIR="$WD/../build"
mkdir -p "$BUILD_DIR"

TMPDIR=$(mktemp -d /tmp/rbtest.XXXXXXXX)
CONFIGDIR="$TMPDIR/config"
mkdir -p "$CONFIGDIR"
cleanup() { rm -rf "$TMPDIR"; }
trap cleanup EXIT HUP INT TERM

echo "Using temp state root: $TMPDIR"

HOST_CC=${HOST_CC:-cc}
CFLAGS="-std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion -fstack-protector-strong -D_FORTIFY_SOURCE=2"

"$HOST_CC" $CFLAGS -Isrc/tools -Isrc/tools/rollback -Isrc/tools/common -Itests \
    -DROUTER_AGENT_TEST_BACKEND \
    -DROUTER_AGENT_TEST_STATE_ROOT=\"$TMPDIR\" \
    -DROUTER_AGENT_TEST_CONFIG_ROOT=\"$CONFIGDIR\" \
    -o "$BUILD_DIR/test_network_set_preview_host" \
    tests/test_network_set_preview_host.c \
    src/tools/network_set_preview.c \
    src/tools/common/tool_common.c \
    src/tools/common/validator.c \
    src/tools/rollback/rollback.c \
    src/tools/rollback/network_plan.c

echo "Running host test binary..."
"$BUILD_DIR/test_network_set_preview_host"

"$HOST_CC" $CFLAGS -Isrc/tools -Isrc/tools/rollback -Isrc/tools/common -Itests \
    -DROUTER_AGENT_TEST_BACKEND \
    -DROUTER_AGENT_TEST_STATE_ROOT=\"$TMPDIR\" \
    -DROUTER_AGENT_TEST_CONFIG_ROOT=\"$CONFIGDIR\" \
    -o "$BUILD_DIR/test_network_set_apply_host" \
    tests/test_network_set_apply_host.c \
    src/tools/network_set_preview.c \
    src/tools/common/tool_common.c \
    src/tools/common/validator.c \
    src/tools/rollback/rollback.c \
    src/tools/rollback/network_plan.c

echo "Running apply host test binary..."
"$BUILD_DIR/test_network_set_apply_host"
