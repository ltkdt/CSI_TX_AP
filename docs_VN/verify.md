# Kiểm chứng: Nhật ký nghiệm thu phần cứng (Hardware acceptance log)

Đây không phải là tài liệu mô tả module. Tệp này ghi lại những gì đã được **đo đạc trên phần cứng thực tế**, theo đúng trình tự, kèm theo các thông số quan sát được thực tế và những lỗi gặp phải trước đó để bạn nắm rõ hành vi kỳ vọng khi tự vận hành.

Quy tắc cho tệp này:

- Mỗi bài kiểm thử là một mục riêng, được nối thêm vào cuối, tuyệt đối không viết lại để làm đẹp kết quả;
- Mỗi mục nêu rõ những gì nó chứng minh được và những gì nó **không** chứng minh được;
- Một con số trông có vẻ sai vẫn được ghi nhận là sai, không làm tròn để đánh đạt (pass);
- Các điều kiện tiên quyết dễ bị bỏ quên (tường lửa, ghim kết nối mạng) là một phần bắt buộc của mỗi mục, vì chúng là nguyên nhân gây ra toàn bộ các kết quả âm tính giả (false negative) từ trước đến nay.

Môi trường chung cho tất cả các mục: laptop `mx`, địa chỉ MAC của `wlan0` là `c0:35:32:0c:80:c7`, ESP-IDF v6.1, bo mạch kết nối qua cổng `/dev/ttyACM0` (USB-Serial-JTAG).

---

## Bài kiểm thử 1 — Luồng TX AP + gói tin đánh dấu UDP, dùng laptop đóng vai trò RX thay thế

**Ngày:** 2026-12-01 · **Trạng thái: ĐẠT (PASS)** · **Phạm vi:** Firmware phía TX, SoftAP, DHCP, danh sách cho phép (allowlist), điều nhịp gửi tin (pacing), truyền tải UDP. **Chưa có bo mạch RX tham gia.**

### Mô hình kết nối (Topology)

```text
laptop  ──kết nối csi-tx-ap──>  TX ESP32-C5 (SoftAP + bộ phát gói tin)
192.168.4.2                     192.168.4.1, kênh 6, 2.4 GHz, WPA2
                                targets=1  →  laptop
```

Laptop đóng vai trò thay thế cho RX: nó đếm số lượng gói tin đánh dấu (marker) mà TX gửi tới.

Phần cứng được sử dụng cho bài kiểm thử này: [Bo mạch ESP32-C5 Mini USB-C](https://www.cnx-software.com/2026/04/28/esp32-c5-mini-usb-c-board-offers-dual-band-wifi-6-and-up-to-14x-gpio-pins-for-iot-projects/)

### Cấu hình

| Thiết lập | Giá trị |
|---|---|
| `CONFIG_CSI_TX_AP_BAND` | 2.4 GHz (`WIFI_BAND_MODE_2G_ONLY`) |
| `CONFIG_CSI_TX_AP_CHANNEL` | 6 |
| `CONFIG_CSI_TX_MODE` | `UDP_MARKER` |
| `CONFIG_CSI_TX_PPS` | 100 |
| `CONFIG_CSI_TX_UDP_PORT` | 5555 |
| `CONFIG_CSI_TX_DSCP` | 46 |
| `CONFIG_CSI_TX_TARGET_MACS` | `c0:35:32:0c:80:c7` |

Các lệnh được sử dụng để thiết lập và kiểm chứng ở phía máy tính (desktop):

```
nmcli connection up csi-tx-ap
ip -4 addr show wlan0 | grep inet      # phải hiển thị dải 192.168.4.x
ping -c 3 192.168.4.1                  # tỷ lệ mất gói (loss) phải là 0%
sudo -v
sudo tcpdump -ni wlan0 udp port 5555 > /tmp/tcpdump.txt 2>&1 &
python3 tools/udp_marker_count.py --expect-pps 100 --duration 20
```


### Bằng chứng phía TX (log serial, `idf.py monitor --no-reset`)

```text
I (1284) esp_netif_lwip: DHCP server started on interface WIFI_AP_DEF with IP: 192.168.4.1
I (1332) tx_board: band=2g proto=0x07 bw=20MHz ch=6
I (1343) gen: socket bound to AP address 192.168.4.1
I (1347) gen: mode=udp-marker pps=100 period=10000 us dscp=46
I (1xxxx) tx_ap: station c0:35:32:0c:80:c7 joined (aid=1)
I (1xxxx) tx_ap: lease c0:35:32:0c:80:c7 -> 192.168.4.2 (allowed=1)
I (1xxxx) tx_ap: target c0:35:32:0c:80:c7 -> 192.168.4.2
I (1xxxx) gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0
```

`proto=0x07` = `11B|11G|11N`, không có cờ `0x40` — việc khóa tắt chuẩn AX (802.11ax) hoạt động đúng.

### Bằng chứng trên đường truyền (`tcpdump -ni wlan0 -c 30 udp port 5555`)

```text
15:41:46.956269 IP 192.168.4.1.60942 > 192.168.4.2.5555: UDP, length 4
... 30 packets, ~10 ms apart, up to 15:41:47.246503
30 packets captured / 39 received by filter / 0 dropped by kernel
```

### Bằng chứng phía nhận (`tools/udp_marker_count.py`)

```text
total_datagrams     2001        valid_markers      2001
wrong_payload          0        wrong_port            0
span_seconds      20.001        mean_pps          99.997
interval_mean_ms    10.0        interval_stdev_ms   1.509
interval_p95_ms    11.71        interval_max_ms     25.82
interval_min_ms    0.013        max_gap_in_periods   2.58
expected_pps       100.0        deviation_percent    -0.0
within_tolerance    True
```

### Những gì bài kiểm thử này chứng minh được

1. SoftAP 2.4 GHz kết nối (associate) thành công với một station và cấp phát địa chỉ IP qua DHCP.
2. Danh sách cho phép (MAC allowlist) khớp thành công và đưa station vào danh sách đích (target) thông qua cơ chế sự kiện (event-driven), không dùng vòng lặp thăm dò (polling).
3. Bộ phát gói tin (generator) duy trì đúng tốc độ đã cấu hình: `tx=100.0/s`, `err=0`, `coalesced=0` xuyên suốt nhiều phút.
4. Gói tin đánh dấu 4-byte `F0 9F 91 BB` đến được station trên cổng 5555, tỷ lệ hợp lệ 2001/2001, không sai payload, không sai cổng.
5. Tốc độ trung bình khớp với cấu hình với sai số chỉ 0.003% trong suốt 20 giây.

### Những gì bài kiểm thử này **không** chứng minh được

- **Pha điều nhịp (pacing phase) chưa sạch.** Các chỉ số `interval_stdev_ms 1.509` và `max_gap_in_periods 2.58`, cùng với `interval_min_ms 0.013`, cho thấy các gói tin đến đúng tốc độ *trung bình* nhưng nhịp không đều: thỉnh thoảng có các cặp gói đến sát nhau (`0.013 ms`) được bù trừ bằng một khoảng trễ (`25.8 ms`). Đường cơ sở giả lập (synthetic baseline) cho cùng bộ đếm này đạt `stdev 0.127 ms` / `max_gap 1.05`, do đó sự bất thường này nằm ở bộ điều nhịp phía TX chứ không phải do công cụ đo. **Không được tuyên bố hệ thống đạt điều nhịp pha cố định (fixed-phase pacing) từ lần chạy này.** Hãy đặt mục tiêu cần đạt là `max_gap_in_periods < 1.5`.
- Chưa có bo mạch RX thực tế tham gia; chất lượng CSI, số lượng sóng mang phụ (subcarrier) và `csi_target_pps` chưa được kiểm chứng.
- Chế độ ICMP chưa được kiểm thử ở đây.
- Băng tần 5 GHz chưa được kiểm thử thành công trong lần chạy này — xem ghi chú bên dưới.

### Các điều kiện tiên quyết bắt buộc (thiếu sẽ gây lỗi)

Đây là những vấn đề tốn nhiều thời gian tìm ra nhất; hãy kiểm tra kỹ trước khi chạy lại.

| # | Yêu cầu | Lý do |
|---|---|---|
| 1 | `sudo ufw allow in on wlan0 to any port 5555 proto udp` | `ufw` đang đặt chính sách mặc định `INPUT policy drop`; nhân hệ điều hành (kernel) nhận gói tin nhưng không socket nào đọc được. `tcpdump` bắt gói ở tầng `AF_PACKET` (**trước** netfilter), nên nó vẫn hiển thị luồng gói tin bình thường trong khi cả bộ đếm lẫn raw socket probe đều không nhận được gì. |
| 2 | Giữ kết nối trên `csi-tx-ap` suốt quá trình chạy | Laptop tự động chuyển vùng (roam) sang profile mạng khác có internet; mọi kết quả bằng 0 trước đó đều do quá trình chạy bị ngắt quãng khỏi AP. Hãy ghim mạng bằng lệnh `nmcli connection modify csi-tx-ap connection.autoconnect-priority 100`. |
| 3 | Log serial phải hiển thị `targets=1` | `targets=0` nghĩa là chưa cấp được DHCP lease; bộ đếm sẽ luôn in ra 0 bất kể cấu hình ra sao. |
| 4 | Dùng `idf.py monitor --no-reset` để bắt log trực tiếp | Lệnh `monitor` thông thường sẽ reset chip khi kết nối, làm ngắt kết nối Wi-Fi giữa chừng khi đang đo. |
| 5 | Chỉ có duy nhất một tiến trình lắng nghe trên cổng `:5555` | `espectre collect` và add-on HA cũng chiếm dụng (bind) cổng marker này. |

### Các hướng điều tra sai được ghi lại để tránh lặp lại

| Nhận định đưa ra trong phiên làm việc | Kết luận thực tế |
|---|---|
| Đường truyền TX 5 GHz làm rơi gói tin (drop frames) | **Sai.** Băng tần 2.4 GHz hành xử y hệt; vấn đề không nằm ở băng tần. |
| Socket chưa bind (unbound) đã chọn nhầm interface nguồn | **Sai về mặt chẩn đoán.** Việc thêm bind giúp tăng tính ổn định vô hại, nhưng không giải quyết được vấn đề. |
| `rp_filter=2` trên `wlan0` làm rơi gói tin | **Sai.** Đã chỉnh về `0`, gói tin nhận được vẫn bằng 0. |
| Lỗi `sendto` `ENOMEM` (errno 12) là nguyên nhân gốc rễ | **Sai.** Chỉ xảy ra 3 lần lúc khởi động trước khi có DHCP lease đầu tiên; sau đó `err=0`. |
| `IP_EVENT_ASSIGNED_IP_TO_CLIENT` là ID sự kiện sai | **Sai.** Tệp `esp_netif_types.h:102` đã alias tên cũ này; trình xử lý sự kiện (handler) vốn đã đúng ngay từ đầu. |

Bài học rút ra: kết hợp `tcpdump` với một raw socket probe giúp phân biệt ngay lập tức lỗi do tường lửa phía client hay do firmware chỉ trong một lần kiểm tra — lẽ ra cặp công cụ này phải là bước thực hiện **đầu tiên**.

---

## Bài kiểm thử 2 — TX AP băng tần 5 GHz, RX chạy ESPectre nguyên bản, CSI được kéo về laptop

**Ngày:** 2026-12-02 · **Trạng thái: ĐẠT (PASS)** cho đúng câu hỏi mà bài kiểm thử này đặt ra ("liệu CSI đã được tạo và thu được hay chưa"). **Phạm vi:** SoftAP băng tần 5 GHz, bo mạch ESP32-C5 thứ hai chạy ESPectre kết nối được **mà không cần nạp lại firmware**, TX là nguồn phát lưu lượng duy nhất, và CSI được truyền về laptop qua HTTP. **Chưa dùng ứng dụng thu thập nào.**

### Mô hình kết nối (Topology)

```text
          TX ESP32-C5                         RX ESP32-C5 (ESPectre, nguyên bản, 5 GHz auto)
          SoftAP csi-tx-ap, ch36    ◀──CSI──  d0:cf:13:e5:6f:38
          192.168.4.1, 5 GHz,                  192.168.4.2, :62587 direct HTTP
          UDP marker generator
                     ▲
                     │ join csi-tx-ap, 192.168.4.4
                laptop (chỉ chạy curl)
```

Chỉ có **một** liên kết vô tuyến mang khung CSI (TX → RX). Laptop là trạm thứ ba trên cùng AP và chỉ *đọc* luồng HTTP của RX; nó không mang lưu lượng kích thích, và đây chính là điểm loại bỏ router khỏi đường truyền so với các lần đo qua desktop AP.

### Cấu hình

| Thiết lập | Giá trị |
|---|---|
| `CONFIG_CSI_TX_AP_BAND` | 5 GHz (`WIFI_BAND_MODE_5G_ONLY`) |
| `CONFIG_CSI_TX_AP_CHANNEL` | 36 |
| `CONFIG_CSI_TX_MODE` | `UDP_MARKER` |
| `CONFIG_CSI_TX_PPS` | 100 |
| `CONFIG_CSI_TX_UDP_PORT` | 5555 |
| `CONFIG_CSI_TX_TARGET_MACS` | `d0:cf:13:e5:6f:38` (chỉ RX) |
| Firmware RX | ESPectre **không thay đổi** — `wifi_band_policy` vẫn là `auto` |

```bash
# Phía TX
idf.py build && idf.py -p /dev/ttyACM0 flash
idf.py -p /dev/ttyACM0 monitor --no-reset     # tuyệt đối không dùng monitor trần: nó reset chip

# Phía laptop, khi đã kết nối vào csi-tx-ap
for h in 192.168.4.2 192.168.4.3 192.168.4.4; do
  s=$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 \
      -H 'Origin: https://test.espectre.dev' "http://$h:62587/espectre/v1/health")
  echo "$h -> $s"        # host trả 200 chính là RX
done
curl -sS --max-time 5 -H "Origin: https://test.espectre.dev" \
     -D /tmp/csi_headers.txt -o /tmp/csi_probe.bin \
     "http://192.168.4.2:62587/espectre/v1/csi"
```

### Bằng chứng phía TX (log serial)

```text
I (xxx) tx_board: band=5g proto=0x34 bw=20MHz ch=36
I (xxx) gen: socket bound to AP address 192.168.4.1
I (xxx) gen: mode=udp-marker pps=100 period=10000 us dscp=46
I (xxx) tx_ap: station d0:cf:13:e5:6f:38 joined (aid=1)
I (xxx) tx_ap: lease d0:cf:13:e5:6f:38 -> 192.168.4.2 (allowed=1)
I (xxx) gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0
```

`proto=0x34` = `11A|11N|11AC`; không có bit `0x40`, nghĩa là chốt chặn AX vẫn giữ nguyên trên băng 5 GHz.

### Bằng chứng phía RX

Log console của RX trong lúc kéo dữ liệu:

```text
gen:0.0 tx:0.0 rx:100.2 cb:100.2 accepted:99.2 hwerr:0.0 occ:100%
```

`gen:0.0` và `tx:0.0` là bằng chứng RX không tự tạo lưu lượng: mọi khung CSI nó đo được đều do marker của TX kích thích.

### Bằng chứng HTTP và dữ liệu I/Q

```text
HTTP/1.1 200 OK
Content-Type: application/octet-stream
Transfer-Encoding: chunked
Access-Control-Allow-Origin: https://test.espectre.dev
curl: (28) Operation timed out after 5000 ms with 125748 bytes received
```

`125748` byte giải mã được bằng schema V8 của `rt-wireless-sensing/src/csi_header.rs` + `src/decoder.rs`:

| Thuộc tính | Giá trị quan sát được |
|---|---|
| Khung truyền | magic `0x52505345`, prefix 60 B, record 192 B (64 header + 128 payload), phần dư **0** |
| Số bản ghi | **499**, `stream_sequence 1 → 499`, `fresh_record_total 499`, `raw_drop_total 0`, `raw_send_backpressure_total 0` |
| Nhịp | dải `device_ticks_us` là 4980 ms, trung vị delta **10 001 µs** → đúng 100 pps |
| Chip / flags | `chip_code 5` = C5, `flags 0x0A` = FRESH \| `wifi_rx_ts` hợp lệ |
| Vô tuyến | `channel 36`, PHY **vht**, LTF **vht-ltf**, băng thông 20 MHz, `num_sc 64` |
| Tín hiệu | RSSI −46 dBm, nhiễu nền −99 dBm, 90.6 % slot I/Q khác 0, bin null (0,1) bằng 0, trung bình \|H\| mỗi bản ghi 742 … 9391 |

### Những gì bài kiểm thử này chứng minh được

1. Firmware TX dựng được SoftAP **5 GHz** ở kênh 36 và ghim mặt nạ giao thức về 11A/11N/11AC (`0x34`).
2. Một bo mạch RX ESP32-C5 chạy ESPectre **nguyên bản** kết nối được vào AP đó mà không cần build lại, không cần ép băng tần (`wifi_band_policy: auto`), và dừng đúng ở `ch:36`.
3. Allowlist MAC nhận trạm theo sự kiện: `allowed=1`, `targets=1`.
4. TX là nguồn kích thích **duy nhất** (`gen:0.0 tx:0.0 rx:100.2` tại RX).
5. CSI được tạo, được ghi nhận và đọc được qua HTTP ở 100 bản ghi/giây, không mất gói, không backpressure — và đây là CSI thật: VHT 20 MHz, 64 sóng mang phụ, RSSI −46 dBm, biên độ biến thiên.

### Những gì bài kiểm thử này **không** chứng minh được

- **Tệp 499 bản ghi chỉ là cửa sổ 5 giây** bị `curl --max-time 5` cắt ngang. Nó chứng minh định dạng, tốc độ và thứ tự, không chứng minh độ ổn định dài hạn.
- **Pha điều nhịp vẫn chưa đo tại RX.** Con số `max_gap_in_periods 2.58` của Bài 1 đo ở card Wi-Fi laptop; mục tiêu `< 1.5` chưa được xác nhận lẫn chưa bị bác bỏ ở đây.
- **Chưa chạy ứng dụng thu thập nào.** `rt-wireless-sensing --marker-free` (không gửi marker, giữ thiết bị ở `external`, ghi ra `capture_v8_marker_free.bin`) chưa được chạy với AP này.
- Chưa chấm chất lượng phát hiện; `occ:100%` là độ lấp đầy của lưới chấp nhận (admission grid), không phải một phép đo độ chính xác.

### Các điều kiện tiên quyết bắt buộc (thiếu sẽ gây lỗi)

| # | Điều kiện | Lý do |
|---|---|---|
| 1 | Gửi `Origin: https://test.espectre.dev` trong **mọi** request | Thiếu header này API trả về body 15 byte `Origin required` (HTTP 403). Nó trông giống một luồng rỗng và là kiểu lỗi gây hiểu nhầm nhiều nhất của bài kiểm thử này. |
| 2 | Không chạy `idf.py monitor` mà thiếu `--no-reset` | `monitor` trần sẽ reset chip, làm RX mất kết nối giữa lần đo. |
| 3 | Không giữ `/dev/ttyACM0` khi đang flash/provision | Lỗi `Improv provisioning failed: … multiple access on port?` trước đây do chính một phiên monitor giữ cổng. |
| 4 | Kiểm tra địa chỉ mình đang probe **không phải** laptop | Ping chính mình trả về `0.049 ms`, còn một vòng Wi-Fi thật là `~1.3 ms`. Kiểm tra `ip -4 addr show wlan0` trước. |
| 5 | Đừng mặc định `192.168.4.2` là RX | DHCP cấp `.2` cho trạm đầu tiên; RX và laptop có thể đổi vai giữa các lần chạy. Luôn quét lại. |
| 6 | `ip neigh` không tìm ra RX | RX không khởi tạo kết nối nào nên chỉ xuất hiện trong bảng ARP sau khi có thứ gì đó nói chuyện với nó. Cách tìm đáng tin là quét `/health` như trên. |

### Vì sao ESPectre chọn HTTP thay vì console serial

Cổng serial là phương án truyền tải khả dĩ còn lại, và cũng chính là nơi đọc được các bộ đếm CSI như `rx:100.2 cb:100.2 occ:100%`. Nó phù hợp cho việc đó — văn bản vài trăm byte mỗi giây — và hoàn toàn bất khả thi với payload I/Q. Phép tính, dùng chính số liệu của bài kiểm thử này:

| Đại lượng | Mỗi bản ghi | Ở 100 bản ghi/giây |
|---|---|---|
| HTTP prefix | 60 B | 6 000 B/s |
| Header bản ghi CSI V8 | 64 B | 6 400 B/s |
| Payload I/Q (64 sóng mang × 2 × int16) | 128 B | 12 800 B/s |
| **Tổng** | **252 B** | **25 200 B/s = 201 600 bit/s** |

So với các mức serial thực tế:

- **115 200 baud** (mức mặc định của `monitor`) chỉ tải được 11 520 B/s → luồng dữ liệu cần **2.19×** dung lượng đó; cộng thêm log console thì càng tệ.
- **921 600 baud**, mức cao nhất thường gặp trên bridge, tải được 92 160 B/s → đủ trên lý thuyết (dư 3.66×), nhưng không đủ trên thực tế: cùng cổng đó còn phải mang log console, và bên đọc không được phép làm nghẽn tác vụ Wi-Fi.
- **3 Mbaud USB-Serial-JTAG** đủ nhanh nhưng không phải câu trả lời ổn định: callback CSI chạy trong tác vụ Wi-Fi, nên một `uart_write_bytes` bị chặn khi FIFO TX đầy sẽ làm nghẽn bộ thu và tạo ra đúng những lần mất gói mà việc chuyển sang serial định tránh.

Và cái giá không chỉ là băng thông. Mọi khung truyền serial đều phải tự phát minh lại những gì HTTP đã có sẵn:

| Nhu cầu | Serial phải tự thêm | HTTP/V8 đã có |
|---|---|---|
| Đóng khung và đồng bộ lại | marker bắt đầu + độ dài + escape các byte kiểu `0xC0` | prefix 60 byte có magic + `record_len` |
| Nhìn thấy mất gói | trường sequence, nếu không khoảng trống là vô hình | `stream_sequence`, `fresh_record_total`, `raw_drop_total` |
| Nhiều bên cùng đọc | chỉ một cổng mở tại một thời điểm | một phiên `/csi`, cùng `/health`, `/wifi`, `/sensing` |
| Khoảng cách | giới hạn dây, không cách ly | chính liên kết Wi-Fi mà thiết bị đã cần để đo CSI |
| Backpressure | phải giảm tốc phía thiết bị, làm lệch dataset | ring 16 bản ghi cố định kèm bộ đếm drop tường minh |

Dòng cuối là lý do quyết định, và cũng là lý do được ghi lại trong tài liệu: ESPectre chủ động không cho phản hồi từ đường truyền quyết định *bản ghi nào* được vào dataset (`espectre docs/adr/2026-07-03-unify-raw-csi-collection-over-http.md`, mục "Pace or replace samples inside the HTTP data plane — Rejected"). Một bản ghi bị mất phải hiện ra thành khoảng trống sequence, không được lặng lẽ thay bằng mẫu mới hơn. Một liên kết serial 115 200 baud thậm chí không mang nổi luồng dữ liệu, nên nó sẽ buộc phải giảm tốc và chọn mẫu — đúng những gì thiết kế cấm.

Hệ quả cho bàn đo là điều dễ gây bất ngờ: vì CSI rời RX dưới dạng HTTP trên chính giao diện Wi-Fi của nó, laptop **buộc phải** ở cùng mạng với RX mỗi khi muốn lấy payload. Trên `csi-tx-ap`, điều đó đồng nghĩa mất internet trong suốt thời gian thu. Đó là thuộc tính của đường truyền, không phải lỗi cấu hình — console serial vẫn dùng được song song để xem trạng thái (`occ:100%`, `rssi`, các bộ đếm), nhưng nó không bao giờ mang được mẫu I/Q.

### Bước tiếp theo

Chạy chính ứng dụng thu thập ở chế độ marker-free để xác nhận toàn bộ pipeline từ đầu đến cuối. → **Bài kiểm thử 3.**

---

## Bài kiểm thử 3 — Thu thập end-to-end bằng `rt-wireless-sensing --marker-free`

**Ngày:** 2026-12-04 · **Trạng thái: ĐẠT (PASS)** · **Phạm vi:** toàn bộ pipeline — firmware TX là nguồn phát lưu lượng duy nhất, RX chạy ESPectre nguyên bản, và ứng dụng thu thập `rt-wireless-sensing` ghi ra tệp và hiển thị.

### Lệnh chạy

```bash
cd ~/Development/rt-wireless-sensing
cargo run --release --bin collect -- \
  --ip 192.168.4.2 --api-port 62587 \
  --marker-free --duration 5s --pps 100
```

Giá trị mặc định của `--ip` là `10.178.22.9`, nên bắt buộc phải truyền. Địa chỉ của RX do DHCP của TX cấp và **không** ổn định giữa các lần chạy (thứ tự kết nối quyết định ai nhận `.2`), nên hãy quét `/health` trước — xem phần điều kiện tiên quyết của Bài kiểm thử 2.

### Kết quả (từ `capture_v8_marker_free.bin`, 126 504 byte)

| Chỉ số | Giá trị |
|---|---|
| Giải mã | 502 bản ghi, prefix 60 B + record 192 B, phần dư **0** |
| `stream_sequence` | 1 … 502, **0 khoảng trống** |
| Bộ đếm thiết bị | `raw_drop_total 0`, `raw_send_backpressure_total 0` |
| Thời lượng | dải `device_ticks_us` là **5.010 s** so với khai báo `5.0 s` |
| Tốc độ | **100.2 pps** đo được (`effective_pps 100.0005` trong trình xem) |
| Độ lấp đầy slot | 491/500 được lấp, `extra_records 11` |
| **Mất mát theo slot** | **1.8 %** — `loss_ratio 0.018`, `empty_slots 9`, tất cả `cause: generator_missed` |
| Vô tuyến | ch 36, PHY vht, 20 MHz, 64 sóng mang phụ, RSSI −35 … −40 dBm (trung bình −37.4) |
| Phiên | một session id duy nhất cho toàn bộ bản ghi |

Phân loại đầy đủ 9 slot rỗng trên toàn cửa sổ: `device_drop 0`, `desktop_backpressure 0`, `air_loss 0`, `generator_missed 9`, `ambiguous 0`.

### Cách đọc con số 1.8 %

Đây là con số để trích dẫn, và nó **không** phải mất mát trên đường truyền:

- **Không mất gói nào trên đường truyền.** Luồng V8 không có khoảng trống sequence nào, RX không mất bản ghi nào (`raw_drop_total 0`), và ứng dụng thu thập không gây backpressure. `device_drop`, `desktop_backpressure` và `air_loss` đều bằng 0.
- **Toàn bộ 1.8 % là rung pha phía nguồn phát.** 9 slot rỗng là do bộ điều nhịp của TX thỉnh thoảng trôi qua ranh giới slot 10 ms: các cặp bản ghi lân cận đều cho `dropped_frames 0` và bộ đếm liên tục, đúng định nghĩa của `generator_missed`. Cùng bản ghi này còn có `extra_records 11` — những slot nhận hai bản ghi — nên tốc độ trung bình vẫn là 100.2 pps trong khi pha slot bị dao động.
- Đây chính là **vấn đề pha điều nhịp** đã ghi ở Bài kiểm thử 1 (`interval_stdev_ms 1.509`, `max_gap_in_periods 2.58`), nay được đo từ phía RX với một ứng dụng tiêu thụ CSI thật. Nó thuộc về bộ điều nhịp của TX, không phải hành vi của RX, và không phải đường truyền.

### Những gì bài kiểm thử này chứng minh được

1. TX AP kích thích RX **không cần** ứng dụng thu thập trợ giúp: ở chế độ marker-free laptop không gửi gì cả, vậy mà bản ghi vẫn đầy đúng 100 pps theo cấu hình.
2. Luồng V8 không mất mát từ đầu đến cuối — 502/502 bản ghi giải mã được, không khoảng trống, không thiết bị nào bỏ bản ghi, không backpressure.
3. Bản ghi là một dataset thật và hoàn chỉnh: 5.01 s CSI VHT 20 MHz trên kênh 36 ở RSSI ≈ −37 dBm, và hiển thị được (xem `marker_free_csi_tx.html`).
4. Giá trị `--pps 100` khai báo khớp với thực tế (`100.2` đo được), nên firmware TX và hợp đồng `csi_target_pps` thống nhất với nhau.

### Những gì bài kiểm thử này **không** chứng minh được

- **Không chứng minh độ ổn định dài hạn.** Chỉ 5 s; hiện tượng trôi (drift) và ảnh hưởng nhiệt cần một lần chạy dài hàng phút.
- **Không phải kết quả về độ chính xác.** Độ lấp đầy và RSSI không phải chất lượng của bộ phát hiện.
- **Không phải một bản sửa điều nhịp.** 1.8 % được giữ nguyên có chủ đích: nó được ghi thành một hạng mục còn mở, không làm tròn để xóa đi.
- Chưa thử khi vắng laptop, và chưa thử khi có trạm thứ hai tranh băng thông.

---

## Bài kiểm thử 4 — TX và RX là hai bo mạch ESP32-C5 vật lý

**Trạng thái: Đang chờ thực hiện (pending).** Cần có đủ cả hai bo mạch và phòng đo phù hợp.

### Mục đích

Chứng minh liên kết CSI thực tế, với bo mạch RX chạy firmware ESPectre nguyên bản ở chế độ lưu lượng `external` và bo mạch TX là nguồn phát lưu lượng duy nhất.

### Điều kiện tiên quyết

| # | Điều kiện tiên quyết | Kiểm tra |
|---|---|---|
| 1 | RX được build cho cùng băng tần với AP | Dùng `ESPECTRE_WIFI_BAND_2G` với nhánh 2.4 GHz; lệch cấu hình băng tần sẽ khiến RX không thể kết nối (associate) và phía TX cũng không báo lỗi gì |
| 2 | `csi_target_pps` của RX bằng với `CONFIG_CSI_TX_PPS` | Cả hai cùng đặt là 100 trừ khi cố ý thay đổi đồng thời |
| 3 | Chế độ lưu lượng của RX là `external` | Tham số lưu trong NVS, ghi đè lên giá trị mặc định của Kconfig |
| 4 | Địa chỉ MAC của RX nằm trong `CONFIG_CSI_TX_TARGET_MACS` | Nếu không sẽ bị báo `allowed=0` và không bao giờ trở thành target |
| 5 | Chỉ duy nhất RX nhận lưu lượng | Loại bỏ MAC của laptop khỏi allowlist, hoặc chấp nhận việc laptop cũng nhận gói tin |

### Các bước thực hiện

1. Nạp firmware (flash) nhánh 2.4 GHz cho TX và chỉ định MAC của RX làm target duy nhất.
2. Khởi động RX; kiểm tra qua API của chính nó để xác nhận đã kết nối vào `csi-tx-ap` và báo cáo `csi_profile = ht20`.
3. Kiểm tra log serial phía TX: kỳ vọng thấy `targets=1`, `tx=100.0/s`, `err=0`.
4. Kiểm tra phía RX: kỳ vọng thấy `csi_target_pps = 100` và chỉ số `csi_occupancy` ổn định.
5. Thu một bản ghi dữ liệu (recording) thông qua TX AP và đối chiếu với bản ghi thực hiện qua AP thông thường (desktop AP): phải có cùng số lượng bản ghi mỗi giây và phân bố biên độ (amplitude distribution) tương đương nhau.

### Tiêu chí đạt (Pass criteria)

- Phía TX: `targets=1`, `err=0`, `coalesced=0`, và `max_gap_in_periods < 1.5` được đo **tại phía RX** (RX mới là thiết bị nhận thực tế; số liệu từ laptop ở Bài 1 chỉ mang tính đại diện).
- Phía RX: kết nối ở chuẩn HT20, 64 sóng mang phụ (subcarriers), không dùng chuẩn HE.
- Bản ghi thu được qua TX AP có thể giải mã và hiển thị (render) tương tự như bản ghi thu qua desktop AP.

### Rủi ro đã biết kế thừa từ Bài kiểm thử 1

Độ trễ khoảng cách chu kỳ `2.58` được đo bằng card Wi-Fi có chế độ tiết kiệm điện (power-save) trên laptop. Card mạng máy tính bàn (desktop NIC) không rơi vào trạng thái ngủ (sleep), nên một phần độ biến thiên trễ (jitter) có thể sẽ không lặp lại trên RX. Cần đo trực tiếp tại phía RX trước khi kết luận lỗi nằm ở bộ điều nhịp (pacer).
---

## Bài kiểm thử 5 — Khởi tạo màn hình trạng thái SH1106 (nhánh `display-device`)

**Ngày:** 2026-12-05 · **Trạng thái: PASS** · **Phạm vi:** dây I2C, driver panel,
bộ đệm khung, phông chữ, và quy tắc "không có màn hình không phải lỗi chí mạng".
**Không liên quan đến CSI.**

Đây là bài kiểm thử trên bàn cho riêng module màn hình: chứng minh màn hình vẽ
được và việc thiếu màn hình không làm máy phát ngừng chạy. Nó không nói gì về CSI.

### Sơ đồ

```
ESP32-C5 (firmware TX, OLED trên IO8/IO9)  — không có RX, không có laptop vào AP
```

### Cấu hình

| Tùy chọn | Giá trị |
|---|---|
| `CONFIG_CSI_TX_DISPLAY_ENABLE` | `y` |
| `CONFIG_CSI_TX_DISPLAY_SELFTEST` | `y` cho bài dải trang, `n` cho khung khởi động |
| `CONFIG_CSI_TX_DISPLAY_SDA` / `_SCL` | 8 / 9 |
| `CONFIG_CSI_TX_DISPLAY_I2C_HZ` | 400000 |

### Bước 1 — kiểm tra bus trước khi bật driver

Nạp với `CONFIG_CSI_TX_DISPLAY_PROBE_ONLY=y`, `ENABLE=n`:

```
I (395) i2c_scan: scan 8..119 on SDA=8 SCL=9 at 400000 Hz: 1 responded
I (396) i2c_scan:   0x3C  (7-bit) / 0x78 (8-bit)  <- SH1106 candidate
I (397) main: I2C scan done: 1 device(s), SH1106 at 0x3C FOUND
```

### Bước 2 — khởi tạo driver, khung hình khởi động

Nạp với `ENABLE=y`, `SELFTEST=n`:

```
I (485) display: sh1106 128x64 at 0x3c, SDA=8 SCL=9, 400000 Hz, 128x64
I (512) display: hello frame rendered
I (1484) tx_board: band=5g proto=0x34 bw=20MHz ch=36
I (1489) tx_ap: SoftAP 'csi-tx-ap' ch36 auth=WPA2-PSK max_sta=3
```

### Bước 3 — bài tự kiểm tra dải trang, và lỗi nó phát hiện

Với `SELFTEST=y`, khung khởi động thành tám dải có nhãn `P0`…`P7`, mỗi dải kèm một
thanh có độ dài và vị trí bắt đầu riêng cho trang đó.

| Module | Kết quả |
|---|---|
| Module A (gắn đầu tiên) | `P0` bị cắt ở mép trên, `P7` lấn ra ngoài mép dưới; khung khởi động mất dòng đầu và dòng cuối |
| Module B (module thứ hai) | Đủ 8 dải, `P0` ở trên cùng, `P7` ở dưới cùng, các thanh dài dần đều |

**Kết luận:** firmware đúng, vùng kính của module A thấp hơn 64 dòng. Đổi sang
module thứ hai là cách nhanh nhất để xác nhận — dạng dải trang biến một nhận xét
mơ hồ "thiếu mấy dòng chữ" thành kết luận về module chỉ trong một lần khởi động,
không cần máy phân tích logic và không cần nạp lại giữa hai module.

Bài tự kiểm tra được giữ lại trong firmware sau `CONFIG_CSI_TX_DISPLAY_SELFTEST`
đúng vì mục đích này, và mặc định tắt.

### Bước 4 — R18: thiếu màn hình không được làm máy phát ngừng chạy

Rút USB, tháo 4 dây jumper của OLED, cắm USB lại để firmware dò một bus đang sống
mà không có thiết bị nào trả lời:

```
W (382) display: display absent (no ack at 0x3c on SDA=8 SCL=9); running without a screen
I (398) pp: pp rom version: 78a72e9d5
I (398) net80211: net80211 rom version: 78a72e9d5
I (400) wifi:wifi driver task: 408263d4, prio:23, stack:6656, core=0
```

Một cảnh báo, không crash, Wi-Fi vẫn khởi tạo tiếp. Lưu ý **không có** dòng
`sh1106 ... at 0x3c` và không có dòng vẽ khung: phần khởi tạo được bỏ qua hoàn
toàn, đúng như thiết kế.

### Điều bài này chứng minh

- Bus I2C và hai chân hoạt động ở 400 kHz trên breadboard.
- Driver esp_lcd SH1106 với `column_offset = 2` định địa chỉ đúng vùng nhìn thấy
  trên module tốt.
- Phông 5×7 và bộ đệm khung theo trang hiển thị rõ ở 128×64.
- Thiếu màn hình chỉ còn là một cảnh báo; AP vẫn khởi động (R18).

### Điều bài này **không** chứng minh

- Không nói gì về CSI, thông lượng, hay thiết bị nhận — tất cả nằm ở Bài 1–4.
- Chưa có cơ chế làm mới 2 Hz; pha 1 chỉ vẽ một khung tĩnh.
- Mới thử hai module. Module thứ ba có thể lại có vùng kính khác.

### Phát hiện phụ, chưa sửa trong bài này

Log khởi động báo `Detected size(4096k) larger than the size in the binary image
header(2048k)`: board có 4 MB flash nhưng `sdkconfig` khai báo 2 MB, nên bảng phân
vùng được tính cho chip nhỏ hơn. Vô hại khi image chỉ ~1 MB, nhưng cần sửa trước
khi có thứ gì muốn dùng 2 MB phía trên.

---

## Bài kiểm thử 6 — Bố cục trạng thái trực tiếp (pha 2, nhánh `display-device`)

**Ngày:** 2026-12-05 · **Trạng thái: PASS** · **Phạm vi:** khung trạng thái 2 Hz,
ngữ nghĩa allowlist trên màn hình, và cập nhật từng phần. Kiểm thử trên bàn;
không liên quan đến CSI.

### Màn hình mong đợi

```
   WiFi Sensing TX      ← dòng 1, căn giữa
      SPARC Lab          ← dòng 2, căn giữa
5g 36 VHT 0x34 100/s     ← dòng 3, thông số radio đọc lại từ driver
AP 192.168.4.3           ← dòng 4, địa chỉ của chính TX
.4.3 RX                  ← dòng 5-8, mỗi thiết bị được phép một dòng
```

### Kết quả quan sát

| Hạng mục | Kết quả |
|---|---|
| Tiêu đề dòng 1–2, căn giữa | ✅ hiển thị |
| Dòng 3 `5g 36 VHT 0x34 100/s` | ✅ `proto=0x34` nghĩa là AX không lọt vào |
| Dòng 4 địa chỉ của TX | ✅ `.4.3` — AP được cấp `.3`, không phải `.1` |
| Dòng thiết bị nhận cho RX được phép | ✅ `.4.3 RX` |
| Laptop vào AP nhưng **không** trong allowlist | ✅ **không có dòng** — đúng, xem dưới |
| Cột RSSI | không có, theo quyết định |
| Vòng lặp khởi động lại ở lần nạp đầu | `E BOD: Brownout detector was triggered` — do nguồn, không phải firmware |

### Vì sao laptop không hiện, và vì sao đúng

`tx_ap_get_targets()` chỉ trả về các thiết bị có MAC khớp allowlist; thiết bị
không được phép không bao giờ vào `s_targets[]` nên không có dòng thuê để vẽ.
Laptop vẫn kết nối và có địa chỉ, chỉ là nó không phải thiết bị nhận, nên màn
hình không dành một dòng cho nó. Đó là hành vi đã thống nhất (`PLAN.md` §4) và
giữ đủ bốn dòng cho các thiết bị nhận thật.

Do đó một dòng có nghĩa là "thiết bị này đang được gửi marker", không phải "thiết
bị này đang tính CSI". Thiết bị được phép nhưng không hoạt động vẫn hiện.

### Vì sao không có RSSI

Đã quyết định khi lên phạm vi pha 2: dòng thiết bị nhận chỉ có `IP RX`. RSSI là
ứng viên duy nhất cho một trường thay đổi ở 2 Hz, và không cần thiết để trả lời
"thiết bị này có đang được gửi marker không?". Thêm vào còn cần một truy vấn theo
từng thiết bị mà firmware hiện không thực hiện.

### Cập nhật từng phần

`s_shadow` phản chiếu khung hình vừa đẩy; `fb_flush_changed()` so sánh từng trang
128 byte và chỉ gửi trang khác biệt. Khi danh sách thiết bị nhận ổn định, mọi
trang giống nhau sau lần vẽ đầu, nên bus I2C im lặng ở 2 Hz.

### Lưu ý phần cứng trông giống lỗi firmware

Lần nạp đầu sau khi flash bị lặp `rst:0x3` khoảng mỗi ~500 ms, không có backtrace
và không có dòng `E (…)` nào từ module. Nguyên nhân là
`E BOD: Brownout detector was triggered` trong `phy_init`: xung dòng của radio 5 GHz
làm sụt nguồn USB yếu. Cùng image đó khởi động bình thường với nguồn khoẻ hơn.
Triệu chứng cần nhớ: vòng lặp reset **không** kèm lỗi từ module nào.

Ngoài ra: `app_init: Compile time:` giữ mốc thời gian của lần build cuối cùng biên
dịch lại `main.c`, nên image pha 2 vẫn in mốc của pha 1. Đừng dùng nó để nhận diện
image; hãy đọc ngược flash.
