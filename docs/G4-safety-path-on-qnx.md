# G4: the safety path on QNX (vbusd, guardian, cabaudio)

Date: 2026-12-04. Result: **a forward collision warning goes from the
vehicle frame to the cab speaker in well under a millisecond on QNX, and it
cuts off the assistant mid-sentence.** In the 90 s money-shot drive, the
alert fired at t = 35.70 s (lead vehicle braking from t = 34.0 s, time to
collision 2.63 s), and its first audio left QNX **383 µs** after the frame
that caused it arrived. A second run measured 128 µs. In a direct preemption
test, an assistant reply was cut and the alert started **75 µs** after the
request. The captured speaker stream matches the clip sample for sample.

These are single runs. The latency harness (thousands of events, under
load, with a "no priorities" control) comes next and is the number to
quote. QEMU timing is indicative of the design, not of a given ECU.

## Processes

```
drive-sim (host) --UDP J1939--> vbusd        /dev/vehicle   FIFO 40 (rx thread)
                                  | pulse after every frame (MsgDeliverEvent)
                                  v
                                guardian     FIFO 50, 10 ms timer pulse as watchdog
                                  | devctl CAB_DCMD_PLAY "fcw" at SAFETY (MsgSend)
                                  v
brain (later) --write PCM-->    cabaudio     /dev/cabaudio  playback thread FIFO 45
                                  | 20 ms chunks, SAFETY > COMPLIANCE > ASSIST
                                  v
                                UDP to the host speaker (tools/playout/playout.py)
```

- **vbusd** (`src/vbus/vbusd.c`): a receive thread stamps every frame with
  its arrival time (CLOCK_MONOTONIC) and merges it into the vehicle state
  (`vstate.c`). A resource manager publishes it at `/dev/vehicle`:
  `devctl` for the state, a registered pulse after every frame, and `cat
  /dev/vehicle` for people. Writes are refused (`EROFS`); nothing writes to
  the vehicle.
- **guardian** (`src/guardian/guardian.c`, rules in `hazard.c`): wakes on
  the vbusd pulse, and on its own 10 ms timer pulse so stale data is caught
  even when no frame comes. It raises FCW below 2.7 s time to collision at
  20 km/h or more, clears it above 4.0 s, and re-arms after 3 s, so one
  hazard gives one alert. It also tracks driver workload (FCW, hard
  deceleration, heavy braking, plus 5 s), which brain will use to hold
  back non-urgent replies. guardian does no inference and no disk access,
  and locks its memory.
- **cabaudio** (`src/cabaudio/cabaudio.c`, arbitration in `arbiter.c`):
  loads the pre-rendered clips at start-up and locks them in RAM
  (`mlockall`). One playback thread sends a continuous 24 kHz stream, one 20
  ms chunk per timer pulse, with silence when idle. The highest level
  queued always plays. A SAFETY request also sends a kick pulse, so the
  first alert chunk goes out at once instead of at the next tick. An ASSIST
  reply that is cut is dropped (brain can say it again); a COMPLIANCE
  warning that is cut is replayed after the alert.
- **cabctl** (`src/cabaudio/cabctl.c`): play a clip, write a WAV as the
  assistant, flush a level, show counters.

## QNX features used

| Feature | Where |
|---|---|
| Resource managers (`resmgr_attach`, `iofunc_*`) | `/dev/vehicle`, `/dev/cabaudio`: `cat`, `devctl`, `write` |
| Message passing with priority inheritance | guardian's `devctl` calls are served at priority 50: `pidin` shows the vbusd and cabaudio message threads at 50 while their own threads run at 40 and 45 (`docs/evidence/G4-safety/pidin_priorities.txt`) |
| Pulses and registered events (`MsgRegisterEvent`, `MsgDeliverEvent`) | vbusd notifies guardian after every frame; QNX 8 requires server-delivered events to be registered |
| Timers delivering pulses (`timer_create` + `SIGEV_PULSE`) | guardian's 10 ms watchdog, cabaudio's 20 ms playback clock |
| `MsgSendPulse` | cabaudio's kick that preempts the assistant |
| SCHED_FIFO priorities, `mlockall` | guardian 50, cabaudio 45, vbusd 40; voiced runs SCHED_SPORADIC 15/5 (G3) |

## Results on QNX (QEMU/KVM, 4 vCPU)

**Money-shot drive** (`tools/drive-sim/scenarios/money_shot.json`, 90 s,
11,705 J1939 frames, 0 lost). Log: `docs/evidence/G4-safety/money_shot_qnx.log`.

| Step | Time |
|---|---|
| Lead vehicle starts braking (scenario truth) | t = 34.00 s |
| FCW raised, TTC 2.63 s, 38 m gap at 100 vs 48 km/h | t = 35.70 s |
| Frame arrival to guardian's decision | 35.5 µs |
| Frame arrival to cabaudio accepting the request | 227.7 µs |
| Frame arrival to first alert audio sent | **383.2 µs** (a second run: 128.3 µs) |
| FCW cleared (gap opening, TTC 4.15 s) | t = 39.90 s |

**Preemption** (`docs/evidence/G4-safety/preempt_test.txt`): with a 9.5 s
assistant reply playing, a SAFETY request 3 s in. The capture shows exactly
3.000 s of the reply, then the whole alert, then silence. The rest of the
reply was dropped, and the alert went out 74.9 µs after the request.

## Clips

`tools/alerts/make_alerts.py assets/alerts` renders the clips in Trevor's
voice (Phonon, on the host) at 24 kHz: safety clips start with three fast
high beeps, compliance clips with a two-tone chime.

| Clip | Level | Words |
|---|---|---|
| fcw | SAFETY | "Brake! Vehicle stopping ahead." |
| hos_30 | COMPLIANCE | "Thirty minutes of driving time left." |
| hos_break | COMPLIANCE | "Your thirty minute break is due now." |
| assist_restarted | ASSIST | "Assistant restarted." |
| demo_reply | ASSIST | a 9.5 s sample reply, for preemption tests |

## Run it

```
make BUILD=build-qnx safety CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket   # in the SDP environment
tools/qnx/safety_up.sh                                   # copy to the VM, start all three
python3 tools/playout/playout.py                         # host speaker
python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/money_shot.json --udp 127.0.0.1:47100
# on QNX: cat /dev/vehicle; /data/codriver/cabctl status
```

The logic (state merge, hazard rules, arbitration, WAV reader) is pure C and
tested on the host: `tests/test_safety.c`, 5 tests, also clean under
ASan/UBSan.

## Next

- Latency harness: thousands of events in four configurations (idle, LLM
  generating, LLM plus CPU hogs on every core, and a "naive" build with
  every process at one priority) with histograms.
- hosd feeding COMPLIANCE warnings; warden restarting a killed brain;
  secpol keeping brain away from `/dev/vehicle` writes and the network.
