#!/usr/bin/env python3
"""Writes SECONDS of truck-interior noise (Vehicle Interior Sound Dataset, class 6,
CC BY 4.0) as a 16 kHz mono WAV, joined the same way as the cab-noise test.

  truck_bed.py VISC_TRUCK_DIR OUT.wav [--seconds 130]
"""
import argparse, os, sys, wave
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_noise_streams import truck_bed, RATE  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("visc"); ap.add_argument("out"); ap.add_argument("--seconds", type=float, default=130)
a = ap.parse_args()
bed = truck_bed(a.visc)[: int(a.seconds * RATE)]
pcm = (np.clip(bed / max(1e-9, np.abs(bed).max()) * 0.9, -1, 1) * 32767).astype(np.int16)
with wave.open(a.out, "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm.tobytes())
print(f"truck_bed: {len(pcm) / RATE:.0f} s -> {a.out}")
