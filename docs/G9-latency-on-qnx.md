# G9: alert latency under load, with and without the design

Date: 2026-12-05. Result: **with CoDriver RT's priorities, 2,999 to 3,000 of
3,000 hazards per configuration reached the speaker, with a median
of 64 to 198 µs from the vehicle frame to the first alert audio, whether the
language model was working or every CPU was saturated. With the same
software at one shared priority (the "naive" design), the median was
19 ms, about 100 times slower, and 30 of 3,000 hazards were never alerted.**

## What is measured

`tools/harness/run_latency.py` restarts the stack on the QNX VM for each
configuration and streams hazards from the host (`hazard_sender.py`): every
60 ms the lead vehicle switches from safe to 10 m ahead at half our speed
(time to collision 0.7 s) and back, so guardian (re-arming at once, `-r 0`)
raises one forward collision warning per hazard, about 16 a second.

- **Alert latency:** from the moment vbusd received the vehicle frame
  (CLOCK_MONOTONIC) to the moment cabaudio sent the first packet of the
  alert to the speaker. Both stamps are taken on QNX.
- Also from guardian: frame to decision, and frame to cabaudio accepting
  the request.
- A newer alert replaces one still playing (the newest hazard matters), so
  every warning is measured at its own start.

| Configuration | Load |
|---|---|
| idle | the stack only (all seven services) |
| LLM busy | brain generating answers back to back (`ask --burn`), in the assistant process under its SCHED_SPORADIC budget |
| LLM + CPU hogs | as above, plus 4 threads spinning at round-robin priority 10 (every CPU busy at application priority) |
| naive | as above, but every service and pulse at the same priority 10, round-robin, no sporadic budgets (`CODRIVER_FLAT_PRIO=10`) |

## Results (QNX 8.0, QEMU/KVM, 4 vCPU; 180 s per configuration)

| Configuration | Alerts | p50 | p90 | p99 | p99.9 | max | within 1 ms |
|---|---|---|---|---|---|---|---|
| idle | 2,999 of 3,000 hazards | 104 µs | 246 µs | 427 µs | 1.75 ms | 3.33 ms | 99.6 % |
| LLM busy | 3,000 of 3,000 hazards | 198 µs | 317 µs | 389 µs | 0.73 ms | 5.57 ms | 99.9 % |
| LLM + CPU hogs | 3,000 of 3,000 hazards | 64 µs | 86 µs | 188 µs | 0.30 ms | 0.32 ms | 100 % |
| **naive (one priority)** | **2,970** of 3,000 hazards | **19.0 ms** | **23.0 ms** | **27.9 ms** | **31.0 ms** | **32.0 ms** | **0 %** |

![Alert latency histograms](evidence/G9-latency/latency.svg)

Frame to guardian's decision (p50 / p99): idle 10.6 / 130 µs, LLM busy
7.4 / 41 µs, LLM + hogs 4.4 / 17 µs, naive 8.0 / 12.0 ms.

Reading the numbers:

- **Counting:** the sender switched to danger 3,000 times per run; the
  idle run raised 2,999 warnings (all played). Every warning raised was
  played in every configuration.
- **The design holds under load.** The alert path runs at priorities 40 to
  50 (vbusd, cabaudio, guardian), above everything the assistant does, so
  neither the model nor CPU hogs at application priority delay it.
- **Busy CPUs are faster than idle ones here.** With every vCPU busy, none
  sleeps, so no wake-up cost is added; idle and "LLM busy" show the cost of
  waking a vCPU in the VM. The rare millisecond-scale maxima (idle 3.3 ms,
  LLM busy 5.6 ms, one or two events each) are of that kind.
- **Without the design the alert waits its turn.** At one shared priority,
  guardian and cabaudio take turns with brain and the hog threads in 4 ms
  round-robin slices: the median rises from about 0.1 ms to 19 ms, and 30
  hazards (1 %) ended before guardian even ran, so they were never alerted.
- **The model was starved, by design, in the two hog configurations:** the
  hogs run at brain's priority, brain's sporadic budget runs out and it
  drops to priority 3, so it completed 1 generation in 3 minutes (121 in
  "LLM busy"). That is the intended trade: the assistant slows down, the
  safety path does not.

Caveat: this is QEMU/KVM on a laptop. The numbers show the design's
behaviour; a given in-vehicle computer would have its own.

## Run it

```
make BUILD=build-qnx safety hosd ttsd brain voiced warden hog CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
python3 tools/harness/run_latency.py OUT --seconds 180      # about 15 minutes
```

Evidence: `docs/evidence/G9-latency/` (`summary.md`, `summary.json`, a CSV
of every alert latency per configuration, `latency.svg`).
