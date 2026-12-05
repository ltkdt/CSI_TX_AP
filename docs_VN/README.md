# Tài liệu Mô-đun

`csi_tx_ap` là firmware ESP-IDF cho một **ESP32-C5** vừa là điểm truy cập Wi-Fi
vừa là nguồn phát gói tin cho một node RX chạy ESPectre ở chế độ lưu lượng
`external`. Mỗi mô-đun là một tệp riêng trong [`main/`](../main) với một nhiệm vụ
duy nhất, và mỗi mô-đun có trang tài liệu riêng ở đây và trong
[`docs_VN/`](../docs_VN).

| Mô-đun | Nguồn | Mục đích | Khối Kconfig |
|---|---|---|---|
| Board | `main/tx_board.c` | Chính sách chip: chỉ 2.4 GHz, 11b/g/n, 20 MHz, tốc độ TX cố định tùy chọn | Radio |
| Wi-Fi AP | `main/wifi_ap.c` | Khởi tạo SoftAP và bảng đích (MAC → IP) | AP identity, Targets |
| Generator | `main/tx_gen.c` | Tick theo nhịp → một gói mỗi đích, không bao giờ bù gói trễ | Traffic |
| Frames | `main/tx_frame.c` | Bộ dựng payload: ICMP echo, UDP marker | Traffic |
| Stats | `main/tx_stats.c` | Bộ đếm và log tốc độ chỉ dùng số nguyên | Diagnostics |
| Main | `main/main.c` | Chỉ lắp ghép: NVS → AP → generator | — |
| Display † | `main/display.c` | Màn hình trạng thái SH1106 128×64 qua I2C: bus, bộ đệm trang, đẩy khung | Display |
| Font † | `main/display_font5x7.c` | Bảng glyph 5×7 (70 glyph), ký tự → 5 cột | — |
| I2C scan † | `main/i2c_scan.c` | Quét bus chỉ để dò, kiểm tra dây trước khi bật driver | Display |

Công cụ ngoài thiết bị, không cần ESP-IDF:

| Công cụ | Mục đích | Tài liệu |
|---|---|---|
| `tools/tx_frame_host_test.c` | Kiểm tra thuộc tính cho bộ dựng khung (checksum, marker, lọc reply) | [tx_frame](tx_frame.md#kiểm-chứng) |
| `tools/udp_marker_count.py` | Đếm marker UDP qua không khí và báo tốc độ | [marker_counter](marker_counter.md) |

Các quyết định thiết kế đằng sau cách chia này nằm ở
[`../PLAN.md`](../PLAN.md) §2–§4; các dữ kiện đã kiểm chứng mà mọi mô-đun dựa vào
nằm ở [`../Memory.md`](../Memory.md) §2–§3.

## Luồng điển hình

```bash
# 1. Kiểm tra trên máy host (không cần phần cứng): checksum ICMP + lọc reply
make -C tools host-test

# 2. Biên dịch và nạp firmware cho TX
idf.py set-target esp32c5
idf.py menuconfig                 # menu "CSI TX access point"
idf.py build flash monitor

# 3. Đếm marker qua không khí, trước khi cần đến RX
python3 tools/udp_marker_count.py --bind 0.0.0.0 --expect-pps 100 --duration 30

# 4. Đưa RX sang chế độ external, một lần, bằng phía thu thập
cargo run --bin device -- --ip <rx-ip> --show
cargo run --bin device -- --ip <rx-ip> --mode external

# 5. Cho RX kết nối vào AP của TX, rồi chép MAC của RX vào
#    CSI_TX_TARGET_MACS và nạp lại. Log của TX in:
#    target aa:bb:cc:dd:ee:ff -> 192.168.4.2

# 6. Kiểm tra đường truyền từ máy thu thập (đã nối vào AP của TX)
curl http://<rx-ip>:62587/espectre/v1/device    # csi_profile phải là "ht20"
curl http://<rx-ip>:62587/espectre/v1/sensing   # csi_target_pps == CONFIG_CSI_TX_PPS

# 7. Ghi dữ liệu
cargo run --bin collect -- --ip <rx-ip> --pps 100 --duration 60
```

## Log nối tiếp bạn cần thấy

```
tx_board: band=2g proto=0x07 bw=20MHz
tx_board: TX rate: automatic
tx_ap: SoftAP 'csi-tx-ap' ch6 auth=WPA2-PSK max_sta=3
tx_ap: target aa:bb:cc:dd:ee:ff -> 192.168.4.2
gen: mode=icmp-echo pps=100 period=10000 us dscp=46
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

`proto` chứa `0x40` nghĩa là 802.11ax vẫn còn bật: dừng lại và sửa
[board](board.md) trước khi thu thập bất cứ thứ gì.
