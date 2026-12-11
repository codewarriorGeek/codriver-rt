#!/usr/bin/env python3
"""Renders the gallery images (and video stills) from the evidence files.

  python3 -P tools/video/make_slides.py [OUT_DIR]      (default docs/images)

Every number on an image is read from docs/evidence or quoted from CLAIMS.md;
each image names its source in the footer. 2560x1440 PNG (1280x720 at 2x).
"""
import csv, html, json, math, os, sys
from playwright.sync_api import sync_playwright

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
EV = os.path.join(ROOT, "docs", "evidence")
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs", "images")

CSS = """
:root{--bg:#0d1117;--panel:#161b22;--line:#2b3440;--text:#e6edf3;--dim:#8b98a5;--ok:#3fb950;--warn:#d29922;
--bad:#f85149;--accent:#58a6ff;--assist:#a371f7}
*{box-sizing:border-box}html,body{margin:0;width:1280px;height:720px;background:var(--bg);color:var(--text);
font:18px/1.35 "Noto Sans","DejaVu Sans",system-ui,sans-serif;overflow:hidden}
.page{position:absolute;inset:0;padding:40px 56px 0}
.kick{color:var(--accent);font-size:15px;font-weight:700;letter-spacing:.12em;text-transform:uppercase}
h1{margin:6px 0 22px;font-size:40px;line-height:1.12;font-weight:750;letter-spacing:-.01em}
.foot{position:absolute;left:56px;right:56px;bottom:20px;color:var(--dim);font-size:13px;display:flex;justify-content:space-between}
.card{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:18px 22px}
.big{font-size:64px;font-weight:800;line-height:1;font-variant-numeric:tabular-nums}
.unit{font-size:22px;color:var(--dim);font-weight:600;margin-left:6px}
.lab{color:var(--dim);font-size:16px;margin-top:8px}
.grid{display:grid;gap:18px}
table{border-collapse:collapse;width:100%;font-variant-numeric:tabular-nums}
td,th{padding:9px 12px;border-bottom:1px solid var(--line);text-align:left;font-size:19px}
th{color:var(--dim);font-size:14px;text-transform:uppercase;letter-spacing:.08em;font-weight:700}
.ok{color:var(--ok)}.bad{color:var(--bad)}.warn{color:var(--warn)}.acc{color:var(--accent)}.as{color:var(--assist)}
td.ok,td.bad{white-space:nowrap}
.mono{font-family:"DejaVu Sans Mono",monospace;font-size:16px}
.pill{display:inline-block;padding:2px 10px;border-radius:99px;border:1px solid var(--line);font-size:14px;color:var(--dim)}
"""


def page(kick, title, body, source):
    return f"""<!doctype html><html><head><meta charset="utf-8"><style>{CSS}</style></head><body>
<div class="page"><div class="kick">{kick}</div><h1>{title}</h1>{body}</div>
<div class="foot"><span>CoDriver RT · QNX 8.0 on QEMU/KVM x86_64 · 4 vCPU</span><span>Source: {html.escape(source)}</span></div>
</body></html>"""


def latency():
    rows = [("idle", "Idle", "#58a6ff"), ("llm", "Language model generating", "#3fb950"),
            ("llm_hogs", "Model + all CPUs busy", "#d29922"), ("naive", "Same code, one priority", "#f85149")]
    summ = {c["config"]: c for c in json.load(open(os.path.join(EV, "G9-latency", "summary.json")))}
    W, H, x0, x1 = 1168, 470, 270, 1140
    lo, hi = math.log10(10), math.log10(100000)
    X = lambda us: x0 + (math.log10(max(us, 10)) - lo) / (hi - lo) * (x1 - x0)
    bins = [10 ** (1 + i * 0.1) for i in range(41)]
    svg = [f'<svg width="{W}" height="{H}" xmlns="http://www.w3.org/2000/svg" font-family="Noto Sans,DejaVu Sans" >']
    for t, lab in [(10, "10 µs"), (100, "100 µs"), (1000, "1 ms"), (10000, "10 ms"), (100000, "100 ms")]:
        svg.append(f'<line x1="{X(t):.1f}" y1="0" x2="{X(t):.1f}" y2="{H-34}" stroke="#2b3440"/>'
                   f'<text x="{X(t):.1f}" y="{H-10}" fill="#8b98a5" font-size="15" text-anchor="middle">{lab}</text>')
    rh = (H - 40) / 4
    for k, (cfg, lab, col) in enumerate(rows):
        vals = [float(r["alert_lat_us"]) for r in csv.DictReader(open(os.path.join(EV, "G9-latency", f"{cfg}.csv")))]
        cnt = [0] * (len(bins) - 1)
        for v in vals:
            for i in range(len(bins) - 1):
                if bins[i] <= v < bins[i + 1]:
                    cnt[i] += 1
                    break
        m = max(cnt) or 1
        base = k * rh + rh - 8
        for i, c in enumerate(cnt):
            if c:
                h = (rh - 26) * c / m
                svg.append(f'<rect x="{X(bins[i]):.1f}" y="{base-h:.1f}" width="{X(bins[i+1])-X(bins[i])-1:.1f}" height="{h:.1f}" fill="{col}"/>')
        s = summ[cfg]
        p50 = s["alert"]["p50"]
        p50t = f"{p50/1000:.1f} ms" if p50 >= 1000 else f"{p50:.0f} µs"
        got = s["alerts_played"]
        svg.append(f'<text x="0" y="{base-rh/2+2:.1f}" fill="#e6edf3" font-size="17" font-weight="700">{lab if len(lab)<26 else lab[:24]}</text>')
        if len(lab) >= 26:
            svg.append(f'<text x="0" y="{base-rh/2+22:.1f}" fill="#e6edf3" font-size="17" font-weight="700">{lab[24:].strip()}</text>')
        svg.append(f'<text x="0" y="{base-rh/2+(44 if len(lab)>=26 else 24):.1f}" fill="{col}" font-size="16">median {p50t}'
                   f' · {got:,} of 3,000</text>')
        svg.append(f'<line x1="{x0}" y1="{base:.1f}" x2="{x1}" y2="{base:.1f}" stroke="#2b3440"/>')
    svg.append("</svg>")
    body = f'<div class="card" style="padding:14px 18px">{"".join(svg)}</div>'
    return page("Measured on QNX · about 3,000 hazards per run",
                "Hazard to first alert audio: microseconds, even under full load",
                body, "docs/evidence/G9-latency/*.csv, summary.json")


def naive():
    s = {c["config"]: c for c in json.load(open(os.path.join(EV, "G9-latency", "summary.json")))}
    q, n = s["llm_hogs"], s["naive"]
    body = f"""<div class="grid" style="grid-template-columns:1fr 1fr;margin-top:10px">
<div class="card"><div class="kick" style="color:var(--ok)">QNX design: priorities, sporadic budgets</div>
<div style="margin-top:22px" class="big ok">{q['alert']['p50']:.0f}<span class="unit">µs median</span></div>
<div class="lab">worst of 3,000: {q['alert']['max']:.0f} µs</div>
<div style="margin-top:26px" class="big ok">{q['alerts_played']:,}<span class="unit">of 3,000 alerted</span></div>
<div class="lab">language model generating and every CPU saturated</div></div>
<div class="card"><div class="kick" style="color:var(--bad)">Same software at one priority</div>
<div style="margin-top:22px" class="big bad">{n['alert']['p50']/1000:.0f}<span class="unit">ms median</span></div>
<div class="lab">worst: {n['alert']['max']/1000:.0f} ms</div>
<div style="margin-top:26px" class="big bad">{3000-n['alerts_played']}<span class="unit">hazards never announced</span></div>
<div class="lab">same load, same code, only the scheduling changed</div></div></div>"""
    return page("Why a real-time OS", "Take away QNX's priority design and alerts get 300 times slower, or never come",
                body, "docs/evidence/G9-latency/summary.json")


def secpol():
    rows = [("Send a frame on the vehicle bus (CAN)", "vbusd: custom permission vehicle:send"),
            ("Open a network socket and send", "kernel: no channel to the network stack"),
            ("Start a program (shell escape)", "no spawn ability"),
            ("Signal the safety monitor", "different user, no signal ability")]
    txt = open(os.path.join(EV, "G8-secpol", "probe_results.txt")).read()
    assert txt.count("refused 100/100") == 4
    tr = "".join(f'<tr><td>{a}</td><td class="bad">allowed 100/100</td><td class="ok"><b>refused 100/100</b></td>'
                 f'<td class="mono" style="color:var(--dim)">{b}</td></tr>' for a, b in rows)
    body = f"""<div class="card"><table><tr><th>The running assistant tries to</th><th>No policy</th><th>QNX security policy</th><th>Why refused</th></tr>{tr}
<tr><td>Cancel a safety alert on the speaker</td><td class="bad">possible before 11 Dec</td><td class="ok"><b>refused 100/100</b></td><td class="mono" style="color:var(--dim)">speaker service: root only at safety level</td></tr>
<tr><td>Read vehicle state (its job)</td><td class="ok">allowed 100/100</td><td class="ok">allowed 100/100</td><td></td></tr></table></div>
<div style="margin-top:14px;font-size:19px">The assistant runs as its own user and security type: <b class="ok">400 of 400</b> forbidden actions refused under the policy (4 Dec), and the speaker service refuses alert cancellation by itself (11 Dec). It can still do its job.</div>"""
    return page("Least privilege, enforced by QNX", "The AI cannot touch the truck, the network or the safety alerts",
                body, "docs/evidence/G8-secpol/probe_results.txt, probe_cabaudio_11dec.txt")


def crash():
    log = [json.loads(l) for l in open(os.path.join(EV, "G7-warden", "fault_money_shot_qnx.log")) if l.startswith("{")]
    g = next(e for e in log if e.get("ev") == "recovered" and e["name"] == "guardian")
    b = next(e for e in log if e.get("ev") == "recovered" and e["name"] == "brain")
    play = [e for e in log if e.get("ev") == "play" and e.get("clip") == "fcw"]
    lat = play[0]["lat_us"] if play else None
    body = f"""<div class="grid" style="grid-template-columns:1fr 1fr 1fr;margin-top:6px">
<div class="card"><div class="kick" style="color:var(--bad)">Safety monitor killed</div><div class="lab">SIGSEGV mid-drive</div>
<div style="margin-top:20px" class="big ok">{g['mttr_ms']}<span class="unit">ms</span></div><div class="lab">until guardian was back and ready (restarted after 1 ms)</div></div>
<div class="card"><div class="kick">15 s later</div><div class="lab">a car ahead brakes hard</div>
<div style="margin-top:20px" class="big ok">{lat:.0f}<span class="unit">µs</span></div><div class="lab">collision warning, frame to first audio: normal</div></div>
<div class="card"><div class="kick" style="color:var(--assist)">Assistant killed mid-answer</div><div class="lab">model reload</div>
<div style="margin-top:20px" class="big as">{b['mttr_ms']/1000:.1f}<span class="unit">s</span></div><div class="lab">back, says "Assistant restarted"; safety path untouched</div></div></div>
<div style="margin-top:22px;font-size:20px">warden gets a QNX death pulse the moment a process dies and restarts it. Each service is its own process with its own memory: one crash cannot take down another.</div>"""
    return page("Microkernel isolation", "Crash anything. The warnings keep working.", body, "docs/evidence/G7-warden/fault_money_shot_qnx.log")


def arch():
    def box(x, y, w, h, title, sub, col):
        return (f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="12" fill="#161b22" stroke="{col}" stroke-width="2"/>'
                f'<text x="{x+14}" y="{y+28}" fill="#e6edf3" font-size="17" font-weight="700">{title}</text>'
                f'<text x="{x+14}" y="{y+52}" fill="#8b98a5" font-size="15">{sub}</text>')
    def arrow(x1, y1, x2, y2, col="#8b98a5"):
        return f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{col}" stroke-width="2" marker-end="url(#a)"/>'
    S, A, H = "#f85149", "#a371f7", "#58a6ff"
    p = ['<svg width="1168" height="520" xmlns="http://www.w3.org/2000/svg" font-family="Noto Sans,DejaVu Sans">',
         '<defs><marker id="a" markerWidth="10" markerHeight="8" refX="9" refY="4" orient="auto"><path d="M0,0 L10,4 L0,8 z" fill="#8b98a5"/></marker></defs>',
         '<rect x="200" y="0" width="964" height="518" rx="16" fill="none" stroke="#2b3440" stroke-dasharray="6 6"/>',
         '<text x="216" y="26" fill="#58a6ff" font-size="15" font-weight="700" letter-spacing="2">QNX 8.0 TARGET (OFFLINE)</text>',
         '<text x="0" y="26" fill="#8b98a5" font-size="15" font-weight="700" letter-spacing="2">HOST / CAB I/O</text>']
    p += [box(0, 60, 180, 64, "Vehicle bus", "J1939 over UDP", H), box(0, 210, 180, 64, "Microphone", "PCM over UDP", H),
          box(0, 388, 180, 64, "Speaker", "PCM over UDP", H)]
    p += [box(230, 60, 220, 64, "vbusd  FIFO 40", "/dev/vehicle, read-only", S),
          box(500, 60, 220, 64, "guardian  FIFO 50", "hazard rules, 10 ms", S),
          box(770, 60, 260, 64, "cabaudio  FIFO 45", "/dev/cabaudio, alerts first", S),
          box(230, 210, 220, 64, "voiced  SPORADIC 15/5", "VAD, Parakeet, \"Loomy\"", A),
          box(500, 210, 260, 64, "brain  SPORADIC 10/3", "Qwen3.5 2B, own user, sandboxed", A),
          box(800, 210, 230, 64, "ttsd  SPORADIC 12/4", "/dev/tts, Phonon voice", A),
          box(500, 330, 260, 64, "hosd  FIFO 30", "/dev/hos, hash-chained duty log", H),
          box(230, 440, 260, 64, "warden  FIFO 20", "death pulses, restarts all", "#8b98a5"),
          box(540, 440, 260, 64, "telemetryd", "read-only feed to the display", "#8b98a5")]
    p += [arrow(180, 92, 228, 92), arrow(450, 92, 498, 92), arrow(720, 92, 768, 92), arrow(180, 242, 228, 242),
          arrow(450, 242, 498, 242), arrow(760, 242, 798, 242), arrow(915, 210, 915, 126), arrow(630, 274, 630, 328),
          arrow(600, 208, 600, 126),
          '<polyline points="1030,100 1060,100 1060,420 190,420" fill="none" stroke="#8b98a5" stroke-width="2" marker-end="url(#a)"/>']
    p += ['<text x="1072" y="80" fill="#f85149" font-size="14">safety path</text>',
          '<text x="1072" y="246" fill="#a371f7" font-size="14">assistant</text><text x="1072" y="264" fill="#a371f7" font-size="14">path</text>',
          '<text x="610" y="176" fill="#8b98a5" font-size="13">vehicle facts</text>']
    p.append("</svg>")
    body = f'<div class="card" style="padding:14px 18px">{"".join(p)}</div>'
    return page("Architecture", "Ten QNX processes, each with one job and its own priority", body, "README.md, data/warden.conf")


def features():
    rows = [("Resource managers", "/dev/vehicle, /dev/cabaudio, /dev/tts, /dev/hos: services are files"),
            ("Message passing + priority inheritance", "guardian's requests are served at priority 50"),
            ("Pulses and timer pulses", "a pulse to guardian after every vehicle frame; 10 ms and 20 ms clocks"),
            ("SCHED_FIFO", "safety path at priorities 40 to 50"),
            ("SCHED_SPORADIC", "speech and the language model on 60 ms per 100 ms CPU budgets"),
            ("Death pulses", "warden restarts a crashed service in milliseconds"),
            ("Security policy (secpol)", "assistant as its own type and user; custom permission vehicle:send"),
            ("Named channels", "codriver/brain, codriver/guardian")]
    tr = "".join(f'<tr><td><b>{a}</b></td><td>{b}</td></tr>' for a, b in rows)
    return page("QNX-specific technology", "Every guarantee maps to a QNX primitive",
                f'<div class="card"><table>{tr}</table></div>', "QNX-EVIDENCE.md")


def noise():
    # (noise, SNR, woke of 26 incl. 4 bare-name calls, tool requests heard = right tool, false wakes); docs/G11-cab-noise.md
    rows = [("truck", "10 dB(A)", 23, 19, 0), ("truck", "5 dB(A)", 17, 13, 0), ("truck", "0 dB(A)", 10, 10, 0),
            ("truck", "-5 dB(A)", 0, 0, 0), ("bus", "0 dB(A)", 1, 1, 0)]
    tr = "".join(f'<tr><td>{a}</td><td>{b}</td><td>{c} of 26</td><td class="ok">{t} of {t}</td><td class="ok">{d}</td></tr>' for a, b, c, t, d in rows)
    body = f"""<div class="grid" style="grid-template-columns:1.5fr 1fr">
<div class="card"><table><tr><th>Real noise</th><th>Speech vs noise</th><th>Woke Loomy</th><th>Right tool, of heard</th><th>False wakes</th></tr>{tr}</table></div>
<div class="grid"><div class="card"><div class="big ok">195<span class="unit">of 195</span></div><div class="lab">heard requests went to the right tool, 18 noise streams</div></div>
<div class="card"><div class="big ok">0<span class="unit">of 108</span></div><div class="lab">noise-only slots woke Loomy</div></div></div></div>
<div style="margin-top:16px;font-size:17px;color:var(--dim)">Truck-interior recordings (Vehicle Interior Sound Dataset, CC BY 4.0) and DEMAND bus noise. 200 Hz high-pass filter in voiced. When it misses, it stays silent: it fails safe.</div>"""
    return page("Tested in real cab noise", "When Loomy hears a request, it does the right thing", body,
                "docs/G11-cab-noise.md, docs/evidence/G11-noise/")


def brain():
    body = """<div class="grid" style="grid-template-columns:1fr 1fr 1fr">
<div class="card"><div class="big ok">27<span class="unit">of 27</span></div><div class="lab">requests routed to the right tool (Qwen3.5 2B on QNX, grammar-constrained)</div></div>
<div class="card"><div class="big ok">22<span class="unit">of 22</span></div><div class="lab">answers with a number passed the fact check: every number must come from a tool</div></div>
<div class="card"><div class="big acc">31<span class="unit">tokens/s</span></div><div class="lab">generation on QNX, 4 threads (2B model)</div></div></div>
<div class="card" style="margin-top:18px"><div class="mono" style="line-height:1.7">
driver: "Loomy, how long can I still drive today?"<br>
brain:  tool <span class="acc">hos_status</span> -> hosd: break due in 2 h 30 min<br>
loomy:  "You can drive for 2 hours 30 minutes before your required break is due."  <span class="pill">AI phrased, fact-checked</span></div></div>"""
    return page("The AI never supplies facts", "The model picks a tool and phrases one sentence; QNX services supply the numbers",
                body, "docs/evidence/G6-brain/route_eval_qwen35_2b.txt, docs/G0-llm-on-qnx.md")


def wake():
    body = """<div class="grid" style="grid-template-columns:1fr 1fr 1fr">
<div class="card"><div class="big ok">40<span class="unit">of 40</span></div><div class="lab">woke on its name alone: "Loomy, ...", "..., Loomy?" (4 voices, clean and noisy)</div></div>
<div class="card"><div class="big ok">0<span class="unit">of 48</span></div><div class="lab">false wakes on mentions and sound-alikes: "Tell Loomy hello.", "a gloomy day"</div></div>
<div class="card"><div class="big ok">6<span class="unit">of 6</span></div><div class="lab">Spanish requests heard and routed: "¿Cuánto combustible me queda, Lumi?"</div></div></div>
<div style="margin-top:20px;font-size:19px">Speech recognition (Parakeet TDT 0.6B v3) runs on QNX in about 0.5 s per line. The wake word is matched on the transcript with punctuation and grammar rules, so talking <i>about</i> Loomy does not wake it.</div>"""
    return page("Wake word", "Call it by name, in English or Spanish", body,
                "docs/evidence/G3-voiced/wake_name_only.txt, docs/evidence/G6-brain/spanish_requests.txt")


def real():
    body = """<div class="grid" style="grid-template-columns:1fr 1fr">
<div class="card"><div class="kick" style="color:var(--ok)">Real</div><ul style="font-size:20px;line-height:1.6;padding-left:22px">
<li>QNX 8.0 itself, in QEMU with KVM</li><li>All models run on QNX: language model, speech recognition, voice</li>
<li>Every QNX service, priority and security policy</li><li>Truck and bus noise recordings</li><li>Ohio Turnpike truck parking facts</li></ul></div>
<div class="card"><div class="kick" style="color:var(--warn)">Simulated</div><ul style="font-size:20px;line-height:1.6;padding-left:22px">
<li>Vehicle bus traffic: a scenario simulator sends J1939 frames</li><li>Microphone and speaker live on the host and stream audio over UDP (the QEMU image has no audio stack)</li>
<li>Test speech is synthetic voices</li></ul></div></div>
<div class="card mono" style="margin-top:18px">tools/judge/demo.sh build | up | voice | fault | latency | probe | dashboard</div>"""
    return page("What is real", "Every number has a command that reproduces it", body, "CLAIMS.md, tools/judge/demo.sh")


SLIDES = [("02_architecture", arch), ("03_alert_latency", latency), ("04_one_priority_vs_qnx", naive),
          ("05_security_policy", secpol), ("06_crash_recovery", crash), ("07_qnx_features", features),
          ("08_cab_noise", noise), ("09_ai_never_supplies_facts", brain), ("10_wake_word", wake),
          ("11_real_vs_simulated", real)]


def main():
    os.makedirs(OUT, exist_ok=True)
    only = set(sys.argv[2:])
    with sync_playwright() as p:
        b = p.chromium.launch()
        pg = b.new_page(viewport={"width": 1280, "height": 720}, device_scale_factor=2)
        for name, fn in SLIDES:
            if only and name not in only:
                continue
            pg.set_content(fn())
            pg.wait_for_timeout(150)
            pg.screenshot(path=os.path.join(OUT, name + ".png"))
            print("wrote", name)
        b.close()


if __name__ == "__main__":
    main()
