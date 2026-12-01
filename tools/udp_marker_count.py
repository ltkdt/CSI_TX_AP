#!/usr/bin/env python3
"""Count ESPectre CSI traffic markers arriving over UDP.

This is the first hardware check for csi_tx_ap: it answers "is the TX ESP32-C5
actually sending packets to me, at the rate I configured, with the payload the
RX will accept?" without needing the RX, ESPectre, or any HTTP at all.

Two producer/consumer combinations are worth testing:

  1. TX ESP32-C5  -> this laptop     (proves the generator and the AP path)
  2. TX ESP32-C5  -> RX ESP32-C5     (the real link; run the byte counter on
                                      the RX, or mirror the traffic with a
                                      switch port mirror)

Usage
  python3 tools/udp_marker_count.py --bind 0.0.0.0 --port 5555 --expect-pps 100
  python3 tools/udp_marker_count.py --duration 30 --json out.json

The script binds the ESPectre marker port, so it must run on the machine the TX
targets (CONFIG_CSI_TX_TARGET_MACS) and no other marker listener may hold the
port — ESPectre's own `./espectre collect` and its Home Assistant add-on both
do, and both must be stopped first.

Exit codes: 0 = rate within tolerance, 1 = rate out of tolerance or no traffic,
2 = argument/setup error.
"""

from __future__ import annotations

import argparse
import json
import socket
import statistics
import sys
import time
from dataclasses import dataclass, field

# The only payload an ESPectre device accepts as an external UDP marker:
# "👻".encode("utf-8"). Any other length or content is ignored by the RX even
# though it arrives here, so it is counted separately and never as valid.
TRAFFIC_MARKER = b"\xf0\x9f\x91\xbb"


@dataclass
class MarkerStats:
    """Everything one listening session observed."""

    total: int = 0
    valid: int = 0
    wrong_payload: int = 0
    wrong_port: int = 0
    first_at: float | None = None
    last_at: float | None = None
    intervals_us: list[int] = field(default_factory=list)
    _prev_at: float | None = None

    def record(self, payload: bytes, port: int, now: float, expected_port: int) -> None:
        self.total += 1
        if port != expected_port:
            self.wrong_port += 1
            return
        if payload != TRAFFIC_MARKER:
            self.wrong_payload += 1
            return
        self.valid += 1
        if self.first_at is None:
            self.first_at = now
        if self._prev_at is not None:
            self.intervals_us.append(int((now - self._prev_at) * 1_000_000))
        self._prev_at = now
        self.last_at = now

    @property
    def span_s(self) -> float:
        if self.first_at is None or self.last_at is None:
            return 0.0
        return self.last_at - self.first_at

    def summary(self, expect_pps: float | None, tolerance: float) -> dict:
        span = self.span_s
        # Same formula the collection side uses: frames minus one over the span,
        # because the first marker only opens the measurement window.
        mean_pps = (self.valid - 1) / span if self.valid > 1 and span > 0 else 0.0
        gaps = self.intervals_us
        out = {
            "total_datagrams": self.total,
            "valid_markers": self.valid,
            "wrong_payload": self.wrong_payload,
            "wrong_port": self.wrong_port,
            "span_seconds": round(span, 3),
            "mean_pps": round(mean_pps, 3),
        }
        if gaps:
            gaps_sorted = sorted(gaps)
            p95 = gaps_sorted[min(len(gaps_sorted) - 1, int(len(gaps_sorted) * 0.95))]
            out.update(
                {
                    "interval_mean_ms": round(statistics.fmean(gaps) / 1000, 3),
                    "interval_stdev_ms": round(
                        statistics.pstdev(gaps) / 1000, 3
                    ),
                    "interval_p95_ms": round(p95 / 1000, 3),
                    "interval_max_ms": round(gaps_sorted[-1] / 1000, 3),
                    "interval_min_ms": round(gaps_sorted[0] / 1000, 3),
                    # A fixed-phase generator should hold this well under one
                    # period; a value at or above 1.0 means catch-up bursts.
                    "max_gap_in_periods": (
                        round(gaps_sorted[-1] / 1e6 * expect_pps, 2)
                        if expect_pps
                        else None
                    ),
                }
            )
        if expect_pps:
            out["expected_pps"] = expect_pps
            out["deviation_percent"] = round(
                (mean_pps - expect_pps) / expect_pps * 100, 2
            )
            out["within_tolerance"] = (
                abs(mean_pps - expect_pps) <= expect_pps * tolerance
            )
        return out


def listen(
    bind_addr: str,
    port: int,
    duration: float | None,
    expect_pps: float | None,
    report_every: float,
    stats: MarkerStats,
    log_path: str | None = None,
) -> None:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    try:
        sock.bind((bind_addr, port))
    except OSError as exc:
        raise SystemExit(
            f"error: cannot bind {bind_addr}:{port} ({exc}); "
            "stop any other marker listener (espectre collect, the HA add-on)"
        ) from exc

    # Everything is mirrored to a file and flushed per line: the operator is
    # usually on a link with no internet, so the terminal that ran this may be
    # gone by the time the run ends. The log is the result, not the scrollback.
    log = open(log_path, "a", encoding="utf-8") if log_path else None

    def emit(line: str) -> None:
        print(line, flush=True)
        if log is not None:
            log.write(line + "\n")
            log.flush()

    sock.settimeout(0.2)
    started = time.monotonic()
    next_report = started + report_every
    last_valid = 0
    emit(
        f"listening on udp {bind_addr}:{port}"
        + (f" for {duration:g}s" if duration else " until Ctrl+C")
        + " — waiting for markers"
    )

    try:
        while True:
            now_wall = time.monotonic()
            if duration is not None and now_wall - started >= duration:
                break
            try:
                payload, addr = sock.recvfrom(2048)
            except socket.timeout:
                payload = None
                addr = None
            now = time.monotonic()
            if payload is not None and addr is not None:
                before = stats.wrong_payload
                stats.record(payload, port, now, port)
                if stats.wrong_payload > before and stats.wrong_payload <= 3:
                    emit(
                        f"  note: datagram from {addr[0]} is not the marker "
                        f"(got {payload[:8].hex()}, {len(payload)} B), "
                        "counted separately"
                    )
            if now >= next_report:
                delta = stats.valid - last_valid
                last_valid = stats.valid
                emit(
                    f"  t={now - started:6.1f}s  valid={stats.valid:7d} "
                    f"(+{delta:5d}/{report_every:g}s ≈ {delta / report_every:6.1f}/s)"
                    f"  bad_payload={stats.wrong_payload} bad_port={stats.wrong_port}"
                )
                if stats.total == 0 and now - started >= 15.0:
                    emit(
                        "  hint: no datagram at all — the TX only sends to "
                        "stations holding a lease from its own AP. Check that "
                        "this machine's address starts with 192.168.4."
                    )
                next_report = now + report_every
    except KeyboardInterrupt:
        emit("  stopped by user")
    finally:
        sock.close()
        if log is not None:
            log.close()


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Count ESPectre UDP CSI traffic markers and report the rate.",
        formatter_class=argparse.ArgumentDefaultsHelpFormatter,
    )
    parser.add_argument("--bind", default="0.0.0.0", help="local address to bind")
    parser.add_argument(
        "--port", type=int, default=5555, help="marker port (RX csi_traffic_udp_port)"
    )
    parser.add_argument(
        "--duration", type=float, default=None, help="seconds to listen; default until Ctrl+C"
    )
    parser.add_argument(
        "--expect-pps", type=float, default=None, help="expected rate for the verdict"
    )
    parser.add_argument(
        "--tolerance",
        type=float,
        default=0.05,
        help="allowed relative deviation from --expect-pps (0.05 = ±5%%)",
    )
    parser.add_argument(
        "--report-every", type=float, default=5.0, help="seconds between progress lines"
    )
    parser.add_argument("--json", metavar="PATH", help="write the summary as JSON")
    parser.add_argument(
        "--log",
        metavar="PATH",
        default="marker_count.log",
        help="append the whole run here, flushed per line, so the result "
        "survives losing the terminal (empty string disables)",
    )
    return parser.parse_args(argv)


def verdict_text(stats: MarkerStats, summary: dict) -> str:
    if stats.valid == 0:
        return "FAIL: no valid marker arrived"
    if summary.get("within_tolerance") is None:
        return "no --expect-pps given; rate not judged"
    return "PASS" if summary["within_tolerance"] else "FAIL: rate out of tolerance"


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    if args.port < 1 or args.port > 65535:
        print("error: --port must be in 1..65535", file=sys.stderr)
        return 2
    if args.report_every <= 0:
        print("error: --report-every must be positive", file=sys.stderr)
        return 2
    if args.expect_pps is not None and args.expect_pps <= 0:
        print("error: --expect-pps must be positive", file=sys.stderr)
        return 2

    stats = MarkerStats()
    listen(
        args.bind,
        args.port,
        args.duration,
        args.expect_pps,
        args.report_every,
        stats,
        args.log or None,
    )

    summary = stats.summary(args.expect_pps, args.tolerance)
    print("\nsummary")
    for key, value in summary.items():
        print(f"  {key:22} {value}")
    if args.log:
        with open(args.log, "a", encoding="utf-8") as handle:
            handle.write("\nsummary\n")
            for key, value in summary.items():
                handle.write(f"  {key:22} {value}\n")
            handle.write(f"  verdict                {verdict_text(stats, summary)}\n")
            handle.flush()

    if args.json:
        with open(args.json, "w", encoding="utf-8") as handle:
            json.dump(summary, handle, indent=2)
            handle.write("\n")
        print(f"  written to             {args.json}")

    if args.expect_pps is None:
        return 0 if stats.valid > 0 else 1
    return 0 if summary.get("within_tolerance") else 1


if __name__ == "__main__":
    sys.exit(main())
