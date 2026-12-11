# CoDriver RT

**An offline voice co-pilot for truck drivers that can never get in the way of a safety alert, built on QNX 8.0.**

Long-haul drivers need hands-free answers: how long they can still drive, where to park, how far the fuel goes. A language model can give them, but it is the least predictable software you could put in a cab: it can take seconds, hog the CPU or crash. The question a truck maker asks is: *can I add a voice AI without risking the collision warning that has to sound immediately?*

CoDriver RT answers yes, and measures it. Everything runs on the QNX target, offline: wake word, speech recognition, a small language model, Trevor's voice. The safety path is a separate set of high-priority QNX processes. The assistant runs under a CPU budget, sandboxed by a QNX security policy, and is restarted if it crashes.

New to QNX or trucking terms? See the [glossary](docs/GLOSSARY.md).

## What it does

> **Driver:** "Loomy, how long can I still drive today?"
> **Loomy:** "You can drive for 2 hours 30 minutes before your required break is due."
>
> **Driver:** "What's my fuel range, Loomy?"
> *(the truck ahead brakes hard: beeps, "Brake! Vehicle stopping ahead." The answer is held back.)*
> **Loomy**, once it is calm: "Earlier you asked about fuel. You have about 1,060 miles of range with the current 58 percent fuel level."

- **Wake by name**, anywhere in the sentence: "Loomy, ...", "..., Loomy?"
- **Answers from the truck's own data:** hours-of-service clocks from a tamper-evident duty log, fuel and odometer from the J1939 bus, the Ohio Turnpike's truck parking.
- **The AI never supplies facts.** The model picks a tool and phrases one sentence; a fact check rejects any number not produced by the tools.
- **Safety first:** a collision warning cuts the assistant off at once; answers wait while the driver is busy and are repeated afterwards.

## Measured on QNX 8.0 (QEMU/KVM, 4 vCPU)

Every number below has a command that reproduces it and an evidence file: [CLAIMS.md](CLAIMS.md).

| Result | Value |
|---|---|
| Hazard to first alert audio, about 3,000 hazards per configuration | median **104 µs** idle, **198 µs** with the LLM generating, **64 µs** with every CPU saturated; p99 at most 427 µs; 2,999 to 3,000 of 3,000 hazards alerted ([G9](docs/G9-latency-on-qnx.md)) |
| Same software with one priority for everything | median **19 ms**, and **30 of 3,000** hazards never alerted |
| Security policy: forbidden actions by the running assistant | **400 of 400 refused** (put a frame on the vehicle bus, open a network socket, start a program, signal the safety monitor); without the policy, 400 of 400 got through ([G8](docs/G8-secpol-on-qnx.md)) |
| Safety monitor crashed mid-drive | back in **48 ms**; the collision warning 15 s later fired normally ([G7](docs/G7-warden-on-qnx.md)) |
| Assistant crashed mid-answer | back in 12.9 s, "Assistant restarted" spoken |
| Right tool for the request (27 requests) | **27 of 27**; model's sentences passing the fact check 22 of 22 ([G6](docs/G6-brain-on-qnx.md)) |
| Spoken question to spoken answer | about 3.3 s from the end of the question to the first word |
| Wake word "Loomy" alone (40 clips, 4 voices, clean and noisy) | woke 40 of 40, false wakes 0 of 48 ([G3](docs/G3-voiced-on-qnx.md)) |
| Requests spoken into real truck-cab noise (A-weighted) | heard 23 of 26 at 10 dB(A), 17 at 5 dB(A), 10 at 0 dB(A) with a 200 Hz high-pass filter; every heard request went to the right tool (195 of 195); noise alone never woke Loomy ([G11](docs/G11-cab-noise.md)) |
| Spanish-speaking driver | 6 of 6 Spanish requests heard, routed and answered in spoken Spanish by a Spanish voice on QNX ([G12](docs/G12-spanish-replies.md)) |
| Live text to speech on QNX (Phonon, ported from Rust) | first audio 124 to 211 ms, 4x faster than real time ([G5](docs/G5-live-tts-on-qnx.md)) |

Caveat: the numbers come from a QEMU/KVM virtual machine on a laptop. They show how the design behaves; a given truck computer would have its own.

## How it is built

```
 host (laptop)                     QNX 8.0 target
 drive simulator --J1939/UDP--> vbusd      /dev/vehicle   FIFO 40   vehicle state, read-only
 microphone -----PCM/UDP-----> voiced                     SPORADIC 15/5   VAD, Parakeet ASR, "Loomy"
                                  |  codriver/brain channel (message passing)
                                brain                     SPORADIC 10/3, user 1001, sandboxed
                                  |  Qwen3.5 2B: pick a tool, phrase from facts, fact check
                                  |  /dev/hos (hosd, FIFO 30): hours of service, hash-chained duty log
                                  v
                                ttsd       /dev/tts       SPORADIC 12/4   Phonon, Trevor's voice
                                  v
 speaker <-------PCM/UDP----- cabaudio     /dev/cabaudio  FIFO 45   SAFETY > COMPLIANCE > ASSIST
                                  ^
                                guardian                  FIFO 50   hazard rules on every frame
                                warden                    FIFO 20   starts, watches, restarts all
 cab display <---UDP--------- telemetryd                  RR 12     read-only telemetry
```

| QNX feature | How CoDriver RT uses it |
|---|---|
| Resource managers | `/dev/vehicle`, `/dev/cabaudio`, `/dev/tts`, `/dev/hos`: `cat` them from a shell, `devctl` from code |
| Message passing, priority inheritance | guardian's requests are served at priority 50 by servers that normally run lower (`pidin` evidence in G4) |
| Pulses, registered events | vbusd notifies guardian after every vehicle frame (`MsgRegisterEvent`, `MsgDeliverEvent`); timers deliver pulses |
| SCHED_FIFO and SCHED_SPORADIC | the safety path at 40 to 50; speech recognition, the model and speech synthesis on CPU budgets |
| Death pulses | warden restarts a crashed service at once (`procmgr_event_notify_add`) |
| Security policy (secpol) | learned with `secpolgenerate`, enforced on a secure image; custom permission `vehicle send`; the assistant as its own type and user |
| Named channels | `codriver/brain`, `codriver/guardian` (`name_attach`) |

Feature by feature, with file and function: [QNX-EVIDENCE.md](QNX-EVIDENCE.md).

## Reproduce

You need a Linux PC with KVM, the **QNX SDP 8.0** (free non-commercial licence) installed in an Ubuntu 24.04 distrobox called `qnx2404`, and Rust nightly with `rust-src` (for the Phonon port).

```
# 1. A QNX 8.0 VM (4 vCPU, 6 GB, 8 GB /data): mkqnximage --type=qemu ... (options in docs/G7 and tools/qnx/secure_rebuild.sh)
# 2. Ports: llama.cpp and whisper.cpp patches in ports/, Phonon:
ports/phonon/build.sh prepare && (source ~/qnx800/qnxsdp-env.sh && ports/phonon/build.sh build)
# 3. Models (checksummed) onto the VM
tools/models/fetch.sh && tools/qnx/provision.sh
# 4. Build, start, demonstrate
tools/judge/demo.sh build
tools/judge/demo.sh up
tools/judge/demo.sh voice        # the money-shot drive, spoken
tools/judge/demo.sh fault        # crash and restart
tools/judge/demo.sh latency      # the harness, about 15 minutes
tools/judge/demo.sh dashboard    # the cab display
# the enforced security policy:
tools/qnx/secure_rebuild.sh && tools/judge/demo.sh probe
```

Host tests (no QNX needed): `make test` (72 tests; also clean under ASan/UBSan).

## Repository

| Path | What |
|---|---|
| `src/` | the QNX services: `vbus/`, `guardian/`, `cabaudio/`, `hos/`, `voiced/`, `brain/`, `ttsd/`, `warden/`, `telemetry/`, `ipc/` (shared interfaces) |
| `secpol/` | the learned policy, the hand edits (`make_policy.py`) and the enforced policy |
| `ports/` | patches and build scripts for llama.cpp, whisper.cpp and Phonon on QNX 8.0 |
| `tools/` | drive simulator, mic bridge, speaker, harness, dashboard, VM scripts, judge script |
| `data/` | service list for warden, trip plan, Ohio Turnpike parking table (sources in `data/parking/README.md`) |
| `docs/` | one write-up per step, G0 to G12, with `evidence/` |

## Models and data

| Component | Licence |
|---|---|
| Qwen3.5 2B (Instruct, Q4_K_M GGUF) | Apache-2.0 |
| NVIDIA Parakeet TDT 0.6B v3 | CC-BY-4.0 |
| Silero VAD | MIT |
| Phonon 31M English, voice "Trevor" (Gradium) | Apache-2.0 / MIT |
| llama.cpp, whisper.cpp | MIT |
| Ohio Turnpike plaza facts | compiled from the Ohio Turnpike and Infrastructure Commission's pages, one source link per row |

CoDriver RT's own code is under the Apache License 2.0 ([LICENSE](LICENSE)).

## Limits

- QEMU VM, not a truck computer; the microphone and speaker are bridged over UDP because the image has no audio driver.
- The drive data is simulated (J1939 frames from scripted scenarios); parking counts are capacity, not live availability.
- The policy and images are for this demo. In the development image the stack starts from an ssh login, which needs a small widening of sshd's rights; a production image would start warden at boot.
