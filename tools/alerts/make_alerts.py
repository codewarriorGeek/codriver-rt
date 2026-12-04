#!/usr/bin/env python3
"""Render cabaudio's pre-rendered clips (24 kHz mono 16-bit) in Trevor's voice.

  make_alerts.py OUT [--ptts PATH]

Safety clips start with three fast high beeps, compliance clips with a soft
two-tone chime, so the driver knows the kind of message before the words.
The clips are generated once on the host and loaded into RAM by cabaudio;
nothing on the QNX alert path synthesises speech.
"""
import argparse, array, math, os, subprocess, sys, tempfile, wave

RATE = 24000
CLIPS = {
    # name: (kind, text)
    "fcw": ("safety", "Brake! Vehicle stopping ahead."),
    "hos_30": ("compliance", "Thirty minutes of driving time left."),
    "hos_break": ("compliance", "Your thirty minute break is due now."),
    "assist_restarted": ("plain", "Assistant restarted."),
    "demo_reply": ("plain", "You can drive for five hours and twenty minutes before your next "
                            "required break. The next truck stop with open parking is "
                            "forty two miles ahead, at exit one fifteen."),
}


def tone(freqs, ms, amp):
    n = int(RATE * ms / 1000)
    out = []
    for i in range(n):
        env = min(1.0, i / (0.005 * RATE), (n - i) / (0.01 * RATE))  # 5 ms attack, 10 ms release
        out.append(int(amp * env * sum(math.sin(2 * math.pi * f * i / RATE) for f in freqs) / len(freqs)))
    return out


def silence(ms):
    return [0] * int(RATE * ms / 1000)


def prefix(kind):
    if kind == "safety":
        s = []
        for _ in range(3):
            s += tone([1800, 2400], 70, 14000) + silence(40)
        return s + silence(60)
    if kind == "compliance":
        return tone([880], 150, 9000) + tone([1320], 220, 9000) + silence(120)
    return []


def read24k(path):
    with wave.open(path) as w:
        assert w.getsampwidth() == 2 and w.getnchannels() == 1, path
        rate = w.getframerate()
        s = array.array("h", w.readframes(w.getnframes()))
    if rate != RATE:
        n = int(len(s) * RATE / rate)
        s = array.array("h", (s[min(len(s) - 1, int(i * rate / RATE))] for i in range(n)))
    return list(s)


def trim(s, thr=300, keep_ms=30):
    """Drops the TTS's leading and trailing silence, so the words follow the beeps at once."""
    i = next((k for k, x in enumerate(s) if abs(x) > thr), 0)
    j = len(s) - next((k for k, x in enumerate(reversed(s)) if abs(x) > thr), 0)
    pad = int(RATE * keep_ms / 1000)
    return s[max(0, i - pad):min(len(s), j + pad)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--ptts", default=os.path.expanduser("~/hackathons/tools/tts-venv/bin/ptts"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for name, (kind, text) in CLIPS.items():
        with tempfile.TemporaryDirectory() as td:
            raw = os.path.join(td, "v.wav")
            subprocess.run([a.ptts, "-m", "hf://gradium/phonon-31m-en", "-l", "en", "-q", "q8_0",
                            "-v", "Trevor", "-s", "1", "-o", raw, text],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            voice = trim(read24k(raw))
        pcm = array.array("h", prefix(kind) + voice + silence(150))
        with wave.open(os.path.join(a.out, name + ".wav"), "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(pcm.tobytes())
        print(f"{name:18} {kind:10} {len(pcm) / RATE:5.2f} s  {text}", file=sys.stderr)


if __name__ == "__main__":
    main()
