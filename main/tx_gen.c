/*
 * tx_gen - the paced CSI traffic generator.
 *
 * One job: turn one esp_timer tick into one packet per target, at the
 * configured rate, without ever bursting.
 *
 * Pacing (PLAN.md D6, mirrors ESPectre's host generator):
 *   A periodic esp_timer only notifies this task; the task reads the
 *   notification COUNT. More than one means ticks piled up: the extras are
 *   counted as "coalesced" and never replayed, so a delay cannot turn into a
 *   burst. The phase is preserved by re-basing the next deadline whenever it
 *   would be less than half a period away -- the same rule and constant as
 *   next_send_deadline() in
 *   espectre tools/ha_traffic_generator_addon/espectre_traffic_generator.py:67-77.
 */
#include "tx_gen.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_ip_addr.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "sdkconfig.h"

#include "tx_frame.h"
#include "tx_stats.h"
#include "wifi_ap.h"

static const char *TAG = "gen";

#if CONFIG_CSI_TX_MODE_PING
#define TX_GEN_KIND TX_FRAME_ICMP_ECHO
#else
#define TX_GEN_KIND TX_FRAME_UDP_MARKER
#endif

/* The marker port is compiled in either way so the constant always exists; in
 * ping mode the raw ICMP socket ignores the destination port. */
static const uint16_t s_marker_port = CONFIG_CSI_TX_UDP_PORT;

static TaskHandle_t       s_task;
static esp_timer_handle_t s_timer;
static int                s_sock = -1;
static int                s_send_err_logged;

static int open_socket(void)
{
#if CONFIG_CSI_TX_MODE_PING
    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
#else
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (fd < 0) {
        ESP_LOGE(TAG, "socket() failed, errno=%d", errno);
        return -1;
    }

    /* Bind to the AP address explicitly. An unbound UDP socket lets lwIP pick
     * the source from the routing table at first send, and with the SoftAP up
     * but no default route the chosen source can be the wrong interface, in
     * which case frames are counted as sent and never leave the radio. */
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (ap != NULL) {
        esp_netif_ip_info_t ip = {0};
        if (esp_netif_get_ip_info(ap, &ip) == ESP_OK && ip.ip.addr != 0) {
            struct sockaddr_in src = {
                .sin_family = AF_INET,
                .sin_port = 0,
                .sin_addr.s_addr = ip.ip.addr,
            };
            if (bind(fd, (struct sockaddr *)&src, sizeof(src)) != 0) {
                ESP_LOGW(TAG, "bind " IPSTR " failed, errno=%d (%s)",
                         IP2STR(&ip.ip), errno, strerror(errno));
            } else {
                ESP_LOGI(TAG, "socket bound to AP address " IPSTR,
                         IP2STR(&ip.ip));
            }
        } else {
            ESP_LOGW(TAG, "AP netif has no IPv4 address yet; socket unbound");
        }
    } else {
        ESP_LOGW(TAG, "no WIFI_AP_DEF netif; socket unbound");
    }

    /* DSCP lives in the upper six bits of the TOS byte. A gateway may ignore
     * it, so a failure is a warning and never fatal. */
    int tos = CONFIG_CSI_TX_DSCP << 2;
    if (setsockopt(fd, IPPROTO_IP, IP_TOS, &tos, sizeof(tos)) != 0) {
        ESP_LOGW(TAG, "IP_TOS not applied, errno=%d", errno);
    }
    return fd;
}

/* Non-blocking drain of our own echo replies. Draining keeps the lwIP mailbox
 * from filling; counting them doubles as a link-health indicator.
 *
 * UDP mode sends no ICMP, so the reply counter simply stays at zero there and
 * this is compiled out. */
#if CONFIG_CSI_TX_MODE_PING
static void drain_replies(int fd)
{
    uint8_t rx[128];
    for (;;) {
        const ssize_t n = recvfrom(fd, rx, sizeof(rx), MSG_DONTWAIT, NULL, NULL);
        if (n <= 0) {
            return;                              /* EWOULDBLOCK: nothing left */
        }
        if (tx_frame_is_our_reply(rx, (size_t)n)) {
            tx_stats_bump(TX_STAT_REPLY);
        }
    }
}
#endif  /* CONFIG_CSI_TX_MODE_PING */

static bool send_one(int fd, const tx_ap_target_t *target, uint16_t seq)
{
    static uint8_t frame[TX_FRAME_MAX_LEN] __attribute__((aligned(4)));

    const size_t len = tx_frame_build(TX_GEN_KIND, frame, sizeof(frame), seq);
    if (len == 0) {
        return false;                            /* configuration error, counted */
    }

    struct sockaddr_in dst = {
        .sin_family = AF_INET,
        .sin_port = htons(s_marker_port),          /* 0 for raw ICMP */
        .sin_addr.s_addr = target->ip.addr,        /* already network order */
    };
    const ssize_t sent = sendto(fd, frame, len, 0,
                                (struct sockaddr *)&dst, sizeof(dst));
    if (sent != (ssize_t)len) {
        /* errno is the only clue when the frame never leaves: ENETUNREACH and
         * EHOSTUNREACH mean the AP interface was not chosen as the source. */
        if (s_send_err_logged < 3) {
            s_send_err_logged++;
            ESP_LOGW(TAG, "sendto " IPSTR " failed: errno=%d (%s)",
                     IP2STR(&target->ip), errno, strerror(errno));
        }
        return false;
    }
    return true;
}

/*
 * Next deadline, as an absolute microsecond stamp on the esp_timer clock.
 * Keeps the requested phase through ordinary jitter, but restarts from the
 * actual send time when the next phase would be less than half a period away,
 * so the generator never emits a close catch-up pair.
 */
static int64_t next_deadline(int64_t previous, int64_t send_started, int64_t period)
{
    if (period <= 0) {
        return send_started;
    }
    if (previous <= 0) {
        return send_started + period;
    }
    const int64_t phase = previous + period;
    if (phase - send_started < period / 2) {
        return send_started + period;
    }
    return phase;
}

static void gen_task(void *arg)
{
    (void)arg;

    s_sock = open_socket();
    if (s_sock < 0) {
        ESP_LOGE(TAG, "generator stopped: no socket");
        vTaskDelete(NULL);
        return;
    }

    uint16_t       seq = 0;
    const int64_t  period_us = 1000000LL / CONFIG_CSI_TX_PPS;
    int64_t        deadline_us = 0;
    tx_ap_target_t targets[TX_AP_MAX_TARGETS];

    for (;;) {
        const uint32_t ticks = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
        if (ticks == 0) {
            tx_stats_maybe_log(tx_ap_target_count());
            continue;
        }
        for (uint32_t i = 1; i < ticks; i++) {
            tx_stats_bump(TX_STAT_COALESCED);     /* late: do NOT catch up */
        }

        const int64_t send_started_us = esp_timer_get_time();
        if (deadline_us > 0 && send_started_us > deadline_us + period_us) {
            tx_stats_bump(TX_STAT_COALESCED);     /* deadline missed outright */
        }

#if CONFIG_CSI_TX_MODE_PING
        drain_replies(s_sock);
#endif

        const size_t n = tx_ap_get_targets(targets, TX_AP_MAX_TARGETS);
        for (size_t i = 0; i < n; i++) {
            if (send_one(s_sock, &targets[i], seq++)) {
                tx_stats_bump(TX_STAT_TX_OK);
            } else {
                tx_stats_bump(TX_STAT_TX_ERR);
            }
        }

        deadline_us = next_deadline(deadline_us, send_started_us, period_us);
        tx_stats_maybe_log(n);
    }
}

/* Runs in the esp_timer task: keep it trivial. */
static void tick_cb(void *arg)
{
    xTaskNotifyGive((TaskHandle_t)arg);
}

esp_err_t tx_gen_start(void)
{
    tx_stats_init();

    /* Priority 10: above app_main (1), below lwIP tcpip (18) and the esp_timer
     * task (22). Stack 4096 covers the 128-byte reply buffer and the frame. */
    if (xTaskCreate(gen_task, "csi_gen", 4096, NULL, 10, &s_task) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }

    const esp_timer_create_args_t args = {
        .callback = tick_cb,
        .arg = s_task,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "csi_tick",
    };
    esp_err_t err = esp_timer_create(&args, &s_timer);
    if (err != ESP_OK) {
        return err;
    }

    /* 1e6 / pps is exact for the common rates (1, 2, 4, 5, 8, 10, 20, 25, 40,
     * 50, 100, 125, 200, 250, 500); others are off by < 0.05 %. */
    const uint64_t period_us = 1000000ULL / CONFIG_CSI_TX_PPS;
#if CONFIG_CSI_TX_MODE_PING
    const char *mode_name = "icmp-echo";
#else
    const char *mode_name = "udp-marker";
#endif
    ESP_LOGI(TAG, "mode=%s pps=%d period=%llu us dscp=%d",
             mode_name, CONFIG_CSI_TX_PPS, (unsigned long long)period_us,
             CONFIG_CSI_TX_DSCP);
    return esp_timer_start_periodic(s_timer, period_us);
}

esp_err_t tx_gen_stop(void)
{
    if (s_timer != NULL) {
        (void)esp_timer_stop(s_timer);
    }
    if (s_sock >= 0) {
        close(s_sock);
        s_sock = -1;
    }
    return ESP_OK;
}
