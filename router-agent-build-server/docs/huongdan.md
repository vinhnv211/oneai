# Hướng dẫn: tính năng đổi Wi-Fi (`wifi_set_*`)

Tài liệu ghi lại cách tính năng đổi SSID và mật khẩu Wi-Fi được xây dựng trong agent, để có thể quay lại làm tiếp sau này.

| Giai đoạn | Nhánh / commit (repo agent) | Nội dung |
|---|---|---|
| Tính năng gốc | `feature/wifi-config`: `83ec0e0`, `a619168`, `4ed5503` | 3 tool, đổi **một** AP (`rax0` hoặc `ra0`) |
| Mở rộng `"all"` | `feature/wifi-all-bands`: `66efaa6` → `80fc12e` | Đổi **cả hai băng** trong một giao dịch |

Trên board (OpenWrt 21.02, chip MT7993):

| Section | Băng tần | Radio (`wifi reload`) | Device (UCI) |
|---|---|---|---|
| `rax0` | 2.4 GHz | `MT7993.1.1` | `MT7993_1_1` |
| `ra0` | 5 GHz | `MT7993.1.2` | `MT7993_1_2` |

Agent không bao giờ đụng vào các interface khác (`rax1`, `ra1`, `ra2`, `apcli0`, `apclix0`).

---

## 1. Các file chính

```
src/tools/wifi_set.c            ← 3 tool: preview / apply / health_confirm
src/tools/rollback/
  wifi_backend.{c,h}            ← bảng rax0/ra0, chạy "wifi reload", hỏi hostapd, kiểm tra ký tự
  wifi_uci.{c,h}                ← đọc/ghi /etc/config/wireless qua libuci
  wifi_plan.{c,h}               ← tạo/đọc file plan (giữ mật khẩu giữa preview và apply)
  rollback.c                    ← rb_guard_begin() dùng chung cho mọi scope
  network_plan.c                ← hàm tạo token, ghi/đọc/xóa plan dùng chung
  native_apply.c                ← khôi phục Wi-Fi bằng /sbin/wifi thay vì ubus
src/mcp_stdio_server.c          ← đăng ký 3 tool + schema
tests/                          ← test_wifi_*.c, test_guard_begin.c, test_plan_store.c, fixtures/fake_wifi.sh
```

## 2. Lớp thấp nhất: `wifi_backend.c`

**a) Bảng target cố định:**
```c
{ "rax0", "MT7993_1_1", "MT7993.1.1" },   // section UCI, device, radio
{ "ra0",  "MT7993_1_2", "MT7993.1.2" }
```
Agent chỉ được đụng vào hai section này. Mọi tên khác đều bị `rb_wifi_target_find()` trả về NULL.

**b) Kiểm tra ký tự (`safe_text`):**
- SSID dài 1–32 ký tự, mật khẩu dài 8–63 ký tự.
- Chỉ nhận ASCII in được (0x20–0x7E), cấm 4 ký tự `"`, `$`, `` ` ``, `\`.
- Lý do: các ký tự này nguy hiểm khi giá trị đi qua shell hoặc script cấu hình của firmware.

**c) `rb_wifi_reload(radio, timeout)`:**
- Chạy `/sbin/wifi reload [radio]` bằng `fork` + `execve`, **không qua shell**.
- Môi trường sạch: chỉ có `PATH`; stdin, stdout, stderr chuyển vào `/dev/null`; đóng mọi file descriptor khác.
- Tiến trình con chạy trong process group riêng. Quá hạn thì `kill` cả nhóm.
- Tên radio phải nằm trong bảng. `NULL` nghĩa là reload mọi radio.

**d) `rb_wifi_live_ssid(ifname)`:**
- Gửi `STATUS` vào socket điều khiển `/var/run/hostapd/<ifname>`, chờ tối đa 2 giây.
- Đọc dòng `ssid[0]=` trong câu trả lời.
- Đây là cách biết **tên Wi-Fi đang phát thật**, không chỉ dựa vào file cấu hình.

## 3. `wifi_uci.c`: đọc và ghi cấu hình

- **Đọc** (`native_read`): lấy 6 option `device`, `mode`, `disabled`, `encryption`, `sae`, `ssid`.
- **Kiểm tra** (`rb_wifi_section_check`): section phải đúng device trong bảng, `mode=ap`, không bị `disabled`. Nếu đổi mật khẩu thì phải đang có mã hóa (khác `none`). Không đạt thì báo `target_not_supported`.
- **Ghi** (`native_commit`):
  - Ghi `ssid`, `key`, và thêm `sae_password` nếu section dùng WPA3 (`sae=1`).
  - Sau đó `uci_save` + `uci_commit`. Lỗi giữa chừng thì `uci_revert`.
  - Kiểm tra ký tự lần nữa ngay tại đây (phòng thủ nhiều lớp).

## 4. `wifi_plan.c`: cầu nối giữa preview và apply

Preview và apply là **hai lần gọi riêng**: app hỏi người dùng ở giữa. Mật khẩu mới được giữ trong một file plan:

```
/etc/router-agent/plans/<token 64 ký tự hex>     (quyền 0600, ghi atomic)
kind=wifi
target=ra0            (hoặc rax0, hoặc all)
ssid=...
password=...
baseline_ssid.<section>=<SSID lúc preview>   (một dòng cho mỗi section)
health_token=<token thứ hai>
expires=<now + 300>
```
- **Token** là số ngẫu nhiên, đồng thời là tên file. Không biết token thì không dùng được plan.
- **`rb_wifi_plan_take`** đọc file, **xóa file trước**, rồi mới kiểm tra hạn. Vì vậy mỗi plan chỉ dùng được một lần, kể cả khi đã hết hạn.
- Bộ đọc file rất chặt: thiếu hay thừa dòng, sai `kind`, section lạ, sai thứ tự hay định dạng cũ đều bị từ chối.
- Mọi bộ đệm chứa mật khẩu được xóa bằng `rb_wifi_secure_zero` (con trỏ volatile, để compiler không bỏ qua thao tác xóa).
- Plan chỉ được xem trước rồi bỏ đó **không tự bị xóa** khi hết hạn (xem mục 11).

## 5. `wifi_set.c`: ba tool

**Bộ đọc JSON riêng:**
- Chỉ nhận object phẳng, giá trị là chuỗi hoặc boolean.
- Không nhận escape `\`, không nhận field lạ (`invalid_field`), không nhận field trùng.
- Lý do: input chính là mật khẩu, nên bộ đọc giữ đơn giản để dễ kiểm chứng.

### `wifi_set_preview {target, ssid?, password?}`
1. Kiểm tra `target` (`rax0`, `ra0`, `all`), phải có ít nhất ssid hoặc password, kiểm tra ký tự.
2. Đọc và kiểm tra **mọi** section thuộc target (mục 3). Một section không đạt thì từ chối cả yêu cầu.
3. Nếu chỉ đổi SSID mà mọi section đã có tên đó thì báo `no_change`.
4. Tạo plan, lưu SSID hiện tại của từng section làm baseline.
5. Trả về:
   ```json
   {"plan_token":"…","health_token":"…","target":"all","targets":["rax0","ra0"],
    "plan_expires":…,"health_window_seconds":180,
    "changes":{"ssid":[{"target":"rax0","before":"…","after":"…"},
                       {"target":"ra0","before":"…","after":"…"}],
               "password_changed":true}}
   ```
   **Không bao giờ trả mật khẩu.**

### `wifi_set_apply {plan_token, confirmed:true}`
1. Bắt buộc `confirmed=true`.
2. Khóa, rồi kiểm tra không có giao dịch nào khác đang chạy (`transaction_busy`). Bước này làm **trước** khi lấy plan, để plan không bị tiêu mất vô ích.
3. Lấy plan (một lần), đọc lại từng section, so baseline. Nếu cấu hình đã bị sửa từ lúc preview thì báo `baseline_mismatch`.
4. **`rb_guard_begin(RB_SCOPE_WIRELESS)`**: sao lưu **toàn bộ** `/etc/config/wireless`, ghi bản ghi giao dịch kèm hạn chót now+180s.
5. Ghi UCI cho từng section (mỗi section dùng cờ `sae_password` riêng của nó), rồi chuyển trạng thái COMMITTED → APPLYING.
6. `wifi reload`: một target thì chỉ reload radio của nó, `all` thì reload mọi radio.
7. Hỏi hostapd ở từng section mỗi giây, tối đa 30 lần, xem đã phát SSID mới chưa.
8. Chuyển sang `PENDING_HEALTH_CONFIRMATION` và trả `deadline`, `ssid_verified:true`, `password_verified_by:"client_reconnect_and_health_confirm"`.
9. Lỗi ở bất kỳ bước nào từ 5 đến 8 thì `rollback_now()` khôi phục ngay.

Agent **không tự kiểm chứng được mật khẩu**, vì hostapd không cho biết. Mật khẩu chỉ được coi là đúng khi có thiết bị kết nối lại được và gọi `health_confirm`.

### `wifi_set_health_confirm {health_token}`
- Phải có giao dịch scope WIRELESS đang chờ và đúng token. Khi đó trạng thái thành `confirmed`, bản sao lưu bị bỏ.
- Nếu quá hạn thì khôi phục và báo `health_confirmation_expired`.

## 6. Cơ chế rollback (guard)

- **`rb_guard_begin`** (trong `rollback.c`): dùng được cho mọi scope. Sao lưu file cấu hình của scope và ghi `plan_token`, `health_token`, `deadline`.
- **`native_apply.c`:** khi khôi phục scope WIRELESS, gọi `rb_wifi_reload(NULL)`, tức reload **mọi radio**. Firmware VNPT không dùng ubus `network.wireless reconf`.
- **Tiến trình `rollback_guard`** chạy nền. Hết 180 giây mà không có confirm thì nó tự khôi phục, kể cả khi app đã mất kết nối hoàn toàn.
- Vì guard sao lưu cả file, khôi phục với `"all"` đưa **mỗi băng về đúng tên cũ của nó**. Điều này đã được kiểm chứng trên board.

## 7. Đăng ký MCP (`mcp_stdio_server.c`)

- Thêm 3 tool vào bảng tool.
- Schema của preview: `target` là enum `["all","rax0","ra0"]`, `ssid` dài 1–32, `password` dài 8–63, bắt buộc có `target`.
- Apply và health_confirm dùng lại schema của tool LAN tương ứng.
- Cờ `JSON_C_TO_STRING_NOSLASHESCAPE` để ký tự `/` không bị json-c đổi thành `\/`. Nếu bị đổi, bộ đọc JSON chặt ở mục 5 sẽ từ chối.
- Lưu ý: khi tool lỗi, MCP vẫn trả `isError:false`. Kết quả thật nằm ở trường `status` của nội dung trả về.

## 8. Phần mở rộng `"all"`

| File | Thay đổi |
|---|---|
| `wifi_backend.{h,c}` | `rb_wifi_targets_expand()`: `"all"` mở rộng thành `[rax0, ra0]`, tên đơn giữ nguyên, tên khác trả 0. `rb_wifi_target_find("all")` **vẫn trả NULL**, nên hàm cấp thấp chỉ nhận section thật. Có `_Static_assert` để số phần tử của bảng luôn bằng `RB_WIFI_TARGETS_MAX` (2) |
| `wifi_plan.{h,c}` | Baseline riêng cho từng section (`baseline_ssid.<section>=`). `WIFI_PLAN_TEXT_SIZE` tăng lên 768 |
| `wifi_set.c` | Preview, apply và kết quả trả về đều lặp qua các target. Tên target được lấy từ bảng, không chép chuỗi người dùng gửi |
| `mcp_stdio_server.c` | Thêm `"all"` vào enum |
| `Makefile` | Bỏ khoảng trắng thừa ở `OPENWRT_STAGING_ROOT` (lỗi có sẵn gây `Permission denied`) |

## 9. Test

Chạy `make test` (cần toolchain trong `~/Documents`).

| File | Kiểm tra gì |
|---|---|
| `test_wifi_backend.c` | Bảng target, giới hạn ký tự, đọc `ssid[0]=` từ câu trả lời hostapd |
| `test_wifi_reload.c` | Chạy `wifi` bằng `fake_wifi.sh`: đúng tham số, môi trường sạch, không rò file descriptor, mã lỗi, quá hạn; hàm `targets_expand` |
| `test_wifi_uci.c` | Luật kiểm tra section |
| `test_wifi_plan.c` | Tạo/đọc plan, dùng một lần, hết hạn, file bị sửa, plan `"all"` |
| `test_guard_begin.c`, `test_plan_store.c` | Hàm guard và lưu plan dùng chung |
| `test_wifi_set_host.c` | Cả luồng với UCI giả có 2 section (`rax0` dùng SAE, `ra0` không) và hostapd giả. 20 ca, gồm: lỗi ở băng thứ hai sau khi băng đầu đã ghi, một băng bị sửa giữa chừng, hết 180 giây… |
| `test_tools.sh` | Gọi qua MCP từ đầu đến cuối |

**Kiểm tra chính các test:** cố tình làm hỏng code theo 4 kiểu (chỉ ghi một băng, chỉ kiểm tra hostapd một băng, bỏ kiểm tra baseline, reload sai radio). Cả 4 lần test đều báo lỗi.

## 10. Deploy và kết quả trên board

Quy trình deploy:
- SSH: dropbear trên board **chỉ nhận key RSA**.
- `scp` cần cờ `-O`.
- Chỉnh đồng hồ board theo laptop trước khi test, vì đồng hồ board bị trôi và có thể khiến guard khôi phục sai lúc.
- Sao lưu binary cũ trước khi chép.
- Dừng guard → chép `rollback_guard` → chạy lại guard. Chép `mcp_stdio_server`. So khớp md5.
- Chi tiết các bước test nằm trong `wifi-board-test.md`.

| Test | Kết quả |
|---|---|
| Danh sách tool và dữ liệu sai | Có 11 tool. 5 kiểu dữ liệu sai đều bị từ chối, file cấu hình không đổi |
| `"all"` nhưng không confirm | Apply mất khoảng 1 giây, cả hai băng phát tên mới (kênh 11 và kênh 44). Sau 180 giây guard khôi phục, mỗi băng về đúng tên cũ |
| Đổi thật và confirm | Cả hai băng đổi tên và ở trạng thái `confirmed`. Có thiết bị đã kết nối vào băng 5 GHz |

## 11. Giới hạn còn lại

- **Ghi UCI là 2 lần riêng** cho 2 băng. Nếu lần ghi thứ hai lỗi, guard khôi phục cả file (đã có test). Còn nếu board mất điện đúng giữa hai lần ghi, cách xử lý phụ thuộc vào việc guard khôi phục sau khi khởi động lại.
- **`wifi reload` mọi radio** (khi dùng `all` hoặc khi khôi phục) làm rớt mọi thiết bị đang kết nối, kể cả mạng phụ và mesh, trong khoảng 25 giây.
- **Mật khẩu ở băng 2.4 GHz** chưa được thiết bị nào thử kết nối.
- **Plan chỉ xem trước rồi bỏ đó** không tự bị xóa. Hướng xử lý: cho agent tự dọn plan hết hạn mỗi lần tạo plan mới.
- **Test qua dây LAN** không mô phỏng được cảnh điện thoại mất Wi-Fi rồi kết nối lại.

## 12. Việc tiếp theo: phía app (hướng A)

Nguyên tắc: **mật khẩu được nhập trong hộp thoại, không bao giờ đi qua chat**, nên không vào SQLite và không tới model.

Plan đang chờ duyệt:
1. Thêm `lib/net/wifi_change_flow.dart` (`runApprovedWifiChange`), theo mẫu `network_apply_flow.dart`.
2. Thêm `validateWifiSsid` / `validateWifiPassword` vào `validation.dart`, cùng luật với agent.
3. Trong `ToolHost`: thêm callback `askWifiChange` / `awaitWifiRejoin` và hàm `applyApprovedWifiChange`, dùng chung khóa `_networkChangeInProgress`. Sau khi kết nối lại: đọc lại SSID, rồi gọi `wifi_set_health_confirm`.
4. Tool cho LLM: `wifi_set_preview` với `ssid?` và `change_password: bool`, **không có tham số password**; app tự điền `target: "all"`. Chỉ đưa tool vào `kLlmRouterToolNames` khi server có đủ 3 tool. Sửa `kWifiSections` thành `['ra0','rax0']`, vì hiện model không đọc được `rax0`.
5. UI: `wifi_change_dialog.dart` (nhập SSID/mật khẩu kèm cảnh báo) và `wifi_rejoin_dialog.dart` (đếm ngược 180 giây). Nối cả hai vào `chat_screen.dart`.
6. Quy tắc trong system prompt, cùng một đường tắt không qua model.
7. Che mật khẩu nếu người dùng lỡ gõ vào chat.
8. Test tự động, rồi test thủ công trên Linux desktop với board.
9. Commit vào `dev/emulator-setup`.

Câu hỏi còn mở:
- Chỉ xác nhận một lần (hộp thoại nhập đồng thời là xác nhận) hay hai lần?
- Có làm bước 6 không?
- Có làm bước 7 không?

Việc để sau:
- Nạp model từ file có sẵn trên máy.
- Chạy app trên Android emulator.
