/*
 * tx_frame - payload construction.
 *
 * One job: own the bytes. No sockets, no timing, no state beyond the checksum
 * helper, so the layout can be unit-tested on a host.
 *
 * The RX (ESPectre, external mode) accepts exactly two stimuli:
 *   - unicast ICMP Echo Request addressed to it, or
 *   - a 4-byte UDP marker F0 9F 91 BB on the configured port.
 * docs/API.md:324-331 in the ESPectre tree.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Largest frame this module builds: ICMP header + max configured payload. */
#define TX_FRAME_MAX_LEN (8 + 56)

/* The only UDP payload the RX accepts ("ghost" emoji, UTF-8). */
#define TX_FRAME_UDP_MARKER_LEN 4

/*
 * Echo payload size, clamped to the range Kconfig offers. Defined here rather
 * than read straight from CONFIG_CSI_TX_ICMP_PAYLOAD, because that symbol only
 * exists while the ICMP traffic type is selected - and this module compiles in
 * both traffic types.
 */
#if defined(CONFIG_CSI_TX_ICMP_PAYLOAD)
#define TX_FRAME_ICMP_PAYLOAD CONFIG_CSI_TX_ICMP_PAYLOAD
#else
#define TX_FRAME_ICMP_PAYLOAD 32
#endif

typedef enum {
    TX_FRAME_ICMP_ECHO,
    TX_FRAME_UDP_MARKER,
} tx_frame_kind_t;

/*
 * Build one frame into `buf` of `cap` bytes. Returns the frame length, or 0 on
 * argument error (buffer too small, payload out of range).
 */
size_t tx_frame_build(tx_frame_kind_t kind, uint8_t *buf, size_t cap, uint16_t seq);

/* Destination port: the marker port for UDP, 0 for raw ICMP. */
uint16_t tx_frame_port(tx_frame_kind_t kind);

/*
 * True when `ip_packet` (an IPv4 packet, header first) carries one of our own
 * echo replies. Used to drain and count replies without touching foreign ICMP.
 */
bool tx_frame_is_our_reply(const uint8_t *ip_packet, size_t len);

/* RFC 1071 Internet checksum, ready to store in the header field. */
uint16_t tx_frame_checksum(const void *data, size_t len);
