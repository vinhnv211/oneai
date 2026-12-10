# Giao thức MCP và hợp đồng tool

`mcp_stdio_server` đọc từng dòng JSON-RPC 2.0 từ stdin và ghi một JSON object
mỗi dòng ra stdout. Nó thường được chạy bởi SSH exec từ ứng dụng Android.

```text
Flutter/Android → SSH → stdin/stdout → mcp_stdio_server → C handler
```

## MCP methods

| Method | Vai trò |
|---|---|
| `initialize` | Trả protocol version, `serverInfo` và capability `tools` |
| `notifications/initialized` | Notification, không có response |
| `tools/list` | Trả danh sách tool và input schema |
| `tools/call` | Gọi một tool theo tên và arguments |

Server công bố `protocolVersion: "2024-11-05"`, tên `router-agent-c` và version
`0.1.0`.

## Tool hiện có

| Tool | Arguments | Chức năng |
|---|---|---|
| `traffic_stats` | `interface` | Đọc bộ đếm từ `/proc/net/dev` |
| `network_get` | `interface` | Đọc named UCI network section |
| `network_list` | không có | Liệt kê named UCI network section |
| `route_info` | không có | Đọc `network.interface dump` từ ubus |
| `wifi_get` | `section` | Đọc trường Wi-Fi không chứa secret |
| `network_set_preview` | `interface`, `proto`, `ipaddr`, `netmask`, `gateway` | Tạo plan, không thay đổi router |
| `network_set_apply` | `plan_token`, `confirmed: true` | Áp dụng plan đã xác nhận |
| `network_set_health_confirm` | `health_token` | Hoàn tất giao dịch sau khi app kiểm tra router |
| `wifi_set_preview` | `target` (`all`, `rax0`, `ra0`), `ssid` và/hoặc `password` | Tạo plan đổi SSID/mật khẩu, không thay đổi router |
| `wifi_set_apply` | `plan_token`, `confirmed: true` | Áp dụng plan Wi-Fi đã xác nhận |
| `wifi_set_health_confirm` | `health_token` | Hoàn tất giao dịch sau khi app kết nối lại bằng Wi-Fi mới |

### `wifi_set_*`: target và response

`target`:

- `all`: AP chính của **cả hai** băng tần (`rax0` và `ra0`) cùng nhận một SSID
  và/hoặc mật khẩu, trong **một** giao dịch: ghi cả hai section, `wifi reload`
  một lần cho mọi radio, kiểm tra hostapd trên cả hai. Một section không hợp lệ
  thì cả plan bị từ chối; bất kỳ bước apply nào lỗi thì cả hai được rollback.
- `rax0` hoặc `ra0`: chỉ một băng tần, chỉ reload radio của nó.

`all` **không** gồm AP phụ (`ra1`, `ra2`, `rax1`) hay AP-client (`apcli*`).

Response liệt kê target dưới dạng mảng, kể cả khi chỉ có một:

```json
{"plan_token":"<64 hex>","health_token":"<64 hex>","target":"all",
 "targets":["rax0","ra0"],"plan_expires":1796894925,"health_window_seconds":180,
 "changes":{"ssid":[{"target":"rax0","before":"0neai2","after":"MyWifi"},
                    {"target":"ra0","before":"0neai","after":"MyWifi"}],
            "password_changed":true}}
```

`wifi_set_apply` trả `{"status":"pending_health_confirmation","target":"all",
"targets":["rax0","ra0"],"deadline":...,"ssid_verified":true,...}`.

`no_change` chỉ trả khi chỉ đổi SSID và **mọi** target đã có SSID đó.

Chuỗi argument đơn phải dài từ 1 đến 63 ký tự. Tool không có argument vẫn nhận
object JSON rỗng.

## Ví dụ gọi tool

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "method": "tools/call",
  "params": {
    "name": "network_get",
    "arguments": {"interface": "lan"}
  }
}
```

Kết quả MCP chứa text. Text đó là JSON envelope của handler C:

```json
{
  "jsonrpc": "2.0",
  "id": 2,
  "result": {
    "content": [{"type": "text", "text": "{\"status\":\"ok\",\"data\":{}}"}],
    "isError": false
  }
}
```

Handler C dùng một trong hai envelope:

```json
{"status":"ok","data":{}}
```

```json
{"status":"error","error":{"code":"invalid_arguments","message":"..."}}
```

Client phải parse cả JSON-RPC envelope lẫn JSON nằm trong `content[0].text`.

## Thứ tự đổi IP LAN và mất SSH

`network_set_preview` trả một cặp `plan_token` và `health_token` cùng với
deadline. App giữ hai token ngoài prompt và lịch sử chat. Khi
`network_set_apply` reload network, SSH/IP cũ có thể mất trước khi response
apply đến app; đây là trạng thái có thể xảy ra bình thường, không phải bằng
chứng apply thất bại.

App phải thử kết nối tới IP mới, kiểm tra `network_get(lan)`, rồi gọi
`network_set_health_confirm` bằng health token đã nhận ở preview. Guard chỉ
chấp nhận token đó sau khi apply đã arm transaction pending. App chỉ báo thành
công sau health-confirm; nếu thiết bị không tự renew DHCP thì mới hướng dẫn
người dùng tắt/bật Wi-Fi hoặc kết nối lại SSID.
