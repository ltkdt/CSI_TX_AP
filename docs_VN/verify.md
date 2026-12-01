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

## Bài kiểm thử 2 — TX và RX là hai bo mạch ESP32-C5 vật lý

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