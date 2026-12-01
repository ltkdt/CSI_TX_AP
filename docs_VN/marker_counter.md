# Bộ đếm Marker

Nguồn: [`tools/udp_marker_count.py`](../tools/udp_marker_count.py)

Một nhiệm vụ: bind cổng marker của ESPectre, đếm những gì nhận được, và cho biết
TX có đang phát đúng tốc độ đã cấu hình hay không. Không cần ESPectre, không cần
RX, không cần HTTP, nên đây là bước kiểm tra đầu tiên chạy được trên phần cứng
thật.

Đây là cổng P2/P3 trong [`../PLAN.md`](../PLAN.md): nó chứng minh bộ phát và đường
truyền qua AP trước khi bất cứ thứ gì phụ thuộc vào RX.

## Đo những gì

| Trường | Ý nghĩa |
|---|---|
| `total_datagrams` | mọi datagram đến cổng |
| `valid_markers` | đúng `F0 9F 91 BB` — payload duy nhất RX chấp nhận |
| `wrong_payload` | đến đây nhưng RX sẽ bỏ qua |
| `wrong_port` | cùng host, khác cổng (thường là công cụ khác) |
| `mean_pps` | `(valid − 1) / span`, cùng công thức phía thu thập dùng |
| `interval_*` | khoảng cách trung bình/stdev/p95/max/min giữa các marker |
| `max_gap_in_periods` | khoảng trống tệ nhất tính theo bội số `1/pps`; ≥ 1 nghĩa là có cụm bù hoặc dừng |
| `deviation_percent` | độ lệch so với `--expect-pps` |

`max_gap_in_periods` là trường phát hiện lỗi nhịp: bộ phát giữ pha cố định sẽ giữ
nó quanh 1, còn cụm phát bù tạo ra hai gói sát nhau kèm một khoảng trống gấp đôi
xung quanh.

## Cách dùng

```bash
# 1. TX ở chế độ UDP, nhắm vào IP của laptop này (CSI_TX_TARGET_MACS)
idf.py menuconfig     # CSI traffic type -> UDP marker
python3 tools/udp_marker_count.py --bind 0.0.0.0 --port 5555 \
        --expect-pps 100 --duration 30 --json marker.json
```

Kết quả mong đợi:

```
listening on udp 0.0.0.0:5555 for 30s — waiting for markers
  t=   5.0s  valid=    500 (+  500/5s ≈  100.0/s)  bad_payload=0 bad_port=0
  ...
summary
  valid_markers          3001
  mean_pps               99.997
  interval_max_ms        10.5
  max_gap_in_periods     1.05
  within_tolerance       True
```

Mã thoát: `0` tốc độ trong dung sai, `1` ngoài dung sai hoặc không nhận được gì,
`2` lỗi đối số hoặc bind.

## Ba bài kiểm tra phần cứng mà nó mở ra

**1. TX → laptop (bộ phát + đường AP).** Đặt `CSI_TX_TARGET_MACS` là MAC của
laptop, cho laptop kết nối vào AP của TX, rồi chạy bộ đếm. Đây là bài duy nhất
không cần RX.

**2. TX → RX (đường truyền thật).** Cổng marker nằm trên RX, nên bộ đếm phải chạy
*trên RX* — hoặc phải mirror lưu lượng. Ba cách:

- mở bộ đếm trên RX (MicroPython/ESP-IDF) — không thực tế;
- mirror cổng của RX trên switch quản lý, hoặc
- dùng chẩn đoán của chính RX:

```bash
curl -s "http://<rx-ip>:62587/espectre/v1/diagnostics" \
  | python3 -c 'import json,sys; d=json.load(sys.stdin); print({k:v for k,v in d.items() if "traffic" in k or "occup" in k})'
```

`csi_occupancy` gần 1.0 với `csi_target_pps` = `CONFIG_CSI_TX_PPS` là bằng chứng
tương đương, và còn chứng minh RX đo đúng thứ TX gửi.

**3. So sánh A/B với bộ phát trên desktop.** Chạy cùng `--expect-pps` với bộ phát
marker của `rt-wireless-sensing` và với TX. `interval_stdev_ms` của hai lần phải
cùng mức: TX áp dụng đúng quy tắc giữ pha, nên stdev lớn hơn nhiều nghĩa là logic
pha bị hỏng.

## Vì sao nó bind cổng một cách nghiêm ngặt

`./espectre collect` và add-on Home Assistant của ESPectre đều phát marker, và
`collect` còn mở `/csi` trên RX. Hai nguồn marker trong một bản ghi thì không thể
tách ra về sau — đúng thất bại mà phía thu thập đã sửa bằng cách biến đường thu
thành chỉ đọc. Vì vậy bộ đếm từ chối khởi động trên cổng đang bận thay vì chia sẻ
nó với `SO_REUSEPORT`.

## Hạn chế

- Chỉ đếm marker UDP. Ở `CSI_TX_MODE_PING` không có gì để đếm; hãy dùng chẩn đoán
  của RX (`replies` trong dòng thống kê của TX là tương đương phía TX).
- Không biết station nào gửi; dùng `SO_BINDTODEVICE` hoặc luật firewall khi có
  nhiều nguồn.
- Thời gian đo trên loopback không đại diện: hãy chạy qua AP, không chạy trên `lo`.
