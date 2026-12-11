#!/usr/bin/env python3
"""Drive a scenario and speak to the cab at set times, recording the cab speaker.

  drive_and_talk.py SCENARIO.json OUT_DIR [--line T "TEXT"]... [--voice Trevor] [--tail 15]

The driver's lines are rendered with Phonon on the host (cached in OUT_DIR),
placed on one track at their scenario times, and streamed in real time to
voiced through micbridge, while drivesim replays the scenario to vbusd and
playout records everything the cab speaker plays to OUT_DIR/speaker.wav.
Without --line, the scenario's "say:" markers are used.
"""
import argparse, array, hashlib, json, os, subprocess, sys, time, wave

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "micbridge"))
from micbridge import RATE, load_16k  # noqa: E402


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("scenario")
    ap.add_argument("out")
    ap.add_argument("--line", nargs=2, action="append", metavar=("T", "TEXT"))
    ap.add_argument("--clip", nargs=2, action="append", metavar=("T", "WAV"),
                    help="also place a recorded clip (e.g. a Spanish request) at time T")
    ap.add_argument("--noise", help="16 kHz mono WAV of cab noise mixed under the whole driver track (looped)")
    ap.add_argument("--snr", type=float, default=5.0,
                    help="speech-to-noise ratio in dB (broadband, speech power over its active frames)")
    ap.add_argument("--voice", default="Trevor")
    ap.add_argument("--tail", type=float, default=15.0, help="seconds to keep recording after the drive")
    ap.add_argument("--ptts", default=os.path.expanduser("~/hackathons/tools/tts-venv/bin/ptts"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    sc = json.load(open(a.scenario))
    lines = [(float(t), x) for t, x in (a.line or [])] if (a.line or a.clip) else [
        (e["t"], e["mark"][5:]) for e in sc.get("events", []) if e.get("mark", "").startswith("say: ")]

    dur = sc["duration"] + a.tail
    track = array.array("h", bytes(2 * int(dur * RATE)))
    plan = []
    for t, text in lines:
        key = hashlib.sha1(f"{a.voice}|{text}".encode()).hexdigest()[:10]
        p = os.path.join(a.out, f"say_{key}.wav")
        if not os.path.exists(p):
            subprocess.run([a.ptts, "-m", "hf://gradium/phonon-31m-en", "-l", "en", "-q", "q8_0", "-v", a.voice,
                            "-s", "1", "-o", p, text], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        s = load_16k(p)
        i = int(t * RATE)
        track[i:i + len(s)] = s[:max(0, len(track) - i)]
        plan.append({"t": t, "said": text, "seconds": round(len(s) / RATE, 2)})
    for t, p in (a.clip or []):
        s = load_16k(p)
        i = int(float(t) * RATE)
        track[i:i + len(s)] = s[:max(0, len(track) - i)]
        plan.append({"t": float(t), "said": os.path.basename(p), "seconds": round(len(s) / RATE, 2)})
    if a.noise:
        nz = load_16k(a.noise)
        sp = [x for x in track if x]                       # speech samples only
        p_s = sum(x * x for x in sp) / max(1, len(sp))
        p_n = sum(x * x for x in nz) / max(1, len(nz))
        g = (p_s / p_n / 10 ** (a.snr / 10)) ** 0.5 if p_n else 0.0
        for i in range(len(track)):
            v = track[i] + g * nz[i % len(nz)]
            track[i] = int(max(-32768, min(32767, v)))
        plan.append({"noise": os.path.basename(a.noise), "snr_db": a.snr})
    mic = os.path.join(a.out, "driver_track.wav")
    with wave.open(mic, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(track.tobytes())
    json.dump(plan, open(os.path.join(a.out, "plan.json"), "w"), indent=1)

    py = sys.executable
    timing = {"rec_start": time.time()}
    rec = subprocess.Popen([py, os.path.join(ROOT, "tools/playout/playout.py"), "--save",
                            os.path.join(a.out, "speaker.wav"), "--seconds", str(dur)], stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    sim = subprocess.Popen([py, os.path.join(ROOT, "tools/drive-sim/drivesim.py"), a.scenario,
                            "--udp", "127.0.0.1:47100"], stderr=subprocess.DEVNULL)
    talk = subprocess.Popen([py, os.path.join(ROOT, "tools/micbridge/micbridge.py"), mic, "--gap", "0"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    t0 = time.time()
    timing["drive_and_mic_start"] = t0     # wall clock: scenario t=0 and driver_track.wav sample 0
    json.dump(timing, open(os.path.join(a.out, "timing.json"), "w"), indent=1)
    for p in (sim, talk, rec):
        p.wait()
    print(f"drive_and_talk: {len(plan)} lines over {dur:.0f} s in {time.time() - t0:.0f} s -> {a.out}", file=sys.stderr)


if __name__ == "__main__":
    main()
