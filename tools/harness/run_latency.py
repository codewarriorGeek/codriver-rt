#!/usr/bin/env python3
"""The CoDriver RT latency harness: how fast does a hazard reach the speaker,
and does the assistant's load change that?

  run_latency.py OUT_DIR [--seconds 180] [--configs idle,llm,llm_hogs,naive]

For each configuration it (re)starts the stack on the QNX VM under warden
(data/warden_harness.conf: guardian re-arms at once), starts the load,
streams hazards with hazard_sender.py, and collects from the target:
  - cabaudio: frame arrival to first alert audio sent, per alert (lat_us)
  - guardian: frame arrival to decision and to the request being accepted
Configurations:
  idle      the stack only
  llm       brain answering a question every 2.5 s (language model busy)
  llm_hogs  llm plus 4 spinning threads, round-robin priority 10 (all CPUs busy)
  naive     llm_hogs with every service at the same priority 10, round-robin,
            no sporadic budgets: the design without its priorities
Writes OUT_DIR/<config>.csv, OUT_DIR/summary.json, OUT_DIR/summary.md and
OUT_DIR/latency.svg.
"""
import argparse, json, math, os, subprocess, sys, time

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
KEY = os.environ.get("QNX_KEY", os.path.expanduser("~/.ssh/id_ed25519"))
SSH = ["ssh", "-p", "2222", "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
       "-o", "IdentitiesOnly=yes", "-o", "LogLevel=ERROR", "-i", KEY, "root@127.0.0.1"]
CONFIGS = {
    "idle": dict(env="", llm=False, hogs=False, label="idle"),
    "llm": dict(env="", llm=True, hogs=False, label="LLM busy"),
    "llm_hogs": dict(env="", llm=True, hogs=True, label="LLM + CPU hogs"),
    "naive": dict(env="CODRIVER_FLAT_PRIO=10", llm=True, hogs=True, label="naive: one priority"),
}


def qnx(cmd, check=False):
    return subprocess.run(SSH + [cmd], capture_output=True, text=True, check=check).stdout


def pct(v, p):
    if not v:
        return float("nan")
    s = sorted(v)
    k = (len(s) - 1) * p / 100
    f = math.floor(k)
    return s[f] + (s[min(f + 1, len(s) - 1)] - s[f]) * (k - f)


def stop_load():
    qnx("slay -f hog; [ -f /tmp/askloop.pid ] && kill $(cat /tmp/askloop.pid); rm -f /tmp/askloop.pid; "
        "true")


def run_config(name, cfg, seconds, out):
    print(f"== {name}: starting the stack", file=sys.stderr)
    stop_load()  # whatever an interrupted earlier run left behind
    env = ["--env", cfg["env"]] if cfg["env"] else []
    for attempt in range(3):  # a binary can stay busy for a moment while an old service exits
        r = subprocess.run([os.path.join(ROOT, "tools/qnx/stack_up.sh"), "--conf",
                            os.path.join(ROOT, "data/warden_harness.conf")] + env, capture_output=True, text=True)
        if r.returncode == 0 and r.stdout.count('"ready"') >= 7:
            break
        print(f"   stack_up attempt {attempt + 1} failed: {(r.stderr or r.stdout).strip()[:300]}", file=sys.stderr)
        time.sleep(5)
    else:
        raise SystemExit("stack_up failed 3 times")
    qnx("slay -f hog; for s in cabaudio guardian vbusd; do : > /tmp/$s.log; done")
    loads = []
    if cfg["llm"]:
        # continuous inference inside the running assistant (brain), under its own
        # SCHED_SPORADIC budget: back-to-back answer generations (ask --burn)
        loads.append("/data/codriver/ask --burn 100000 < /dev/null")
    if cfg["hogs"]:
        loads.append("(/data/codriver/hog -n 4 -p 10 < /dev/null > /tmp/hog.log 2>&1 &)")
    if loads:
        qnx("; ".join(loads))
    if cfg["llm"]:
        for _ in range(60):  # wait until brain is generating
            if '"ev":"burn"' in qnx("tail -2 /tmp/brain.log"):
                break
            time.sleep(1)
    time.sleep(3)
    print(f"== {name}: {seconds:.0f} s of hazards", file=sys.stderr)
    subprocess.run([sys.executable, os.path.join(ROOT, "tools/harness/hazard_sender.py"), str(seconds)], check=True)
    time.sleep(2)
    burn = [l for l in qnx("grep burn /tmp/brain.log").splitlines() if '"done"' in l]
    llm_lines = json.loads(burn[-1])["done"] if (cfg["llm"] and burn) else 0
    stop_load()
    cab = qnx("cat /tmp/cabaudio.log")
    gua = qnx("cat /tmp/guardian.log")
    lat = [json.loads(l)["lat_us"] for l in cab.splitlines()
           if l.startswith("{") and '"level":"SAFETY"' in l and '"lat_us"' in l]
    dec, req = [], []
    for l in gua.splitlines():
        if l.startswith('{"ev":"fcw"'):
            d = json.loads(l)
            dec.append(d["decide_us"])
            req.append(d["request_us"])
    with open(os.path.join(out, f"{name}.csv"), "w") as f:
        f.write("alert_lat_us\n" + "".join(f"{x}\n" for x in lat))
    s = dict(config=name, label=cfg["label"], fcw_raised=len(dec), alerts_played=len(lat),
             replaced_before_playing=len(dec) - len(lat), llm_generations_during_run=llm_lines)
    for key, v in (("alert", lat), ("decide", dec), ("request", req)):
        s[key] = {p: round(pct(v, q), 1) for p, q in (("p50", 50), ("p90", 90), ("p99", 99), ("p99_9", 99.9))}
        s[key]["max"] = round(max(v), 1) if v else None
    s["within_1ms"] = sum(x <= 1000 for x in lat)
    s["within_10ms"] = sum(x <= 10000 for x in lat)
    s["within_100ms"] = sum(x <= 100000 for x in lat)
    print(f"   {name}: {len(lat)} alerts, p50 {s['alert']['p50']} us, p99 {s['alert']['p99']} us, "
          f"max {s['alert']['max']} us", file=sys.stderr)
    return s, lat


def svg(results, path):
    """Log-scale histogram of alert latency per configuration."""
    edges = [10 * 2 ** (i / 2) for i in range(0, 37)]  # 10 us .. ~2.6 s
    w, h, ml, mb = 900, 140 * len(results) + 60, 70, 40
    colors = {"idle": "#2b7bb9", "llm": "#3a9d5d", "llm_hogs": "#d08b1f", "naive": "#c0392b"}
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" font-family="sans-serif" font-size="12">',
           f'<rect width="{w}" height="{h}" fill="white"/>',
           f'<text x="{ml}" y="20" font-size="15" font-weight="bold">Hazard to first alert audio on QNX: frame arrival to first packet sent</text>']
    xs = lambda v: ml + (w - ml - 20) * (math.log10(max(v, 10)) - 1) / (math.log10(edges[-1]) - 1)
    for i, (s, lat) in enumerate(results):
        top = 40 + i * 140
        counts = [0] * (len(edges) - 1)
        for x in lat:
            for j in range(len(edges) - 1):
                if edges[j] <= max(x, 10) < edges[j + 1]:
                    counts[j] += 1
                    break
        peak = max(counts) or 1
        for j, c in enumerate(counts):
            if not c:
                continue
            bh = 100 * c / peak
            out.append(f'<rect x="{xs(edges[j]):.1f}" y="{top + 105 - bh:.1f}" width="{xs(edges[j + 1]) - xs(edges[j]) - 1:.1f}" '
                       f'height="{bh:.1f}" fill="{colors.get(s["config"], "#555")}"/>')
        a = s["alert"]
        out.append(f'<text x="{ml}" y="{top + 2}" font-weight="bold">{s["label"]}: {s["alerts_played"]} alerts, '
                   f'p50 {a["p50"]:.0f} us, p99 {a["p99"]:.0f} us, max {a["max"]:.0f} us</text>')
        out.append(f'<line x1="{ml}" y1="{top + 105}" x2="{w - 20}" y2="{top + 105}" stroke="#999"/>')
    for v, lab in ((10, "10 us"), (100, "100 us"), (1000, "1 ms"), (10000, "10 ms"), (100000, "100 ms"), (1000000, "1 s")):
        x = xs(v)
        out.append(f'<line x1="{x:.1f}" y1="35" x2="{x:.1f}" y2="{h - mb + 5}" stroke="#ddd"/>')
        out.append(f'<text x="{x:.1f}" y="{h - 15}" text-anchor="middle">{lab}</text>')
    out.append("</svg>")
    open(path, "w").write("\n".join(out))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--seconds", type=float, default=180)
    ap.add_argument("--configs", default="idle,llm,llm_hogs,naive")
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    results = []
    for name in a.configs.split(","):
        results.append(run_config(name, CONFIGS[name], a.seconds, a.out))
    summary = [s for s, _ in results]
    json.dump(summary, open(os.path.join(a.out, "summary.json"), "w"), indent=1)
    with open(os.path.join(a.out, "summary.md"), "w") as f:
        f.write("| Configuration | Alerts | p50 | p90 | p99 | p99.9 | max | within 1 ms | within 100 ms |\n|---|---|---|---|---|---|---|---|---|\n")
        for s in summary:
            al = s["alert"]
            n = s["alerts_played"] or 1
            f.write(f"| {s['label']} | {s['alerts_played']} of {s['fcw_raised']} | {al['p50']:.0f} us | {al['p90']:.0f} us | "
                    f"{al['p99']:.0f} us | {al['p99_9']:.0f} us | {al['max']:.0f} us | {100 * s['within_1ms'] / n:.2f} % | "
                    f"{100 * s['within_100ms'] / n:.2f} % |\n")
    svg(results, os.path.join(a.out, "latency.svg"))
    print(open(os.path.join(a.out, "summary.md")).read())


if __name__ == "__main__":
    main()
