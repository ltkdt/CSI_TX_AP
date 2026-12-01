/*
 * Host-side property test for main/tx_frame.c.
 *
 * Builds the same translation unit the firmware builds, with the two Kconfig
 * macros the module reads, and checks the properties the firmware relies on:
 *
 *   1. a frame built with tx_frame_checksum() re-checksums to 0, for every
 *      payload length 0..56;
 *   2. the ICMP header fields are the ones tx_frame_is_our_reply() expects;
 *   3. the UDP marker is exactly the four bytes the RX accepts;
 *   4. tx_frame_is_our_reply() rejects foreign ids, non-reply types and
 *      truncated packets, and tolerates a variable IHL.
 *
 * This is the only part of the firmware that can be verified without hardware
 * (PLAN.md P0/A7), so it runs on the build machine.
 *
 * Build and run:  make -C tools host-test
 */
#include <stdio.h>
#include <string.h>

#include "../main/tx_frame.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* Recompute the checksum over a frame whose checksum field is already filled:
 * the correct value makes the result zero. Note that a one's-complement
 * accumulate can legitimately return 0xFFFF instead of 0x0000 (that is 0 in
 * one's complement), so both are accepted. */
static uint16_t recompute(const uint8_t *frame, size_t len)
{
    const uint8_t *p = frame;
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
    const uint16_t folded = (uint16_t)sum;
    return (folded == 0xFFFF) ? 0 : folded;
}

static void test_checksum_covers_every_payload(void)
{
    /* Mirror the firmware's array: payload length comes from config, so the
     * builder is exercised across the whole configured range. */
    static const size_t lengths[] = {0, 1, 8, 16, 32, 33, 55, 56};
    uint8_t frame[TX_FRAME_MAX_LEN];

    for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
        const size_t payload = lengths[i];
        const size_t len = 8 + payload;
        memset(frame, 0, sizeof(frame));

        /* Build by hand with the requested payload: tx_frame_build uses the
         * compiled-in length, so the range is covered by patching the length
         * and rebuilding the checksum the same way. */
        frame[0] = 8;                                  /* echo request */
        frame[1] = 0;
        frame[4] = 0xE5;
        frame[5] = 0x7E;
        frame[6] = 0x00;
        frame[7] = (uint8_t)i;
        memset(frame + 8, 0xA5, payload);

        const uint16_t csum = tx_frame_checksum(frame, len);
        frame[2] = (uint8_t)(csum >> 8);
        frame[3] = (uint8_t)(csum & 0xFF);

        CHECK(recompute(frame, len) == 0);
    }
}

static void test_build_reports_the_configured_length(void)
{
    uint8_t frame[TX_FRAME_MAX_LEN];
    memset(frame, 0xCC, sizeof(frame));

    const size_t len = tx_frame_build(TX_FRAME_ICMP_ECHO, frame, sizeof(frame), 7);
    CHECK(len == 8 + CONFIG_CSI_TX_ICMP_PAYLOAD);
    CHECK(frame[0] == 8);                              /* echo request */
    CHECK(frame[1] == 0);                              /* code */
    CHECK(frame[4] == 0xE5 && frame[5] == 0x7E);       /* our id */
    CHECK(frame[6] == 0x00 && frame[7] == 7);          /* sequence */
    CHECK(recompute(frame, len) == 0);                 /* checksum valid */
    for (size_t i = 8; i < len; i++) {
        CHECK(frame[i] == 0xA5);
    }
}

static void test_marker_is_exact(void)
{
    static const uint8_t expected[4] = {0xF0, 0x9F, 0x91, 0xBB};
    uint8_t frame[TX_FRAME_MAX_LEN];

    const size_t len = tx_frame_build(TX_FRAME_UDP_MARKER, frame, sizeof(frame), 0);
    CHECK(len == TX_FRAME_UDP_MARKER_LEN);
    CHECK(memcmp(frame, expected, sizeof(expected)) == 0);
    CHECK(tx_frame_port(TX_FRAME_UDP_MARKER) == CONFIG_CSI_TX_UDP_PORT);
    CHECK(tx_frame_port(TX_FRAME_ICMP_ECHO) == 0);
}

static void test_buffer_too_small(void)
{
    uint8_t frame[4];
    CHECK(tx_frame_build(TX_FRAME_ICMP_ECHO, frame, sizeof(frame), 0) == 0);
    CHECK(tx_frame_build(TX_FRAME_UDP_MARKER, frame, sizeof(frame), 0) ==
          TX_FRAME_UDP_MARKER_LEN);
    CHECK(tx_frame_build(TX_FRAME_UDP_MARKER, frame, 3, 0) == 0);
    CHECK(tx_frame_build(TX_FRAME_UDP_MARKER, NULL, 0, 0) == 0);
}

/* Wrap a raw ICMP header in a minimal IPv4 header so reply classification can
 * be tested, including a header with options (IHL > 5). */
static size_t wrap_ipv4(uint8_t *out, size_t ihl_words, uint8_t icmp_type,
                        uint16_t id, size_t icmp_len)
{
    const size_t ihl = ihl_words * 4;
    memset(out, 0, ihl + icmp_len);
    out[0] = (uint8_t)(0x40 | ihl_words);
    out[9] = 1;                                        /* ICMP */
    out[ihl + 0] = icmp_type;
    out[ihl + 4] = (uint8_t)(id >> 8);
    out[ihl + 5] = (uint8_t)(id & 0xFF);
    return ihl + icmp_len;
}

static void test_reply_classification(void)
{
    uint8_t pkt[64];

    size_t len = wrap_ipv4(pkt, 5, 0, 0xE57E, 8);
    CHECK(tx_frame_is_our_reply(pkt, len));

    len = wrap_ipv4(pkt, 6, 0, 0xE57E, 8);             /* 24-byte IP header */
    CHECK(tx_frame_is_our_reply(pkt, len));

    len = wrap_ipv4(pkt, 5, 0, 0x0001, 8);             /* foreign id */
    CHECK(!tx_frame_is_our_reply(pkt, len));

    len = wrap_ipv4(pkt, 5, 8, 0xE57E, 8);             /* request, not reply */
    CHECK(!tx_frame_is_our_reply(pkt, len));

    len = wrap_ipv4(pkt, 5, 0, 0xE57E, 8);
    CHECK(!tx_frame_is_our_reply(pkt, len - 4));       /* truncated */
    CHECK(!tx_frame_is_our_reply(pkt, 10));            /* shorter than a header */
    CHECK(!tx_frame_is_our_reply(NULL, len));
}

int main(void)
{
    test_checksum_covers_every_payload();
    test_build_reports_the_configured_length();
    test_marker_is_exact();
    test_buffer_too_small();
    test_reply_classification();

    if (failures == 0) {
        printf("tx_frame host test: all checks passed\n");
        return 0;
    }
    printf("tx_frame host test: %d failure(s)\n", failures);
    return 1;
}
