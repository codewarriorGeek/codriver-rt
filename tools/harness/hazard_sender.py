#!/usr/bin/env python3
"""Sends a stream of forward-collision hazards to vbusd for the latency harness.

  hazard_sender.py SECONDS [--period-ms 60] [--udp 127.0.0.1:47100]

Every period the lead vehicle switches between danger (10 m ahead at 50 km/h
while we do 100 km/h: time to collision 0.7 s) and safe (pulling away), half
a period each, so guardian (run with -r 0) raises one warning per period.
Speed frames go every 10 ms as on a real bus. The J1939 encoding comes from
the drive simulator, so the bytes match what vbusd decodes.
"""
import argparse, os, socket, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "drive-sim"))
import drivesim as ds  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("seconds", type=float)
    ap.add_argument("--period-ms", type=float, default=60)
    ap.add_argument("--udp", default="127.0.0.1:47100")
    a = ap.parse_args()
    host, port = a.udp.rsplit(":", 1)
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    dest = (host, int(port))
    seq, t0 = 0, time.monotonic()
    start_us = int(time.time() * 1e6)
    ccvs = ds.can_id(6, ds.PGN_CCVS1, 0x00)
    acc = ds.can_id(4, ds.PGN_ACC1, 0x2A)
    n_danger = 0
    last_phase = None
    tick = 0
    while True:
        now = time.monotonic() - t0
        if now >= a.seconds:
            break
        phase = int(now * 1000 / (a.period_ms / 2)) % 2  # 0 danger, 1 safe
        t_us = start_us + int(now * 1e6)
        pkts = [ds.packet(ds.PKT_CAN, seq, t_us, cid=ccvs, data=ds.encode(ds.PGN_CCVS1, {"speed_kmh": 100.0}))]
        seq += 1
        if phase != last_phase:
            lead = {"lead_kmh": 50, "lead_m": 10} if phase == 0 else {"lead_kmh": 120, "lead_m": 120}
            pkts.append(ds.packet(ds.PKT_CAN, seq, t_us, cid=acc, data=ds.encode(ds.PGN_ACC1, lead)))
            seq += 1
            n_danger += phase == 0
            last_phase = phase
        for p in pkts:
            sock.sendto(p, dest)
        tick += 1
        delay = t0 + tick * 0.010 - time.monotonic()
        if delay > 0:
            time.sleep(delay)
    print(f"hazard_sender: {n_danger} hazards in {a.seconds:.0f} s, {seq} packets", file=sys.stderr)


if __name__ == "__main__":
    main()
