# Build và triển khai router agent

Tài liệu này hướng dẫn build agent C trên build server và cài các binary lên
board OpenWrt. Agent chạy trên router; build server chỉ dùng để cross-compile.

## Môi trường

- Build server: `inter01`.
- Thư mục dự án: `~/src/router-agent-build-server`.
- Đích build: OpenWrt `aarch64_cortex-a53`, dùng musl.
- Router chạy binary tại `/usr/libexec/router-agent/`.

OpenWrt SDK nằm trên build server. Các biến quan trọng trong Makefile là
`OPENWRT_STAGING_ROOT`, `OPENWRT_TARGET_DIR` và
`OPENWRT_TOOLCHAIN_DIR`. Không cần, và không nên, cài compiler lên router.

## Build

```sh
cd ~/src/router-agent-build-server
make clean
make
make test
file build/mcp_stdio_server build/rollback_guard build/runtime_probe
```

Ba file cuối phải là ELF AArch64/musl dành cho OpenWrt. Nếu `file` báo binary
của máy build thì không được cài nó lên router.

## Các file cài lên router

| File build | Đường dẫn trên router | Vai trò |
|---|---|---|
| `mcp_stdio_server` | `/usr/libexec/router-agent/mcp_stdio_server` | MCP server qua stdin/stdout |
| `runtime_probe` | `/usr/libexec/router-agent/runtime_probe` | Thu thập thông tin runtime, chỉ đọc |
| `rollback_guard` | `/usr/libexec/router-agent/rollback_guard` | Theo dõi và rollback giao dịch mạng chưa được xác nhận |

Init script duy nhất của rollback guard là:

```text
/etc/init.d/router-agent-rollback-guard
```

Script này chạy `rollback_guard` không có tham số. Không dùng hoặc tạo lại
script cũ gọi `rollback_guard --daemon`.

## Triển khai

Không ghi IP, mật khẩu hoặc private key vào repository. Đặt địa chỉ router chỉ
trong terminal đang dùng:

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
ssh "$ROUTER_DEST" 'mkdir -p /usr/libexec/router-agent'
scp -O -p build/mcp_stdio_server build/runtime_probe \
  "$ROUTER_DEST:/usr/libexec/router-agent/"
```

Khi cài mới rollback guard, copy init script và bật service:

```sh
scp -O -p files/init.d/router-agent-rollback-guard "$ROUTER_DEST:/tmp/"
scp -O -p build/rollback_guard "$ROUTER_DEST:/tmp/rollback_guard.new"
ssh "$ROUTER_DEST" '
  chmod 755 /tmp/router-agent-rollback-guard
  mv /tmp/router-agent-rollback-guard /etc/init.d/router-agent-rollback-guard
  chmod 755 /tmp/rollback_guard.new
  mv /tmp/rollback_guard.new /usr/libexec/router-agent/rollback_guard
  /etc/init.d/router-agent-rollback-guard enable
  /etc/init.d/router-agent-rollback-guard start
'
```

Khi cập nhật `rollback_guard`, phải dừng service trước; Linux không cho ghi đè
file executable đang chạy. Chỉ làm việc này khi không có giao dịch mạng chờ
health-confirm hoặc rollback:

```sh
ssh "$ROUTER_DEST" '/etc/init.d/router-agent-rollback-guard stop'
scp -O -p build/rollback_guard "$ROUTER_DEST:/tmp/rollback_guard.new"
ssh "$ROUTER_DEST" '
  chmod 755 /tmp/rollback_guard.new
  mv /tmp/rollback_guard.new /usr/libexec/router-agent/rollback_guard
  /etc/init.d/router-agent-rollback-guard start
  ps | grep "[r]ollback_guard"
'
```

## Cập nhật chỉ MCP server

Khi thay đổi chỉ nằm trong handler tool (ví dụ luồng preview/apply/health
confirm), chỉ cần cài lại `mcp_stdio_server`; không cần thay `runtime_probe`,
`rollback_guard` hoặc init script. Copy qua `/tmp` vì một số image OpenWrt
không có `sftp-server` hoặc lệnh `install`:

```sh
scp -O -p build/mcp_stdio_server "$ROUTER_DEST:/tmp/mcp_stdio_server.new"
ssh "$ROUTER_DEST" '
  chmod 755 /tmp/mcp_stdio_server.new
  mv /tmp/mcp_stdio_server.new /usr/libexec/router-agent/mcp_stdio_server
'
```

`mcp_stdio_server` được mở cho từng SSH exec, nên không cần restart service.
Không gọi tool trong lúc thay binary.

## Kiểm tra sau triển khai

```sh
ssh "$ROUTER_DEST" '
  ls -l /usr/libexec/router-agent
  ls -l /etc/init.d/router-agent-rollback-guard
  ps | grep "[r]ollback_guard"
'
```

Không copy toàn bộ source, OpenWrt SDK hoặc thư mục `build/` sang router. Chỉ
copy ba binary cần chạy và init script.
