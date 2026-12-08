#!/usr/bin/env python3
"""Scores a cab-noise run: matches voiced's events to the stream's slots by
time, and brain's routed requests to voiced's commands by text.

  score_noise.py STREAMS_DIR TAG [TAG...]     (reads TAG.json, TAG_voiced.log, TAG_brain.log)

Per stream: requests heard (woke), right tool, word error rate of what was
heard, false wakes on mentions, sound-alikes and noise-only slots. A command
that arrives "via follow" in the slot after a bare "Loomy." is the follow-up
window working as designed and is counted apart.
"""
import json, os, re, sys, unicodedata

NAMES = r"\b(loomy|lumi|loumi|loomie|lumie|loomi)\b"


def events(path):
    out = []
    for line in open(path, errors="replace"):
        line = line.strip().strip("\x00")
        if line.startswith("{"):
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def words(s):
    s = unicodedata.normalize("NFKD", s.lower())
    s = "".join(c for c in s if not unicodedata.combining(c))
    s = re.sub(NAMES, " ", s)
    return re.findall(r"[a-z0-9']+", s)


def request_of(said):
    """The request in what was said: the words after the name, or before it
    when the name comes last (as voiced extracts it)."""
    m = re.search(NAMES, said, re.I)
    if not m:
        return said
    after = said[m.end():]
    return after if words(after) else said[:m.start()]


def wer(said, hyp):
    r, h = words(request_of(said)), words(hyp)
    d = list(range(len(h) + 1))
    for i, rw in enumerate(r, 1):
        prev, d[0] = d[0], i
        for j, hw in enumerate(h, 1):
            cur = min(d[j] + 1, d[j - 1] + 1, prev + (rw != hw))
            prev, d[j] = d[j], cur
    return d[len(h)], max(len(r), 1)


def score(d, tag):
    meta = json.load(open(os.path.join(d, tag + ".json")))
    slots, S = meta["slots"], meta["slot_s"]
    ve = events(os.path.join(d, tag + "_voiced.log"))
    be = [e for e in events(os.path.join(d, tag + "_brain.log")) if e.get("ev") == "request"]
    for s in slots:
        s["ev"] = []
    for e in ve:
        if e.get("ev") in ("command", "wake", "ignored"):
            k = int((e["t"] - 1.0) // S)
            if 0 <= k < len(slots):
                slots[k]["ev"].append(e)
    # brain requests in order, matched to commands by text
    bi = 0
    for s in slots:
        for e in s["ev"]:
            if e["ev"] != "command":
                continue
            for j in range(bi, len(be)):
                if be[j].get("text", "").strip() == e["text"].strip():
                    e["tool"] = be[j]["tool"]
                    bi = j + 1
                    break

    r = {"tag": tag, "noise": meta["noise"], "snr_db": meta["snr_db"], "unit": meta.get("unit", "dB")}
    cnt = lambda k: r.__setitem__(k, r.get(k, 0) + 1)
    werr = {"en": [0, 0], "es": [0, 0]}
    prev_bare = False
    for s in slots:
        cmds = [e for e in s["ev"] if e["ev"] == "command"]
        wakes = [e for e in s["ev"] if e["ev"] == "wake"]
        follow = [e for e in cmds if e.get("via") == "follow"]
        own = [e for e in cmds if e.get("via") != "follow"]
        if s["wake"]:
            lang = s["lang"]
            cnt(f"{lang}_wake_total")
            heard = own or follow
            if s["tool"] is None:                     # bare name
                if wakes or heard:
                    cnt(f"{lang}_woke")
            elif heard:
                cnt(f"{lang}_woke")
                e = heard[0]
                if e.get("tool") == s["tool"]:
                    cnt(f"{lang}_right_tool")
                w, n = wer(s["said"], e["text"])
                werr[lang][0] += w; werr[lang][1] += n
            if s["tool"] is not None:
                cnt(f"{lang}_tool_total")
        else:
            kind = "noise_only" if not s["file"] else "mention"
            cnt(f"{kind}_total")
            if own or wakes:
                cnt(f"{kind}_false_wake")
                r.setdefault("false_wakes", []).append({"said": s["said"], "heard": [e.get("text", "(name)") for e in own + wakes]})
            if follow:
                cnt(f"{kind}_follow_after_bare" if prev_bare else f"{kind}_false_wake")
            if kind == "noise_only" and any(e["ev"] == "ignored" for e in s["ev"]):
                cnt("noise_only_speech_detected")
        prev_bare = s["wake"] and s["tool"] is None
    for lang, (w, n) in werr.items():
        if n:
            r[f"{lang}_wer_pct"] = round(100 * w / n, 1)
    return r


def main():
    d = sys.argv[1]
    rows = [score(d, t) for t in sys.argv[2:]]
    for r in rows:
        print(json.dumps(r, ensure_ascii=False))
    print()
    print("| Noise | SNR | English requests heard | right tool | Spanish heard | right tool | words wrong (en / es) | false wakes: mentions | noise only |")
    print("|---|---|---|---|---|---|---|---|---|")
    g = lambda r, k: r.get(k, 0)
    for r in rows:
        print(f"| {r['noise']} | {r['snr_db']:g} {r['unit'].replace('dBA', 'dB(A)')} | {g(r,'en_woke')} of {g(r,'en_wake_total')} | "
              f"{g(r,'en_right_tool')} of {g(r,'en_tool_total')} | {g(r,'es_woke')} of {g(r,'es_wake_total')} | "
              f"{g(r,'es_right_tool')} of {g(r,'es_tool_total')} | {r.get('en_wer_pct','-')}% / {r.get('es_wer_pct','-')}% | "
              f"{g(r,'mention_false_wake')} of {g(r,'mention_total')} | {g(r,'noise_only_false_wake')} of {g(r,'noise_only_total')} |")


if __name__ == "__main__":
    main()
