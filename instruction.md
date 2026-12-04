# Instruction: bring up TX (5 GHz AP) + RX and verify CSI

Step-by-step for the two-board test: the TX ESP32-C5 serves a **5 GHz** SoftAP and
generates the CSI traffic; the RX ESP32-C5 runs ESPectre unchanged and joins that
AP. The laptop only records — it never drives traffic (marker-free pipeline).

Everything below is a command you run, in order. Stop at the first step whose
check does not pass.

---

## 0. Current state of the TX

Already flashed and verified on the board:

```text
I (1364) tx_board: band=5g proto=0x34 bw=20MHz ch=36
I (1369) tx_ap: SoftAP 'csi-tx-ap' ch36 auth=WPA2-PSK max_sta=3
I (1379) gen: mode=udp-marker pps=100 period=10000 us dscp=46
```

| Setting | Value |
|---|---|
| Band | 5 GHz, `WIFI_BAND_MODE_5G_ONLY` |
| Protocols | `11A\|11N\|11AC` (`0x34`), 802.11ax off |
| Channel | 36, HT20 |
| SSID / password | `csi-tx-ap` / `changeme123` |
| Traffic | UDP marker, 100 pps, port 5555, DSCP 46 |
| Target allowlist | `d0:cf:13:e5:6f:38` (the RX; from `secret.txt`) |

`targets=0` on the TX until the RX joins. That is correct, not a fault.

---

## 1. Provision the RX to join the TX AP

`provision` uses **Improv Serial over USB**, so the RX must be plugged into *this*
laptop's USB port — being merely powered is not enough.

```bash
# which port is the RX? (if two boards are plugged, confirm the MAC first)
ls /dev/ttyACM*
esptool --port /dev/ttyACM0 read-mac     # must print d0:cf:13:e5:6f:38 (base MAC)

cd /home/ltkdt/Development/espectre
ESPECTRE_WIFI_PASSWORD='changeme123' ./espectre provision \
  --chip c5 --frontend native --port /dev/ttyACM0 --ssid csi-tx-ap
```

The Wi-Fi password is read from `ESPECTRE_WIFI_PASSWORD` only; it is never
accepted as a command-line argument.

### Check 1 — did the RX join?

Look at the TX serial console (any of these):

```bash
cd /home/ltkdt/Development/rtws_ap
idf.py -p /dev/ttyACM0 monitor --no-reset      # --no-reset: attach without rebooting
```

Expected, in this order:

```text
tx_ap: station d0:cf:13:e5:6f:38 joined (aid=1)
tx_ap: lease d0:cf:13:e5:6f:38 -> 192.168.4.2 (allowed=1)
tx_ap: target d0:cf:13:e5:6f:38 -> 192.168.4.2
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0
```

If `joined` never appears, the RX never associated. The most likely cause is its
band policy: it must be `AUTO` (the ESPectre default) to join a 5 GHz AP. A device
pinned to `BAND_2G` fails silently — the TX logs nothing.

### Result of the provisioning run (2026-12-01)

```text
Improv provisioning completed.
Device endpoint: http://192.168.4.2:62587/espectre/v1
```

**The RX is `192.168.4.2`.** Use that everywhere below as `$RX`. If the TX assigns a
different lease later, the `target … -> 192.168.4.x` line in the TX log is the
authority, not this document.

The laptop therefore takes `192.168.4.3` (or any later lease) and the RX holds
`.2` — the opposite of the earlier single-board test, where the laptop was `.2`.
Do not confuse the two roles when reading old logs.

---

## 2. Join the laptop to the TX AP

Required: the RX is only reachable at its AP-side address. The AP has no internet
by design, so this terminal loses connectivity — expected.

> **Point of no return for this session.** Everything in §3 is run while the
> laptop is on `csi-tx-ap`, so this assistant session goes offline the moment the
> next command succeeds. Run the whole of §3 in one shell **before** reconnecting
> to the internet, and save its output to a file so nothing is lost.

```bash
nmcli connection up csi-tx-ap
ip -4 addr show wlan0 | grep 192.168.4     # must print 192.168.4.y
```

If it shows anything else, stop: every later measurement would be meaningless.
Pin the profile so it cannot roam away mid-test:

```bash
nmcli connection modify csi-tx-ap connection.autoconnect-priority 100
```

---

## 3. Verify CSI is produced and captured on the laptop

No `rt-wireless-sensing` needed for this — three `curl` calls and one parser. The
laptop is offline from the internet while this runs, so **paste the whole block at
once** and let it write everything to `/tmp/csi_check.txt`; read that file after
reconnecting.

> **The device requires an `Origin` header on every request.** Without it the API
> answers with the literal text `Origin required` (15 bytes) and nothing else —
> which looks like an empty CSI stream but is a rejection. `rt-wireless-sensing`
> always sends one (`collection.rs:75`, `Origin` config field); a bare `curl` does
> not, so `-H "Origin: …"` is mandatory here.

```bash
RX=192.168.4.2                                  # the RX, from the provisioning endpoint
ORIGIN='https://test.espectre.dev'              # same value the collector uses

{
  echo "=== 3a. wifi state (want band 5g, channel 36)"
  curl -s --max-time 5 -H "Origin: $ORIGIN" http://$RX:62587/espectre/v1/wifi; echo

  echo "=== 3b. sensing state (want traffic_generator_mode=external, csi_target_pps=100)"
  curl -s --max-time 5 -H "Origin: $ORIGIN" http://$RX:62587/espectre/v1/sensing; echo

  echo "=== 3c. response headers for /csi (want 200 + chunked)"
  curl -s --max-time 5 -H "Origin: $ORIGIN" -D - -o /dev/null \
       http://$RX:62587/espectre/v1/csi

  echo "=== 3d. 3 s of the raw CSI stream"
  curl -s --max-time 3 -H "Origin: $ORIGIN" http://$RX:62587/espectre/v1/csi \
       -o /tmp/csi_probe.bin
  ls -l /tmp/csi_probe.bin
} 2>&1 | tee /tmp/csi_check.txt

# parse outside the braces: quoting survives here
python3 - <<'EOF'
d = open('/tmp/csi_probe.bin', 'rb').read()
print('bytes:', len(d))
print('first 16:', d[:16].hex() if d else 'EMPTY')
if d.startswith(b'Origin required'):
    print('>> REJECTED: Origin header missing/incorrect, not an empty stream')
EOF
```

Then reconnect to the internet (`nmcli connection up ltkdt-temp-hs`) and read
`/tmp/csi_check.txt`.

`GET /espectre/v1/csi` (`espectre docs/API.md:312`) opens the only CSI session:
one at a time, closing the connection ends it, motion detection pauses while it
is open, and any sensing/Wi-Fi/OTA change meanwhile returns `409`.

### How to read the result

| Observation | Meaning | Next |
|---|---|---|
| 3a shows `"band":"5g"`, `"channel":36` | The RX really is on the 5 GHz AP | continue |
| 3a shows `"band":"2g"` or `connected:false` | Wrong AP or not associated | back to Check 1 |
| 3b shows `"traffic_generator_mode":"external"`, `"csi_target_pps":100` | Rate matches `CONFIG_CSI_TX_PPS=100` | continue |
| 3b shows a device-generated mode (`ping`, `dns`, `dns_tcp`, `wifi_raw`) | The RX generates its own traffic, so the TX's frames are not the stimulus | `PATCH /sensing` with `{"traffic_generator_mode":"external"}` |
| 3c gives `0 bytes` | No CSI reaching the laptop | check `targets=1` on the TX, then retry |
| 3c gives bytes, 3d shows a repeating 64-byte structure | **CSI is produced and captured** — the pipeline works | proceed to §4 |

---

## 4. Optional: confirm at the TX that traffic is flowing

While 3c runs, the TX stats line should keep reporting:

```text
gen: targets=1 tx=100.0/s (want 100 x targets) err=0 coalesced=0 replies=0.0/s
```

`err=0` with `targets=1` means `sendto()` accepted every packet. It does **not**
prove the RX received them — only a non-empty `/csi` stream does.

---

## 5. Known issues and what is still unverified

| # | Issue | Status |
|---|---|---|
| 1 | **Pacing phase is not clean.** Measured on the 2.4 GHz laptop test: `interval_stdev_ms 1.509`, `max_gap_in_periods 2.58`, `interval_min_ms 0.013`. Right average rate, uneven rhythm. Target is `< 1.5`. | open — measure at the RX before blaming the pacer |
| 2 | **5 GHz CSI quality is unvalidated** in ESPectre (`docs/CSI.md:79`). The AP works; whether the CSI is usable for sensing is unknown. | open |
| 3 | **Client firewall eats markers silently** if the laptop must count them: `ufw` `INPUT policy drop` drops the datagrams while `tcpdump` still shows them. Fix: `sudo ufw allow in on wlan0 to any port 5555 proto udp`. Not needed for the marker-free pipeline. | known |
| 4 | **`rt-wireless-sensing` has not been run against this TX AP.** The `--marker-free` path was read from source (`collection.rs:110-121`, `:186-190`), not executed. | open |
| 5 | Laptop shares the channel. It sends no markers in marker-free mode, but its HTTP pull still occupies airtime on the channel being measured. Keep it otherwise idle. | by design |

---

## 6. Quick reference

```bash
# provision RX (over USB Improv Serial)
cd /home/ltkdt/Development/espectre
ESPECTRE_WIFI_PASSWORD='changeme123' ./espectre provision \
  --chip c5 --frontend native --port /dev/ttyACM0 --ssid csi-tx-ap

# TX serial, without rebooting the chip
cd /home/ltkdt/Development/rtws_ap
idf.py -p /dev/ttyACM0 monitor --no-reset

# laptop joins the TX AP
nmcli connection up csi-tx-ap
ip -4 addr show wlan0 | grep 192.168.4

# CSI probe
curl -s -H "Origin: https://test.espectre.dev" http://192.168.4.2:62587/espectre/v1/wifi; echo
curl -s -H "Origin: https://test.espectre.dev" http://192.168.4.2:62587/espectre/v1/sensing; echo
curl -s --max-time 3 -H "Origin: https://test.espectre.dev" http://192.168.4.2:62587/espectre/v1/csi -o /tmp/csi_probe.bin
ls -l /tmp/csi_probe.bin

# rebuild the TX for 2.4 GHz again (laptop as target) — old config is backed up
# at /tmp/sdkconfig.2g-laptop.bak
```

Related documents: [`PLAN.md`](PLAN.md) (design and open questions),
[`docs_EN/verify.md`](docs_EN/verify.md) (hardware log), [`Memory.md`](Memory.md)
(citations and history).
