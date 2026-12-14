# Hướng dẫn: phía app (Flutter) — từ cài môi trường đến đổi Wi-Fi qua chat

Tài liệu ghi lại toàn bộ những gì đã làm ở phía app để cấu hình router OpenWrt qua chat với LLM chạy trên máy, từ lúc cài Flutter SDK đến tính năng đổi Wi-Fi. Phía agent trên router (C, MCP) được mô tả riêng trong [`router-agent-build-server/docs/huongdan.md`](../router-agent-build-server/docs/huongdan.md).

## Tổng quan

```
 Người dùng gõ chat
        │
        ▼
 ┌──────────────── App Flutter (Linux desktop / Android) ────────────────┐
 │ ChatController ──► LLM trên máy (llamadart, Qwen2.5-3B GGUF)           │
 │       │                 │ gọi tool                                     │
 │       │ (đường tắt)      ▼                                              │
 │       └──────────► net_tools.dart ──► ToolHost ──► McpClient           │
 │                    (tool cho model)   (SSH, khóa, hộp thoại)           │
 └───────────────────────────────────────────────┬────────────────────────┘
                                                 │ SSH + JSON-RPC (MCP)
                                                 ▼
                          Router OpenWrt: mcp_stdio_server + rollback_guard
```

| Thành phần | Vai trò |
|---|---|
| Flutter 3.50.2 / Dart 3.14.2 | Framework của app |
| `llamadart` | Chạy model GGUF ngay trên máy, có gọi tool và ràng buộc grammar (GBNF) |
| `sqflite` (+ `sqflite_common_ffi` trên desktop) | Lưu hội thoại vào `chat.db` |
| `flutter_secure_storage` | Lưu mật khẩu SSH của thiết bị |
| `dartssh2` | Kết nối SSH tới router |
| Agent trên router | Thực thi tool: đọc cấu hình, preview/apply/health_confirm, kèm rollback tự động |

---

## Giai đoạn 0: Cài môi trường

### 0.1 Công cụ cơ bản
```bash
sudo apt update
sudo apt install -y git curl unzip xz-utils zip libglu1-mesa
```

### 0.2 Flutter SDK (kênh stable, cài bằng git)
```bash
mkdir -p ~/development && cd ~/development
git clone https://github.com/flutter/flutter.git -b stable --depth 1
echo 'export PATH="$HOME/development/flutter/bin:$PATH"' >> ~/.bashrc
source ~/.bashrc
flutter --version        # cần Dart >= 3.12.2 (pubspec: sdk ^3.12.2)
```
Cài bằng `git clone` thay vì `snap` để dễ đổi phiên bản và tránh lỗi phân quyền của snap.

### 0.3 Gói hệ thống để build app Linux desktop
```bash
sudo apt install -y clang cmake ninja-build pkg-config libgtk-3-dev \
  liblzma-dev libstdc++-12-dev libsecret-1-dev
flutter doctor -v
```
- `libsecret-1-dev` là bắt buộc vì `flutter_secure_storage` dùng nó trên Linux.
- `flutter doctor` cần **Linux toolchain OK**. `Android toolchain` và `Chrome` chưa có là bình thường.

### 0.4 VS Code
- Cài extension **Flutter** (Dart Code). Extension Dart được cài kèm.
- Trỏ VS Code tới SDK: thêm vào `~/.config/Code/User/settings.json`
  ```json
  "dart.flutterSdkPath": "/home/<user>/development/flutter"
  ```
  hoặc chạy `Flutter: Change SDK` trong Command Palette.

### 0.5 Thư viện của dự án
```bash
cd ~/Documents/OneAI-Network-config-main
flutter pub get          # kết thúc bằng "Got dependencies!"
```

### 0.6 Git và GitHub
Mã nguồn ban đầu là file ZIP người hướng dẫn gửi. Các bước đã làm:
1. `git init` và commit nguyên bản ZIP (`dd06fb9`) để luôn có mốc so sánh.
2. Tạo repo riêng trên GitHub, `git remote add origin git@github.com:<tài-khoản>/<repo>.git`.
   - Lỗi `Repository not found` khi đó là do gõ sai tên repo (chữ số `0` và chữ `O`). GitHub còn tự đổi tên repo sang chữ thường, nên phải sửa lại URL remote.
3. Làm việc trên nhánh `dev/emulator-setup`. Nhánh `main` giữ nguyên bản ZIP.
4. Thư mục `router-agent-build-server/` trong repo app là **bản sao đồng bộ** từ repo agent riêng (các commit `ed3e687`, `a33bd1c` ghi rõ commit nguồn).

### 0.7 Nối với board
- Cắm dây từ laptop vào **cổng LAN** của board (không dùng cổng WAN). Laptop nhận IP cùng dải với board.
- SSH: dropbear trên board **chỉ nhận key RSA**. Tạo key riêng:
  ```bash
  ssh-keygen -t rsa -b 3072 -f ~/.ssh/id_rsa_board
  ssh -i ~/.ssh/id_rsa_board -o IdentitiesOnly=yes \
      -o PubkeyAcceptedAlgorithms=+ssh-rsa root@<IP-board>
  ```
  Thêm `~/.ssh/id_rsa_board.pub` vào `/etc/dropbear/authorized_keys` trên board. `scp` cần thêm cờ `-O`.
- **Không** nối laptop vào Wi-Fi của chính board khi test đổi Wi-Fi. Đường dây LAN giữ cho app không bị mất kết nối khi Wi-Fi reload.

---

## Giai đoạn 1: Chạy app trên Linux desktop

### 1.1 Sửa lỗi database trên desktop (`2ff2b26`)
**Triệu chứng:** `flutter run -d linux` báo `databaseFactory not initialized`.

**Nguyên nhân:** `sqflite` chỉ có sẵn trên Android/iOS. Trên desktop phải dùng bản FFI.

**Sửa:**
```bash
flutter pub add sqflite_common_ffi
```
Trong `lib/main.dart`, trước `ChatDatabase.open()`:
```dart
if (!kIsWeb &&
    (defaultTargetPlatform == TargetPlatform.linux ||
     defaultTargetPlatform == TargetPlatform.windows ||
     defaultTargetPlatform == TargetPlatform.macOS)) {
  sqfliteFfiInit();
  databaseFactory = databaseFactoryFfi;
}
```

### 1.2 Chạy app
```bash
flutter run -d linux
```
- Lần đầu chạy, app tải model GGUF (khoảng 2 GB) vào `~/.local/share/com.example.chatbot/models/`.
- Trên Linux, `chat.db` nằm ở `~/Documents/chat.db` (thư mục "Documents" của `path_provider`).
- Thêm router: biểu tượng router → **Thiết bị OpenWrt** → **+ Thêm thiết bị** (Bí danh, Địa chỉ IP, Tên đăng nhập, Cổng, Mật khẩu SSH) → Lưu.
- Trong chat: `kết nối tới <bí danh>`, rồi hỏi về LAN, Wi-Fi, route, lưu lượng…

### 1.3 Đồng bộ agent có tính năng Wi-Fi
- Agent được thêm 3 tool `wifi_set_preview`, `wifi_set_apply`, `wifi_set_health_confirm`, kèm `target: "all"` để đổi **cả hai băng** trong một giao dịch.
- Trên board: `rax0` là 2.4 GHz, `ra0` là 5 GHz.
- Agent không bao giờ trả mật khẩu trong kết quả. Mọi lỗi tool đều trả về mã chung `tool_failed`, và `isError` luôn là `false`. App đọc trường `status` bên trong kết quả để biết thành công hay lỗi.

---

## Giai đoạn 2: Tính năng đổi Wi-Fi trong app (hướng A)

### Nguyên tắc thiết kế
1. **Mật khẩu chỉ nhập trong hộp thoại.** Nó không đi qua chat, SQLite hay model. Tool của model **không có tham số mật khẩu**.
2. **Xác nhận một lần.** Hộp thoại nhập đồng thời là bước đồng ý.
3. **Model không bao giờ thấy `wifi_set_apply` hay `wifi_set_health_confirm`.** App tự apply và tự xác nhận.
4. **Không xác nhận thì router tự khôi phục** sau 180 giây (guard trên router). App không bao giờ tự chốt thay đổi khi người dùng chưa xác nhận đã kết nối lại được.
5. **Câu trả lời cuối do app viết** từ `status` thật, không để model tự thuật lại.
6. Câu lệnh rõ ràng ("đổi tên wifi thành X") đi **đường tắt không qua model**: nhanh hơn và không phụ thuộc model 3B gọi đúng tool.

### Luồng hoàn chỉnh
```
"đổi tên wifi thành NhaMoi"
   │  parseWifiChangeCommand (đường tắt) — hoặc model gọi wifi_set_preview
   ▼
ToolHost.changeWifi()
   ├─ wifi_get rax0, ra0              → SSID hiện tại
   ├─ ① hộp thoại nhập (askWifiChange) → WifiChangeInput{ssid?, password?} | Hủy
   ▼
runApprovedWifiChange()  (khóa _networkChangeInProgress)
   ├─ wifi_set_preview {target:"all", ssid?, password?} → plan_token, health_token
   ├─ deadline = giờ app trước apply + 180s − 5s
   ├─ wifi_set_apply {plan_token, confirmed:true}       (mất phản hồi → vẫn đi tiếp)
   ├─ ② hộp thoại chờ kết nối lại (awaitWifiRejoin), đếm ngược
   │     "Không kết nối được" / hết giờ → rollback_pending (guard tự khôi phục)
   └─ _reconnectAndConfirmWifi: SSH mới → wifi_get 2 băng = SSID mới
                                 → wifi_set_health_confirm → confirmed
   ▼
WifiChangeOutcome {status, message, ssid?, password_changed}  → câu trả lời trong chat
```

### Các bước đã làm

| Bước | File | Nội dung |
|---|---|---|
| 1 | `lib/net/wifi_change_flow.dart` (mới) | `runApprovedWifiChange`: luồng quy tắc thuần, test được (không phụ thuộc SSH/UI/LLM). `WifiChangeInput` (`toString` che mật khẩu), `WifiChangeOutcome` (không có token và mật khẩu). Hạn chót tính theo đồng hồ app, không theo đồng hồ board (vì board có thể lệch) |
| 2 | `lib/net/validation.dart` | `isAgentSafeWifiText`, `wifiSsidProblem`, `wifiPasswordProblem`: **cùng luật với agent**. ASCII in được, không có `" $ \` \\`; SSID 1–32, mật khẩu 8–63. Trả về chuỗi lỗi để hộp thoại hiển thị ngay khi gõ |
| 3 | `lib/net/tool_host.dart` | `kWifiSetToolNames`, `WifiChangeRequest`, `WifiRejoinRequest`, hai callback `askWifiChange` và `awaitWifiRejoin` (mặc định là từ chối), `changeWifi()` và `_reconnectAndConfirmWifi()`. Dùng chung khóa với luồng đổi LAN |
| 4 | `lib/llm/net_tools.dart`, `router_state.dart` | Tool `wifi_set_preview` cho model, tham số `ssid` và `change_password`. `llmRouterToolsFor()` chỉ đưa tool ra khi router có đủ 3 tool Wi-Fi, và được dùng chung ở `toolsFor`, `connect_device`, trạng thái router. `kWifiSections = ['ra0','rax0']` để model đọc được cả băng 2.4 GHz (trước đây chỉ có `ra0`, nên grammar ép model đọc sai) |
| 5 | `lib/ui/wifi_change_dialog.dart`, `wifi_rejoin_dialog.dart` (mới), `chat_screen.dart` | ① Hộp thoại nhập: SSID hiện tại từng băng, SSID điền sẵn, công tắc đổi mật khẩu, nhập lại mật khẩu, ẩn/hiện, bàn phím không gợi ý, nút Áp dụng chỉ bật khi hợp lệ và có thay đổi. ② Hộp thoại chờ: đếm ngược theo giờ thật, hết giờ tự trả `false`. `chat_screen` gán hai callback trong `initState` và trả về mặc định trong `dispose` |
| 6 | `lib/llm/chat_controller.dart` | Quy tắc 11 trong system prompt và ghi chú băng tần ở quy tắc 4. `parseWifiChangeCommand` (đường tắt; không bao giờ lấy mật khẩu từ câu chat). `wifiChangeCompletionText`. Gộp `_runDirectTool` dùng chung cho LAN và Wi-Fi |
| 7 | `test/wifi_change_flow_test.dart`, `wifi_chat_test.dart`, `wifi_dialog_test.dart` (mới), `tool_scope_test.dart` | 29 test mới; toàn bộ **113 test đạt**. Đã thử cố ý làm hỏng code (bỏ kiểm tra "không kết nối được", gửi thừa tham số) và test đều bắt được |
| 8 | (chạy app với board) | Đã chạy thử thành công trên Linux desktop với board thật |

### Các trạng thái kết quả (`status`)

| status | Ý nghĩa | Router |
|---|---|---|
| `confirmed` | Đã đổi và xác nhận | Giữ cấu hình mới |
| `cancelled` | Người dùng bấm Hủy | Không đổi |
| `invalid_input` | Dữ liệu sai luật agent | Không đổi |
| `preview_failed` / `no_change` | Router từ chối preview | Không đổi |
| `apply_failed` | Router lỗi khi apply | Giữ hoặc đã khôi phục cấu hình cũ |
| `rollback_pending` | Người dùng báo không kết nối được, hoặc hết giờ | Tự khôi phục khi hết 180s |
| `health_confirmation_failed` | Không kết nối lại hoặc không xác nhận được trước hạn | Tự khôi phục |
| `apply_disabled` / `unsupported` / `transaction_busy` | App chưa bật, router thiếu tool, hoặc đang có thay đổi khác | Không đổi |

---

## Kiểm tra

### Tự động
```bash
dart format lib test
flutter analyze          # chỉ có info "material.dart is deprecated" (có từ trước)
flutter test             # +113: All tests passed!
```

### Thủ công với board (bước 8)

| # | Kịch bản | Mong đợi |
|---|---|---|
| K1 | `đổi wifi` → Hủy | Router không đổi |
| K2 | Đổi tên → Áp dụng → "Không kết nối được" | `rollback_pending`; sau khoảng 3 phút router về tên cũ |
| K3 | Đổi tên → Áp dụng → "Đã kết nối được" | `confirmed`; cả 2 băng phát tên mới |
| K4 | Đổi tên và mật khẩu, kiểm bằng thiết bị khác | `confirmed`; thiết bị vào được cả 2.4 GHz và 5 GHz |
| K5 | Câu không khớp đường tắt (đi qua model) | Model gọi `wifi_set_preview`, không hỏi mật khẩu trong chat |
| K6 | Kiểm tra `chat.db` | Không có mật khẩu Wi-Fi trong database |

Lệnh kiểm tra trên board (chỉ đọc):
```bash
ssh -i ~/.ssh/id_rsa_board -o IdentitiesOnly=yes -o PubkeyAcceptedAlgorithms=+ssh-rsa \
  root@<IP-board> 'pgrep rollback_guard; ls /etc/router-agent/plans; \
  uci get wireless.rax0.ssid; uci get wireless.ra0.ssid'
```
Lệnh kiểm tra K6 (mật khẩu không hiện trên màn hình, kết quả mong đợi là `0`):
```bash
read -rs -p 'Mật khẩu Wi-Fi: ' PW; echo
python3 -c 'import sqlite3,sys; db=sqlite3.connect(sys.argv[1]); print(db.execute("select count(*) from messages where instr(content,?)>0 or instr(coalesce(tool_arguments_json,\"\"),?)>0",(sys.argv[2],sys.argv[2])).fetchone()[0])' ~/Documents/chat.db "$PW"; unset PW
```

---

## Giới hạn và lưu ý

- Mỗi lần đổi, **mọi thiết bị dùng Wi-Fi của router mất kết nối khoảng 25 giây**, kể cả mạng phụ (`ra1`, `ra2`, `rax1`) và mesh, vì router reload mọi radio.
- Agent gộp mọi lỗi tool thành `tool_failed`, nên app không phân biệt được nguyên nhân cụ thể (ví dụ `no_change`). Hộp thoại chặn trường hợp "không có thay đổi" ngay từ đầu.
- Mật khẩu người dùng **lỡ gõ vào chat** vẫn được lưu nguyên văn trong `chat.db` (đã quyết định không che). App không bao giờ dùng mật khẩu đó.
- Trên điện thoại dùng Wi-Fi của router, phản hồi của apply thường bị mất khi Wi-Fi reload. App vẫn đi tiếp tới bước chờ kết nối lại. Trường hợp này mới được tính tới trong thiết kế, **chưa thử trên điện thoại thật**.
- Sau `health_confirmation_failed`, app ở trạng thái đã ngắt kết nối; cần `kết nối tới <bí danh>` lại.

## Việc còn lại

1. **Commit/push** các thay đổi của giai đoạn 2 lên `dev/emulator-setup` (chưa merge vào `main`).
2. Nạp model từ file có sẵn trên máy (`--dart-define=MODEL_PATH=…`), để dùng chung cho desktop và emulator.
3. Chạy app trên Android emulator: cài Android SDK, tạo AVD với 6 GB RAM, `adb push` file model.
4. Thử trên điện thoại thật: mất Wi-Fi rồi kết nối lại, hiệu năng model.
5. Có thể thêm: đọc cả hai băng khi hỏi Wi-Fi chung chung; agent tự dọn các plan đã hết hạn.
