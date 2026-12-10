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

- `libuci`: `network_get`, `network_list`, `wifi_get`, giao dịch `network.lan`
  và ghi cấu hình Wi-Fi của `wifi_set_*`.
- `libubus`: `route_info` và áp dụng/khôi phục cấu hình mạng.
- `/proc/net/dev`: `traffic_stats`.

Không dùng `/sbin/uci`, `/sbin/ubus`, `system()`, `popen()` hoặc `sh -c` để thực
hiện tool call. `fork()`/`exec*()` bị cấm, trừ một ngoại lệ hẹp:

- Chỉ `src/tools/rollback/wifi_backend.c` được `fork()` + `execve()` chương trình
  cố định `/sbin/wifi` với argv cố định `wifi reload [radio]`. `radio` lấy từ bảng
  target biên dịch sẵn (`MT7993.1.1`, `MT7993.1.2`), không bao giờ từ dữ liệu
  người dùng; SSID và mật khẩu không bao giờ nằm trong argv.
- Không qua shell của agent; môi trường chỉ có `PATH`; stdin/stdout/stderr nối vào
  `/dev/null`; mọi file descriptor khác bị đóng trước `execve`; có timeout và kill
  cả process group khi quá hạn.
- Lý do: firmware VNPT áp dụng Wi-Fi bằng script vendor `/sbin/wifi`; không coi
  `ubus network.wireless` của OpenWrt chuẩn là hoạt động đúng trên firmware này.
  Mã thoát 0 của reload không được coi là bằng chứng thay đổi đã có hiệu lực.

`wifi_get` chỉ đọc các trường Wi-Fi được allow-list. Nó không trả về `key`,
`password`, `private_key`, PSK, credential hoặc trường UCI không rõ nguồn gốc.

## Tool thay đổi mạng

Hai loại giao dịch được hiện thực:

- `network.lan` (`network_set_*`): các trường được kiểm tra là `interface`,
  `proto`, `ipaddr`, `netmask` và `gateway`; section phải là `lan`.
- Wi-Fi (`wifi_set_*`): đổi SSID và/hoặc mật khẩu của AP chính. Target là
  `rax0` (radio `MT7993.1.1`), `ra0` (`MT7993.1.2`), hoặc `all` = cả hai trong
  một giao dịch; chỉ lấy từ bảng biên dịch sẵn. Mọi section liên quan phải thuộc
  đúng `wifi-device`, `mode=ap`, không bị disable, nếu không cả request bị từ
  chối. Không bao giờ chạm `apcli*`, `ra1`, `ra2` hay `rax1`.

Luồng bắt buộc là preview → người dùng xác nhận → apply → ứng dụng kết nối lại
và kiểm tra sức khỏe → health-confirm. Plan token và health token là token riêng
có thời hạn, được app giữ từ preview; điều này cho phép recovery khi apply làm
mất response SSH. Rollback guard phục hồi cấu hình khi không có health-confirm.

Không bật hoặc gọi `network_set_apply` hay `wifi_set_apply` từ model. Ứng dụng
phải giữ token ngoài lịch sử chat và chỉ gọi apply sau khi người dùng xác nhận
rõ ràng.

## Giao dịch Wi-Fi

- **Bộ ký tự:** SSID 1–32 ký tự, mật khẩu 8–63 ký tự, chỉ ASCII in được
  (0x20–0x7E) và không chứa `"`, `$`, `` ` ``, `\`. Lý do: script quick-setting
  của vendor đặt giá trị trong dấu nháy kép của một lệnh shell chạy bằng root.
  Parser JSON của tool không chấp nhận escape.
- **Ghi cấu hình:** ghi `ssid`; với mật khẩu ghi `key`, và thêm `sae_password`
  khi `sae=1` (hostapd dùng `sae_password` cho SAE). Không đổi mật khẩu của AP
  có `encryption` rỗng hoặc `none`.
- **Kiểm chứng:** mã thoát 0 của `wifi reload` không được coi là thành công.
  SSID được đọc lại từ hostapd qua control socket (`STATUS`). Mật khẩu không đọc
  lại được; chỉ được coi là đúng khi app kết nối lại bằng mật khẩu mới và gọi
  `wifi_set_health_confirm` trong 180 giây. Nếu không, rollback guard khôi phục
  `/etc/config/wireless` rồi chạy `wifi reload` (tất cả radio).
- **Bí mật:** mật khẩu không bao giờ xuất hiện trong log, stdout, response
  preview hay thông báo lỗi của agent. Plan (chứa mật khẩu mới) nằm trong thư
  mục `plans` 0700, file 0600, bị xoá khi apply lấy ra (token dùng một lần).
  Bản backup cấu hình (chứa mật khẩu cũ) là file 0600 trong thư mục 0700. Bộ nhớ
  chứa mật khẩu được xoá về 0 sau khi dùng; bản sao do json-c giữ trong MCP
  server thì không xoá được.
- **Rò rỉ phía firmware, ngoài phạm vi agent:** `/sbin/wifi reload` của VNPT ghi
  mật khẩu dạng rõ vào script `quick_setting_cmd.sh`, vào log
  `quick_setting_cmds.log` (mode 0644) và vào syslog debug (`iface2cfg`). Agent
  không sửa được các chỗ này. Cần coi người có quyền đọc file hệ thống hoặc
  syslog trên router là người biết mật khẩu Wi-Fi.

## Quy tắc vận hành

- Không lưu IP nội bộ, mật khẩu hay private key trong source, docs hoặc log.
- Kiểm tra output tool trước khi đưa cho model.
- Chỉ deploy binary được build cho đúng AArch64/musl target.
- Không cập nhật `rollback_guard` trong lúc có giao dịch mạng đang chờ.
- Với thử nghiệm thay đổi LAN, cần đường quản trị dự phòng như serial console.
- Không cập nhật `rollback_guard` trong lúc có giao dịch Wi-Fi đang chờ. Thử
  nghiệm Wi-Fi cần một đường quản trị không đi qua AP đang đổi (LAN cáp hoặc
  serial console).
