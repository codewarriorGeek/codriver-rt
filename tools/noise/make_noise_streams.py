#!/usr/bin/env python3
"""Build cab-noise test streams for voiced: continuous vehicle noise with the
wake-word and Spanish requests spoken into it, one per 8 s slot, at a set
speech-to-noise ratio (SNR), plus noise-only slots that must not wake Loomy.

  make_noise_streams.py OUT --truck VISC_DIR --bus TBUS_ch01.wav \
      --name ~/qnx/clips/name --spanish ~/qnx/clips/spanish [--snr 10 5 0]

Noise (not in this repo; see docs/G11-cab-noise.md for sources and licences):
  truck: Vehicle Interior Sound Dataset (Akbal, Tuncer, Dogan), class 6
         "truck", 900 clips joined in order with 50 ms crossfades
  bus:   DEMAND TBUS, channel 1 (public transit bus interior)

SNR is the speech power over its active frames against the noise power, so
0 dB means the voice is as loud as the cab. Writes OUT/<noise>_<snr>dB.wav
(16 kHz mono) and OUT/<noise>_<snr>dB.json (the slots: when, what was said,
whether it should wake, which tool should answer).

Needs numpy and ffmpeg.
"""
import argparse, glob, json, os, random, re, subprocess, wave
import numpy as np

RATE = 16000
SLOT_S = 8.0
LEAD_S = 1.0          # speech starts this far into its slot
CROSSFADE = int(0.05 * RATE)

TOOLS = [  # (pattern in what was said, expected tool)
    (r"park|estacionar|parada", "parking"),
    (r"break|drive|horas|descanso|manejar", "hos"),
    (r"fuel|combustible", "fuel"),
    (r"velocidad|speed", "vehicle"),
]


def ffmpeg_16k(path):
    out = subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-ac", "1", "-ar", str(RATE),
                          "-f", "f32le", "-"], check=True, capture_output=True).stdout
    return np.frombuffer(out, dtype=np.float32).copy()


def join(clips):
    out = clips[0]
    ramp = np.linspace(0, 1, CROSSFADE, dtype=np.float32)
    for c in clips[1:]:
        if len(c) <= CROSSFADE or len(out) <= CROSSFADE:
            out = np.concatenate([out, c])
            continue
        mid = out[-CROSSFADE:] * (1 - ramp) + c[:CROSSFADE] * ramp
        out = np.concatenate([out[:-CROSSFADE], mid, c[CROSSFADE:]])
    return out


def truck_bed(d):
    num = lambda p: int(re.search(r"\((\d+)\)", os.path.basename(p)).group(1))
    files = sorted(glob.glob(os.path.join(d, "*.wav")), key=num)
    return join([ffmpeg_16k(f) for f in files])


def active_power(s):
    """Mean power over 20 ms frames within 35 dB of the loudest frame."""
    f = 320
    fr = s[: len(s) // f * f].reshape(-1, f)
    p = (fr.astype(np.float64) ** 2).mean(axis=1)
    return p[p > p.max() * 10 ** (-35 / 10)].mean()


def a_weight(s):
    """The signal filtered by the A-weighting curve (IEC 61672), so power
    measured on it is in dB(A), as cab noise is quoted. Vehicle noise is
    mostly below 300 Hz, which A-weighting (and the ear) largely discounts."""
    f = np.fft.rfftfreq(len(s), 1 / RATE)
    f2 = f ** 2
    ra = (12194 ** 2 * f2 ** 2) / ((f2 + 20.6 ** 2) * np.sqrt((f2 + 107.7 ** 2) * (f2 + 737.9 ** 2))
                                    * (f2 + 12194 ** 2))
    ra *= 10 ** (2.0 / 20)
    return np.fft.irfft(np.fft.rfft(s) * ra, n=len(s))


def tool_for(said):
    for pat, tool in TOOLS:
        if re.search(pat, said, re.I):
            return tool
    return None


def utterances(name_dir, es_dir):
    items = json.load(open(os.path.join(name_dir, "items.json")))
    u = [{"file": os.path.join(name_dir, i["file"]), "said": i["said"], "voice": i["voice"],
          "lang": "en", "wake": i["wake"]} for i in items if i["kind"] == "clean"]
    lines = [l.strip() for l in open(os.path.join(es_dir, "lines.txt")) if l.strip()]
    for k, said in enumerate(lines):
        u.append({"file": os.path.join(es_dir, f"es{k + 1}.wav"), "said": said, "voice": "em_alex",
                  "lang": "es", "wake": True})
    for x in u:
        x["tool"] = tool_for(x["said"]) if x["wake"] else None
        if x["said"].strip(" .?!").lower() in ("loomy", "lumi"):
            x["tool"] = None          # the name alone: a wake with no request
    return u


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("--truck", required=True)
    ap.add_argument("--bus", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--spanish", required=True)
    ap.add_argument("--snr", type=float, nargs="+", default=[10, 5, 0])
    ap.add_argument("--noise-only", type=int, default=6)
    ap.add_argument("--aweight", action="store_true", help="set the SNR in dB(A), not broadband")
    ap.add_argument("--only", nargs="+", default=["truck", "bus"], help="noise beds to use")
    a = ap.parse_args()
    W = a_weight if a.aweight else (lambda s: s)
    unit = "dBA" if a.aweight else "dB"
    os.makedirs(a.out, exist_ok=True)

    utts = utterances(a.name, a.spanish)
    for x in utts:
        x["pcm"] = ffmpeg_16k(x["file"])
    slots = utts + [{"file": None, "said": "", "lang": None, "wake": False, "tool": None}
                    for _ in range(a.noise_only)]
    random.Random(7).shuffle(slots)
    n = int(SLOT_S * RATE)
    total = len(slots) * n + 2 * RATE

    load = {"truck": lambda: truck_bed(a.truck), "bus": lambda: ffmpeg_16k(a.bus)}
    for name in a.only:
        bed = load[name]()
        if len(bed) < total:
            bed = np.tile(bed, total // len(bed) + 1)
        bed = bed[:total].astype(np.float64)
        bed /= np.sqrt((W(bed) ** 2).mean())              # unit (weighted) power
        speech_rms = 10 ** (-30 / 20)                       # speech level (active, weighted)
        for snr in a.snr:
            mix = bed * speech_rms * 10 ** (-snr / 20)
            meta = []
            for k, s in enumerate(slots):
                t0 = 1.0 + k * SLOT_S
                m = {kk: vv for kk, vv in s.items() if kk != "pcm"}
                m["t_slot"] = t0
                if s["file"]:
                    p = s["pcm"].astype(np.float64)
                    p *= speech_rms / np.sqrt(active_power(W(p)))
                    i = int((t0 + LEAD_S) * RATE)
                    mix[i:i + len(p)] += p[: n - int(LEAD_S * RATE)]
                    m["file"] = os.path.basename(s["file"])
                meta.append(m)
            peak = np.abs(mix).max()
            if peak > 0.98:
                mix *= 0.98 / peak
            tag = f"{name}_{snr:g}{unit}"
            with wave.open(os.path.join(a.out, tag + ".wav"), "wb") as w:
                w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
                w.writeframes((mix * 32767).astype("<i2").tobytes())
            json.dump({"noise": name, "snr_db": snr, "unit": unit, "slot_s": SLOT_S,
                       "peak_scale": round(min(1.0, 0.98 / peak), 4), "slots": meta},
                      open(os.path.join(a.out, tag + ".json"), "w"), indent=1)
            print(tag, f"{len(mix) / RATE:.0f} s", len(slots), "slots")


if __name__ == "__main__":
    main()
