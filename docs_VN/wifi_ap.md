# Mô-đun Wi-Fi AP

Nguồn: [`main/wifi_ap.c`](../main/wifi_ap.c) · Header:
[`main/wifi_ap.h`](../main/wifi_ap.h)

Một nhiệm vụ: dựng SoftAP và trả lời câu hỏi "station nào nhận lưu lượng, ngay
lúc này". Mô-đun không dựng gói tin và không quyết định thời điểm gửi.

## Bố cục mạng

```
TX ESP32-C5 (SoftAP 192.168.4.1/24, DHCP từ .2)
  ├── RX ESP32-C5   (station, ESPectre, chế độ external)  <- nhận toàn bộ lưu lượng
  └── máy thu thập  (station)                             <- đọc /csi qua HTTP
```

TX hoạt động độc lập: không nối vào router gia đình và không có uplink Internet.
Mẹo: đặt **cùng SSID và mật khẩu** mà RX đã được provision, để RX không phải
provision lại.

## Vì sao đích được theo dõi bằng MAC

Cùng một AP còn được máy thu thập kết nối, và máy đó không được nhận lưu lượng
CSI — các khung thừa gửi tới laptop là kích thích mà RX không thấy và phân tích
không tính đến. Vì vậy `CSI_TX_TARGET_MACS` là cấu hình bình thường; danh sách
rỗng vẫn được chấp nhận nhưng ghi cảnh báo và phát cho mọi client DHCP.

`IP_EVENT_AP_STAIPASSIGNED` mang cả MAC và IP và chỉ phát cho client DHCP, nên
station đặt IP tĩnh sẽ không bao giờ trở thành đích. Đó là hạn chế đã ghi nhận,
không phải lỗi: hãy dùng DHCP cho RX.

## API quan trọng

### `tx_ap_start() -> esp_err_t`

Thứ tự khởi động, tất cả trong một lời gọi:

1. kiểm tra độ dài mật khẩu (rỗng = mạng mở, hoặc 8..63 ký tự);
2. `esp_netif_init()`, `esp_event_loop_create_default()`,
   `esp_netif_create_default_wifi_ap()`;
3. `esp_wifi_init()` **đúng một lần** — lần thứ hai trả `ESP_ERR_INVALID_STATE`
   trên ESP-IDF 6;
4. đăng ký handler `WIFI_EVENT` và `IP_EVENT_AP_STAIPASSIGNED`;
5. `esp_wifi_set_storage(WIFI_STORAGE_RAM)` để cấu hình AP luôn là firmware, không
   bao giờ là giá trị đã lưu;
6. `esp_wifi_set_config(WIFI_IF_AP, …)` — WPA2-PSK, không bắt buộc PMF;
7. `esp_wifi_start()`;
8. `tx_board_apply_radio_policy()` — band mode, giao thức và băng thông chỉ nhận
   lời gọi khi driver đã chạy;
9. giới hạn công suất, tốc độ TX và log radio hiệu lực.

### `tx_ap_get_targets(out, max) -> size_t`

Sao chép ảnh chụp bảng đích dưới mutex. Generator gọi hàm này mỗi tick, nên
không bao giờ giữ khóa trong lúc gửi.

### `tx_ap_target_count() -> size_t`

Số station hiện đang nhận lưu lượng; dùng cho dòng thống kê.

## Ma trận sự kiện

| Sự kiện | Hành động |
|---|---|
| `WIFI_EVENT_AP_START` | chỉ ghi log |
| `WIFI_EVENT_AP_STACONNECTED` | ghi log MAC và AID; **chưa** là đích |
| `IP_EVENT_AP_STAIPASSIGNED` | kiểm tra allowlist, rồi upsert `(mac, ip)` — thành đích |
| `WIFI_EVENT_AP_STADISCONNECTED` | xóa MAC khỏi bảng |

Dùng upsert chứ không phải insert, vì sự kiện cấp phát có thể phát nhiều lần cho
một lần kết nối.

## Cấu hình

| `CSI_TX_*` | Mặc định | Ý nghĩa |
|---|---|---|
| `AP_SSID` | `csi-tx-ap` | SSID; trùng với provision của RX để không phải nạp lại nó |
| `AP_PASSWORD` | `changeme123` | WPA2-PSK, rỗng = mạng mở |
| `AP_CHANNEL` | `6` | Kênh 2.4 GHz cố định; chọn kênh ít nhiễu nhất |
| `AP_MAX_STA` | `3` | RX + máy thu thập + dự phòng |
| `TARGET_MACS` | rỗng | Allowlist phân tách bằng dấu phẩy, tối đa 4 (cảnh báo khi rỗng) |

## Các kiểu lỗi

| Hiện tượng | Nguyên nhân | Cách xử lý |
|---|---|---|
| `esp_wifi_init` trả `INVALID_STATE` | `esp_wifi_init` bị gọi hai lần | chỉ `tx_ap_start()` được gọi nó |
| `target table full … ignored` | hơn 4 station khớp | thu hẹp `TARGET_MACS` |
| Station kết nối nhưng không thành đích | IP tĩnh | dùng DHCP cho RX |
| Cảnh báo `no target MAC allowlist` | `TARGET_MACS` rỗng | đặt MAC của RX |
