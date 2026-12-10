# Kiểm thử MCP từ Android tới board OpenWrt
Tài liệu này kiểm tra luồng thực tế:
Flutter/Android → SSH stdio → mcp_stdio_server → C tool → libuci/libubus

Smoke test trong tài liệu này chỉ gọi các tool read_only: `traffic_stats`,
`network_get`, `network_list`, `route_info`, và `wifi_get`. Agent cũng có các
tool thay đổi mạng được bảo vệ, nhưng không gọi `network_set_preview`,
`network_set_apply`, hoặc `network_set_health_confirm` trong bài kiểm thử này.

## 1. Build trên inter01

Đăng nhập user `inter01`, rồi vào thư mục agent trên build server. Dùng SDK
OpenWrt đã cấu hình cho board:

```sh
cd ~/src/router-agent-build-server
make clean
make
make test
file build/mcp_stdio_server build/rollback_guard build/runtime_probe
```

Kết quả phải là ELF AArch64/musl dành cho OpenWrt, không phải executable của
build server.

## 2. Chép binary lên board

Đặt địa chỉ board chỉ trong shell tương tác; không ghi địa chỉ, mật khẩu, hay
private key vào repository.

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
ssh "$ROUTER_DEST" 'mkdir -p /usr/libexec/router-agent'
scp -p \
  build/mcp_stdio_server \
  build/runtime_probe \
  "$ROUTER_DEST:/usr/libexec/router-agent/"
ssh "$ROUTER_DEST" 'ls -l /usr/libexec/router-agent'
```

Năm read tool được liên kết trong `mcp_stdio_server` dưới dạng API handler,
không tồn tại dưới dạng process riêng.

## 3. Cập nhật rollback guard

`rollback_guard` là một process đang chạy, nên không thể ghi đè binary khi
service đang hoạt động. Chỉ làm bước này khi router không có thay đổi mạng chờ
health-confirm hoặc rollback.

Trên board chỉ dùng một init script:

```text
/etc/init.d/router-agent-rollback-guard
```

Đừng dùng `router-agent-rollback`: phiên bản cũ của script này gọi
`rollback_guard --daemon`, trong khi binary hiện tại không nhận tham số đó.

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
ssh "$ROUTER_DEST" '/etc/init.d/router-agent-rollback-guard stop'
scp -p build/rollback_guard \
  "$ROUTER_DEST:/usr/libexec/router-agent/rollback_guard"
ssh "$ROUTER_DEST" '
  chmod 755 /usr/libexec/router-agent/rollback_guard
  /etc/init.d/router-agent-rollback-guard enable
  /etc/init.d/router-agent-rollback-guard start
  ps | grep "[r]ollback_guard"
'
```

Kết quả cuối phải hiện một process có đường dẫn:

```text
/usr/libexec/router-agent/rollback_guard
```

## 4. Smoke test MCP qua SSH

Lệnh dưới mở chính MCP stdio server, gửi `initialize`, rồi gọi `route_info`.
Nó không thay đổi cấu hình router.

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"smoke-test","version":"1"}}}' \
  '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"route_info","arguments":{}}}' \
  | ssh "$ROUTER_DEST" /usr/libexec/router-agent/mcp_stdio_server
```

Kỳ vọng hai phản hồi: response `id:1`, không có response cho notification, và
response `id:2`. Content của `id:2` là text chứa envelope C:

```json
{"status":"ok","data":{}}
```

Kiểm tra discovery riêng:

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"smoke-test","version":"1"}}}' \
  '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}' \
  | ssh "$ROUTER_DEST" /usr/libexec/router-agent/mcp_stdio_server
```

`tools/list` phải có tám tool: năm tool đọc nêu trên cùng
`network_set_preview`, `network_set_apply` và `network_set_health_confirm`.
Không gọi preview, apply hoặc health-confirm trong smoke test nếu không có
đường quản trị dự phòng tới router.

## 5. Chạy Flutter từ Android Studio trên macOS

1. Mở project Flutter/Android hiện tại trong Android Studio và chạy ứng dụng
   trên thiết bị Android/emulator cùng mạng LAN với board.
2. Trong ứng dụng, thêm thiết bị bằng IP LAN, cổng SSH, tài khoản và mật khẩu
   của board.
3. Trong chat, yêu cầu lần lượt: liệt kê thiết bị, kết nối bằng bí danh, rồi
   gọi một trong các câu kiểm thử dưới đây.

| Câu yêu cầu | Tool MCP kỳ vọng |
|---|---|
| “Đọc route và trạng thái mạng hiện tại.” | `route_info` |
| “Liệt kê interface router.” | `network_list` |
| “Đọc cấu hình interface lan.” | `network_get` với `interface: lan` |
| “Đọc lưu lượng br-lan.” | `traffic_stats` với `interface: br-lan` |
| “Đọc WiFi section default_radio0.” | `wifi_get` với `section: default_radio0` |

Tên WiFi section phụ thuộc board. Có thể xác định trước trong SSH session bằng
`uci show wireless`; không gửi mật khẩu WiFi vào chat.

## 6. Điều kiện đạt

- Các binary `mcp_stdio_server`, `runtime_probe` và `rollback_guard` đã có trên
  board; `rollback_guard` đang chạy.
- App kết nối thành công và nhận danh sách tool agent.
- Mỗi yêu cầu đọc trả về dữ liệu thật từ board hoặc lỗi JSON có mã rõ ràng.
- Bài kiểm thử không gọi preview, apply hoặc health-confirm.
- Không có thay đổi nào trong `/etc/config/network` hoặc `/etc/config/wireless`
  sau các bài test.
