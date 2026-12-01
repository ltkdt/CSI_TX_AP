# Frame module

Source: [`main/tx_frame.c`](../main/tx_frame.c) · Header:
[`main/tx_frame.h`](../main/tx_frame.h) · Host test:
[`tools/tx_frame_host_test.c`](../tools/tx_frame_host_test.c)

One job: own the bytes. No sockets, no timing, no state — which is what makes it
the only module that can be tested without hardware.

## What the RX accepts

In `external` mode an ESPectre device measures CSI on **two** stimuli only:

- a **4-byte UDP marker** `F0 9F 91 BB` on port `5555`, or
- a **unicast ICMP Echo Request** addressed to the device.

Both are documented in ESPectre's `docs/API.md` §External CSI traffic.
Broadcast and subnet-directed markers arrive as legacy PHY and do not produce
HT20 CSI, so the TX always sends unicast to the target IP.

## ICMP echo layout

| Offset | Bytes | Field | Value |
|---|---|---|---|
| 0 | 1 | type | `8` (Echo Request) |
| 1 | 1 | code | `0` |
| 2 | 2 | checksum | RFC 1071 over header + payload, big-endian |
| 4 | 2 | identifier | `0xE57E` (ours; foreign replies are ignored) |
| 6 | 2 | sequence | increments per packet |
| 8 | N | payload | `CSI_TX_ICMP_PAYLOAD` bytes of `0xA5` (0..56) |

ESPectre's own internal generator sends the 8-byte header and **no payload**.
This module adds a configurable payload so the sensed frame stays long enough to
produce a usable estimate; ESPectre's C5/C6 trials show 40-byte data frames give
valid estimates while 28-byte Null Data frames do not. Setting
`CSI_TX_ICMP_PAYLOAD=0` reproduces ESPectre's echo exactly, which is the A/B arm
for the empty-room test.

## UDP marker

Exactly four bytes, no padding: `F0 9F 91 BB` — `"👻".encode("utf-8")`. Any other
length is rejected by the RX, so the array size is a compile-time constant and
`tx_frame_build()` never writes less.

## Important API

### `tx_frame_build(kind, buf, cap, seq) -> size_t`

Writes one frame into `buf` and returns its length, or `0` when the buffer is too
small or `buf` is `NULL`. Never allocates.

### `tx_frame_port(kind) -> uint16_t`

`CSI_TX_UDP_PORT` for the marker, `0` for raw ICMP.

### `tx_frame_is_our_reply(ip_packet, len) -> bool`

Classifies a packet received on the raw socket. Reads the IP header length from
the first byte (so an IHL of 6 with options works), copies the ICMP header out
without unaligned access, and returns true only for `type == 0` (Echo Reply) with
our identifier.

### `tx_frame_checksum(data, len) -> uint16_t`

RFC 1071 Internet checksum, returned in **host order**. `build_echo()` stores it
big-endian, which is what makes a built packet re-checksum to zero.

## Verification

The checksum and the reply filter are the two places where a single bit flip
silently produces a valid-looking but useless stimulus, so both are covered
off-hardware:

```bash
make -C tools host-test
# tx_frame host test: all checks passed
```

The test builds `main/tx_frame.c` with stub `sdkconfig.h` values and asserts:

1. a frame built with `tx_frame_checksum()` re-checksums to `0` for payloads
   0, 1, 8, 16, 32, 33, 55 and 56 bytes (`0xFFFF` counts as zero in one's
   complement);
2. the built frame has the expected length, type, identifier, sequence and fill
   bytes;
3. the marker is exactly `F0 9F 91 BB` and the port comes from Kconfig;
4. a buffer that is too small, or `NULL`, yields `0` instead of a partial write;
5. `tx_frame_is_our_reply()` accepts our replies with a 20- and a 24-byte IP
   header, and rejects foreign identifiers, requests, truncated packets and
   `NULL`.

Nothing here needs a device, so it runs on every change (PLAN.md P0).
