#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TEST_BUILD_DIR="$PROJECT_DIR/build/tests_embedded"
HOST_CC=${HOST_CC:-cc}

rm -rf "$TEST_BUILD_DIR"
mkdir -p "$TEST_BUILD_DIR"

# Compile object files with embedded and test backend defines
CFLAGS='-std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_EMBEDDED -DROUTER_AGENT_TEST_BACKEND -I'$PROJECT_DIR'/src/tools/common'

$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/common/tool_common.c -o $TEST_BUILD_DIR/tool_common.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/common/validator.c -o $TEST_BUILD_DIR/validator.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/traffic_stats.c -o $TEST_BUILD_DIR/traffic_stats.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/network_get.c -o $TEST_BUILD_DIR/network_get.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/network_list.c -o $TEST_BUILD_DIR/network_list.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/wifi_get.c -o $TEST_BUILD_DIR/wifi_get.o
$HOST_CC $CFLAGS -c $PROJECT_DIR/src/tools/route_info.c -o $TEST_BUILD_DIR/route_info.o

ar rcs $TEST_BUILD_DIR/librouter_tools.a $TEST_BUILD_DIR/*.o

# small test program that calls router_tool_network_get and prints result
cat > $TEST_BUILD_DIR/run_handlers.c <<'EOF'
#include <stdio.h>
#include <string.h>
#include "router_tool_api.h"
int main(void) {
    char out[8192];
    int r;
    r = router_tool_network_get("lan", out, sizeof(out));
    if (r != 0) {
        fprintf(stderr, "network_get handler returned error\n");
        return 2;
    }
    if (strstr(out, "\"status\":\"ok\"") == NULL) {
        fprintf(stderr, "network_get did not return ok: %s\n", out);
        return 3;
    }
    printf("OK: %s", out);
    return 0;
}
EOF

$HOST_CC -std=c11 -I$PROJECT_DIR/src/tools -I$TEST_BUILD_DIR -L$TEST_BUILD_DIR -Wl,-rpath,$TEST_BUILD_DIR -o $TEST_BUILD_DIR/run_handlers $TEST_BUILD_DIR/run_handlers.c $TEST_BUILD_DIR/librouter_tools.a

$TEST_BUILD_DIR/run_handlers

# Build a host-side MCP test binary for JSON-RPC dispatch checks.
# The production AArch64 artifact is not executed on the x86_64 host.
HOST_TEST_BUILD_DIR="$PROJECT_DIR/build/tests"
rm -rf "$HOST_TEST_BUILD_DIR"
mkdir -p "$HOST_TEST_BUILD_DIR"

# Check whether json-c development headers are available for the host compiler.
if ! printf '#include <json-c/json.h>\n' | "$HOST_CC" -x c - -c -o /tmp/json-c-check.o >/dev/null 2>&1; then
    echo "SKIP: host MCP dispatch test requires json-c development headers"
else
    HOST_CFLAGS='-std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_EMBEDDED -DROUTER_AGENT_TEST_BACKEND -I'$PROJECT_DIR'/src/tools/common'

    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/common/tool_common.c -o $HOST_TEST_BUILD_DIR/tool_common_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/common/validator.c -o $HOST_TEST_BUILD_DIR/validator_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/traffic_stats.c -o $HOST_TEST_BUILD_DIR/traffic_stats_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/network_get.c -o $HOST_TEST_BUILD_DIR/network_get_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/network_list.c -o $HOST_TEST_BUILD_DIR/network_list_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/wifi_get.c -o $HOST_TEST_BUILD_DIR/wifi_get_host.o
    $HOST_CC $HOST_CFLAGS -c $PROJECT_DIR/src/tools/route_info.c -o $HOST_TEST_BUILD_DIR/route_info_host.o
    ar rcs $HOST_TEST_BUILD_DIR/librouter_tools_host.a $HOST_TEST_BUILD_DIR/*_host.o

    $HOST_CC -std=c11 -O2 -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion -I$PROJECT_DIR/src/tools -I$PROJECT_DIR/src -DROUTER_AGENT_EMBEDDED -DROUTER_AGENT_TEST_BACKEND \
        $PROJECT_DIR/src/mcp_stdio_server.c $HOST_TEST_BUILD_DIR/librouter_tools_host.a -ljson-c \
        -o $HOST_TEST_BUILD_DIR/mcp_stdio_server_host

    printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}}' | $HOST_TEST_BUILD_DIR/mcp_stdio_server_host
    printf '%s\n' '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"network_get","arguments":{"interface":"lan"}}}' | $HOST_TEST_BUILD_DIR/mcp_stdio_server_host
fi

# Production artifact is cross-compiled for AArch64 and must only be inspected on the target host.
file $PROJECT_DIR/build/mcp_stdio_server

exit 0
