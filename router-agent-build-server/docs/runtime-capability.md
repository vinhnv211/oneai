# Kiểm tra khả năng runtime của router

`runtime_probe` là binary chỉ đọc. Nó giúp xác nhận board có thư viện và dịch
vụ cần thiết trước khi thử công cụ thay đổi mạng.

## Probe kiểm tra gì

- Thông tin OpenWrt, kernel, CPU và musl loader.
- Sự tồn tại của `/etc/config/network`, `/etc/config/wireless`, `/etc/config/dhcp`.
- Thư viện `libuci`, `libubus`, `libubox` và `libblobmsg_json`.
- Object/method liên quan mạng từ ubus bằng thao tác lookup, không invoke.
- Dấu hiệu `procd` và các backend service cố định.

Probe không đọc secret Wi-Fi, không ghi UCI, không reload service và không thay
đổi cấu hình.

## Chạy probe

Build trước:

```sh
cd ~/src/router-agent-build-server
make
file build/runtime_probe
```

Copy và chạy qua SSH. Đặt địa chỉ router trong terminal, không ghi vào source:

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
scp -p build/runtime_probe "$ROUTER_DEST:/tmp/router-agent-runtime-probe"
ssh "$ROUTER_DEST" '
  chmod 700 /tmp/router-agent-runtime-probe
  /tmp/router-agent-runtime-probe
'
```

Để lưu output trên build server:

```sh
ssh "$ROUTER_DEST" /tmp/router-agent-runtime-probe \
  > router-runtime-capabilities.json
```

## Điều kiện cần trước khi thử apply

- Board có kiến trúc và musl loader phù hợp binary.
- Các thư viện cần thiết tồn tại và ubus kết nối được.
- Object/method mạng cần thiết xuất hiện trong report.
- `procd` đang chạy.
- Có serial console hoặc đường khôi phục ngoài mạng LAN.

Report thành công chỉ cho thấy runtime có khả năng hỗ trợ. Nó không chứng minh
reload mạng, rollback và kết nối lại đã an toàn trên firmware cụ thể. Những bước
đó vẫn phải được thử riêng với đường khôi phục dự phòng.
