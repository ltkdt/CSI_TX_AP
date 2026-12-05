# csi_tx_ap

One **ESP32-C5** that is simultaneously the Wi-Fi access point and the CSI
traffic source for a second ESP32-C5 running
[ESPectre](https://github.com/francescopace/espectre) in `external` traffic mode.

```
before   desktop hotspot + Rust UDP generator ──> RX (ESPectre heuristics + /csi)
after    TX ESP32-C5 = SoftAP + generator    ──> RX (ESPectre, unchanged)
```

Why: **dataset uniformity**. The device that sends the frames also defines the
link — antenna, TX power, rate, channel and pacing — so amplitude scale, RSSI
and frame cadence stop varying between recording sessions. The RX firmware is not
modified, and the recorded CSI stream is byte-compatible with
[`rt-wireless-sensing`](../rt-wireless-sensing), which continues to own decoding,
`.npz` export, DSP and visualization.

## Notice

There is another branch called "display-device" that pairs the ESP TX 
device with an OLED SSH1106 128x64 screen for status monitoring: 
displaying current PHY profile and IP address of connecting device.

## Status

**Not compiled or flashed yet.** The host-side property test passes; everything
else is specified in [`PLAN.md`](PLAN.md) with the verified basis in
[`Memory.md`](Memory.md). Phase gates: P0 host test ✅ → P1 build + AP → P2
generator → P3/P4 hardware.

## Structure

```
main/
  main.c          composition only: NVS -> AP -> generator
  tx_board.c/.h   chip policy: 2.4 GHz, 11b/g/n, 20 MHz, optional fixed rate
  wifi_ap.c/.h    SoftAP bring-up + target table (MAC -> IP)
  tx_gen.c/.h     paced generator: esp_timer tick, no catch-up bursts
  tx_frame.c/.h   payload builders: ICMP echo, 4-byte UDP marker
  tx_stats.c/.h   counters + integer-only rate log
  Kconfig.projbuild   one block per module
tools/            host build of tx_frame + its property test
docs_EN/, docs_VN/    per-module docs in two languages
```

| Module | Function | Docs |
|---|---|---|
| **Board** | Pins the radio to what HT20 CSI needs; fails the boot if 802.11ax survives | [EN](docs_EN/board.md) · [VN](docs_VN/board.md) |
| **Wi-Fi AP** | SoftAP + DHCP + the target table, filtered by MAC allowlist | [EN](docs_EN/wifi_ap.md) · [VN](docs_VN/wifi_ap.md) |
| **Generator** | `esp_timer` tick → one packet per target; missed ticks are counted, never replayed; phase preserved | [EN](docs_EN/tx_gen.md) · [VN](docs_VN/tx_gen.md) |
| **Frames** | ICMP echo with RFC 1071 checksum, or the exact 4-byte ghost marker | [EN](docs_EN/tx_frame.md) · [VN](docs_VN/tx_frame.md) |
| **Stats** | tx/err/reply/coalesced counters and the integer rate line | [EN](docs_EN/tx_stats.md) · [VN](docs_VN/tx_stats.md) |

Verification is tracked separately from the per-module docs, because it belongs
to the system rather than to one file:

| Document | Contents | Docs |
|---|---|---|
| **Verify** | Hardware acceptance log: test 1 (TX AP + UDP marker path, laptop as stand-in RX, **PASS** with an open pacing-phase issue), test 2 (5 GHz AP + stock ESPectre RX + HTTP CSI pull, **PASS**), test 3 (TX + RX boards over a runtime collection) | [EN](docs_EN/verify.md) · [VN](docs_VN/verify.md) |

Tools that need no ESP-IDF:

| Tool | Function | Docs |
|---|---|---|
| **Frame host test** | Compiles `tx_frame.c` on the build machine and checks the ICMP checksum, the marker bytes and the reply filter | `make -C tools host-test` |
| **Marker counter** | Binds the marker port, counts over-the-air UDP markers and reports the rate, jitter and worst gap | [EN](docs_EN/marker_counter.md) · [VN](docs_VN/marker_counter.md) |

## Quick start

```bash
# 1. Host-side check (no hardware)
make -C tools host-test

# 2. Build and flash
idf.py set-target esp32c5
idf.py menuconfig                 # "CSI TX access point"
idf.py build flash monitor

# 3. Count markers over the air — TX in UDP mode, laptop as the target
python3 tools/udp_marker_count.py --bind 0.0.0.0 --expect-pps 100 --duration 30

# 4. Put the RX into external mode — once, deliberately (NVS-persistent)
cargo run --bin device -- --ip <rx-ip> --show
cargo run --bin device -- --ip <rx-ip> --mode external

# 5. Put the RX MAC into CSI_TX_TARGET_MACS, reflash, then capture
cargo run --bin collect -- --ip <rx-ip> --pps 100 --duration 60
```

Two numbers must agree, and neither is runtime-settable:

| TX | RX |
|---|---|
| `CONFIG_CSI_TX_PPS` | `csi_target_pps` |

## What the TX must never do

- **Change the RX's mode.** The capture side owns that, explicitly, via
  `cargo run --bin device`. `traffic_generator_mode` is NVS-persistent.
- **Send broadcast or multicast.** A SoftAP transmits those at the basic rate;
  HT20 CSI is lost.
- **Burst after a delay.** The RX's detector assumes an even rate; late ticks are
  dropped, not replayed.

## Documentation

- [Module index and typical flow (EN)](docs_EN/README.md) · [(VN)](docs_VN/README.md)
- [Plan](PLAN.md) — decisions, module specs, acceptance gates
- [Memory](Memory.md) — verified facts with citations, and the review of the
  first draft

---

# csi_tx_ap (Tiếng Việt)

Một **ESP32-C5** vừa là điểm truy cập Wi-Fi vừa là nguồn phát lưu lượng CSI cho
một ESP32-C5 thứ hai chạy [ESPectre](https://github.com/francescopace/espectre)
ở chế độ lưu lượng `external`.

```
trước   hotspot desktop + bộ phát UDP Rust ──> RX (ESPectre)
sau     TX ESP32-C5 = SoftAP + generator   ──> RX (ESPectre, không đổi)
```

Mục đích: **thống nhất bộ dữ liệu**. Thiết bị phát khung cũng chính là thiết bị
định hình đường truyền — antenna, công suất phát, tốc độ, kênh và nhịp gửi — nên
biên độ, RSSI và nhịp khung không còn thay đổi giữa các lần ghi. Firmware của RX
không bị sửa, và dòng CSI ghi được tương thích byte với
[`rt-wireless-sensing`](../rt-wireless-sensing), nơi vẫn phụ trách giải mã, xuất
`.npz`, DSP và hiển thị.

## Chú ý

Có một branch khác tên gọi "display-device" để kết nối ESP TX với màn 
hình OLED SSH1106 128x64 để theo dõi trạng thái: Hiện thị PHY profile 
hiện tại và các địa chỉ IP của các thiết bị kết nối.

## Trạng thái

**Chưa biên dịch hay nạp thử.** Bài kiểm tra trên host đã qua; phần còn lại được
đặc tả trong [`PLAN.md`](PLAN.md) với cơ sở đã kiểm chứng ở [`Memory.md`](Memory.md).

## Cấu trúc

```
main/
  main.c          chỉ lắp ghép: NVS -> AP -> generator
  tx_board.c/.h   chính sách chip: 2.4 GHz, 11b/g/n, 20 MHz, tốc độ cố định tùy chọn
  wifi_ap.c/.h    dựng SoftAP + bảng đích (MAC -> IP)
  tx_gen.c/.h     bộ phát theo nhịp: tick esp_timer, không bù gói trễ
  tx_frame.c/.h   dựng payload: ICMP echo, UDP marker 4 byte
  tx_stats.c/.h   bộ đếm + log tốc độ chỉ dùng số nguyên
  Kconfig.projbuild   mỗi mô-đun một khối
tools/            bản build host của tx_frame và bài kiểm tra thuộc tính
docs_EN/, docs_VN/    tài liệu từng mô-đun bằng hai ngôn ngữ
```

| Mô-đun | Chức năng | Tài liệu |
|---|---|---|
| **Board** | Ghim radio đúng nhu cầu HT20 CSI; báo lỗi khởi động nếu 802.11ax còn bật | [EN](docs_EN/board.md) · [VN](docs_VN/board.md) |
| **Wi-Fi AP** | SoftAP + DHCP + bảng đích, lọc theo allowlist MAC | [EN](docs_EN/wifi_ap.md) · [VN](docs_VN/wifi_ap.md) |
| **Generator** | Tick `esp_timer` → một gói mỗi đích; tick trễ được đếm, không phát bù; giữ pha | [EN](docs_EN/tx_gen.md) · [VN](docs_VN/tx_gen.md) |
| **Frames** | ICMP echo với checksum RFC 1071, hoặc đúng marker 4 byte | [EN](docs_EN/tx_frame.md) · [VN](docs_VN/tx_frame.md) |
| **Stats** | Bộ đếm tx/err/reply/coalesced và dòng tốc độ số nguyên | [EN](docs_EN/tx_stats.md) · [VN](docs_VN/tx_stats.md) |

Công cụ không cần ESP-IDF:

| Công cụ | Chức năng | Tài liệu |
|---|---|---|
| **Kiểm tra frame trên host** | Biên dịch `tx_frame.c` trên máy build và kiểm tra checksum ICMP, byte marker và bộ lọc reply | `make -C tools host-test` |
| **Bộ đếm marker** | Bind cổng marker, đếm marker UDP qua không khí và báo tốc độ, jitter, khoảng trống tệ nhất | [EN](docs_EN/marker_counter.md) · [VN](docs_VN/marker_counter.md) |

## Bắt đầu nhanh

```bash
# 1. Kiểm tra trên host (không cần phần cứng)
make -C tools host-test

# 2. Biên dịch và nạp
idf.py set-target esp32c5
idf.py menuconfig                 # "CSI TX access point"
idf.py build flash monitor

# 3. Đếm marker qua không khí — TX ở chế độ UDP, laptop làm đích
python3 tools/udp_marker_count.py --bind 0.0.0.0 --expect-pps 100 --duration 30

# 4. Đưa RX sang chế độ external — một lần, có chủ đích (lưu trong NVS)
cargo run --bin device -- --ip <rx-ip> --show
cargo run --bin device -- --ip <rx-ip> --mode external

# 5. Đưa MAC của RX vào CSI_TX_TARGET_MACS, nạp lại, rồi ghi dữ liệu
cargo run --bin collect -- --ip <rx-ip> --pps 100 --duration 60
```

Hai con số phải bằng nhau, và cả hai đều không đổi được lúc chạy:

| TX | RX |
|---|---|
| `CONFIG_CSI_TX_PPS` | `csi_target_pps` |

## Những điều TX không bao giờ được làm

- **Đổi chế độ của RX.** Phía thu thập làm việc đó một cách tường minh qua
  `cargo run --bin device`. `traffic_generator_mode` được lưu trong NVS.
- **Gửi broadcast hoặc multicast.** SoftAP phát chúng ở tốc độ cơ bản; CSI HT20
  bị mất.
- **Phát bù sau khi trễ.** Bộ phát hiện của RX giả định tốc độ đều; tick trễ bị
  bỏ, không phát lại.

## Tài liệu

- [Danh mục mô-đun và luồng điển hình (EN)](docs_EN/README.md) · [(VN)](docs_VN/README.md)
- [Kế hoạch](PLAN.md) — quyết định, đặc tả mô-đun, cổng nghiệm thu
- [Ghi nhớ](Memory.md) — dữ kiện đã kiểm chứng kèm nguồn, và phần soát xét bản
  thảo đầu tiên
