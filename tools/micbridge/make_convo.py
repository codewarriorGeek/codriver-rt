#!/usr/bin/env python3
"""Render the voiced test conversation in Trevor's voice (Phonon, on the host).

Writes OUT/convo_clean.wav and OUT/convo_noisy.wav (16 kHz mono) and
OUT/expected.json. The noisy version carries brown noise, as cab road noise,
through the whole track, the pauses included, at about 10 dB below the speech.

  make_convo.py OUT [--ptts PATH]

The script lists what voiced must do with each line: answer a request,
arm on a bare wake word and take the next line as the request, or ignore
cab talk, including a line that only mentions Loomy.
"""
import argparse
import array
import json
import math
import os
import random
import subprocess
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from micbridge import RATE, load_16k  # noqa: E402

LINES = [
    ("Loomy, how many hours can I still drive today?", "command",
     "how many hours can I still drive today?"),
    ("Looks like the rain is finally clearing up out here.", "ignored", None),
    ("Loomy.", "wake", None),
    ("Where is the next truck stop with open parking?", "command",
     "Where is the next truck stop with open parking?"),
    ("What is my fuel range right now, Loomy?", "command",
     "What is my fuel range right now?"),
    ("I told Loomy about that driver who keeps changing lanes.", "ignored", None),
    ("Hey Loomy, is it going to rain tonight?", "command",
     "is it going to rain tonight?"),
]
GAP = 1.6  # seconds between lines


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--ptts", default=os.path.expanduser("~/hackathons/tools/tts-venv/bin/ptts"))
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)

    track = array.array("h", bytes(2 * int(0.8 * RATE)))
    spans = []
    for i, (text, _, _) in enumerate(LINES):
        p = os.path.join(a.out, f"line{i + 1}.wav")
        if not os.path.exists(p):
            subprocess.run([a.ptts, "-m", "hf://gradium/phonon-31m-en", "-l", "en", "-q", "q8_0",
                            "-v", "Trevor", "-s", str(i + 1), "-o", p, text],
                           check=True, stdout=subprocess.DEVNULL)
        s = load_16k(p)
        if i:
            track.extend(array.array("h", bytes(2 * int(GAP * RATE))))
        spans.append((len(track) / RATE, (len(track) + len(s)) / RATE))
        track.extend(s)
    track.extend(array.array("h", bytes(2 * int(1.5 * RATE))))

    def write(name, samples):
        with wave.open(os.path.join(a.out, name), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(RATE)
            w.writeframes(samples.tobytes())

    write("convo_clean.wav", track)

    # brown noise (integrated white noise, leaky), scaled to speech RMS - 10 dB
    speech = [x for (t0, t1) in spans for x in track[int(t0 * RATE):int(t1 * RATE)]]
    s_rms = math.sqrt(sum(x * x for x in speech) / len(speech))
    rnd = random.Random(7)
    b, noise = 0.0, []
    for _ in range(len(track)):
        b = 0.995 * b + rnd.gauss(0, 1)
        noise.append(b)
    n_rms = math.sqrt(sum(x * x for x in noise) / len(noise))
    k = s_rms * 10 ** (-10 / 20) / n_rms
    noisy = array.array("h", (max(-32768, min(32767, int(x + k * n)))
                              for x, n in zip(track, noise)))
    write("convo_noisy.wav", noisy)

    exp = [{"line": i + 1, "said": t, "expect": e, "request": r,
            "start_s": round(spans[i][0], 2), "end_s": round(spans[i][1], 2)}
           for i, (t, e, r) in enumerate(LINES)]
    with open(os.path.join(a.out, "expected.json"), "w") as f:
        json.dump(exp, f, indent=1)
    print(f"make_convo: {len(track) / RATE:.1f} s, {len(LINES)} lines, speech RMS {s_rms:.0f}, "
          f"noise at -10 dB -> {a.out}", file=sys.stderr)


if __name__ == "__main__":
    main()
