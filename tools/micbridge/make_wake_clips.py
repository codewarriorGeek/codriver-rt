#!/usr/bin/env python3
"""Render the wake-word test clips (16 kHz mono): wake phrases in 4 voices, clean + noisy, plus confusers."""
import array, json, math, os, random, subprocess, sys, wave
sys.path.insert(0, os.path.expanduser("~/hackathons/qnx/codriver-rt/tools/micbridge"))
from micbridge import RATE, load_16k
OUT = sys.argv[1]
PTTS = os.path.expanduser("~/hackathons/tools/tts-venv/bin/ptts")
WAKE = ["Hey Loomy, how many hours can I still drive today?",
        "Hey Loomy.",
        "Okay Loomy, where can I park tonight?"]
CONF = ["Hey Louie, over here.", "This cab is really roomy.", "Hey you, me first.", "Hey, look at me."]
VOICES = ["Trevor", "Alfie", "Hugh", "Hadley"]

def save(p, s):
    with wave.open(p, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE); w.writeframes(s.tobytes())

def noisy(s, db=-10, seed=3):
    rms = math.sqrt(sum(x * x for x in s) / len(s)); rnd = random.Random(seed); b = 0.0; n = []
    for _ in s:
        b = 0.995 * b + rnd.gauss(0, 1); n.append(b)
    nr = math.sqrt(sum(x * x for x in n) / len(n)); k = rms * 10 ** (db / 20) / nr
    return array.array("h", (max(-32768, min(32767, int(x + k * y))) for x, y in zip(s, n)))

items = []
def render(text, voice, tag):
    raw = os.path.join(OUT, f"{tag}_raw.wav")
    subprocess.run([PTTS, "-m", "hf://gradium/phonon-31m-en", "-l", "en", "-q", "q8_0", "-v", voice,
                    "-s", "1", "-o", raw, text], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    pad = array.array("h", bytes(2 * int(0.3 * RATE)))
    s = pad + load_16k(raw) + pad
    os.remove(raw)
    for kind, data in (("clean", s), ("noisy", noisy(s))):
        f = f"{tag}_{kind}.wav"; save(os.path.join(OUT, f), data)
        items.append({"file": f, "said": text, "voice": voice, "kind": kind, "wake": tag.startswith("w")})

for vi, v in enumerate(VOICES):
    for pi, t in enumerate(WAKE):
        render(t, v, f"w{pi}{v}")
for ci, t in enumerate(CONF):
    render(t, "Trevor", f"c{ci}")
json.dump(items, open(os.path.join(OUT, "items.json"), "w"), indent=1)
print(len(items), "clips")
