#!/usr/bin/env python3
"""Captures the cab display (tools/dashboard) as timed frames for the demo video.

  capture_cab.py OUT_DIR --seconds 90 [--fps 8] [--url http://127.0.0.1:8088]

Writes OUT_DIR/frames/NNNNN.jpg at 2560x2016 (1280x1008 page at 2x) and
OUT_DIR/frames.json with the wall-clock time of each frame, so the frames can
be lined up with drive_and_talk.py's timing.json and recorded audio.
Run with python3 -P (Playwright lives in the user site-packages).
"""
import argparse, json, os, time
from playwright.sync_api import sync_playwright


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, required=True)
    ap.add_argument("--fps", type=float, default=8)
    ap.add_argument("--url", default="http://127.0.0.1:8088")
    a = ap.parse_args()
    fdir = os.path.join(a.out, "frames")
    os.makedirs(fdir, exist_ok=True)
    idx = []
    with sync_playwright() as p:
        b = p.chromium.launch()
        pg = b.new_page(viewport={"width": 1280, "height": 1008}, device_scale_factor=2)
        pg.goto(a.url)
        pg.wait_for_timeout(1500)
        t_end = time.time() + a.seconds
        step = 1.0 / a.fps
        nxt = time.time()
        while time.time() < t_end:
            t = time.time()
            path = os.path.join(fdir, f"{len(idx):05d}.jpg")
            pg.screenshot(path=path, type="jpeg", quality=88)
            idx.append({"t": t, "src": os.path.basename(path)})
            nxt += step
            time.sleep(max(0.0, nxt - time.time()))
        b.close()
    json.dump(idx, open(os.path.join(a.out, "frames.json"), "w"))
    print(f"capture_cab: {len(idx)} frames over {a.seconds:.0f} s")


if __name__ == "__main__":
    main()
