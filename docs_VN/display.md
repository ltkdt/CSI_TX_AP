# `display` — màn hình trạng thái (OLED SH1106 qua I2C)

Chỉ có trên nhánh **`display-device`**. Nhánh `master` không chứa module này.

## Mục đích

Hiển thị trạng thái của board TX lên OLED 128×64 mà không cần console serial, để
có thể kiểm tra thiết bị khi nó đang chạy bằng nguồn riêng trong lúc đo đạc.

Màn hình chỉ để **đọc**. Nó không bao giờ quyết định việc gửi gói, không thay đổi
chính sách radio, và không chặn bộ phát gói: màn hình thiếu hoặc hỏng chỉ là một
cảnh báo, không phải lỗi.

## Phần cứng

| Hạng mục | Giá trị |
|---|---|
| Vi điều khiển màn hình | SH1106 (không phải SSD1306 — tập lệnh khác nhau) |
| Độ phân giải | 128×64, đơn sắc |
| Địa chỉ I2C | `0x3C` dạng 7-bit / `0x78` dạng 8-bit |
| SDA | IO8 (`CONFIG_CSI_TX_DISPLAY_SDA`) |
| SCL | IO9 (`CONFIG_CSI_TX_DISPLAY_SCL`) |
| Tần số | 400 kHz (`CONFIG_CSI_TX_DISPLAY_I2C_HZ`) |
| Chân reset | không nối (`reset_gpio_num = -1`) |

Hai chân này đều trống trên header ESP32-C5-Mini. Tránh IO0 (strapping),
IO10/IO11 (UART TXD/RXD), IO23/IO24 (flash/RGB) và IO28 (nút BOOT).

Bản thân module đã có điện trở kéo lên cho SDA/SCL; `enable_internal_pullup` vẫn
để bật cho chắc nhưng không bắt buộc.

## Các module

| Tệp | Nhiệm vụ duy nhất |
|---|---|
| `main/display.c` | Quản lý bus I2C, khởi tạo panel, giữ bộ đệm trang, đẩy khung hình |
| `main/display_font5x7.c` | Đổi một ký tự thành năm cột bảy điểm ảnh |
| `main/i2c_scan.c` | Quét bus chỉ để dò, dùng để kiểm tra dây trước khi bật driver |

## Cấu hình

| Tùy chọn | Mặc định | Ý nghĩa |
|---|---|---|
| `CONFIG_CSI_TX_DISPLAY_ENABLE` | `n` | Biên dịch driver và vẽ khung hình khởi động |
| `CONFIG_CSI_TX_DISPLAY_PROBE_ONLY` | `n` | Chỉ biên dịch phần quét bus, không có driver panel |
| `CONFIG_CSI_TX_DISPLAY_SELFTEST` | `n` | Vẽ bài tự kiểm tra dạng dải trang thay cho khung khởi động |
| `CONFIG_CSI_TX_DISPLAY_SDA` / `_SCL` | 8 / 9 | Chân bus |
| `CONFIG_CSI_TX_DISPLAY_I2C_HZ` | 400000 | Tần số bus |
| `CONFIG_CSI_TX_DISPLAY_PERIOD_MS` | 500 | Chu kỳ làm mới (2 Hz) |
| `CONFIG_CSI_TX_DISPLAY_MAX_RX` | 5 | Số dòng thiết bị nhận trước dòng tràn |

Khi `ENABLE=n`, toàn bộ module được biên dịch thành hàm rỗng, nên nhánh này build
và chạy giống hệt `master` khi không gắn màn hình.

## Thứ tự khởi tạo

```
i2c_new_master_bus(I2C_NUM_0)
  → i2c_master_probe(0x3C)          → không có? ghi log một lần, thoát, radio vẫn chạy
  → esp_lcd_new_panel_io_i2c        → dc_bit_offset = 6, control_phase_bytes = 1
  → esp_lcd_new_panel_sh1106        → height 64, contrast 128, column_offset 2
  → esp_lcd_panel_init
  → esp_lcd_panel_disp_on_off(true)
```

`column_offset = 2` là bắt buộc: vi điều khiển màn hình có 132 cột driver nhưng
chỉ 128 điểm ảnh hiển thị, nên vùng nhìn thấy bắt đầu từ cột 2 của controller.

## Bố cục bộ đệm khung

Bộ đệm dùng đúng định dạng bộ nhớ của controller — mỗi byte là một cột tám dòng,
bit 0 là dòng trên cùng — nên việc đẩy ra màn hình chỉ là sao chép, không cần
chuyển đổi.

```
s_fb[page * 128 + x]   bit y%8 = điểm ảnh tại (x, page*8 + y%8)
```

SH1106 không đọc ngược được bộ nhớ, nên driver chỉ nhận các trang tròn 8 dòng. Do
đó chữ được đặt theo ranh giới trang: một ô ký tự rộng 6 px, cao 7 px, nằm gọn
trong một trang 8 dòng.

## Phông chữ

Bảng 5×7 viết tay, **70 glyph / 350 byte**:

```
A-Z a-z 0-9  dấu cách . - / : % _
```

Ký tự khác sẽ hiển thị thành `?`. Bit 7 của mọi cột luôn bằng 0, nên glyph 7 điểm
ảnh không bao giờ tràn sang trang kế tiếp.

Các ký tự ASCII in được khác được cố ý bỏ: không chuỗi nào trong bố cục dùng đến,
và đủ 95 glyph sẽ tốn thêm 275 byte mà không dùng tới.

## Tự kiểm tra màn hình

Một số module có vùng kính hiển thị thấp hơn 64 dòng. Bài tự kiểm tra giúp phát
hiện điều đó ngay trong một lần khởi động: bật `CONFIG_CSI_TX_DISPLAY_SELFTEST`,
khung hình khởi động sẽ thành tám dải có nhãn `P0`…`P7` từ trên xuống, mỗi dải kèm
một thanh có **độ dài** (`4 + page*5` px) và **vị trí bắt đầu** (`24 + page*3` px)
riêng cho trang đó.

Kết quả mong đợi trên module tốt:

```
P0 ▁▁▁▁
P1 ▁▁▁▁▁▁▁▁▁
P2 ▁▁▁▁▁▁▁▁▁▁▁▁▁▁
...
P7 ▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁▁
```

| Hiện tượng | Ý nghĩa |
|---|---|
| Đủ 8 dải, `P0` trên cùng, `P7` dưới cùng | Module tốt |
| `P0` hoặc `P7` bị cắt ở mép | Vùng kính thấp hơn 64 dòng — thử module khác |
| Thiếu nhãn ở giữa | Lỗi controller hoặc dây nối |
| Các thanh sai thứ tự | Lỗi ánh xạ trang trong driver |
| Không hiện gì, log không có `0x3C` | Lỗi dây hoặc nguồn |

Bình thường nên tắt tự kiểm tra; đây là công cụ lúc khởi tạo, không phải màn hình
trạng thái.

## Kiểm tra dây trước khi bật driver

`CONFIG_CSI_TX_DISPLAY_PROBE_ONLY` chỉ biên dịch `i2c_scan.c` — không có driver
panel, không phụ thuộc `esp_lcd`:

```
I (395) i2c_scan: scan 8..119 on SDA=8 SCL=9 at 400000 Hz: 1 responded
I (396) i2c_scan:   0x3C  (7-bit) / 0x78 (8-bit)  <- SH1106 candidate
```

Kết quả timeout toàn bộ nghĩa là bus chết (chân, nguồn, hoặc thiếu trở kéo lên);
còn NACK ở mọi địa chỉ nghĩa là bus sống nhưng không có thiết bị nào trả lời.

## Bố cục trạng thái (pha 2)

`display_start()` tạo task 2 Hz với độ ưu tiên **4**; bộ phát gói chạy ở 10, nên
việc làm mới không bao giờ làm trễ một tick. Bố cục cố định (`PLAN.md` §4):

```
dòng 1  WiFi Sensing TX        căn giữa, cố định
dòng 2  SPARC Lab              căn giữa, cố định
dòng 3  5g 36 VHT 0x34 100/s   băng, kênh, bitmap giao thức, CONFIG_CSI_TX_PPS
dòng 4  AP 192.168.4.3         địa chỉ của chính AP
dòng 5  .4.3 RX                thiết bị nhận 1  \
dòng 6  .4.3 RX                thiết bị nhận 2   |  tx_ap_get_targets(),
dòng 7  .4.3 RX                thiết bị nhận 3   |  tăng dần theo địa chỉ
dòng 8  .4.3 RX                thiết bị nhận 4  /
dòng 9  (trống)
```

Dòng 3 được đọc lại từ driver qua `tx_board_read_effective()`, nên nó phản ánh
đúng những gì radio đang làm. `0x34` = `11A|11N|11AC`; còn `0x74` nghĩa là
802.11ax đã lọt vào và mọi mẫu CSI đều không hợp lệ.

Tốc độ ở dòng 3 là `CONFIG_CSI_TX_PPS`, giá trị **đã cấu hình**. Nó cố định từ lúc
nạp firmware nên không nhấp nháy. Tốc độ đo được vẫn nằm trong log serial.

**Không có cột RSSI** và **không có dòng tràn**. RSSI bị bỏ vì nó sẽ là trường duy
nhất thay đổi ở 2 Hz và không cần để trả lời "thiết bị này có đang được gửi marker
không?"; dòng tràn bị bỏ vì `TX_AP_MAX_TARGETS` là 4 nên nó không bao giờ hiển thị.

### Một dòng thiết bị nhận nghĩa là gì

Một dòng xuất hiện khi thiết bị **có thuê địa chỉ và khớp allowlist**. Nghĩa là
"thiết bị này đang được gửi marker", không phải "thiết bị này đang tính CSI". Bất
kỳ thứ gì không nằm trong allowlist — điện thoại, laptop thu thập — đều không có
dòng, nên cả bốn dòng vẫn dành cho thiết bị nhận thật.

### Cập nhật từng phần

`s_shadow` phản chiếu khung hình vừa đẩy. `fb_flush_changed()` so sánh từng trang
128 byte và chỉ gửi trang khác biệt, vì không đọc ngược được controller. Dòng 1–4
là hằng số lúc khởi động, nên ở trạng thái ổn định với danh sách thiết bị nhận
không đổi, bus im lặng ở 2 Hz.

## Phụ thuộc

Driver panel là `esp-idf-lib/sh1106` từ component registry, khai báo trong
`main/idf_component.yml`:

```yaml
dependencies:
  idf: ">=6.0"
  esp-idf-lib/sh1106: "^1.0.0"
```

Dùng nguyên bản — không fork, không chép sửa. HAL `mkfrey/u8g2-hal-esp-idf` ban
đầu được cân nhắc không build được trên C5: nó chọn `I2C_NUM_1`, không tồn tại khi
`SOC_HP_I2C_NUM == 1`, và nó yêu cầu một ký hiệu Kconfig đã bị bỏ trong IDF 6.1.

## Hành vi khi lỗi

| Lỗi | Kết quả |
|---|---|
| Không có thiết bị tại `0x3C` | Một cảnh báo `display absent`; AP và bộ phát vẫn khởi động bình thường |
| Tạo panel IO hoặc panel lỗi | Giải phóng handle, ghi cảnh báo, radio vẫn chạy |
| Đẩy khung hình lỗi | Ghi cảnh báo, bỏ qua khung đó; lần làm mới sau thử lại |

Màn hình thiếu không bao giờ được làm AP ngừng phục vụ, vì board này trước hết là
máy phát. Điều này được kiểm tra bằng Test 4 trong [verify](verify.md).
