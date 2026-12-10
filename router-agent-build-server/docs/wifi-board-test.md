# Kiểm thử đổi Wi-Fi trên board thật (`wifi_set_*`)

Phạm vi: AP `rax0` (radio `MT7993.1.1`), và `target: "all"` (`rax0` + `ra0`)
ở mục 13. Không bao giờ đổi `apcli*`, `ra1`, `ra2`, `rax1`.

## Mock và board thật khác nhau ở đâu

`make test` trên PC (`test_wifi_*`) chạy với UCI giả, `/sbin/wifi` giả
(`tests/fixtures/fake_wifi.sh`) và socket hostapd giả. Nó chứng minh logic:
kiểm tra input, token dùng một lần, khoá giao dịch, deadline, rollback gọi đúng
hàm. Nó **không** chứng minh:

- libuci thật ghi `ssid`, `key`, `sae_password` vào `/etc/config/wireless`;
- `/sbin/wifi reload MT7993.1.1` của VNPT áp dụng thay đổi;
- đọc SSID đang phát qua `/var/run/hostapd/rax0` (`STATUS`);
- điện thoại vào được bằng mật khẩu mới, mật khẩu cũ bị từ chối;
- guard rollback sau 180 giây: khôi phục file và chạy `wifi reload` không tham
  số (đường này chưa từng chạy trên board).

Các bước dưới đây kiểm những điểm đó.

Ký hiệu: **[PC]** là terminal trên PC, trong thư mục repo. **[Board]** là phiên
SSH vào board (`ssh "$ROUTER_DEST"`).

## 0. Điều kiện trước

- PC nối board bằng **cáp LAN**. Không SSH qua Wi-Fi `rax0`: test sẽ cắt nó.
- Một điện thoại để kết nối Wi-Fi 2.4 GHz.
- Board còn bản gốc `/root/wifi-orig/` (tạo khi khảo sát).
- SSID và mật khẩu thử: chỉ ASCII in được, không có `"` `$` `` ` `` `\`; SSID
  1–32 ký tự, mật khẩu 8–63 ký tự. Ví dụ SSID: `0neai-test`.
- Không ghi mật khẩu vào file, tài liệu, chat hay lịch sử shell. Không bật
  `set -x`.

## 1. Build và test mock — [PC]

```sh
make clean && make OPENWRT_STAGING_ROOT=$HOME/Documents
make OPENWRT_STAGING_ROOT=$HOME/Documents test 2>&1 | tail -n 1
file build/mcp_stdio_server build/rollback_guard
```

Mong đợi: dòng `Router-agent C tool and read-only probe tests passed`; cả hai
file là `ELF 64-bit ... ARM aarch64`, interpreter `/lib/ld-musl-aarch64.so.1`.

## 2. Cài lên board

Phải thay cả `rollback_guard`: bản mới khôi phục scope Wi-Fi bằng
`/sbin/wifi reload`.

[PC] Kiểm tra không có giao dịch đang chờ:

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
ssh "$ROUTER_DEST" 'ls /etc/router-agent/transactions/pending/ 2>/dev/null'
```

Mong đợi: không in gì. Nếu có file thì **dừng lại**, không cài.

[PC] Cài hai binary:

```sh
scp -O -p build/mcp_stdio_server "$ROUTER_DEST:/tmp/mcp_stdio_server.new"
scp -O -p build/rollback_guard "$ROUTER_DEST:/tmp/rollback_guard.new"
ssh "$ROUTER_DEST" '
  /etc/init.d/router-agent-rollback-guard stop
  chmod 755 /tmp/mcp_stdio_server.new /tmp/rollback_guard.new
  mv /tmp/mcp_stdio_server.new /usr/libexec/router-agent/mcp_stdio_server
  mv /tmp/rollback_guard.new /usr/libexec/router-agent/rollback_guard
  /etc/init.d/router-agent-rollback-guard start
  ps | grep "[r]ollback_guard"
'
```

Mong đợi: một dòng chứa `/usr/libexec/router-agent/rollback_guard`.

## 3. Chuẩn bị

[PC] Tạo hàm gọi một tool. Mỗi lần gọi là một phiên SSH riêng, giống app.
Tham số đi qua stdin của SSH, không nằm trong argv trên board; `printf` là
lệnh có sẵn của bash nên mật khẩu không hiện trong danh sách process của PC.

```sh
mcp_call() {
  printf '%s\n' \
    '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"wifi-board-test","version":"1"}}}' \
    '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}' \
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"$1\",\"arguments\":$2}}" \
  | ssh "$ROUTER_DEST" /usr/libexec/router-agent/mcp_stdio_server | tail -n 1
}
```

[PC] Kiểm tra server đã có 3 tool mới:

```sh
printf '%s\n' \
  '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"wifi-board-test","version":"1"}}}' \
  '{"jsonrpc":"2.0","id":2,"method":"tools/list","params":{}}' \
  | ssh "$ROUTER_DEST" /usr/libexec/router-agent/mcp_stdio_server | tail -n 1 \
  | grep -o '"name":"[a-z_]*"'
```

Mong đợi: 11 tên, trong đó có `wifi_set_preview`, `wifi_set_apply`,
`wifi_set_health_confirm`.

[Board] Ghi lại trạng thái gốc (chép kết quả ra giấy hoặc giữ trong terminal):

```sh
md5sum /etc/config/wireless
uci -q get wireless.rax0.ssid
uci -q get wireless.ra0.ssid
hostapd_cli -p /var/run/hostapd -i rax0 status | grep '^ssid\[0\]='
```

Không dùng `uci show wireless`: lệnh đó in cả mật khẩu.

## 4. Test A — Từ chối input sai (không được đổi gì)

[PC]

```sh
mcp_call wifi_set_preview '{"target":"apclix0","ssid":"x"}'
mcp_call wifi_set_preview '{"target":"ra2","ssid":"x"}'
mcp_call wifi_set_preview '{"target":"rax0","ssid":"a$b"}'
mcp_call wifi_set_preview '{"target":"rax0","password":"short"}'
mcp_call wifi_set_preview '{"target":"rax0"}'
mcp_call wifi_set_preview '{"target":"rax0","ssid":"x","extra":"1"}'
```

Mong đợi: cả 6 lệnh trả lỗi. MCP server hiện chỉ trả mã chung `tool_failed` /
`Router tool reported an error.`, không trả mã chi tiết.

[Board] `ls /etc/router-agent/plans; md5sum /etc/config/wireless`

Mong đợi: thư mục `plans` rỗng (không có plan nào được tạo), md5 trùng bước 3.

## 5. Test B — Không xác nhận thì phải rollback

Mục đích: chứng minh guard khôi phục cả cấu hình lẫn Wi-Fi đang phát.

Lưu ý: rollback chạy `wifi reload` **không tham số**, tức khởi động lại mọi
radio. `ra0`, `ra2`, `apclix0` mất kết nối một lúc; dịch vụ mesh VNPT khởi động
lại khoảng 20 giây.

[PC] Nhập mật khẩu thử (không hiện trên màn hình) và preview:

```sh
read -rs -p 'Mat khau thu: ' WIFI_PASS; echo
OUT=$(mcp_call wifi_set_preview "{\"target\":\"rax0\",\"ssid\":\"0neai-test\",\"password\":\"$WIFI_PASS\"}")
printf '%s\n' "$OUT"
printf '%s' "$OUT" | grep -cF -- "$WIFI_PASS"
PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p)
```

Mong đợi:

- `status` là `ok`, có `plan_token`, `health_token`, `target` = `rax0`,
  `changes.ssid.before` = SSID gốc, `after` = `0neai-test`,
  `password_changed` = `true`.
- Lệnh `grep -cF` in `0`: response **không** chứa mật khẩu.

[PC] Apply:

```sh
mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"; date
```

Mong đợi: sau tối đa khoảng 1–2 phút, response có
`"status":"pending_health_confirmation"`, `"ssid_verified":true` và `deadline`
(epoch, bằng thời điểm apply + 180 s).

[Board] Ngay sau apply:

```sh
ls -l /etc/router-agent/transactions/pending/
uci -q get wireless.rax0.ssid
hostapd_cli -p /var/run/hostapd -i rax0 status | grep '^ssid\[0\]='
```

Mong đợi: `config.backup` và `pending.record`, quyền `-rw-------`;
`0neai-test` ở cả UCI lẫn hostapd. Điện thoại thấy `0neai-test`.

[PC] Thử dùng lại plan token (token chỉ dùng một lần):

```sh
mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"
```

Mong đợi: lỗi `tool_failed`.

**Không gọi health_confirm.** Đợi ít nhất **4 phút** kể từ lúc apply
(180 s + reload tối đa 60 s + mesh).

[Board] Sau 4 phút:

```sh
md5sum /etc/config/wireless
uci -q get wireless.rax0.ssid
uci -q get wireless.ra0.ssid
hostapd_cli -p /var/run/hostapd -i rax0 status | grep '^ssid\[0\]='
ls /etc/router-agent/transactions/pending/
```

Mong đợi:

- md5 **trùng** bước 3 (guard chép lại đúng từng byte bản backup);
- SSID `rax0` (UCI và hostapd) là SSID gốc; `ra0` không đổi;
- thư mục `pending` rỗng.

Điện thoại: `0neai-test` biến mất; kết nối SSID gốc bằng **mật khẩu gốc** được.

Nếu sau 6 phút vẫn chưa rollback: xem mục 9.

## 6. Test C — Đổi thành công và xác nhận

Đã chạy đạt trên board ngày 2026-12-07 (`rax0`: `0neai1` → `0neai2`, confirm
77 giây sau apply). Tất cả lệnh chạy ở **[PC]**, khi dấu nhắc là của PC
(`user@pc:...$`), không phải `root@VNPT:~#`. Mỗi khối là **một dòng**: dán vào
phiên SSH của board dễ bị dính dòng, còn một dòng thì luôn an toàn.

Điều kiện:

- Có `ROUTER_DEST` và hàm `mcp_call` (mục 3) **trong terminal đang dùng**; mở
  terminal mới là phải tạo lại.
- SSID mới khác SSID hiện tại, mật khẩu mới khác mật khẩu hiện tại; nếu trùng,
  bài test không chứng minh được gì.
- Giờ board đúng (`ssh "$ROUTER_DEST" date`); xem mục 11.

**C.0 — Kiểm tra môi trường và nhập mật khẩu mới**

```sh
echo "DEST=$ROUTER_DEST"; type mcp_call | head -1; ssh "$ROUTER_DEST" 'echo board-ok; uci -q get wireless.rax0.ssid; ls /etc/router-agent/transactions/pending/'
```

Mong đợi: `DEST=root@...`, `mcp_call is a function`, `board-ok`, SSID hiện tại,
và `pending/` không có `pending.record` (chỉ `finalized.record` là bình thường).

```sh
read -rs -p 'Mat khau moi: ' NEW_PASS; echo; echo "len=${#NEW_PASS}"
```

Mong đợi: `len=` từ 8 đến 63. Mật khẩu không hiện khi gõ, không vào lịch sử shell.

Tuỳ chọn, để chỉ gõ mật khẩu SSH một lần trong 20 phút (giúp kịp 180 giây):

```sh
ssh() { command ssh -o ControlMaster=auto -o ControlPath=/tmp/ssh-board-%C -o ControlPersist=20m "$@"; }; ssh "$ROUTER_DEST" 'echo connected'; ssh "$ROUTER_DEST" 'echo reuse-ok'
```

Nếu dòng thứ hai vẫn hỏi mật khẩu hoặc lỗi: `unset -f ssh`. Khi rút cáp hoặc
đổi đường mạng: `unset -f ssh; rm -f /tmp/ssh-board-*`.

**C.1 — Preview, apply, quét sóng** (thay `SSID_MOI`)

Chỉ apply khi cả hai token dài 64 ký tự và response không chứa mật khẩu. Quét
sau **25 giây**: quét sau 5 giây không thấy SSID nào của `rax0` vì beacon và
dịch vụ mesh còn đang khởi động lại. Lọc theo **tên**, không theo kênh, vì
radio 2.4G để `channel=auto`.

```sh
OUT=$(mcp_call wifi_set_preview "{\"target\":\"rax0\",\"ssid\":\"SSID_MOI\",\"password\":\"$NEW_PASS\"}"); PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p); HEALTH=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 2p); LEAK=$(printf '%s' "$OUT" | grep -cF -- "$NEW_PASS"); echo "PLAN=${#PLAN} HEALTH=${#HEALTH} leak=$LEAK"; printf '%s' "$OUT" | grep -o 'before\\":\\"[^\\]*\|after\\":\\"[^\\]*'; if [ ${#PLAN} -eq 64 ] && [ ${#HEALTH} -eq 64 ] && [ "$LEAK" = 0 ]; then mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"; date; sleep 25; nmcli -t -f CHAN,SIGNAL,SSID dev wifi list --rescan yes | grep -i neai; else echo "KHONG APPLY"; fi
```

Mong đợi:

- `PLAN=64 HEALTH=64 leak=0`; `before` = SSID hiện tại, `after` = `SSID_MOI`;
- apply: `pending_health_confirmation`, `ssid_verified:true`, `deadline`;
- `date` = giờ apply. **Từ đây có 180 giây** để confirm;
- quét: `<kênh 2.4G>:<sóng>:SSID_MOI`, không còn SSID cũ. Cột sóng có thể là `0`
  ở lần quét đầu; điều cần thấy là tên mạng.

**C.2 — Điện thoại**

Tắt rồi bật Wi-Fi (Android hiện danh sách quét cũ). Kết nối `SSID_MOI` bằng
mật khẩu mới. Phải vào được: đây là bằng chứng duy nhất mật khẩu mới có hiệu
lực, vì hostapd không cho đọc lại mật khẩu.

**C.3 — Token sai, token đúng, trạng thái** (ngay khi điện thoại vào được)

```sh
mcp_call wifi_set_health_confirm '{"health_token":"0000000000000000000000000000000000000000000000000000000000000000"}'; mcp_call wifi_set_health_confirm "{\"health_token\":\"$HEALTH\"}"; date; ssh "$ROUTER_DEST" 'grep "^state=" /etc/router-agent/transactions/pending/finalized.record; ls /etc/router-agent/transactions/pending/; echo "live: $(hostapd_cli -p /var/run/hostapd -i rax0 status | grep -E "^(ssid\[0\]|channel|num_sta\[0\])=" | tr "\n" " ")"'
```

Mong đợi:

- token sai: `tool_failed`; token đúng: `\"status\":\"confirmed\"`;
- `date` cách giờ apply dưới 180 giây;
- `state=confirmed`; `pending/` chỉ còn `finalized.record`;
- `live: channel=... ssid[0]=SSID_MOI num_sta[0]=1` (hoặc hơn: điện thoại).

Ghi chú: PC gọi health_confirm qua cáp LAN. App thật gọi qua điện thoại sau khi
kết nối lại; C.2 thay cho phần đó.

**C.4 — Không rollback, mật khẩu cũ bị từ chối** (sau giờ apply + 4 phút)

```sh
ssh "$ROUTER_DEST" 'date; grep "^state=" /etc/router-agent/transactions/pending/finalized.record; ls /etc/router-agent/transactions/pending/; echo "live: $(hostapd_cli -p /var/run/hostapd -i rax0 status | grep "^ssid\[0\]=")"'
```

Mong đợi: vẫn `state=confirmed` và `SSID_MOI`. Điện thoại: quên mạng
`SSID_MOI`, kết nối bằng **mật khẩu cũ**: phải bị từ chối; rồi kết nối lại bằng
mật khẩu mới.

Kết thúc: `unset NEW_PASS`.

## 7. Test D — Đưa về cấu hình gốc bằng tool

[PC]

```sh
read -rs -p 'Mat khau goc: ' ORIG_PASS; echo
OUT=$(mcp_call wifi_set_preview "{\"target\":\"rax0\",\"ssid\":\"SSID_GOC\",\"password\":\"$ORIG_PASS\"}")
PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p)
HEALTH=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 2p)
mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"
```

Thay `SSID_GOC` bằng SSID ghi ở bước 3. Điện thoại kết nối lại SSID gốc bằng
mật khẩu gốc, rồi [PC]:

```sh
mcp_call wifi_set_health_confirm "{\"health_token\":\"$HEALTH\"}"
unset ORIG_PASS
```

Mong đợi: `confirmed`; SSID ở UCI và hostapd là SSID gốc. md5 có thể **khác**
bước 3, vì libuci ghi lại định dạng file; điều cần so là giá trị.

## 8. Kiểm tra rò rỉ mật khẩu

Dùng mật khẩu thử (`WIFI_PASS`), lúc này không còn được dùng. [PC]

```sh
printf '%s\n' "$WIFI_PASS" | ssh "$ROUTER_DEST" '
  umask 077; cat > /tmp/.wifi-test-pattern
  echo "== agent:";   grep -rlF -f /tmp/.wifi-test-pattern /etc/router-agent
  echo "== config:";  grep -rlF -f /tmp/.wifi-test-pattern /etc/config
  echo "== vendor:";  grep -rlF -f /tmp/.wifi-test-pattern /tmp/mtk/wifi
  echo "== syslog: $(logread | grep -cF -f /tmp/.wifi-test-pattern)"
  rm -f /tmp/.wifi-test-pattern
'
unset WIFI_PASS
```

Mong đợi:

- `agent` và `config`: không có file nào;
- `vendor` và `syslog`: có thể có. Đây là rò rỉ của firmware VNPT đã ghi trong
  `docs/security.md`; ghi lại kết quả để xác nhận tài liệu đó.

## 9. Khôi phục khẩn cấp (chỉ khi guard không rollback)

[Board]

```sh
/etc/init.d/router-agent-rollback-guard stop
cp /root/wifi-orig/uci-wireless /etc/config/wireless
wifi reload MT7993.1.1
hostapd_cli -p /var/run/hostapd -i rax0 status | grep '^ssid\[0\]='
ls -l /etc/router-agent/transactions/pending/
```

Giữ nguyên thư mục `pending`, không khởi động lại guard. Gửi kết quả cho người
phát triển trước.

## 10. Điều kiện đạt

- [ ] Test A: 6 lỗi, không có plan, md5 không đổi.
- [ ] Test B: apply trả `ssid_verified`; sau 4 phút md5 trùng bản gốc, SSID gốc
      ở hostapd, mật khẩu gốc vào được, `pending` rỗng; token dùng lại bị từ chối.
- [ ] Test C: mật khẩu mới vào được, mật khẩu cũ bị từ chối, token sai bị từ
      chối, confirm thành công, không rollback sau 4 phút.
- [ ] Test D: về lại SSID và mật khẩu gốc.
- [ ] Mục 8: không có mật khẩu trong `/etc/router-agent` và `/etc/config`.
- [ ] Preview không chứa mật khẩu (`grep -cF` = 0).

Chưa kiểm: `ra0`; mã lỗi chi tiết (server đang giấu).

## 11. Những điều đã gặp khi chạy trên board (2026-12-07)

- **Giờ board sai.** Board không có pin giữ giờ; sau khởi động `date` có thể lệch
  cả năm trong khi `ntpd` vẫn chạy nhưng chưa đồng bộ được. Plan, deadline và
  guard dùng giờ thực, nên nếu NTP nhảy giờ giữa giao dịch, guard có thể rollback
  ngay. Trước khi test, chỉnh giờ theo PC:
  `ssh "$ROUTER_DEST" "date -s '$(date '+%Y-%m-%d %H:%M:%S')' && date"`.
- **`finalized.record`** trong `pending/` là biên bản giao dịch kết thúc gần
  nhất (`state=confirmed` hoặc `rolled_back`); luôn còn đó và không chặn giao
  dịch mới. Chỉ `pending.record` / `config.backup` nghĩa là có giao dịch đang chờ.
- **Chữ `O` và số `0`** trông giống nhau (`Oneai-test` khác `0neai`). Lấy SSID gốc
  từ board thay vì gõ tay:
  `ORIG_SSID=$(ssh "$ROUTER_DEST" 'uci -q get wireless.rax0.ssid')`.
- **`iwinfo rax0 info`** báo `ESSID: unknown` trên driver MTK: không dùng được để
  kiểm tra SSID; dùng `hostapd_cli ... status` và quét bằng laptop (`nmcli`).
- **Plan bỏ dở** (preview mà không apply) nằm lại trong `/etc/router-agent/plans`
  và chứa mật khẩu mới cho tới khi bị xoá tay; code chưa tự dọn plan hết hạn.

## 12. Chạy nhanh — các lệnh đã dùng trên board

Toàn bộ chạy ở **[PC]** (dấu nhắc của PC, không phải `root@VNPT:~#`), trong
**cùng một terminal** từ đầu đến cuối. Mỗi khối dán một lần. Chỉ cần sửa
`ROUTER_DEST` và `NEW_SSID`; mật khẩu luôn nhập bằng `read -rs`, không ghi vào
lệnh.

### 12.1 Chuẩn bị terminal (mỗi lần mở terminal mới)

```sh
ROUTER_DEST='root@BOARD_LAN_IP'
```

```sh
mcp_call() {
  printf '%s\n' \
    '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2024-11-05","capabilities":{},"clientInfo":{"name":"wifi-board-test","version":"1"}}}' \
    '{"jsonrpc":"2.0","method":"notifications/initialized","params":{}}' \
    "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/call\",\"params\":{\"name\":\"$1\",\"arguments\":$2}}" \
  | ssh "$ROUTER_DEST" /usr/libexec/router-agent/mcp_stdio_server | tail -n 1
}
```

```sh
echo "DEST=$ROUTER_DEST"; type mcp_call | head -1; ssh "$ROUTER_DEST" 'date; echo "rax0: $(uci -q get wireless.rax0.ssid)"; ls /etc/router-agent/transactions/pending/'
```

Mong đợi: `DEST=root@...`, `mcp_call is a function`, giờ board đúng (nếu sai:
mục 11), SSID hiện tại, `pending/` không có `pending.record`.

### 12.2 Đổi SSID + mật khẩu, có health_confirm

```sh
NEW_SSID='0neai2'
```

```sh
read -rs -p 'Mat khau moi: ' NEW_PASS; echo; echo "len=${#NEW_PASS}"
```

Preview → kiểm tra → apply → quét sau 25 giây (một dòng):

```sh
OUT=$(mcp_call wifi_set_preview "{\"target\":\"rax0\",\"ssid\":\"$NEW_SSID\",\"password\":\"$NEW_PASS\"}"); PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p); HEALTH=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 2p); LEAK=$(printf '%s' "$OUT" | grep -cF -- "$NEW_PASS"); echo "PLAN=${#PLAN} HEALTH=${#HEALTH} leak=$LEAK"; printf '%s' "$OUT" | grep -o 'before\\":\\"[^\\]*\|after\\":\\"[^\\]*'; if [ ${#PLAN} -eq 64 ] && [ ${#HEALTH} -eq 64 ] && [ "$LEAK" = 0 ]; then mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"; date; sleep 25; nmcli -t -f CHAN,SIGNAL,SSID dev wifi list --rescan yes | grep -i neai; else echo "KHONG APPLY"; fi
```

Kết quả đã thấy (2026-12-07):

```text
PLAN=64 HEALTH=64 leak=0
before\":\"0neai1
after\":\"0neai2
... \"status\":\"pending_health_confirmation\",\"target\":\"rax0\",\"deadline\":...,\"ssid_verified\":true ...
Mon Dec  7 02:37:52 PM +07 2026
11:0:0neai2
44:0:0neai
```

Điện thoại: tắt/bật Wi-Fi, kết nối `NEW_SSID` bằng mật khẩu mới. Ngay khi vào
được (trong 180 giây kể từ giờ apply), token sai → token đúng → trạng thái:

```sh
mcp_call wifi_set_health_confirm '{"health_token":"0000000000000000000000000000000000000000000000000000000000000000"}'; mcp_call wifi_set_health_confirm "{\"health_token\":\"$HEALTH\"}"; date; ssh "$ROUTER_DEST" 'grep "^state=" /etc/router-agent/transactions/pending/finalized.record; ls /etc/router-agent/transactions/pending/; echo "live: $(hostapd_cli -p /var/run/hostapd -i rax0 status | grep -E "^(ssid\[0\]|channel|num_sta\[0\])=" | tr "\n" " ")"'
```

Kết quả đã thấy:

```text
... \"code\":\"tool_failed\" ...                 (token sai bị từ chối)
... \"status\":\"ok\",\"data\":{\"status\":\"confirmed\"} ...
Mon Dec  7 02:39:09 PM +07 2026                   (77 giây sau apply)
state=confirmed
finalized.record
live: channel=11 ssid[0]=0neai2 num_sta[0]=1
```

Sau giờ apply + 4 phút, kiểm tra không rollback; điện thoại thử mật khẩu cũ
(phải bị từ chối):

```sh
ssh "$ROUTER_DEST" 'date; grep "^state=" /etc/router-agent/transactions/pending/finalized.record; ls /etc/router-agent/transactions/pending/; echo "live: $(hostapd_cli -p /var/run/hostapd -i rax0 status | grep "^ssid\[0\]=")"'
```

### 12.3 Không confirm → guard phải rollback

SSID/mật khẩu test phải khác cấu hình hiện tại; sau rollback board quay về
đúng cấu hình hiện tại.

```sh
TMP_SSID='0neai3'; BASE_MD5=$(ssh "$ROUTER_DEST" 'md5sum /etc/config/wireless' | cut -d' ' -f1); echo "BASE_MD5=$BASE_MD5"
```

```sh
read -rs -p 'Mat khau thu: ' TMP_PASS; echo; echo "len=${#TMP_PASS}"
```

```sh
OUT=$(mcp_call wifi_set_preview "{\"target\":\"rax0\",\"ssid\":\"$TMP_SSID\",\"password\":\"$TMP_PASS\"}"); PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p); LEAK=$(printf '%s' "$OUT" | grep -cF -- "$TMP_PASS"); echo "PLAN=${#PLAN} leak=$LEAK"; printf '%s' "$OUT" | grep -o 'before\\":\\"[^\\]*\|after\\":\\"[^\\]*'; if [ ${#PLAN} -eq 64 ] && [ "$LEAK" = 0 ]; then mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"; date; sleep 25; nmcli -t -f CHAN,SIGNAL,SSID dev wifi list --rescan yes | grep -i neai; else echo "KHONG APPLY"; fi
```

**Không** gọi health_confirm. Sau giờ apply + 4 phút:

```sh
ssh "$ROUTER_DEST" 'date; md5sum /etc/config/wireless; ls -l /etc/router-agent/transactions/pending/; grep "^state=" /etc/router-agent/transactions/pending/finalized.record; echo "rax0 uci: $(uci -q get wireless.rax0.ssid)"; echo "rax0 live: $(hostapd_cli -p /var/run/hostapd -i rax0 status | grep -E "^(ssid\[0\]|channel)=" | tr "\n" " ")"; echo "ra0 uci: $(uci -q get wireless.ra0.ssid)"; logread | grep -i "rollback_guard" | tail -n 3'; echo "BASE_MD5=$BASE_MD5"; nmcli -t -f CHAN,SIGNAL,SSID dev wifi list --rescan yes | grep -i neai
```

Mong đợi: md5 trùng `BASE_MD5`, `state=rolled_back`, `pending/` chỉ còn
`finalized.record`, `rax0` về SSID trước test, `ra0` không đổi, không có
`guard check failed`, laptop không còn thấy `TMP_SSID`.

### 12.4 Dọn dẹp cuối buổi

```sh
unset NEW_PASS TMP_PASS WIFI_PASS REPLY; unset -f ssh 2>/dev/null; rm -f /tmp/ssh-board-*
```

## 13. Test E — `target: "all"` (cả hai băng tần)

Chuẩn bị terminal như mục 12.1 (`ROUTER_DEST`, `mcp_call`). Ghi SSID gốc của hai
băng để so sánh:

```sh
ssh "$ROUTER_DEST" 'for s in rax0 ra0; do echo "$s uci=$(uci -q get wireless.$s.ssid) live=$(hostapd_cli -p /var/run/hostapd -i $s status | sed -n "s/^ssid\[0\]=//p")"; done; ls /etc/router-agent/transactions/pending/'
```

### 13.1 `tools/list` có `all`

Mong đợi: `wifi_set_preview` có `"enum":["all","rax0","ra0"]`.

### 13.2 Không xác nhận → guard rollback cả hai

```sh
OUT=$(mcp_call wifi_set_preview '{"target":"all","ssid":"0neai-test"}'); printf '%s\n' "$OUT"
PLAN=$(printf '%s' "$OUT" | grep -o '[0-9a-f]\{64\}' | sed -n 1p)
mcp_call wifi_set_apply "{\"plan_token\":\"$PLAN\",\"confirmed\":true}"; date
```

Mong đợi:

- preview: `targets` = `["rax0","ra0"]`, `changes.ssid` có hai phần tử với
  `before` là SSID gốc **riêng** của từng băng;
- apply: `pending_health_confirmation`, `target` = `all`;
- `uci` và `hostapd` của **cả** `rax0` lẫn `ra0` là `0neai-test`; quét Wi-Fi
  (`nmcli -t -f CHAN,SSID dev wifi list --rescan yes`) thấy `0neai-test` ở cả
  kênh 2.4 GHz và 5 GHz (beacon có thể mất ~25 s mới hiện).

Không gọi health_confirm. Sau 180 s, chạy lại lệnh đọc SSID ở đầu mục: mỗi băng
trở về SSID gốc **của nó** (hai giá trị khác nhau), `finalized.record` có
`state=rolled_back`.

### 13.3 Đổi thật và xác nhận

Dùng script hỏi SSID/mật khẩu bằng `read -s` để mật khẩu không hiện trên màn
hình hay lịch sử shell. Sau apply, kết nối một thiết bị vào SSID mới bằng mật
khẩu mới (cả 2.4 GHz và 5 GHz nếu thiết bị hỗ trợ), rồi gọi
`wifi_set_health_confirm` trong 180 s. Mong đợi `{"status":"confirmed"}` và
`finalized.record` có `state=confirmed`.
