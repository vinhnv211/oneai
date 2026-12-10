# Rollback guard

`rollback_guard` là process C chạy liên tục dưới sự quản lý của procd. Nó độc
lập với SSH/MCP process, nên vẫn có thể rollback khi ứng dụng mất kết nối.

## Thành phần trên router

```text
/usr/libexec/router-agent/rollback_guard
/etc/init.d/router-agent-rollback-guard
/etc/router-agent/
```

Init script gọi binary không có tham số. Nó được bật bằng:

```sh
/etc/init.d/router-agent-rollback-guard enable
/etc/init.d/router-agent-rollback-guard start
```

## Trạng thái

Guard dùng record bền vững để theo dõi giao dịch `network.lan`. Luồng hợp lệ là:

```text
staged → committed → applying → pending_health_confirmation → confirmed
```

Khi không thể hoàn tất, nó chuyển sang rollback, phục hồi cấu hình cũ rồi áp
dụng lại runtime. Backup chỉ bị xóa sau health-confirm thành công.

## Trách nhiệm

- Arm giao dịch trước khi reload mạng.
- Phát hiện deadline đã hết.
- Phục hồi backup nếu app không health-confirm.
- Phục hồi khi guard khởi động lại và còn record pending.
- Dùng lock để không xử lý đồng thời hai giao dịch.

## Vận hành

Kiểm tra guard:

```sh
ps | grep "[r]ollback_guard"
/etc/init.d/router-agent-rollback-guard status
```

Khi cập nhật binary, dừng service trước, copy binary mới, rồi start lại. Không
làm thao tác đó khi mạng đang đổi hoặc đang chờ health-confirm. Xem chi tiết ở
[deployment.md](deployment.md).

## Giới hạn

Rollback bảo vệ giao dịch mạng đã được agent tạo. Nó không thay thế backup toàn
bộ router, không bảo vệ thao tác thực hiện ngoài agent và không chứng minh rằng
mọi firmware/vendor backend đều có hành vi giống nhau. Thử nghiệm thay đổi LAN
trên board thật phải có serial console hoặc đường khôi phục độc lập.
