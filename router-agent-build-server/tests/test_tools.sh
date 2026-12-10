#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
TEST_BUILD_DIR="$PROJECT_DIR/build/tests"
FIXTURE="$PROJECT_DIR/tests/fixtures/proc_net_dev.txt"
HOST_CC=${HOST_CC:-cc}
OPENWRT_TARGET_DIR=${OPENWRT_TARGET_DIR:-/opt/intership/toolchains/staging_dir/target-aarch64_cortex-a53_musl}
TARGET_LIB_DIR="$OPENWRT_TARGET_DIR/usr/lib"

mkdir -p "$TEST_BUILD_DIR"

for tool in traffic_stats network_get route_info wifi_get network_list network_set_preview network_set_apply network_set_health_confirm; do
    if ! grep -q "{\"$tool\"" "$PROJECT_DIR/src/mcp_stdio_server.c"; then
        echo "MCP server does not expose $tool" >&2
        exit 1
    fi
done
if ! grep -q 'health_token' "$PROJECT_DIR/src/mcp_stdio_server.c"; then
    echo "MCP server does not define health confirmation schema" >&2
    exit 1
fi
if grep -n -E '\b(fork|vfork|posix_spawn|execv|execve|popen|system)\s*\(' "$PROJECT_DIR/src/mcp_stdio_server.c"; then
    echo "MCP server contains a child-process execution path" >&2
    exit 1
fi
if ! grep -q 'router_tool_handler_t handler' "$PROJECT_DIR/src/mcp_stdio_server.c"; then
    echo "MCP tools are not dispatched through the handler registry" >&2
    exit 1
fi
if grep -q 'atomic_write_config\|config_root.*interface\|/etc/config/lan' "$PROJECT_DIR/src/tools/network_set_preview.c"; then
    echo "network mutation contains a direct per-interface file write path" >&2
    exit 1
fi

"$HOST_CC" -std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -DPROC_NET_DEV_PATH="\"$FIXTURE\"" \
    -I"$PROJECT_DIR/src/tools/common" \
    "$PROJECT_DIR/src/tools/traffic_stats.c" \
    "$PROJECT_DIR/src/tools/common/tool_common.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    -o "$TEST_BUILD_DIR/traffic_stats_fixture"

for tool in network_get wifi_get route_info network_list; do
    "$HOST_CC" -std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
        -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_TEST_BACKEND \
        -I"$PROJECT_DIR/src/tools/common" \
        "$PROJECT_DIR/src/tools/$tool.c" \
        "$PROJECT_DIR/src/tools/common/tool_common.c" \
        "$PROJECT_DIR/src/tools/common/validator.c" \
        -o "$TEST_BUILD_DIR/$tool"
done

RUNTIME_ROOT="$TEST_BUILD_DIR/runtime-root"
rm -rf "$RUNTIME_ROOT"
cp -R "$PROJECT_DIR/tests/fixtures/runtime-root" "$RUNTIME_ROOT"
mkdir -p "$RUNTIME_ROOT/lib" "$RUNTIME_ROOT/sbin" "$RUNTIME_ROOT/bin" "$RUNTIME_ROOT/etc/init.d"
cp "$TARGET_LIB_DIR"/libuci.so "$RUNTIME_ROOT/lib/libuci.so"
cp "$TARGET_LIB_DIR"/libubus.so.20210630 "$RUNTIME_ROOT/lib/libubus.so.20210630"
cp "$TARGET_LIB_DIR"/libubox.so.20210516 "$RUNTIME_ROOT/lib/libubox.so.20210516"
cp "$TARGET_LIB_DIR"/libblobmsg_json.so.20210516 "$RUNTIME_ROOT/lib/libblobmsg_json.so.20210516"

"$HOST_CC" -std=c11 -Os -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_TEST_BACKEND \
    -DPROBE_ROOT="\"$RUNTIME_ROOT\"" -I"$PROJECT_DIR/src/tools/common" \
    "$PROJECT_DIR/src/tools/runtime_probe.c" \
    "$PROJECT_DIR/src/tools/common/tool_common.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    -o "$TEST_BUILD_DIR/runtime_probe"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/mock_apply.c" \
    -o "$TEST_BUILD_DIR/test_rollback"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_plan_store.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/mock_apply.c" \
    -o "$TEST_BUILD_DIR/test_plan_store"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_guard_begin.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/mock_apply.c" \
    -o "$TEST_BUILD_DIR/test_guard_begin"

cp "$PROJECT_DIR/tests/fixtures/fake_wifi.sh" "$TEST_BUILD_DIR/fake_wifi"
chmod 0755 "$TEST_BUILD_DIR/fake_wifi"
"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -DRB_WIFI_BIN="\"$TEST_BUILD_DIR/fake_wifi\"" \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_wifi_reload.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_backend.c" \
    -o "$TEST_BUILD_DIR/test_wifi_reload"

mkdir -p "$TEST_BUILD_DIR/hostapd"
"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -DRB_HOSTAPD_CTRL_DIR="\"$TEST_BUILD_DIR/hostapd\"" \
    -DRB_WIFI_CLIENT_DIR="\"$TEST_BUILD_DIR\"" \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_wifi_backend.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_backend.c" \
    -o "$TEST_BUILD_DIR/test_wifi_backend"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_TEST_BACKEND \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_wifi_uci.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_uci.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_backend.c" \
    -o "$TEST_BUILD_DIR/test_wifi_uci"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_wifi_plan.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_plan.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_backend.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/mock_apply.c" \
    -o "$TEST_BUILD_DIR/test_wifi_plan"


WIFI_TEST_ROOT="$TEST_BUILD_DIR/wifi-set"
rm -rf "$WIFI_TEST_ROOT"
mkdir -p "$WIFI_TEST_ROOT/state" "$WIFI_TEST_ROOT/config"
"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_TEST_BACKEND \
    -DROUTER_AGENT_TEST_STATE_ROOT="\"$WIFI_TEST_ROOT/state\"" \
    -DROUTER_AGENT_TEST_CONFIG_ROOT="\"$WIFI_TEST_ROOT/config\"" \
    -I"$PROJECT_DIR/src/tools" -I"$PROJECT_DIR/src/tools/rollback" -I"$PROJECT_DIR/src/tools/common" \
    "$PROJECT_DIR/tests/test_wifi_set_host.c" \
    "$PROJECT_DIR/src/tools/wifi_set.c" \
    "$PROJECT_DIR/src/tools/common/tool_common.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_plan.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_uci.c" \
    "$PROJECT_DIR/src/tools/rollback/wifi_backend.c" \
    -o "$TEST_BUILD_DIR/test_wifi_set_host"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_guard_api.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    "$PROJECT_DIR/src/tools/rollback/mock_apply.c" \
    -o "$TEST_BUILD_DIR/test_guard_api"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_NATIVE_APPLY_TEST \
    -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_native_apply.c" \
    "$PROJECT_DIR/src/tools/rollback/native_apply.c" \
    -o "$TEST_BUILD_DIR/test_native_apply"

"$HOST_CC" -std=c11 -O0 -g -Wall -Wextra -Werror -Wformat=2 -Wshadow -Wconversion \
    -fstack-protector-strong -D_FORTIFY_SOURCE=2 -DROUTER_AGENT_RUNNER_NO_MAIN \
    -I"$PROJECT_DIR/src/tools" -I"$PROJECT_DIR/src/tools/rollback" \
    "$PROJECT_DIR/tests/test_network_transaction_runner_host.c" \
    "$PROJECT_DIR/src/tools/network_transaction_runner.c" \
    "$PROJECT_DIR/src/tools/rollback/rollback.c" \
    "$PROJECT_DIR/src/tools/rollback/network_plan.c" \
    "$PROJECT_DIR/src/tools/common/validator.c" \
    -o "$TEST_BUILD_DIR/test_network_transaction_runner"

assert_json() {
    python3 -c 'import json,sys; value=json.load(sys.stdin); assert value[sys.argv[1]] == sys.argv[2], value' "$1" "$2"
}

output=$($TEST_BUILD_DIR/traffic_stats_fixture br-lan)
printf '%s\n' "$output" | assert_json status ok
printf '%s\n' "$output" | python3 -c 'import json,sys; d=json.load(sys.stdin)["data"]; assert d["rx_bytes"] == 123456 and d["tx_packets"] == 210, d'

if output=$($TEST_BUILD_DIR/traffic_stats_fixture 'br-lan;reboot'); then
    echo "injection-shaped interface unexpectedly succeeded" >&2
    exit 1
fi
printf '%s\n' "$output" | assert_json status error

if output=$($TEST_BUILD_DIR/traffic_stats_fixture missing0); then
    echo "missing interface unexpectedly succeeded" >&2
    exit 1
fi
printf '%s\n' "$output" | python3 -c 'import json,sys; e=json.load(sys.stdin)["error"]; assert e["code"] == "interface_not_found", e'

if output=$($TEST_BUILD_DIR/traffic_stats_fixture); then
    echo "missing arguments unexpectedly succeeded" >&2
    exit 1
fi
printf '%s\n' "$output" | assert_json status error

output=$($TEST_BUILD_DIR/network_get lan)
printf '%s\n' "$output" | assert_json status ok
printf '%s\n' "$output" | python3 -c 'import json,sys; d=json.load(sys.stdin)["data"]; assert d["interface"] == "lan" and d["proto"] == "static", d'

output=$($TEST_BUILD_DIR/network_list)
printf '%s\n' "$output" | assert_json status ok
printf '%s\n' "$output" | python3 -c 'import json,sys; d=json.load(sys.stdin)["data"]; assert isinstance(d, list) and any(x.get("interface") == "lan" for x in d), d'

output=$($TEST_BUILD_DIR/wifi_get default_radio0)
printf '%s\n' "$output" | assert_json status ok
printf '%s\n' "$output" | python3 -c 'import json,sys; d=json.load(sys.stdin)["data"]; assert d["ssid"] == "Example WiFi"; assert "key" not in d and "password" not in d, d'

if grep -E 'COPY_WIFI\([^,]+,[[:space:]]*"(key|password|private_key|psk|credential|secret)"' "$PROJECT_DIR/src/tools/wifi_get.c"; then
    echo "wifi_get attempts to read a sensitive UCI option" >&2
    exit 1
fi

output=$($TEST_BUILD_DIR/route_info)
printf '%s\n' "$output" | assert_json status ok
printf '%s\n' "$output" | python3 -c 'import json,sys; d=json.load(sys.stdin)["data"]; assert isinstance(d["interface"], list), d'

expect_error() {
    executable=$1
    expected_code=$2
    shift 2
    if output=$("$executable" "$@"); then
        echo "$executable unexpectedly succeeded" >&2
        exit 1
    fi
    printf '%s\n' "$output" | python3 -c 'import json,sys; e=json.load(sys.stdin)["error"]; assert e["code"] == sys.argv[1], e' "$expected_code"
}

expect_error "$TEST_BUILD_DIR/network_list" invalid_arguments unexpected

oversized=$(printf '%070d' 0)
control_value=$(printf 'lan\001value')
for executable in "$TEST_BUILD_DIR/network_get" "$TEST_BUILD_DIR/wifi_get"; do
    expect_error "$executable" invalid_arguments
    expect_error "$executable" invalid_arguments valid extra
    case "$executable" in
        *network_get) validation_code=invalid_interface ;;
        *) validation_code=invalid_section ;;
    esac
    expect_error "$executable" "$validation_code" "$oversized"
    expect_error "$executable" "$validation_code" "$control_value"
    expect_error "$executable" "$validation_code" -danger
    expect_error "$executable" "$validation_code" 'lan;reboot'
    expect_error "$executable" "$validation_code" 'lan$(reboot)'
done

for rejected_argument in extra "$oversized" "$control_value" -danger 'lan;reboot' 'lan$(reboot)'; do
    expect_error "$TEST_BUILD_DIR/route_info" invalid_arguments "$rejected_argument"
done

fixture_hash_before=$(find "$RUNTIME_ROOT" -type f -exec sha256sum {} \; | sort | sha256sum)
output=$($TEST_BUILD_DIR/runtime_probe)
fixture_hash_after=$(find "$RUNTIME_ROOT" -type f -exec sha256sum {} \; | sort | sha256sum)
[ "$fixture_hash_before" = "$fixture_hash_after" ] || { echo "runtime_probe modified its inspection root" >&2; exit 1; }
printf '%s\n' "$output" | python3 -c '
import json, sys
d = json.load(sys.stdin)["data"]
assert d["system"]["openwrt_release_present"] is True
assert "21.02-test" in d["system"]["openwrt_release"]
assert {item["name"] for item in d["uci_configuration"] if item["present"]} == {"network", "wireless", "dhcp"}
assert all(item["present"] and item["elf"]["valid"] for item in d["libraries"])
assert any(item["name"] == "network" for item in d["ubus"]["objects"])
assert d["service_backends"]["commands_invoked"] is False
assert d["service_backends"]["procd_running"] is True
'
expect_error "$TEST_BUILD_DIR/runtime_probe" invalid_arguments extra

"$TEST_BUILD_DIR/test_rollback"
"$TEST_BUILD_DIR/test_guard_api"
"$TEST_BUILD_DIR/test_plan_store"
"$TEST_BUILD_DIR/test_guard_begin"
"$TEST_BUILD_DIR/test_wifi_reload"
"$TEST_BUILD_DIR/test_wifi_backend"
"$TEST_BUILD_DIR/test_wifi_uci"
"$TEST_BUILD_DIR/test_wifi_plan"
"$TEST_BUILD_DIR/test_wifi_set_host"
"$TEST_BUILD_DIR/test_native_apply"
"$TEST_BUILD_DIR/test_network_transaction_runner"

sh "$PROJECT_DIR/tests/run_test_network_set_preview_host.sh"



if grep -n -E '\b(uci_set|uci_delete|uci_save|uci_commit|uci_revert|ubus_invoke|system|popen|execv|execve|unlink|rename|mkdir|chmod|chown)\s*\(|O_(WRONLY|RDWR|CREAT|TRUNC|APPEND)' "$PROJECT_DIR/src/tools/runtime_probe.c"; then
    echo "runtime_probe contains a state-changing API" >&2
    exit 1
fi

if grep -R -n -E '\b(system|popen)\s*\(|sh[[:space:]]+-c|/bin/sh' "$PROJECT_DIR/src/tools"; then
    echo "forbidden process execution API found" >&2
    exit 1
fi

echo "Router-agent C tool and read-only probe tests passed"
