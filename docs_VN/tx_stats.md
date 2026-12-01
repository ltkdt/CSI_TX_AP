# Mô-đun Stats

Nguồn: [`main/tx_stats.c`](../main/tx_stats.c) · Header:
[`main/tx_stats.h`](../main/tx_stats.h)

Một nhiệm vụ: đếm, tính, in. Mô-đun không bao giờ quyết định gửi.

## Bộ đếm

| `tx_stat_t` | Tăng khi | Giá trị khỏe mạnh |
|---|---|---|
| `TX_STAT_TX_OK` | `sendto()` nhận trọn khung | tăng theo `pps × targets` |
| `TX_STAT_TX_ERR` | `sendto()` lỗi, hoặc không dựng được khung | `0` |
| `TX_STAT_REPLY` | xả được một echo reply **của chúng ta** (chỉ chế độ ICMP) | `≈ TX_OK` |
| `TX_STAT_COALESCED` | một tick bị gộp vì task trễ, hoặc deadline bị trễ hẳn | `0`, hoặc rất ít |

Bộ đếm là `uint32_t` thường, chỉ được task generator ghi, nên không cần khóa.
`tx_stats_get()` dành cho chẩn đoán và console runtime tương lai.

## Công thức tốc độ

```
rate_x10 = (delta × 10 000 000) / dt_us        // sự kiện mỗi giây, nhân mười
printed  = rate_x10 / 10 "." rate_x10 % 10
```

Chỉ dùng số nguyên có chủ đích: ESP-IDF 6 mặc định dùng Picolibc, nơi `%f` không
khả dụng trong mọi ngữ cảnh task. Một chữ số thập phân đủ để biết đường truyền có
đạt tốc độ đích hay không.

`tx_stats_maybe_log()` so `esp_timer_get_time()` với `CONFIG_CSI_TX_STATS_PERIOD_S`
và trả về ngay khi chưa hết chu kỳ, nên gọi nó mỗi tick là miễn phí.

## Dòng log, từng trường

```
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=100.0/s
```

| Trường | Ý nghĩa khi bất thường |
|---|---|
| `targets` | nhiều hơn số RX nghĩa là `CSI_TX_TARGET_MACS` đang cho station không phải RX vào |
| `tx` | dưới `want` nghĩa là mất tick hoặc kênh bận |
| `err` | lỗi `sendto()` — hết mbuf, hàng đợi đầy, không có route |
| `coalesced` | task generator bị bỏ đói; nhịp vẫn đều nhưng tốc độ giảm |
| `replies` | dưới `tx` ở chế độ ping nghĩa là RX không trả lời |

## Kconfig

| Tùy chọn | Mặc định | Ý nghĩa |
|---|---|---|
| `CSI_TX_STATS_PERIOD_S` | `5` | số giây giữa hai dòng log, 1..600 |

## Các kiểu lỗi

Mô-đun không có lỗi riêng: nó không thể thất bại, chỉ có thể báo cáo. Một dòng
thống kê không bao giờ xuất hiện nghĩa là `tx_gen_start()` chưa chạy — xem
[tx_gen](tx_gen.md).
