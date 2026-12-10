# Luồng tool ghi: code, thời gian và recovery

Tài liệu này mô tả giao dịch đổi IP tĩnh của `network.lan`. Model chỉ gọi được
`network_set_preview`; `network_set_apply` và `network_set_health_confirm` là
API nội bộ của ứng dụng sau khi người dùng xác nhận.

## Timeline thực tế

```text
App                              Router agent / rollback guard
───                              ─────────────────────────────
t0  network_set_preview  ─────▶ validate + read UCI + create plan
    ◀────────────────────────── plan_token + health_token + deadline + diff

t1  Người dùng nhấn Đồng ý trong native dialog
t2  network_set_apply    ─────▶ lock + backup + UCI commit + ubus reload
                                 SSH cũ có thể mất, response apply có thể mất

t3  App đóng SSH cũ, thử SSH tới IP mới (mỗi lần tối đa 5 s)
    network_get(lan)     ─────▶ xác minh ipaddr đúng IP mới
    health_confirm       ─────▶ confirmed, xóa backup/pending record
t4  App lưu IP mới và mới thông báo thành công cho người dùng
```

Plan có hạn 300 giây. App dừng thử sớm hơn deadline một giây và chờ một giây
giữa các lần retry. Thiết bị Wi-Fi thường tự renew DHCP; chỉ khi không tự
renew, UI mới hướng dẫn người dùng kết nối lại Wi-Fi.

## Ánh xạ sang code

| Pha | App | Router agent | Bất biến |
|---|---|---|---|
| Preview | `main-test/lib/llm/net_tools.dart` | `src/tools/network_set_preview.c:router_tool_network_set_preview` | Không commit/reload. App giữ kín hai token. |
| Plan bền vững | — | `src/tools/rollback/network_plan.c` | Plan chứa baseline, request, deadline và health token. |
| Apply | `main-test/lib/net/tool_host.dart:applyApprovedStaticLanChange` | `src/tools/network_set_preview.c:router_tool_network_set_apply` | Có lock, backup, baseline check và commit allow-list trước reload. |
| Pending/rollback | — | `src/tools/rollback/rollback.c`, `src/tools/rollback_guard.c` | Health token được copy vào pending record; guard rollback khi hết hạn. |
| Reconnect/confirm | `main-test/lib/net/tool_host.dart:_reconnectAndConfirmHealth` | `network_get`, `network_set_health_confirm` | Bắt buộc đọc lại LAN ở IP mới trước confirm. |

## Vì sao health token phát ở preview

Đổi địa chỉ LAN có thể đóng SSH ngay trong `network_set_apply`. Không thể coi
`fflush(stdout)` là bằng chứng app đã nhận response apply. Vì vậy health token
được sinh và trả với preview trước khi user xác nhận. Nó chưa thể confirm sớm:
guard chỉ chấp nhận token sau khi `network_set_apply` đã arm transaction ở
trạng thái `pending_health_confirmation`.

Nếu response apply bị mất, app dùng token đã giữ để reconnect và confirm. Nếu
apply không thành công hoặc app không thể confirm trước deadline, rollback
guard phục hồi backup. App không cập nhật IP đã lưu và không báo thành công
trước `health_confirm`.

## Checklist thay đổi code

- Không đưa `plan_token` hoặc `health_token` vào prompt, chat history hoặc UI.
- Không expose apply/health-confirm cho model.
- Không lưu IP mới trước khi `network_get(lan)` và health-confirm thành công.
- Giữ `rollback_guard` chạy trong toàn bộ trạng thái pending.
- Test cả response apply bình thường lẫn trường hợp SSH mất response sau reload.
