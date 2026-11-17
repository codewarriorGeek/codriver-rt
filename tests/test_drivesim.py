#!/usr/bin/env python3
"""Checks for the drive simulator (no third-party packages)."""
import json
import os
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools", "drive-sim"))
import drivesim as ds  # noqa: E402

SCEN = os.path.join(ROOT, "tools", "drive-sim", "scenarios")
failures = 0


def check(cond, msg):
    global failures
    if not cond:
        print("  FAIL", msg)
        failures += 1


def load(name):
    with open(os.path.join(SCEN, name)) as f:
        return json.load(f)


def test_vectors_up_to_date():
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, "v.txt")
        ds.write_vectors(p)
        with open(p) as a, open(os.path.join(ROOT, "tests", "vectors", "j1939.txt")) as b:
            check(a.read() == b.read(), "tests/vectors/j1939.txt is stale; rerun drivesim.py --vectors")


def test_deterministic():
    sc = load("money_shot.json")
    a = [p for _, p, _ in ds.generate(sc)]
    b = [p for _, p, _ in ds.generate(sc)]
    check(a == b, "two runs differ")
    seqs = [struct.unpack_from("<I", p, 4)[0] for p in a]
    check(seqs == list(range(len(a))), "sequence numbers are not 0..n-1")


def test_time_order_and_rates():
    sc = load("money_shot.json")
    times, eec1 = [], 0
    for t_us, p, line in ds.generate(sc):
        times.append(t_us)
        if " 0CF00400#" in line:
            eec1 += 1
    check(times == sorted(times), "packets are not in time order")
    check(eec1 == sc["duration"] * 50 + 1, f"EEC1 every 20 ms: got {eec1}")


def test_hazard_visible_in_radar():
    """The money shot must show a closing lead vehicle with a short time to collision."""
    sc = load("money_shot.json")
    min_ttc = None
    for t in [x / 10 for x in range(330, 400)]:
        s = ds.signals(sc, t)
        closing = (s["speed_kmh"] - s["lead_kmh"]) / 3.6
        if closing > 0:
            ttc = s["lead_m"] / closing
            min_ttc = ttc if min_ttc is None else min(min_ttc, ttc)
    check(min_ttc is not None and min_ttc < 2.5, f"min TTC {min_ttc}")
    calm = ds.signals(sc, 10)
    check(calm["lead_kmh"] >= calm["speed_kmh"] - 5, "hazard before t=34")


def test_history_before_start():
    sc = load("break_due.json")
    start = ds.parse_utc(sc["start_utc"]) * 1_000_000
    duty = [(t, p[16]) for t, p, _ in ds.generate(sc) if p[3] == ds.PKT_DUTY]
    check(duty[0] == (start - int(8.25 * 3600) * 1_000_000, ds.DUTY["on_duty"]), f"first duty {duty[0]}")
    check(duty[1][1] == ds.DUTY["driving"] and duty[1][0] < start, "driving starts before the drive")
    check(duty[-1][1] == ds.DUTY["off_duty"], "ends off duty")


def test_mark_packet():
    p = ds.packet(ds.PKT_MARK, 3, 5, text="héllo")
    check(p[16] == len("héllo".encode()) and len(p) == 17 + p[16], "mark length")


tests = [v for k, v in sorted(globals().items()) if k.startswith("test_")]
for t in tests:
    before = failures
    t()
    print(("ok  " if failures == before else "FAIL"), t.__name__[5:].replace("_", " "))
print(f"{len(tests)} tests, {failures} failed checks")
sys.exit(failures != 0)
