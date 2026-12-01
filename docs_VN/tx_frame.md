# Mô-đun Frame

Nguồn: [`main/tx_frame.c`](../main/tx_frame.c) · Header:
[`main/tx_frame.h`](../main/tx_frame.h) · Kiểm tra host:
[`tools/tx_frame_host_test.c`](../tools/tx_frame_host_test.c)

Một nhiệm vụ: sở hữu các byte. Không socket, không thời gian, không trạng thái —
đó là lý do đây là mô-đun duy nhất kiểm chứng được mà không cần phần cứng.

## RX chấp nhận gì

Ở chế độ `external`, thiết bị ESPectre chỉ đo CSI trên **hai** kích thích:

- **UDP marker 4 byte** `F0 9F 91 BB` trên cổng `5555`, hoặc
- **ICMP Echo Request unicast** gửi tới thiết bị.

Cả hai được ghi trong `docs/API.md` §External CSI traffic của ESPectre. Marker
broadcast và subnet-directed đến dưới dạng PHY legacy và không cho CSI HT20, nên
TX luôn gửi unicast tới IP đích.

## Bố cục ICMP echo

| Offset | Byte | Trường | Giá trị |
|---|---|---|---|
| 0 | 1 | type | `8` (Echo Request) |
| 1 | 1 | code | `0` |
| 2 | 2 | checksum | RFC 1071 trên header + payload, big-endian |
| 4 | 2 | identifier | `0xE57E` (của chúng ta; reply lạ bị bỏ qua) |
| 6 | 2 | sequence | tăng dần mỗi gói |
| 8 | N | payload | `CSI_TX_ICMP_PAYLOAD` byte `0xA5` (0..56) |

Bộ phát nội bộ của ESPectre gửi header 8 byte và **không có payload**. Mô-đun
này thêm payload cấu hình được để khung cần đo đủ dài cho một ước lượng dùng
được; thử nghiệm C5/C6 của ESPectre cho thấy khung dữ liệu 40 byte cho ước lượng
hợp lệ còn Null Data 28 byte thì không. Đặt `CSI_TX_ICMP_PAYLOAD=0` tái tạo đúng
echo của ESPectre, là nhánh A/B cho bài kiểm tra phòng trống.

## UDP marker

Đúng bốn byte, không padding: `F0 9F 91 BB` — `"👻".encode("utf-8")`. Độ dài khác
bị RX từ chối, nên kích thước mảng là hằng số biên dịch và `tx_frame_build()`
không bao giờ ghi thiếu.

## API quan trọng

### `tx_frame_build(kind, buf, cap, seq) -> size_t`

Ghi một khung vào `buf` và trả độ dài, hoặc `0` khi buffer quá nhỏ hay `buf` là
`NULL`. Không cấp phát bộ nhớ.

### `tx_frame_port(kind) -> uint16_t`

`CSI_TX_UDP_PORT` cho marker, `0` cho raw ICMP.

### `tx_frame_is_our_reply(ip_packet, len) -> bool`

Phân loại gói nhận được trên raw socket. Đọc độ dài IP header từ byte đầu (nên
IHL = 6 có option vẫn đúng), sao chép header ICMP ra để tránh truy cập lệch căn,
và chỉ trả true cho `type == 0` (Echo Reply) với identifier của chúng ta.

### `tx_frame_checksum(data, len) -> uint16_t`

Checksum Internet RFC 1071, trả về theo **thứ tự host**. `build_echo()` lưu nó
big-endian, và đó là điều làm cho gói đã dựng có checksum lại bằng không.

## Kiểm chứng

Checksum và bộ lọc reply là hai chỗ mà chỉ một bit lật có thể âm thầm tạo ra một
kích thích trông hợp lệ nhưng vô dụng, nên cả hai được kiểm tra ngoài phần cứng:

```bash
make -C tools host-test
# tx_frame host test: all checks passed
```

Bài test biên dịch `main/tx_frame.c` với `sdkconfig.h` giả lập và khẳng định:

1. khung dựng bằng `tx_frame_checksum()` có checksum lại bằng `0` với payload 0,
   1, 8, 16, 32, 33, 55 và 56 byte (`0xFFFF` được coi là không trong bù một);
2. khung dựng ra có đúng độ dài, type, identifier, sequence và byte đệm;
3. marker đúng `F0 9F 91 BB` và cổng lấy từ Kconfig;
4. buffer quá nhỏ, hoặc `NULL`, trả `0` thay vì ghi dở;
5. `tx_frame_is_our_reply()` nhận reply của chúng ta với IP header 20 và 24 byte,
   và từ chối identifier lạ, request, gói bị cắt và `NULL`.

Không phần nào cần thiết bị, nên nó chạy trong mọi thay đổi (PLAN.md P0).
