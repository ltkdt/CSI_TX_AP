# Mô-đun Board

Nguồn: [`main/tx_board.c`](../main/tx_board.c) · Header:
[`main/tx_board.h`](../main/tx_board.h)

Mô-đun này sở hữu mọi quyết định phụ thuộc chip trong component. Đây là tệp duy
nhất nêu tên chip hoặc giao thức 802.11, nhờ đó phần còn lại của firmware không
phụ thuộc radio.

## Vì sao radio bị ghim cấu hình

Đường C5 của ESPectre hỗ trợ cả hai băng, nhưng chỉ **2.4 GHz HT20** là đã được
kiểm chứng; 5 GHz đã được cài đặt nhưng chưa đo chất lượng. Trên C5, phía RX tự
ghim bộ giao thức theo band policy của nó, nên AP phải cung cấp đúng băng mà RX
được build, nếu không RX sẽ không bao giờ kết nối.

| Cấu hình | Nhánh 2.4 GHz | Nhánh 5 GHz | Lý do |
|---|---|---|---|
| Band mode | `WIFI_BAND_MODE_2G_ONLY` | `WIFI_BAND_MODE_5G_ONLY` | C5 là chip hai băng; nhánh được chọn lúc build |
| Protocols | `11B \| 11G \| 11N`, mask 5 GHz `0` | `11A \| 11N \| 11AC`, mask 2.4 GHz `0` | HT20 cần 11n; AX sẽ khiến RX kết nối như HE |
| Bandwidth | `WIFI_BW20` | `WIFI_BW20` | CSI 40/80 MHz không chuẩn hóa được về lưới 64 subcarrier |
| Kênh | cố định `CSI_TX_AP_CHANNEL_2G` (1..13) | cố định `CSI_TX_AP_CHANNEL_5G` (36..165) | RX đi theo AP; kênh nhảy làm tốc độ không so sánh được |
| Yêu cầu ở RX | `ESPECTRE_WIFI_BAND_2G` | `ESPECTRE_WIFI_BAND_5G` | **Firmware này không đổi băng cho RX.** Sai policy = không kết nối được |

Hai nhánh loại trừ nhau (`CONFIG_CSI_TX_AP_BAND_2G` / `_5G`) vì băng quyết định
bộ giao thức, cách đánh số kênh và cấu hình RX phải khớp theo. Cả hai nhánh chung
một luật: 802.11ax luôn tắt.

Thứ tự quan trọng: `esp_wifi_set_protocols()` và `esp_wifi_set_bandwidths()` chỉ
hợp lệ sau khi đã có band mode, nên mô-đun áp dụng band → protocols → bandwidth,
đúng thứ tự phía station của ESPectre dùng.

## API quan trọng

### `tx_board_apply_radio_policy() -> esp_err_t`

Áp dụng cấu hình cho băng đã chọn, rồi **đọc lại band mode và bitmap giao thức**.
Hai lỗi đều chí mạng, và cả hai đều âm thầm nếu bỏ qua:

- bit `WIFI_PROTOCOL_11AX` còn sống — RX sẽ kết nối như HE và mọi mẫu bị loại;
- band mode không có hiệu lực, hoặc bitmap không đúng giá trị mong đợi của nhánh
  (`0x07` cho 2.4 GHz, `0x34` cho 5 GHz: `11A|11N|11AC`).

`wifi_ap` coi bất kỳ lỗi nào trong hai là lỗi chí mạng khi khởi động.

Phải chạy sau `esp_wifi_start()`: `esp_wifi_set_band_mode()`,
`esp_wifi_set_protocols()` và `esp_wifi_set_bandwidths()` đều trả
`ESP_ERR_WIFI_NOT_STARTED` khi driver chưa chạy.

### `tx_board_apply_tx_rate() -> esp_err_t`

Ánh xạ lựa chọn Kconfig sang `esp_wifi_internal_set_fix_rate(WIFI_IF_AP, …)`:

| `CSI_TX_RATE` | Tác dụng |
|---|---|
| `CSI_TX_RATE_AUTO` | không làm gì; driver tự chọn tốc độ từng khung |
| `CSI_TX_RATE_6M` | cố định 6 Mbps OFDM legacy |
| `CSI_TX_RATE_MCS0` | cố định HT20 MCS0 long GI (cần peer 802.11n) |

Tốc độ bị từ chối sẽ ghi cảnh báo và bật lại chọn tự động: PHY mà RX không hỗ
trợ là vấn đề chất lượng, còn AP không khởi động được là vấn đề chặn tiến độ.

### `tx_board_log_effective()`

In `band=<2g|5g> proto=0x<bitmap> bw=20MHz ch=<n>` cùng dòng tốc độ. Đây là dòng
log nghiệm thu (xem [README](README.md)): `proto=0x07 ch=6` cho nhánh 2.4 GHz,
`proto=0x34 ch=36` cho nhánh 5 GHz. Bitmap chứa `0x40` là thất bại.

## Kconfig

| Tùy chọn | Mặc định | Ý nghĩa |
|---|---|---|
| `CSI_TX_AP_BAND` | 2.4 GHz | Chọn nhánh: `CSI_TX_AP_BAND_2G` (đã kiểm chứng) hoặc `CSI_TX_AP_BAND_5G` (hỗ trợ, chưa kiểm chứng) |
| `CSI_TX_AP_CHANNEL_2G` | `6` | Kênh 1..13, chỉ nhánh 2.4 GHz |
| `CSI_TX_AP_CHANNEL_5G` | `36` | Kênh 36..165, chỉ nhánh 5 GHz |
| `CSI_TX_POWER_DBM` | `0` | Giới hạn công suất phát tối đa, đơn vị 1 dBm; `0` giữ mặc định driver. Giới hạn cố định giúp RSSI tại RX so sánh được giữa các lần ghi |
| `CSI_TX_RATE` | tự động | Lựa chọn ở trên |

## Các kiểu lỗi

| Hiện tượng | Nguyên nhân | Cách xử lý |
|---|---|---|
| Khởi động lỗi `802.11ax is still enabled` | driver bỏ qua ghim giao thức | kiểm tra phiên bản IDF và chắc rằng không nơi nào khác đặt protocols |
| `fixed TX rate … rejected` | PHY của RX không có tốc độ đó | để `auto`, hoặc khớp với cấu hình của RX |
| Lỗi biên dịch `csi_tx_ap targets the ESP32-C5 only` | sai `idf.py set-target` | `idf.py set-target esp32c5` |

## Đã kiểm chứng trên host

Không phần nào của mô-đun này chạy được ngoài phần cứng; nó được phủ bởi cổng
nghiệm thu P1 (dòng log `proto=0x07`). Xem [`../PLAN.md`](../PLAN.md) §5.
