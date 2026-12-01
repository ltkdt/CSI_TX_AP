# Verify: nhật ký nghiệm thu trên phần cứng

Đây không phải tài liệu của một mô-đun. Mỗi mô-đun có trang riêng trong
[`docs_EN/`](docs_EN) và [`docs_VN/`](docs_VN); tệp này ghi lại những gì **đã đo
trên phần cứng thật**, theo thứ tự, với đúng con số quan sát được và cả những
thất bại trước đó.

Quy tắc của tệp này:

- mỗi bài kiểm tra là một mục, chỉ thêm vào, không sửa lại cho đẹp hơn;
- mỗi mục nói rõ nó chứng minh được gì và **không** chứng minh được gì;
- con số chưa đạt được ghi là chưa đạt, không làm tròn thành "đạt";
- các điều kiện tiên quyết dễ quên (tường lửa, ghim mạng) là một phần của mục,
  vì chúng là nguyên nhân của mọi kết quả âm tính giả trước đây.

Môi trường cho mọi mục: laptop `mx`, MAC wlan0 `c0:35:32:0c:80:c7`, ESP-IDF v6.1,
board ở `/dev/ttyACM0` (USB-Serial-JTAG).

---

## Bài 1 — AP phát của TX + đường UDP marker, laptop đóng vai RX

**Ngày:** 2026-12-01 · **Trạng thái: ĐẠT** · **Phạm vi:** firmware TX, SoftAP,
DHCP, allowlist, nhịp gửi, phân phối UDP. **Không có board RX.**

### Sơ đồ

```text
laptop  ──join csi-tx-ap──>  TX ESP32-C5 (SoftAP + generator)
192.168.4.2                  192.168.4.1, kênh 6, 2.4 GHz, WPA2
                             targets=1  →  laptop
```

Laptop thay cho RX: nó đếm các marker mà TX gửi tới.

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

### Bằng chứng phía TX (serial, `idf.py monitor --no-reset`)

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

`proto=0x07` = `11B|11G|11N`, không có `0x40` — ghim AX vẫn giữ.

### Bằng chứng trên sóng (`tcpdump -ni wlan0 -c 30 udp port 5555`)

```text
15:41:46.956269 IP 192.168.4.1.60942 > 192.168.4.2.5555: UDP, length 4
... 30 gói, cách nhau ~10 ms, đến 15:41:47.246503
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

### Bài này chứng minh được gì

1. SoftAP 2.4 GHz cho một station kết nối và cấp lease DHCP.
2. Allowlist MAC khớp và station trở thành target **bằng sự kiện**, không phải
   bằng polling.
3. Generator gửi đúng nhịp đã cấu hình: `tx=100.0/s`, `err=0`, `coalesced=0`
   trong nhiều phút.
4. Marker 4 byte `F0 9F 91 BB` đến được station ở cổng 5555, 2001/2001 hợp lệ,
   không sai payload, không sai cổng.
5. Tốc độ trung bình khớp cấu hình tới 0.003 % trong 20 s.

### Bài này **không** chứng minh được gì

- **Pha gửi chưa sạch.** `interval_stdev_ms 1.509` và
  `max_gap_in_periods 2.58`, cùng `interval_min_ms 0.013`, nghĩa là các gói đến
  đúng tốc độ *trung bình* nhưng nhịp không đều: có cặp gói gửi liền nhau
  (`0.013 ms`) bù lại bằng một lần dừng `25.8 ms`. Mốc so sánh của chính công cụ
  trên nguồn tổng hợp là `stdev 0.127 ms` / `max_gap 1.05`, nên đây là nhịp của
  TX, không phải sai số của công cụ. **Không được nói "nhịp cố định đã đạt" từ
  lần đo này.** Mục tiêu cần đạt là `max_gap_in_periods < 1.5`.
- Không có board RX; chất lượng CSI, số subcarrier và `csi_target_pps` chưa được
  động tới.
- Chế độ ICMP chưa được kiểm tra ở đây.
- 5 GHz chưa được kiểm tra thành công trong bài này — xem ghi chú bên dưới.

### Điều kiện tiên quyết, thiếu là hỏng bài

Đây là những thứ tốn thời gian nhất để tìm ra; kiểm tra trước khi chạy lại.

| # | Yêu cầu | Vì sao |
|---|---|---|
| 1 | `sudo ufw allow in on wlan0 to any port 5555 proto udp` | ufw đang ở `INPUT policy drop`; kernel vẫn đưa gói lên nhưng không socket nào nhận được. `tcpdump` bắt ở `AF_PACKET`, **trước** netfilter, nên nó vẫn thấy luồng gói khoẻ mạnh trong khi cả công cụ đếm và một socket thử đều nhận rỗng. |
| 2 | Ở lại `csi-tx-ap` suốt thời gian đo | Laptop tự quay về profile có Internet; mọi kết quả 0 trước đây đều là lần đo mà cửa sổ thời gian có lúc đã rời AP. Ghim bằng `nmcli connection modify csi-tx-ap connection.autoconnect-priority 100`. |
| 3 | Log serial phải có `targets=1` | `targets=0` nghĩa là chưa có lease; công cụ đếm sẽ in 0 dù thế nào. |
| 4 | `idf.py monitor --no-reset` khi cần xem trực tiếp | `monitor` thường reset chip lúc attach, làm rớt kết nối giữa bài đo. |
| 5 | Chỉ một tiến trình nghe cổng 5555 | `espectre collect` và add-on HA cũng bind cổng marker này. |

### Các kết luận sai đã ghi lại, để không lặp lại

| Kết luận trong phiên làm việc | Kết quả |
|---|---|
| Đường phát 5 GHz làm rơi khung | **Sai.** 2.4 GHz hành xử y hệt; băng tần không hề liên quan. |
| Socket không bind nên chọn sai interface nguồn | **Sai khi dùng làm chẩn đoán.** Bind là thay đổi hợp lý để tăng độ bền, nhưng không thay đổi kết quả. |
| `rp_filter=2` trên wlan0 làm rơi gói | **Sai.** Đặt về `0`, vẫn 0 gói. |
| `sendto` trả `ENOMEM` (errno 12) là lỗi chính | **Sai.** Ba lần thất bại lúc khởi động, trước lease đầu tiên; sau đó `err=0`. |
| `IP_EVENT_ASSIGNED_IP_TO_CLIENT` là sai mã sự kiện | **Sai.** `esp_netif_types.h:102` alias tên cũ; handler vốn đã đúng. |

Bài học: `tcpdump` cộng với một socket thử phân biệt được "tường lửa phía client"
với "lỗi firmware" trong một lần chạy, và cặp đó phải là bước **đầu tiên**.

---

## Bài 2 — TX và RX là hai board ESP32-C5 thật

**Trạng thái: chưa thực hiện.** Cần cả hai board và một không gian.

### Mục đích

Chứng minh đường CSI thật, với RX chạy ESPectre nguyên bản ở chế độ traffic
`external` và TX là nguồn lưu lượng duy nhất.

### Điều kiện trước

| # | Điều kiện | Cách kiểm |
|---|---|---|
| 1 | RX build cùng băng với AP | `ESPECTRE_WIFI_BAND_2G` với nhánh 2.4 GHz; lệch policy là không kết nối được, và TX không báo lỗi gì |
| 2 | `csi_target_pps` của RX bằng `CONFIG_CSI_TX_PPS` | cả hai là 100 trừ khi đổi có chủ ý |
| 3 | Chế độ traffic của RX là `external` | lưu trong NVS, ưu tiên hơn mặc định Kconfig |
| 4 | MAC của RX nằm trong `CONFIG_CSI_TX_TARGET_MACS` | nếu không sẽ là `allowed=0` và không bao giờ thành target |
| 5 | Chỉ RX nhận lưu lượng | giữ laptop ngoài allowlist, hoặc chấp nhận nó cũng nhận |

### Các bước

1. Nạp TX với nhánh 2.4 GHz và chỉ MAC của RX làm target.
2. Khởi động RX; xác nhận từ API của nó rằng nó kết nối `csi-tx-ap` và báo
   `csi_profile = ht20`.
3. Trên serial TX: mong đợi `targets=1`, `tx=100.0/s`, `err=0`.
4. Trên RX: mong đợi `csi_target_pps = 100` và `csi_occupancy` ổn định.
5. Ghi một bản capture qua AP của TX và so với bản ghi qua AP desktop: cùng số
   record mỗi giây, phân bố biên độ tương đương.

### Tiêu chí đạt

- TX: `targets=1`, `err=0`, `coalesced=0`, và `max_gap_in_periods < 1.5`
  đo **tại RX** (RX là bên nhận thật; số của laptop chỉ là đại diện).
- RX: kết nối ở HT20, 64 subcarrier, không HE.
- Bản capture qua AP của TX giải mã và hiển thị giống bản qua AP desktop.

### Rủi ro đã biết, mang từ bài 1

Con số `2.58` chu kỳ được đo bằng card Wi-Fi laptop có power-save. NIC desktop
không ngủ, nên một phần jitter có thể không tái hiện trên RX. Hãy đo tại RX
trước khi kết luận bộ định nhịp có lỗi.
