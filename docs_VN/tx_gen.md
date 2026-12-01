# Mô-đun Generator

Nguồn: [`main/tx_gen.c`](../main/tx_gen.c) · Header:
[`main/tx_gen.h`](../main/tx_gen.h)

Một nhiệm vụ: biến một tick `esp_timer` thành một gói cho mỗi đích, đúng tốc độ
cấu hình, và không bao giờ phát bù.

## Hợp đồng tick

```text
esp_timer (chu kỳ = 1e6 / CSI_TX_PPS us, ESP_TIMER_TASK)
    └── tick_cb():  xTaskNotifyGive(gen task)        <- tối giản, chạy trong timer task

gen task (ưu tiên 10, stack 4096)
    └── ticks = ulTaskNotifyTake(pdTRUE, 1000 ms)
          ticks == 0  -> hết thời gian chờ: ghi log thống kê, lặp
          ticks == 1  -> một vòng: xả reply -> gửi tới mọi đích
          ticks >  1  -> một vòng; các tick dư được đếm là "coalesced"
```

Ưu tiên 10 nằm trên `app_main` (1) và dưới `tcpip` (18) cùng esp_timer task (22),
nên việc gửi không thể bỏ đói network stack hay timer.

## Hai quy tắc mà nhịp gửi phải tuân

Bộ phát hiện của ESPectre giả định tốc độ đều, và bộ phát trên host của nó ghi
cùng hai quy tắc:

1. **Không phát bù.** Tick trễ được *đếm*, không bao giờ phát lại. Phát lại sẽ
   đặt hai gói vào một slot của bộ phát hiện, mà RX phân loại là thừa trong cùng
   slot và không dùng được.
2. **Giữ pha.** `next_deadline()` giữ nhịp mong muốn qua jitter thường, nhưng đặt
   lại mốc theo thời điểm gửi thực khi deadline pha kế tiếp chỉ còn dưới nửa chu
   kỳ. Đó đúng là quy tắc và hằng số của `next_send_deadline()` trong
   `tools/ha_traffic_generator_addon/espectre_traffic_generator.py` của ESPectre,
   nhờ đó bản ghi từ TX và từ bộ phát desktop có thể hoán đổi cho nhau.

Lần gửi bắt đầu muộn hơn `deadline + period` cũng được đếm là coalesced: nghĩa
là deadline bị trễ hẳn, không chỉ là jitter.

## API quan trọng

### `tx_gen_start() -> esp_err_t`

Khởi tạo bộ đếm, tạo task, tạo timer định kỳ và chạy nó. Gọi sau `tx_ap_start()`.

### `tx_gen_stop() -> esp_err_t`

Dừng timer và đóng socket. Dành cho console runtime trong tương lai; hiện chưa
nơi nào gọi.

## Socket

| Chế độ | Socket | Đích |
|---|---|---|
| `CSI_TX_MODE_PING` | `SOCK_RAW`, `IPPROTO_ICMP` | IP đích, cổng 0 |
| `CSI_TX_MODE_UDP` | `SOCK_DGRAM`, `IPPROTO_UDP` | IP đích, `CSI_TX_UDP_PORT` |

`IP_TOS = CSI_TX_DSCP << 2` được đặt một lần khi tạo socket. Lỗi chỉ là cảnh báo,
không chí mạng: DSCP là yêu cầu độ trễ, không phải bảo đảm phân phối.

Ở chế độ ICMP, task xả các echo reply của chính mình mỗi tick. Việc xả giữ hộp
thư lwIP không bị đầy; việc đếm chúng là chỉ báo sức khỏe đường truyền.

## Dòng thống kê

```
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

| Trường | Khỏe mạnh | Ý nghĩa khi bất thường |
|---|---|---|
| `targets` | 1 với một RX | đích thừa mở rộng kích thích ra ngoài đường truyền cần đo |
| `tx` | `≈ pps × targets` | thấp hơn nghĩa là mất tick hoặc kênh bận |
| `err` | `0` | lỗi `sendto()`: hết mbuf, hàng đợi đầy, hoặc không có route |
| `coalesced` | `0` (hoặc rất ít) | task bị bỏ đói; tốc độ vẫn đều |
| `replies` | `≈ tx` ở chế độ ping | RX không trả lời, hoặc đường truyền kém |

Tốc độ tính bằng `(delta × 10 000 000) / dt_us` và in dạng `nguyên.phần_mười`:
ESP-IDF 6 mặc định dùng Picolibc, nơi `%f` không khả dụng.

## Các kiểu lỗi

| Hiện tượng | Nguyên nhân | Cách xử lý |
|---|---|---|
| `generator stopped: no socket` | không mở được raw socket | kiểm tra cấu hình `lwip` và việc Wi-Fi đã chạy |
| `tx=0.0/s` với `targets=0` | chưa có đích | RX chưa nhận lease DHCP |
| `coalesced` tăng dần | task bị bỏ đói | kiểm tra task khác ở ưu tiên ≥ 10, hoặc tần số CPU |
| `replies` thấp hơn `tx` nhiều | RX không trả lời | kiểm tra lọc ICMP, kênh, khoảng cách |
