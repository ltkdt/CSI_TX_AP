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

Mục tiếp theo là lần chạy thu thập ở chế độ marker-free (`rt-wireless-sensing --marker-free`), giữ thiết bị ở `external`, không tự gửi marker, và phải ghi được khoảng 100 bản ghi/giây chỉ nhờ TX.

---

## Bài kiểm thử 3 — TX và RX là hai bo mạch ESP32-C5 vật lý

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