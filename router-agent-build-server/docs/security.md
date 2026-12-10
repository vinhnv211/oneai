# Chính sách bảo mật

## Ranh giới tin cậy

- Ứng dụng Android giữ thông tin SSH và mật khẩu; model không được thấy secret.
- Router chỉ thông báo tên tool mà nó hỗ trợ. Ứng dụng sở hữu mô tả/schema đưa
  vào prompt để router bị chiếm quyền không thể chèn chỉ dẫn cho model.
- MCP server chỉ nhận JSON-RPC qua stdin/stdout của SSH exec. Dữ liệu từ model
  không được ghép vào command shell.

## Tool và dữ liệu

Tool chỉ được gọi khi nằm trong allow-list biên dịch sẵn. Tham số phải đúng
schema; trường thừa bị từ chối. Các tool đọc dùng API C gốc:

- `libuci`: `network_get`, `network_list`, `wifi_get` và giao dịch `network.lan`.
- `libubus`: `route_info` và áp dụng/khôi phục cấu hình mạng.
- `/proc/net/dev`: `traffic_stats`.

Không dùng `/sbin/uci`, `/sbin/ubus`, `system()`, `popen()`, `fork()`, `exec*()`
hoặc `sh -c` để thực hiện tool call.

`wifi_get` chỉ đọc các trường Wi-Fi được allow-list. Nó không trả về `key`,
`password`, `private_key`, PSK, credential hoặc trường UCI không rõ nguồn gốc.

## Tool thay đổi mạng

Chỉ giao dịch `network.lan` được hiện thực. Các trường được kiểm tra là
`interface`, `proto`, `ipaddr`, `netmask` và `gateway`; section phải là `lan`.
Wireless mutation chưa được hiện thực.

Luồng bắt buộc là preview → người dùng xác nhận → apply → ứng dụng kết nối lại
và kiểm tra sức khỏe → health-confirm. Plan token và health token là token riêng
có thời hạn; rollback guard phục hồi cấu hình khi không có health-confirm.

Không bật hoặc gọi `network_set_apply` từ model. Ứng dụng phải giữ token ngoài
lịch sử chat và chỉ gọi apply sau khi người dùng xác nhận rõ ràng.

## Quy tắc vận hành

- Không lưu IP nội bộ, mật khẩu hay private key trong source, docs hoặc log.
- Kiểm tra output tool trước khi đưa cho model.
- Chỉ deploy binary được build cho đúng AArch64/musl target.
- Không cập nhật `rollback_guard` trong lúc có giao dịch mạng đang chờ.
- Với thử nghiệm thay đổi LAN, cần đường quản trị dự phòng như serial console.
