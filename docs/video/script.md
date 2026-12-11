# CoDriver RT: demo video script (draft for owner review, 11 Dec 2026)

Target 2:45 to 2:55. 2560x1440, Trevor narration (Phonon), captions 28 px or larger at 1080p.
Every number on screen comes from CLAIMS.md. Spoken "QNX" is written "Q N X" for the voice.
The live run is one real recorded run on QNX 8.0 (money-shot drive, `tools/demo/drive_and_talk.py`),
cab display captured with `tools/video/capture_cab.py`, cab speaker recorded by `playout --save`.

| # | Time | Picture | Narration (Trevor) |
|---|---|---|---|
| 1 | 0:00 to 0:12 | Black, then one sourced figure in large type; source line under it | HOOK (from research_hook_price.md, a sourced number or a dated NTSB case) |
| 2 | 0:12 to 0:30 | Cab display at rest; title "CoDriver RT" | "Truck drivers need answers without taking their eyes off the road: how long they can still drive, where to park tonight, how far the fuel goes. A language model can answer. But it is the least predictable software a truck has ever run. It can take seconds, hog every processor, or crash. So a truck maker asks one question: can it ever delay a collision warning?" |
| 3 | 0:30 to 0:36 | Cab display, "live from Q N X" badge | "CoDriver RT is built so it cannot. Here is one real run, on Q N X eight, fully offline." |
| 4 | 0:36 to 1:30 | LIVE RUN (driver and Loomy audio only, captions from the logs): drive time question and answer; parking; fuel question, the car ahead brakes, red alert, the answer is cut; "Earlier you asked about fuel..."; Spanish question, Spanish answer (if ready) | (no narration over the live audio; two short narrator lines in gaps:) "Everything you hear from the cab was made on Q N X: speech recognition, the language model and the voice." / after the alert: "The warning reached the speaker within a fraction of a millisecond. The answer waited, and came back when it was calm." |
| 5 | 1:30 to 1:52 | 03_alert_latency, then 04_one_priority_vs_qnx | "We fired three thousand hazards per run. With the model generating and every processor saturated, the median time from radar frame to alert sound was sixty-four microseconds. Run the same software at one priority, and the median jumps to nineteen milliseconds, and thirty hazards are never announced." |
| 6 | 1:52 to 2:12 | 05_security_policy, then 06_crash_recovery | "The assistant runs under a processor budget, as its own user, in a Q N X security policy. It tried four hundred forbidden actions, like writing to the vehicle bus or opening the network. All four hundred were refused. Crash the safety monitor, and it is back in forty-eight milliseconds; the next warning fires normally." |
| 7 | 2:12 to 2:30 | 08_cab_noise, 10_wake_word | "We tested it in real truck cab noise. Every request it heard went to the right tool, a hundred and ninety-five of a hundred and ninety-five, and noise alone never woke it. It understands Spanish too." |
| 8 | 2:30 to 2:42 | 07_qnx_features, 02_architecture | "Resource managers, message passing, sporadic budgets, death pulses and security policy. Each guarantee is a Q N X primitive, and each number has a command that reproduces it." |
| 9 | 2:42 to 2:52 | End card: CoDriver RT, buyer line, github.com/codewarriorGeek/codriver-rt, "Q N X 8.0 · QEMU x86_64" | BUYER LINE (from research), then "CoDriver RT. An AI co-pilot that never gets in the way of safety." |

## Live run plan (money_shot.json, 90 s)

| t (s) | Driver (mic) | Expected cab |
|---|---|---|
| 3 | "Loomy, how long can I still drive today?" (Trevor) | hours-of-service answer |
| 12 | "Where can I park tonight, Loomy?" (Trevor) | parking answer |
| 30 | "What's my fuel range, Loomy?" (Trevor) | answer starts, FCW at about 35.7 s cuts it |
| 60 | (hazard clears) | "Earlier you asked about fuel..." |
| 70 | "Lumi, ¿cuánto combustible me queda?" (Spanish clip es3) | Spanish answer |

Command (stack up, dashboard server running):
```
python3 -P tools/video/capture_cab.py OUT --seconds 110 &
python3 tools/demo/drive_and_talk.py tools/drive-sim/scenarios/money_shot.json OUT \
  --line 3 "Loomy, how long can I still drive today?" --line 12 "Where can I park tonight, Loomy?" \
  --line 30 "What's my fuel range, Loomy?" --clip 70 ~/qnx/clips/spanish/es3.wav --tail 15
```

## Owner gates
1. Approve this script (hook, buyer line, order) before the final render.
2. Watch the full render with sound before the YouTube upload.
