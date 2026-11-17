# G3: voiced, the speech front end, on QNX

Date: 2026-11-17. Result: **`voiced` runs on QNX 8.0 as a service.** It
listens to the cab microphone, cuts utterances, transcribes them with the
models kept resident, and answers only to "Hey Loomy". In the test
conversation it handled **6 of 6 lines as expected, clean and with road
noise**, and every request was transcribed word for word. It runs under
**SCHED_SPORADIC**, and the scheduler logs show that speech recognition steps
down below a higher-priority task once its budget is spent.

## What it does

```
host mic / WAV --UDP (VA packets, 16 kHz)--> voiced on QNX
    Silero VAD, one probability per 32 ms frame
    endpointer: start after 96 ms of speech, end after 608 ms of silence
    Parakeet TDT 0.6B v3, once per utterance, model resident
    wake word on the transcript
  --> JSON events on stdout and, with -o HOST:PORT, UDP to the brain
```

- **Audio in:** the QNX image has no audio stack (see G2), so the microphone
  sits on the host and `tools/micbridge/micbridge.py` streams its PCM in the
  same `VA` packet format that voice-out uses. On a real cab the head unit's
  audio service plays this role.
- **Endpointing** (`src/voiced/endpoint.c`) uses hysteresis: 0.5 to start,
  0.35 to stay in speech, so a breath or a short pause does not cut the
  sentence. It keeps 320 ms of audio before the first speech frame, so the
  first syllable is not clipped. It drops bursts under 256 ms (bumps,
  clicks) and cuts any utterance at 15 s.
- **Wake word** (`src/voiced/wake.c`): **"Hey Loomy"** (or "Hi", "OK",
  "Okay" Loomy) **at the start** of the utterance. A short name wakes by
  accident more easily, so the greeting is required. "Hey Loomy" on its own
  arms an 8 s window, and the next utterance is taken as the request.
- **Privacy:** an utterance without the wake word is reported only as
  `{"ev":"ignored","speech_ms":...}`. Its text is never printed, logged or
  sent.

## Results on QNX (QEMU/KVM, 4 vCPU, 4 ASR threads)

Test conversation: `tools/micbridge/make_convo.py` renders six lines in
Trevor's voice (Phonon, on the host), 28.6 s in all, once clean and once with
brown noise about 10 dB below the speech running through the whole track,
pauses included.

| # | Driver says | Expected | Clean | Noisy |
|---|---|---|---|---|
| 1 | Hey Loomy, how many hours can I still drive today? | request | exact | exact |
| 2 | Looks like the rain is finally clearing up out here. | ignored | ignored | ignored |
| 3 | Hey Loomy. | wake, arm | wake | wake |
| 4 | Where is the next truck stop with open parking? | request (follow-up) | exact | exact |
| 5 | Okay Loomy, what is my fuel range right now? | request | exact | exact |
| 6 | That driver ahead keeps changing lanes. | ignored | ignored | ignored |

- **ASR time per request:** 370 to 590 ms for 2.6 to 3.5 s of speech.
- **Reply latency:** the reply is ready about 0.6 s of hangover plus 0.4 to
  0.6 s of ASR after the driver stops talking, so about 1 to 1.2 s.
- **Models loaded:** in 4.4 s at start-up, then kept resident. Nothing is
  dropped, and no UDP gaps occurred.
- Raw logs: `docs/evidence/G3-voiced/voiced_{clean,noisy}.log`, scored against
  `expected.json`.

## Wake word: how "Loomy" is heard

"Loomy" is not a dictionary word, so I measured how Parakeet spells it on QNX
before choosing the accepted spellings. `tools/micbridge/make_wake_clips.py`
renders three wake phrases in four Phonon voices (Trevor, Alfie, Hugh,
Hadley), each clean and with road noise, plus four sound-alikes.

| Heard as | Clips (of 24) |
|---|---|
| Lumi | 16 |
| Loomy | 3 |
| Loumi | 2 |
| Loomie | 1 |
| "Halo me" (missed) | 2 |

- **Woke on 22 of 24.** Every full request worked, in all four voices, clean
  and noisy. The two misses are one clip, the British voice Hugh saying a bare
  "Hey Loomy.", which Parakeet fused into "Halo me". It is left unmatched
  rather than fitted to the test.
- **False wakes: 0 of 8.** None of "Hey Louie", "Hey Louis", "This cab is
  really roomy", "Hey you, me first" or "Hey, look at me" woke it, clean or
  noisy.
- Per-clip transcripts: `docs/evidence/G3-voiced/wake_loomy.txt`.

## Scheduling: ASR cannot starve the safety path

`voiced` sets SCHED_SPORADIC on itself before it loads the models: priority 15
with a 60 ms budget per 100 ms, falling to priority 5 when the budget is spent.
The worker threads that ggml creates for each inference inherit the policy.

`pidin -p voiced`, sampled continuously while one request was transcribed
(`docs/evidence/G3-voiced/sporadic_threads.txt`), shows the main thread and
all three workers alternating between `15s` and `5s`, where `s` means
sporadic. The sampler itself was a busy shell loop at the default priority 10.
Each time `voiced` dropped to 5, the priority-10 loop took the CPU, and that
request took 3.1 s instead of about 0.55 s. That is the intended trade: any
task above priority 5, such as the guardian and its hazard alert, keeps its
CPU, and speech recognition only finishes later.

To do: tune the budget once `brain` (the LLM) is in. Recognition and
generation will then share the four cores, and the reply deadline has to be
met with the safety path idle.

## Pieces

- `src/voiced/voiced.cpp`: the service (C++17, links the QNX static
  `libparakeet`, `libwhisper` and ggml).
- `src/voiced/endpoint.{h,c}` and `src/voiced/wake.{h,c}`: pure C, tested on
  the host by `tests/test_voiced.c` (5 tests, also clean under ASan/UBSan).
- `tools/micbridge/micbridge.py`: streams WAV files, or a live `arecord`
  microphone, to `voiced`.
- `tools/micbridge/make_convo.py`: renders the test conversation and the
  expected outcomes.

## Run it

```
# QNX (VM forwards host udp/47300 to the guest; see ~/qnx/vm/run.sh)
./voiced -m /data/models/parakeet-v3-q4_k.bin -v /data/models/silero-v6.2.0.bin -t 4
# host
python3 tools/micbridge/micbridge.py convo_noisy.wav --gap 0     # or --mic
```

Build: `make voiced CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket`.
