# G5: live text to speech on QNX (ttsd, Phonon in Trevor's voice)

Date: 2026-12-04. Result: **CoDriver RT now speaks on QNX itself.** `ttsd`
turns text into Trevor's voice with Phonon 31M on the CPU and streams it
through `cabaudio` as it is generated. A sentence starts playing **about 125
to 250 ms** after the text arrives, and synthesis runs **4 times faster than
real time** (real-time factor about 0.25), under a CPU budget so it never
competes with the safety path. Until now the assistant could only play
phrases rendered on the host in advance (G2).

## How it works

```
brain / shell --write("text")--> ttsd   /dev/tts   SCHED_SPORADIC 12/4, 60 ms per 100 ms
                                   | Phonon (Rust, via its C interface), model resident
                                   | 100 ms of audio at a time, as it is generated
                                   v
                                 cabaudio  ASSIST level: a safety alert still cuts it off
```

- **`/dev/tts`** is a resource manager: one `write()` is one utterance, so
  `echo "Hello" > /dev/tts` speaks from the shell. `cat /dev/tts` shows the
  counters; `devctl` `TTS_DCMD_CANCEL` stops speech and flushes cabaudio's
  assistant queue (for barge-in).
- **Streaming:** Phonon calls back with audio as it decodes, and `ttsd`
  writes each 100 ms to `cabaudio`, so playback starts long before the
  sentence is finished.
- **Scheduling:** `ttsd` sets SCHED_SPORADIC on itself before loading the
  model, so the worker threads that Phonon creates inherit it: `pidin`
  shows every `ttsd` thread with the `s` (sporadic) policy.
- **Warm-up:** the first sentence after loading took about 850 ms to first
  audio, so `ttsd` speaks one sentence silently at start-up.
- **Privacy:** only the length of the text and the timings are logged.

## Results on QNX (QEMU/KVM, 4 vCPU, 2 synthesis threads, generic x86-64 build)

| Utterance | Audio | First audio | Synthesis | Real-time factor |
|---|---|---|---|---|
| "How many hours can I still drive today?" | 2.80 s | 124 ms | 703 ms | 0.25 |
| "The next truck stop with open parking is 42 miles ahead, at exit 115." | 5.84 s | 211 ms | 1433 ms | 0.25 |
| "Fuel range is about 380 miles." | 3.20 s | 157 ms | 776 ms | 0.24 |

- An AVX2/FMA build (`V3=1`) cuts first audio to about 110 ms and the
  real-time factor to about 0.21 (`ports/phonon/README.md`).
- **Round trip:** a 7.8 s answer spoken by `ttsd`, captured from the
  speaker stream on the host and transcribed by Parakeet on QNX, came back
  word for word.

## The port

Phonon is written in Rust. Rust's QNX 8 target (`x86_64-pc-qnx`) has no
prebuilt standard library, so it is built from source, and three crates
needed attention: a random-number source, a newer `libc`, and a small
`memmap2` patch for QNX's `posix_madvise`. Phonon's own code is unchanged.
Details and the build script: `ports/phonon/`.

## Run it

```
ports/phonon/build.sh prepare && (source ~/qnx800/qnxsdp-env.sh && ports/phonon/build.sh build)
make BUILD=build-qnx ttsd CC="qcc -Vgcc_ntox86_64"
# on QNX, with cabaudio running; the model folder holds voices/Trevor.safetensors
./ttsd -m /data/models/phonon-31m-en -v Trevor
echo "You can drive for five hours and twenty minutes." > /dev/tts
```
