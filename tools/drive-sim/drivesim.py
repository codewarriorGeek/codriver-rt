#!/usr/bin/env python3
"""Drive simulator for CoDriver RT.

Replays a scripted drive as SAE J1939 frames, duty status changes and text
markers, sent over UDP to vbusd on the QNX target (and optionally written to
a candump-style log). The output is deterministic: the same scenario always
gives the same bytes.

  drivesim.py scenarios/money_shot.json --udp 127.0.0.1:47100
  drivesim.py scenarios/money_shot.json --fast --log out.log
  drivesim.py --vectors ../../tests/vectors/j1939.txt

The packet layout and signal scaling must match src/vbus/j1939.h.
"""
import argparse
import json
import math
import socket
import struct
import sys
import time
from datetime import datetime, timezone

PGN_EBC1, PGN_EEC1, PGN_VDC2, PGN_ACC1, PGN_CCVS1 = 61441, 61444, 61449, 65135, 65265
PGN_VDHR, PGN_LFE, PGN_DD = 65217, 65266, 65276
DUTY = {"off_duty": 0, "sleeper": 1, "driving": 2, "on_duty": 3}
PKT_CAN, PKT_DUTY, PKT_MARK = 1, 2, 3

# (pgn, period in ms, priority, source address). Periods follow J1939-71,
# except VDC2 (10 ms there) which is sent every 20 ms to halve the traffic.
SCHEDULE = [
    (PGN_EEC1, 20, 3, 0x00),   # engine
    (PGN_VDC2, 20, 2, 0x0B),   # brakes / stability
    (PGN_CCVS1, 100, 6, 0x00),
    (PGN_EBC1, 100, 6, 0x0B),
    (PGN_ACC1, 100, 4, 0x2A),  # forward radar
    (PGN_LFE, 100, 6, 0x00),   # fuel economy
    (PGN_VDHR, 1000, 6, 0xEE),  # odometer (tachograph)
    (PGN_DD, 1000, 6, 0x17),   # instrument cluster: fuel level
]


def can_id(prio, pgn, sa):
    return ((prio & 7) << 26) | ((pgn & 0x3FFFF) << 8) | sa


def _raw(v, res, offset, mx):
    r = math.floor((v - offset) / res + 0.5)
    return max(0, min(mx, int(r)))


def encode(pgn, sig):
    """Returns 8 data bytes for one PGN. Missing signals are 'not available'."""
    d = bytearray(b"\xff" * 8)
    if pgn == PGN_CCVS1 and sig.get("speed_kmh") is not None:
        d[1:3] = struct.pack("<H", _raw(sig["speed_kmh"], 1 / 256, 0, 0xFAFF))
    elif pgn == PGN_EEC1 and sig.get("engine_rpm") is not None:
        d[3:5] = struct.pack("<H", _raw(sig["engine_rpm"], 0.125, 0, 0xFAFF))
    elif pgn == PGN_EBC1 and sig.get("brake_pct") is not None:
        d[1] = _raw(sig["brake_pct"], 0.4, 0, 250)
    elif pgn == PGN_ACC1:
        if sig.get("lead_kmh") is not None:
            d[0] = _raw(sig["lead_kmh"], 1, 0, 250)
        if sig.get("lead_m") is not None:
            d[1] = _raw(sig["lead_m"], 1, 0, 250)
    elif pgn == PGN_VDC2 and sig.get("accel_mps2") is not None:
        d[7] = _raw(sig["accel_mps2"], 0.1, -12.5, 250)
    elif pgn == PGN_VDHR and sig.get("distance_km") is not None:
        d[0:4] = struct.pack("<I", _raw(sig["distance_km"], 0.005, 0, 0xFAFFFFFF))
    elif pgn == PGN_LFE and sig.get("econ_kmpl") is not None:
        d[4:6] = struct.pack("<H", _raw(sig["econ_kmpl"], 1 / 512, 0, 0xFAFF))
    elif pgn == PGN_DD and sig.get("fuel_pct") is not None:
        d[1] = _raw(sig["fuel_pct"], 0.4, 0, 250)
    return bytes(d)


def packet(ptype, seq, t_us, *, cid=0, data=b"", duty=0, text=""):
    head = struct.pack("<2sBBIq", b"VB", 1, ptype, seq & 0xFFFFFFFF, t_us)
    if ptype == PKT_CAN:
        return head + struct.pack("<IB3x", cid & 0x1FFFFFFF, len(data)) + data.ljust(8, b"\0")
    if ptype == PKT_DUTY:
        return head + bytes([duty]) + bytes(7)
    raw = text.encode("utf-8")[:255]
    return head + bytes([len(raw)]) + raw


def interp(keyframes, t, key):
    """Linear interpolation of one channel; None means 'not available'."""
    pts = [(k["t"], k[key]) for k in keyframes if key in k]
    if not pts:
        return None
    if t <= pts[0][0]:
        return pts[0][1]
    for (t0, v0), (t1, v1) in zip(pts, pts[1:]):
        if t0 <= t <= t1:
            if v0 is None or v1 is None:
                return v0 if t < t1 else v1
            return v0 + (v1 - v0) * (t - t0) / (t1 - t0) if t1 > t0 else v1
    return pts[-1][1]


def signals(sc, t, dist_km=None):
    """Vehicle signals at scenario time t. dist_km is the distance driven
    since t=0 (generate() integrates it); the odometer adds it to the
    scenario's starting reading."""
    kf = sc["keyframes"]
    veh = sc.get("vehicle", {})
    v = interp(kf, t, "speed_kmh") or 0.0
    dt = 0.1
    v_prev = interp(kf, max(0.0, t - dt), "speed_kmh") or 0.0
    accel = (v - v_prev) / 3.6 / dt if t >= dt else 0.0
    return {
        "speed_kmh": v,
        "engine_rpm": 650.0 if v < 1 else min(1800.0, 650.0 + 7.5 * v),
        "brake_pct": interp(kf, t, "brake_pct") or 0.0,
        "lead_kmh": interp(kf, t, "lead_kmh"),
        "lead_m": interp(kf, t, "lead_m"),
        "accel_mps2": accel,
        "distance_km": (veh["odometer_km"] + (dist_km or 0.0)) if "odometer_km" in veh else None,
        "econ_kmpl": veh.get("econ_kmpl"),
        "fuel_pct": (veh["fuel_pct"] - veh.get("fuel_pct_per_km", 0.0) * (dist_km or 0.0))
        if "fuel_pct" in veh else None,
    }


def parse_utc(s):
    return int(datetime.strptime(s, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc).timestamp())


def generate(sc):
    """Yields (t_us, packet_bytes, log_line) in time order."""
    start = parse_utc(sc["start_utc"]) * 1_000_000
    seq = 0

    # Duty history before the drive starts, in time order.
    for h in sorted(sc.get("history", []), key=lambda h: -h["ago_h"]):
        t_us = start - int(round(h["ago_h"] * 3600)) * 1_000_000
        yield t_us, packet(PKT_DUTY, seq, t_us, duty=DUTY[h["duty"]]), f"# DUTY {h['duty']}"
        seq += 1

    events = sorted(sc.get("events", []), key=lambda e: e["t"])
    end_ms = int(sc["duration"] * 1000)
    ei = 0
    dist = 0.0
    for ms in range(0, end_ms + 1, 10):
        t = ms / 1000.0
        t_us = start + ms * 1000
        if ms:
            dist += (interp(sc["keyframes"], t, "speed_kmh") or 0.0) * 0.01 / 3600
        while ei < len(events) and events[ei]["t"] * 1000 <= ms:
            e = events[ei]
            if "duty" in e:
                yield t_us, packet(PKT_DUTY, seq, t_us, duty=DUTY[e["duty"]]), f"# DUTY {e['duty']}"
            else:
                yield t_us, packet(PKT_MARK, seq, t_us, text=e["mark"]), f"# MARK {e['mark']}"
            seq += 1
            ei += 1
        sig = None
        for pgn, period, prio, sa in SCHEDULE:
            if ms % period:
                continue
            sig = sig or signals(sc, t, dist)
            cid = can_id(prio, pgn, sa)
            data = encode(pgn, sig)
            yield t_us, packet(PKT_CAN, seq, t_us, cid=cid, data=data), f"can0 {cid:08X}#{data.hex().upper()}"
            seq += 1


def write_vectors(path):
    cases = [
        (PGN_CCVS1, 6, 0x00, {"speed_kmh": 96.5}),
        (PGN_CCVS1, 6, 0x00, {"speed_kmh": 0.0}),
        (PGN_EEC1, 3, 0x00, {"engine_rpm": 1387.5}),
        (PGN_EBC1, 6, 0x0B, {"brake_pct": 62.4}),
        (PGN_ACC1, 4, 0x2A, {"lead_kmh": 41, "lead_m": 17}),
        (PGN_ACC1, 4, 0x2A, {"lead_kmh": None, "lead_m": None}),
        (PGN_VDC2, 2, 0x0B, {"accel_mps2": -6.2}),
        (PGN_VDC2, 2, 0x0B, {"accel_mps2": 0.4}),
        (PGN_VDHR, 6, 0xEE, {"distance_km": 412873.215}),
        (PGN_LFE, 6, 0x00, {"econ_kmpl": 2.65}),
        (PGN_DD, 6, 0x17, {"fuel_pct": 58.4}),
    ]
    lines = ["# Generated by tools/drive-sim/drivesim.py --vectors. Do not edit.",
             "# CAN <id> <data> <field=value ...>  (absent field = not available)",
             "# PKT <hex>  (a full UDP packet: CAN type, seq 7, t_us 1764597600123456)"]
    for pgn, prio, sa, sig in cases:
        cid = can_id(prio, pgn, sa)
        fields = " ".join(f"{k}={v}" for k, v in sig.items() if v is not None)
        lines.append(f"CAN {cid:08X} {encode(pgn, sig).hex().upper()} {fields}".rstrip())
    p = packet(PKT_CAN, 7, 1764597600123456, cid=can_id(6, PGN_CCVS1, 0), data=encode(PGN_CCVS1, {"speed_kmh": 96.5}))
    lines.append(f"PKT {p.hex().upper()}")
    with open(path, "w") as f:
        f.write("\n".join(lines) + "\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scenario", nargs="?")
    ap.add_argument("--udp", help="HOST:PORT of vbusd")
    ap.add_argument("--log", help="write a candump-style log")
    ap.add_argument("--fast", action="store_true", help="no real-time pacing")
    ap.add_argument("--rate", type=float, default=1.0, help="time scale (2 = twice as fast)")
    ap.add_argument("--vectors", help="write the shared test vectors and exit")
    a = ap.parse_args()

    if a.vectors:
        write_vectors(a.vectors)
        return 0
    if not a.scenario:
        ap.error("a scenario file is required")
    with open(a.scenario) as f:
        sc = json.load(f)

    sock, dest = None, None
    if a.udp:
        host, port = a.udp.rsplit(":", 1)
        dest = (host, int(port))
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    log = open(a.log, "w") if a.log else None

    start_us = parse_utc(sc["start_utc"]) * 1_000_000
    wall0 = time.monotonic()
    n = 0
    for t_us, pkt, line in generate(sc):
        if not a.fast and t_us >= start_us:
            due = wall0 + (t_us - start_us) / 1e6 / a.rate
            delay = due - time.monotonic()
            if delay > 0:
                time.sleep(delay)
        if sock:
            sock.sendto(pkt, dest)
        if log:
            log.write(f"({t_us / 1e6:.6f}) {line}\n")
        if line.startswith("# MARK"):
            print(f"t={(t_us - start_us) / 1e6:7.2f}s {line[2:]}", file=sys.stderr)
        n += 1
    if log:
        log.close()
    print(f"{sc['name']}: {n} packets", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
