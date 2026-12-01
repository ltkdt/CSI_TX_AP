# Wi-Fi AP module

Source: [`main/wifi_ap.c`](../main/wifi_ap.c) · Header:
[`main/wifi_ap.h`](../main/wifi_ap.h)

One job: bring the SoftAP up and answer "which stations get traffic, right
now". It never builds a packet and never decides when to send.

## Network layout

```
TX ESP32-C5 (SoftAP 192.168.4.1/24, DHCP from .2)
  ├── RX ESP32-C5   (station, ESPectre, external mode)  <- receives all traffic
  └── collection machine (station)                      <- reads /csi over HTTP
```

The TX is standalone: it does not join a home router and has no internet
uplink. Tip: give it the **same SSID and password** the RX is already
provisioned for, so the RX needs no re-provisioning.

## Why targets are tracked by MAC

The same AP is also joined by the collection machine, and that machine must not
receive CSI traffic — extra frames addressed to a laptop are stimuli the RX
cannot see and the analysis cannot account for. `CSI_TX_TARGET_MACS` is
therefore the normal configuration; an empty allowlist is accepted but logs a
warning and feeds every DHCP client.

`IP_EVENT_AP_STAIPASSIGNED` carries both MAC and IP and fires for DHCP clients
only, so a station with a static IP never becomes a target. That is a documented
limitation, not a bug: use DHCP for the RX.

## Important API

### `tx_ap_start() -> esp_err_t`

Boot order, all inside this one call:

1. validate the password (empty = open network, or 8..63 characters);
2. `esp_netif_init()`, `esp_event_loop_create_default()`,
   `esp_netif_create_default_wifi_ap()`;
3. `esp_wifi_init()` **exactly once** — a second call returns
   `ESP_ERR_INVALID_STATE` on ESP-IDF 6;
4. register `WIFI_EVENT` and `IP_EVENT_AP_STAIPASSIGNED` handlers;
5. `esp_wifi_set_storage(WIFI_STORAGE_RAM)` so the AP config is always the
   image, never a saved override;
6. `esp_wifi_set_config(WIFI_IF_AP, …)` — WPA2-PSK, PMF not required;
7. `esp_wifi_start()`;
8. `tx_board_apply_radio_policy()` — band mode, protocol and bandwidth only
   accept calls once the driver is started;
9. the power cap, the TX rate and the effective-radio log.

### `tx_ap_get_targets(out, max) -> size_t`

Copies a snapshot of the target table under the mutex. The generator calls it on
every tick, so the lock is never held while sending.

### `tx_ap_target_count() -> size_t`

How many stations currently receive traffic; used by the stats line.

## Event matrix

| Event | Action |
|---|---|
| `WIFI_EVENT_AP_START` | log only |
| `WIFI_EVENT_AP_STACONNECTED` | log MAC and AID; **not** a target yet |
| `IP_EVENT_AP_STAIPASSIGNED` | allowlist check, then upsert `(mac, ip)` — a target |
| `WIFI_EVENT_AP_STADISCONNECTED` | remove the MAC from the table |

An upsert, not a plain insert, because the lease event can fire more than once
per association.

## Configuration

| `CSI_TX_*` | Default | Meaning |
|---|---|---|
| `AP_SSID` | `csi-tx-ap` | SSID; match the RX's provisioning to avoid reflashing it |
| `AP_PASSWORD` | `changeme123` | WPA2-PSK, empty = open |
| `AP_CHANNEL` | `6` | Fixed 2.4 GHz channel; pick the quietest |
| `AP_MAX_STA` | `3` | RX + collection machine + spare |
| `TARGET_MACS` | empty | Comma-separated allowlist, max 4 (warns when empty) |

## Failure modes

| Symptom | Cause | Action |
|---|---|---|
| `esp_wifi_init` returns `INVALID_STATE` | `esp_wifi_init` called twice | only `tx_ap_start()` may call it |
| `target table full … ignored` | more than 4 matching stations | narrow `TARGET_MACS` |
| Station joins but never becomes a target | static IP | use DHCP on the RX |
| `no target MAC allowlist` warning | `TARGET_MACS` empty | set the RX MAC |
