# An toàn khi thay đổi mạng

Tính năng thay đổi cấu hình hiện chỉ áp dụng cho named UCI section `lan` trong
package `network`. Wireless mutation và các package khác không thuộc phạm vi
hiện tại.

## Phạm vi dữ liệu

`network_set_preview` nhận đúng năm trường:

```json
{
  "interface": "lan",
  "proto": "static",
  "ipaddr": "192.168.1.1",
  "netmask": "255.255.255.0",
  "gateway": ""
}
```

- `interface` bắt buộc là `lan`.
- `proto` là `static` hoặc `dhcp`.
- Với `static`, IP, netmask và gateway (nếu có) phải hợp lệ.
- Với `dhcp`, `ipaddr`, `netmask` và `gateway` phải là chuỗi rỗng.
- Trường thừa, thiếu hoặc sai kiểu bị từ chối.

## Luồng giao dịch

```text
preview
  → plan token + health token có hạn
  → người dùng xác nhận
  → apply
  → router có thể mất kết nối
  → app kết nối lại và kiểm tra
  → health-confirm
  → hoàn tất hoặc rollback tự động
```

1. **Preview:** đọc cấu hình `lan` hiện tại qua `libuci`, kiểm tra input và tạo
   plan token cùng health token gắn với baseline. Preview không commit UCI và
   không reload mạng. App giữ hai token, không đưa chúng cho model.
2. **Apply:** chỉ nhận `plan_token` hợp lệ cùng `confirmed: true`. Agent kiểm
   tra plan, baseline và lock; sau đó tạo backup, arm rollback guard, commit
   cấu hình và gọi apply backend.
3. **Health-confirm:** response apply có thể mất vì reload làm SSH cũ ngắt.
   App vẫn dùng health token đã nhận ở preview để kết nối tới IP mới, xác minh
   router hoạt động, rồi health-confirm. Guard đánh dấu giao dịch hoàn tất và
   dọn backup.
4. **Rollback:** nếu apply lỗi, deadline hết, process/board khởi động lại khi
   còn giao dịch pending, hoặc health-confirm sai/thiếu, guard phục hồi backup.

## Điều kiện an toàn

- Model chỉ được thấy `network_set_preview`; apply và health-confirm là API nội
  bộ của ứng dụng.
- Người dùng phải xác nhận trước khi app gọi apply.
- Token không được đặt trong prompt hoặc lịch sử chat.
- Mỗi thời điểm chỉ có một giao dịch; lock từ chối giao dịch song song.
- Backup và record nằm dưới `/etc/router-agent/`, với quyền chỉ dành cho root.
- Restore và apply dùng API C/ubus; không dựng shell command từ input.

## Rủi ro quản trị

Đổi IP LAN, netmask hoặc chuyển static/DHCP có thể cắt kết nối SSH của app.
Thiết bị Wi-Fi thường tự renew DHCP và giữ cùng SSID; chỉ khi không tự renew
thì người dùng mới cần tắt/bật Wi-Fi hoặc kết nối lại SSID.
Trước khi thử trên board thật, cần serial console hoặc đường quản trị dự phòng.
Không dừng `rollback_guard` trong khi giao dịch đang pending.

## Không thuộc phạm vi hiện tại

- Đổi SSID, mật khẩu hoặc encryption Wi-Fi.
- Thay đổi DHCP server, VLAN, firewall hoặc WAN.
- Tự động gọi apply từ model.

Những tính năng này cần schema, backup scope, recovery plan và kiểm thử riêng
trước khi được thêm vào agent.
