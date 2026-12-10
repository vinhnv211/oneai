# OpenWrt Router Agent

Router-side MCP agent and small C tools targeting OpenWrt 21.02-SNAPSHOT on
`mediatek/mt7987` (`aarch64_cortex-a53`). The mobile application is explicitly
outside this repository.

## Current implementation phase

The MCP server provides five read-only API handlers:

- `traffic_stats <interface>` using `/proc/net/dev`
- `network_get <interface>` using native `libuci`
- `network_list` using native `libuci`
- `wifi_get <section>` using native `libuci`, without exposing Wi-Fi secrets
- `route_info` using native `libubus`

It also provides a restricted `network.lan` transaction protocol:

- `network_set_preview` validates and diffs a static/DHCP change without
  modifying UCI.
- `network_set_apply` consumes the short-lived preview token after an explicit
  confirmation from the app UI.
- `network_set_health_confirm` accepts a separate short-lived health token
  only after the app reconnects and verifies the router. If this never arrives,
  the rollback guard restores the backup at its deadline.

The Flutter client keeps apply disabled until reconnect and health-confirm are
fully exercised end-to-end. The MCP runtime is the C `mcp_stdio_server`
included in this repository.

Phase 3.1 adds a read-only `runtime_probe` for collecting real-router dependency, UCI-file, ubus-signature, service-backend, and procd evidence. See `docs/runtime-capability.md` before running it.

## Build and test

```sh
make
make test
```

Build products are placed in `build/`. Clean them with:

```sh
make clean
```

Source code lives under `src/`; `build/` contains generated artifacts only:

```text
src/
├── mcp_stdio_server.c
└── tools/
    ├── common/
    ├── rollback/
    ├── router_tool_api.h
    └── *.c
```

The checked build server SDK is used by default:

```text
Target:       aarch64-openwrt-linux-musl / Cortex-A53 / musl
Compiler:     /opt/intership/toolchains/staging_dir/toolchain-aarch64_cortex-a53_gcc-8.4.0_musl/bin/aarch64-openwrt-linux-musl-gcc
Target SDK:   /opt/intership/toolchains/staging_dir/target-aarch64_cortex-a53_musl
```

Override `OPENWRT_STAGING_ROOT`, `OPENWRT_TARGET_DIR`, or `OPENWRT_TOOLCHAIN_DIR` when the SDK is relocated. Tests use `HOST_CC` because their fixture executables run on the build server; production binaries always use the target compiler unless `CC` is explicitly overridden.

Phase 2 policy is native `libuci` for network/Wi-Fi tools and native `libubus` for route information. CLI execution is not the normal backend. See `docs/security.md` and `docs/deployment.md`.

## Staged installation

```sh
make DESTDIR="$PWD/stage" install
scp -r stage/usr root@ROUTER:/
```

The current build installs `mcp_stdio_server` under
`/usr/libexec/router-agent/`. The read, preview, apply and health-confirm
handlers are linked into that server through `librouter_tools.a`; they are not
installed or launched as separate executables. See `docs/protocol.md` for their
schemas.

Install the independently supervised rollback guard and its procd init script
with `make DESTDIR="$PWD/stage" install-rollback-guard`.

## Android end-to-end MCP test

The Flutter client now starts `mcp_stdio_server` over the existing SSH
connection and translates its MCP responses into the app's tool contract. For
the build-server-to-board-to-Android test sequence, see
[`docs/mcp-board-test.md`](docs/mcp-board-test.md). The app exposes only the
five read tools and `network_set_preview` to the model; apply and health
confirmation remain app-internal.
