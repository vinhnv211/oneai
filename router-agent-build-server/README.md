# Router Agent cho OpenWrt

Đây là MCP agent chạy trên router OpenWrt và bộ công cụ C nhỏ gọn cho mục tiêu
`mediatek/mt7987` (`aarch64_cortex-a53`, musl). Ứng dụng Flutter/Android nằm
ngoài repository này.

## Chức năng hiện có

MCP server cung cấp năm API chỉ đọc:

- `traffic_stats <interface>`: đọc bộ đếm từ `/proc/net/dev`.
- `network_get <interface>`: đọc cấu hình qua `libuci`.
- `network_list`: liệt kê interface network qua `libuci`.
- `wifi_get <section>`: đọc trường Wi-Fi không chứa secret qua `libuci`.
- `route_info`: đọc route/interface runtime qua `libubus`.

Nó cũng có giao dịch giới hạn cho `network.lan`:

- `network_set_preview`: kiểm tra và tạo diff cho thay đổi static/DHCP, không
  sửa UCI.
- `network_set_apply`: dùng preview token sau khi người dùng xác nhận trong
  UI. Khi địa chỉ LAN đổi, response SSH của apply có thể bị mất.
- `network_set_health_confirm`: nhận health token riêng, đã trả cùng preview
  và chỉ hợp lệ sau khi apply arm giao dịch. Vì token đã có trước apply, app có
  thể reconnect/verify router dù response apply bị mất. Nếu không có
  health-confirm trước deadline, rollback guard phục hồi backup.

Flutter client chỉ bật apply sau khi luồng reconnect và health-confirm đã được
kiểm thử end-to-end. MCP runtime là C binary `mcp_stdio_server` trong repo này.

`runtime_probe` là tool chỉ đọc dùng để thu thập bằng chứng về dependency,
file UCI, chữ ký ubus, backend service và procd trên router thật. Xem
[`docs/runtime-capability.md`](docs/runtime-capability.md) trước khi dùng.

## Build và kiểm thử

```sh
make
make test
```

Artifact được tạo trong `build/`. Dọn artifact bằng:

```sh
make clean
```

Source nằm trong `src/`; `build/` chỉ chứa file sinh ra:

```text
src/
├── mcp_stdio_server.c
└── tools/
    ├── common/
    ├── rollback/
    ├── router_tool_api.h
    └── *.c
```

Mặc định project dùng OpenWrt SDK trên build server:

```text
Target:       aarch64-openwrt-linux-musl / Cortex-A53 / musl
Compiler:     /opt/intership/toolchains/staging_dir/toolchain-aarch64_cortex-a53_gcc-8.4.0_musl/bin/aarch64-openwrt-linux-musl-gcc
Target SDK:   /opt/intership/toolchains/staging_dir/target-aarch64_cortex-a53_musl
```

Có thể override `OPENWRT_STAGING_ROOT`, `OPENWRT_TARGET_DIR` hoặc
`OPENWRT_TOOLCHAIN_DIR` nếu SDK được chuyển chỗ. Test dùng `HOST_CC` vì fixture
chạy trên build server; binary production luôn dùng target compiler trừ khi
`CC` được override rõ ràng.

Policy hiện tại dùng `libuci` C gốc cho network/Wi-Fi và `libubus` C gốc cho
route/runtime; không dùng CLI làm backend thông thường. Xem
[`docs/security.md`](docs/security.md) và [`docs/deployment.md`](docs/deployment.md).

## Cài đặt staging

```sh
make DESTDIR="$PWD/stage" install
scp -O -r stage/usr root@ROUTER:/
```

Build hiện tại cài `mcp_stdio_server` tại `/usr/libexec/router-agent/`. Các
handler read, preview, apply và health-confirm được link vào binary đó qua
`librouter_tools.a`; chúng không phải executable riêng. Schema nằm trong
[`docs/protocol.md`](docs/protocol.md).

Cài rollback guard độc lập và init script procd bằng:

```sh
make DESTDIR="$PWD/stage" install-rollback-guard
```

## Kiểm thử Android end-to-end

Flutter client chạy `mcp_stdio_server` qua SSH exec đang có và chuyển MCP
response sang tool contract của app. Xem chuỗi build-server → board → Android
tại [`docs/mcp-board-test.md`](docs/mcp-board-test.md).

App chỉ expose năm tool đọc và `network_set_preview` cho model; apply và
health-confirm là API nội bộ của app.

Để xem chi tiết ánh xạ code, thời gian thực và recovery của luồng ghi, đọc
[`docs/write-tool-flow.md`](docs/write-tool-flow.md).
