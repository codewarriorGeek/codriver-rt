#!/usr/bin/env python3
"""Builds src/data.json and public/ for the CoDriver RT video from spec.json.

  python3 prep.py [--run RUN_DIR] [--no-tts]

spec.json lists scenes in order. Narration lines are rendered with Phonon
(Trevor), cached by text; scene length follows the narration (words-timed),
or the live-run windows. A "live" scene names windows of the recorded run
(seconds on the run clock: 0 = drive start), and captions/badges on that clock.
"""
import argparse, hashlib, json, os, shutil, subprocess, wave

FPS, LEAD, GAP, TAIL = 30, 0.4, 0.35, 0.8
VOICE = os.environ.get("VOICE", "Trevor")   # narrator voice
PTTS = os.environ.get("PTTS", "ptts")   # Phonon text to speech
HERE = os.path.dirname(os.path.abspath(__file__))
PUB = os.path.join(HERE, "public")
CACHE = os.path.join(HERE, "tts_cache")


def dur(p):
    with wave.open(p) as w:
        return w.getnframes() / w.getframerate()


def tts(text):
    os.makedirs(CACHE, exist_ok=True)
    key = hashlib.sha1(f"{VOICE}|{text}".encode()).hexdigest()[:12]
    p = os.path.join(CACHE, key + ".wav")
    if not os.path.exists(p):
        subprocess.run([PTTS, "-m", "hf://gradium/phonon-31m-en", "-l", "en", "-q", "q8_0", "-v", VOICE,
                        "-s", "1", "-o", p, text], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return p


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--run")
    a = ap.parse_args()
    spec = json.load(open(os.path.join(HERE, "spec.json")))
    for d in ("audio", "img", "frames", "run"):
        shutil.rmtree(os.path.join(PUB, d), ignore_errors=True)
        os.makedirs(os.path.join(PUB, d))
    run = a.run
    if run:
        frames = json.load(open(os.path.join(run, "frames.json")))
        t0 = json.load(open(os.path.join(run, "timing.json")))
        drive0, rec0 = t0["drive_and_mic_start"], t0["rec_start"]
        # speaker.wav sample 0 on the run clock: playout starts 1 s before the drive (check against the FCW beep)
        spk_offset = t0.get("speaker_offset", rec0 - drive0)
        shutil.copy(os.path.join(run, "speaker.wav"), os.path.join(PUB, "run", "speaker.wav"))
        shutil.copy(os.path.join(run, "driver_track.wav"), os.path.join(PUB, "run", "driver.wav"))
    scenes = []
    for sc in spec["scenes"]:
        name, out = sc["name"], {"name": sc["name"], "kind": sc["kind"]}
        for k in ("big", "title", "sub", "source"):
            if k in sc:
                out[k] = sc[k]
        if "image" in sc:
            rel = "img/" + os.path.basename(sc["image"])
            shutil.copy(os.path.join(HERE, os.path.expanduser(sc["image"])), os.path.join(PUB, rel))
            out["image"] = rel
        lines, t = [], LEAD
        for i, item in enumerate(sc.get("lines", [])):
            text, at = (item, None) if isinstance(item, str) else (item["text"], item.get("at"))
            if at is not None:
                t = at
            p = tts(text["say"] if isinstance(text, dict) else text)
            rel = f"audio/{name}_{i}.wav"
            shutil.copy(p, os.path.join(PUB, rel))
            d = dur(p)
            shown = text["show"] if isinstance(text, dict) else text
            lines.append({"text": shown, "src": rel, "from": round(t * FPS), "dur": round(d * FPS)})
            t += d + GAP
        length = t - GAP + TAIL if lines else 0
        if sc["kind"] == "live":
            w0, w1 = sc["window"]
            length = max(length, w1 - w0)
            fr = []
            for i, x in enumerate(frames):
                rt = x["t"] - drive0
                if w0 - 0.5 <= rt <= w1:
                    rel = f"frames/{x['src']}"
                    if not os.path.exists(os.path.join(PUB, rel)):
                        shutil.copy(os.path.join(run, "frames", x["src"]), os.path.join(PUB, rel))
                    fr.append({"src": rel, "at": max(0, round((rt - w0) * FPS))})
            out["frames"] = fr
            n = round((w1 - w0) * FPS)
            for k in ("note", "intro"):
                if sc.get(k):
                    out[k] = sc[k]
            amb = [{"src": "run/driver.wav", "from": 0, "startFrom": round(w0 * FPS), "dur": n,
                    "volume": sc["ambience"]}] if sc.get("ambience") else []
            out["clips"] = amb if sc.get("mute") else [{"src": "run/driver.wav", "from": 0, "startFrom": round(w0 * FPS),
                             "dur": min(n, round((sc.get("driver_until", w1) - w0) * FPS)), "volume": 0.9},
                            {"src": "run/speaker.wav", "from": 0, "startFrom": max(0, round((w0 - spk_offset) * FPS)), "dur": n}]
            out["caps"] = [{"who": c[1], "text": c[2], "from": round((c[0] - w0) * FPS), "dur": 0}
                           for c in sc.get("caps", []) if w0 - 0.01 <= c[0] < w1]
            out["badges"] = [{"who": b[1], "text": b[2], "from": round((b[0] - w0) * FPS), "dur": round(b[3] * FPS)}
                             for b in sc.get("badges", []) if w0 - 0.01 <= b[0] < w1]
        if "hold" in sc:
            length = max(length, sc["hold"])
        out["duration"] = round(length * FPS)
        out["lines"] = lines
        scenes.append(out)
        print(f"{name:14} {length:6.1f}s  lines {len(lines)}")
    json.dump({"fps": FPS, "scenes": scenes}, open(os.path.join(HERE, "src", "data.json"), "w"), indent=1)
    print("total", round(sum(s["duration"] for s in scenes) / FPS, 1), "s")


if __name__ == "__main__":
    main()
