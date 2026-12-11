# G6: brain, the full loop on QNX

Date: 2026-12-04. Result: **the driver asks out loud and Trevor answers out
loud, all on QNX, and a safety alert still wins.** In a voice run during the
money-shot drive, three spoken questions were heard exactly, routed to the
right tool and answered correctly. The third answer met the collision
warning: cabaudio refused it while the alert played, and brain said it again
once the driver was calm: "Earlier you asked about fuel. You have about 1,060
miles of range..." On a fixed set of 27 requests, the model chose the right
tool **27 of 27** times, and every answer it phrased that contains a number
passed the fact check (22 of 22).

## The loop

```
mic --> voiced ("Loomy", Parakeet) --UDP JSON--> brain (SCHED_SPORADIC 10/3)
                                                   | 1. route: the LLM picks a tool (grammar-forced)
                                                   | 2. tool: facts from the services
                                                   |      /dev/hos      hosd: driving clocks, hash-chained duty log
                                                   |      /dev/vehicle  vbusd: speed, odometer, fuel, economy
                                                   |      parking table + trip plan (milepost from the odometer)
                                                   | 3. phrase: the LLM writes one sentence from the facts
                                                   | 4. fact check, else a fixed template sentence
                                                   | 5. wait while guardian reports high driver workload
                                                   v
                                                 /dev/tts (ttsd, Trevor) --> cabaudio ASSIST --> speaker
```

- **The model never supplies facts.** hosd computes the hours-of-service
  clocks from the duty log (the 2B model got a clock question wrong on its
  own in G0). The model only chooses the tool and turns the facts into
  speech.
- **Routing** is constrained by a grammar to exactly `hos`, `parking`, `fuel`,
  `vehicle` or `other`. Any other output is impossible.
- **Fact check:** every number in the model's sentence must appear in the
  facts or in the driver's own words, at least one fact number must be said,
  and the sentence must be short and free of markup. Otherwise brain speaks a
  fixed template sentence built from the same facts.
- **Workload:** guardian answers "is the driver busy?" on a named QNX channel
  (`name_attach` / `name_open` / `MsgSend`), served by a low-priority thread
  of its own so a query never lowers the priority of the thread that watches
  for hazards. brain checks right before speaking: while workload is high the
  answer waits.
- **Barge-in by a hazard:** if an alert cuts or refuses an answer, brain sees
  it in cabaudio's counters, works the answer out again when the driver is
  calm (the numbers may have changed) and starts with "Earlier you asked
  about ...". cabaudio refuses assistant speech while an alert is queued or
  playing, so nothing plays straight after an alert.
- **Prompt reuse:** the system prompt (314 tokens) is processed once at
  start-up and the model's state saved; each request restores that snapshot
  and processes only its own 20 or so tokens. A snapshot is needed because
  Qwen3.5 has recurrent layers, whose state cannot be partly rolled back.
- **Privacy:** brain logs tools and timings only; `-v` adds the request and
  answer text for demos.

## Results on QNX (QEMU/KVM, 4 vCPU; Qwen3.5 2B Q4_K_M, 4 threads)

**Evaluation** (`tests/brain/route_eval.tsv`, 27 requests over five tools,
answered from the live services during the money-shot drive):
`docs/evidence/G6-brain/route_eval_qwen35_2b.txt`.

| | Result |
|---|---|
| Right tool | 27 of 27 |
| Model's sentence passed the fact check | 22 of 22 answers that needed a number (the 5 "other" requests get a fixed reply) |
| Route time | 571 ms mean |
| Phrase time | 1.45 s mean |

Qwen3.5 0.8B routed as well (26 of 27) but phrased badly (6 of 27 passed),
so the 2B model is used for both jobs.

**Voice run** (`docs/evidence/G6-brain/voice_loop_*`): Trevor's voice
streamed into voiced while the money-shot drive played.

| Driver said | voiced heard | Tool | Cab speaker |
|---|---|---|---|
| "Loomy, how long can I still drive today?" | How long can I still drive today? | hos | "You can drive for 2 hours 30 minutes before your required break is due." |
| "Loomy, where can I park tonight?" | where can I park tonight? | parking | "You can park at Great Lakes, milepost 170, which is about 9 minutes ahead." |
| "What's my fuel range, Loomy?" (t = 30 s) | What's my fuel range? | fuel | refused: the collision warning had the speaker |
| | | | (beeps) "Brake. Vehicle stopping ahead." at t = 35.7 s |
| | | | "Earlier you asked about fuel. You have about 1,060 miles of range with the current 58% fuel level." once workload was low |

**Response time**, from the moment the driver stops talking to the first
word of the answer: about 0.6 s of end-of-speech detection, 0.3 to 0.4 s of
speech recognition, 0.6 to 0.7 s of routing, then the answer. Since
2026-12-05 brain speaks it **clause by clause as the model writes it**
(the fact check runs per clause, see `speak()`): the first words go to ttsd
1.3 to 1.8 s after the request instead of after the whole sentence (1.7 to
2.0 s), and ttsd adds 0.1 to 0.2 s. In all, **about 3.3 s**. The model's
speed while ttsd works in parallel on the same 4 vCPUs is what limits it.

**Spanish-speaking driver** (`docs/evidence/G6-brain/spanish_requests.txt`).
Parakeet v3 recognises Spanish, and the router works on the meaning, so a
driver can ask in Spanish; at this step the answer came back in English (since G12 it
is spoken in Spanish: `docs/G12-spanish-replies.md`). Six Spanish
requests (synthetic voice) during the money-shot drive:

| Driver said | voiced heard | Tool | Cab speaker |
|---|---|---|---|
| "Lumi, ¿cuántas horas puedo manejar hoy?" | cuántas horas puedo manejar hoy? | hos | "You can drive for 2 hours 30 minutes before your required break is due." |
| "Lumi, ¿dónde puedo estacionar esta noche?" | dónde puedo estacionar esta noche? | parking | "You can park at Great Lakes, milepost 170, which is about 9 minutes ahead." |
| "Lumi, ¿cuánto combustible me queda?" | cuánto combustible me queda. | fuel | "You have about 1060 miles of range with 58 percent fuel." |
| "¿A qué velocidad voy, Lumi?" | A qué velocidad voy? | vehicle | "You are going 62 miles per hour." |
| "Lumi, ¿cuándo tengo que tomar mi descanso?" | cuando tengo que tomar mi descanso. | hos | (after the collision warning) "Earlier you asked about your driving time. You need to take your break in 2 hours and 29 minutes." |
| "Lumi, ¿hay una parada de camiones cerca?" | hay una parada de camiones cerca. | parking | "There is a truck parking area 9 miles ahead at milepost 170." |

The first run missed the fourth line: the recogniser dropped the comma
before the trailing name, and the wake matcher wanted one. It now accepts
a name ending a question without a comma, unless the word before takes it
as an object ("Have you met Loomy?"); the earlier 88-clip name test gives
the same result as before. Spanish answers would need a Spanish voice and
phrasing prompt: next step.

## New and changed pieces

- `src/brain/brain.cpp`: the assistant (`--eval FILE` runs the evaluation).
  `src/brain/ask.c`: send a typed request, as voiced sends a spoken one.
- `src/hos/hosd.c`: `/dev/hos`. It reads the duty changes from vbusd, keeps
  them in a hash-chained duty log (`/data/codriver/duty.log`), recomputes the
  clocks every 250 ms and raises the COMPLIANCE warnings ("Thirty minutes of
  driving time left", "Your thirty minute break is due now") through
  cabaudio.
- vbusd now also decodes fuel level (J1939 DD), odometer (VDHR) and fuel
  economy (LFE), and keeps the last 32 duty changes; the simulator sends them.
- guardian: the workload query channel. cabaudio: no assistant speech while
  an alert is queued or playing. ttsd: stops when its speech is cut or
  refused.
- `data/parking/ohio_turnpike.csv` (sources and limits in
  `data/parking/README.md`), `data/routes/money_shot.conf` (the trip plan).
- `tools/qnx/stack_up.sh` starts all seven services in order;
  `tools/demo/drive_and_talk.py` drives a scenario and speaks to the cab at
  set times, recording the speaker.

## Run it

```
make BUILD=build-qnx safety hosd ttsd brain voiced CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
tools/qnx/stack_up.sh --brain-args -v
python3 tools/demo/drive_and_talk.py tools/drive-sim/scenarios/money_shot.json OUT \
    --line 3 "Loomy, how long can I still drive today?" --line 30 "What's my fuel range, Loomy?"
# or type: /data/codriver/ask "where can I park tonight?"
```
