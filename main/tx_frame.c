/*
 * tx_frame - payload construction.
 *
 * Layouts (see docs_EN/tx_frame.md for the byte tables):
 *   ICMP echo : type=8 code=0 checksum id=0xE57E seq, then N payload bytes.
 *   UDP marker: F0 9F 91 BB, the only payload ESPectre's external listener
 *               accepts (espectre docs/API.md:328).
 *
 * ESPectre's own ICMP generator sends the 8-byte header and no payload
 * (espectre src/cpp/runtime/esp_idf/traffic_generator_service.cpp:140-158).
 * We add a configurable payload so the sensed frame is long enough to give a
 * usable estimate; CONFIG_CSI_TX_ICMP_PAYLOAD=0 reproduces ESPectre exactly.
 */
#include "tx_frame.h"

#include <string.h>

#include "sdkconfig.h"

#define ICMP_TYPE_ECHO_REQUEST 8
#define ICMP_TYPE_ECHO_REPLY   0
#define ECHO_ID                0xE57E   /* arbitrary; lets us ignore foreign replies */
#define ICMP_ECHO_HDR_LEN      8
#define ICMP_PAYLOAD_FILL      0xA5
#define IP_HEADER_MIN_LEN      20

static const uint8_t s_marker[TX_FRAME_UDP_MARKER_LEN] = {0xF0, 0x9F, 0x91, 0xBB};

/*
 * RFC 1071 Internet checksum. The value is returned in
 * host order and stored big-endian by build_echo(): the field on the wire is
 * network order, and a packet built that way re-checksums to 0 (property
 * exercised by the host-side test in tools/).
 */
uint16_t tx_frame_checksum(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t sum = 0;
    while (len > 1) {
        sum += (uint16_t)((p[0] << 8) | p[1]);
        p += 2;
        len -= 2;
    }
    if (len) {
        sum += (uint16_t)(p[0] << 8);
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

static size_t build_echo(uint8_t *buf, uint16_t seq)
{
    const size_t payload_len = TX_FRAME_ICMP_PAYLOAD;
    const size_t len = ICMP_ECHO_HDR_LEN + payload_len;

    buf[0] = ICMP_TYPE_ECHO_REQUEST;
    buf[1] = 0;
    buf[2] = 0;                                   /* checksum placeholder */
    buf[3] = 0;
    buf[4] = (uint8_t)(ECHO_ID >> 8);
    buf[5] = (uint8_t)(ECHO_ID & 0xFF);
    buf[6] = (uint8_t)(seq >> 8);
    buf[7] = (uint8_t)(seq & 0xFF);
    memset(buf + ICMP_ECHO_HDR_LEN, ICMP_PAYLOAD_FILL, payload_len);

    const uint16_t csum = tx_frame_checksum(buf, len);
    buf[2] = (uint8_t)(csum >> 8);
    buf[3] = (uint8_t)(csum & 0xFF);
    return len;
}

size_t tx_frame_build(tx_frame_kind_t kind, uint8_t *buf, size_t cap, uint16_t seq)
{
    if (buf == NULL) {
        return 0;
    }

    switch (kind) {
    case TX_FRAME_ICMP_ECHO: {
        const size_t len = ICMP_ECHO_HDR_LEN + TX_FRAME_ICMP_PAYLOAD;
        if (cap < len) {
            return 0;
        }
        return build_echo(buf, seq);
    }
    case TX_FRAME_UDP_MARKER:
        if (cap < TX_FRAME_UDP_MARKER_LEN) {
            return 0;
        }
        memcpy(buf, s_marker, TX_FRAME_UDP_MARKER_LEN);
        return TX_FRAME_UDP_MARKER_LEN;
    }
    return 0;
}

uint16_t tx_frame_port(tx_frame_kind_t kind)
{
    return kind == TX_FRAME_UDP_MARKER ? (uint16_t)CONFIG_CSI_TX_UDP_PORT : 0;
}

bool tx_frame_is_our_reply(const uint8_t *ip_packet, size_t len)
{
    if (ip_packet == NULL || len < IP_HEADER_MIN_LEN + ICMP_ECHO_HDR_LEN) {
        return false;
    }
    const size_t ihl = (size_t)(ip_packet[0] & 0x0F) * 4;
    if (ihl < IP_HEADER_MIN_LEN || len < ihl + ICMP_ECHO_HDR_LEN) {
        return false;
    }

    uint8_t hdr[ICMP_ECHO_HDR_LEN];
    memcpy(hdr, ip_packet + ihl, sizeof(hdr));    /* avoid unaligned access */

    if (hdr[0] != ICMP_TYPE_ECHO_REPLY) {
        return false;
    }
    const uint16_t id = (uint16_t)((hdr[4] << 8) | hdr[5]);
    return id == ECHO_ID;
}
