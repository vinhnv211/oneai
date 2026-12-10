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
