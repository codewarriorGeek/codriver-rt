# G11: Loomy in cab noise

How well does the voice front end (voiced: voice activity detection,
Parakeet speech recognition, the "Loomy" wake word) and the tool choice
(brain) hold up when the requests are spoken into real vehicle noise? All
runs on QNX 8.0 (QEMU/KVM, 4 vCPU), the full stack up under warden, the
cruise scenario driving (100 km/h, no hazards).

## Test

`tools/noise/make_noise_streams.py` builds 7.5-minute streams: continuous
vehicle noise with one sentence spoken into it every 8 s.

| Slots per stream | |
|---|---|
| 20 English requests that must wake Loomy | 5 phrasings ("Loomy, where can I park tonight?", "Where can I park tonight, Loomy?", "Loomy.", ...) in 4 voices |
| 6 Spanish requests that must wake Loomy | the six lines of the Spanish test (G6) |
| 24 mentions and sound-alikes that must not | "Tell Loomy hello.", "It's a gloomy day out here.", "Hey Louie, over here.", ... in 2 voices |
| 6 noise only | |

Voices are synthetic (Phonon and Kokoro), so they do not raise their voice
in noise as people do (the Lombard effect); real drivers would be a few dB
easier to hear.

**Noise.** Not in this repository; fetched from:

- **Truck:** [Vehicle Interior Sound Dataset](https://zenodo.org/records/5606504)
  (Akbal, Tuncer, Dogan, 2021; CC BY 4.0), class 6 "truck": 900 clips of
  truck-interior sound recorded from point-of-view driving videos, 35.8 min,
  joined in order with 50 ms crossfades.
- **Bus:** [DEMAND](https://zenodo.org/records/1227121) TBUS, channel 1:
  inside a public transit bus, 5 min.

**Level.** The signal-to-noise ratio (SNR) compares the speech power over its
active frames with the noise power. First set broadband, then, because 99% of
this noise's power lies below 300 Hz (engine and road rumble, where speech
has little energy), **A-weighted, dB(A)**: the hearing-based scale cab noise
is quoted in. A truck cab at highway speed is about 65 to 75 dB(A), and a
raised voice at a dashboard microphone is similar, so +5 to -5 dB(A) is the
realistic range.

Score: `tools/noise/score_noise.py` matches voiced's events to the slots by
time and brain's routed requests to voiced's commands by text.

## Results

**Broadband SNR** (`docs/evidence/G11-noise/broadband_no_filter.txt`):

| Noise | SNR | English heard | right tool | Spanish heard | right tool | false wakes |
|---|---|---|---|---|---|---|
| truck | 10, 5, 0 dB | 20 of 20 each | 16 of 16 each | 6 of 6 each | 6 of 6 each | 0 |
| bus | 10, 5 dB | 20 of 20 each | 16 of 16 each | 6 of 6 each | 6 of 6 each | 0 |
| bus | 0 dB | 17 of 20 | 13 of 16 | 6 of 6 | 6 of 6 | 1 of 30 |

**A-weighted SNR, before and after a high-pass filter**
(`aweighted_no_filter.txt`, `aweighted_highpass200.txt`):

| Noise | SNR | Heard, no filter (of 26) | Heard, 200 Hz high-pass (of 26) | Right tool, high-pass (of 22) | false wakes |
|---|---|---|---|---|---|
| truck | 10 dB(A) | 24 | 23 | 19 | 0 |
| truck | 5 dB(A) | 1 | 17 | 13 | 0 |
| truck | 0 dB(A) | 0 | 10 | 10 | 0 |
| truck | -5 dB(A) | 0 | 0 | 0 | 0 |
| bus | 0 dB(A) | 1 | 1 | 1 | 0 |
| bus | -5 dB(A) | 1 | 0 | 0 | 0 |

"Heard" counts requests that woke Loomy (English plus Spanish; 4 of the 26
are the bare name, which has no tool). **Every request that was heard went to
the right tool: 195 of 195 across all 18 streams.** Across the same streams, no mention, sound-alike or noise-only
slot woke Loomy except the one broadband bus case (see below).

## What we learned

1. **The voice activity detector failed first.** At truck 0 dB(A) without
   the filter, Silero VAD never once marked speech: nothing reached the
   recogniser. voiced now runs a **200 Hz high-pass filter** (4th-order
   Butterworth, `src/voiced/hpf.c`, `-H 200`) before detection and
   recognition, the usual first stage in vehicle voice systems. It took
   truck 5 dB(A) from 1 to 17 heard and 0 dB(A) from 0 to 10.
2. **Then the name is the weak link, not the request.** With a debug flag
   (`voiced -d`, off by default so speech not addressed to Loomy is never
   logged) the heard text shows the requests survive almost word for word
   ("where can I park tonight?", "cuánto combustible me queda") while the
   short, unusual name becomes Luna, Looney, Lu, Gloomy, "Blue me" or
   vanishes (`heard_truck_0dBA_highpass200.log`). Word error on the requests
   that were heard stays at 0 to 7%.
3. **It fails safe.** Noise never produced a false wake; missed requests are
   simply not heard, and the safety path is unaffected.
4. **Two wake-matcher fixes** from these logs (host tests, not yet re-measured
   on QNX):
   - "Looney", "Loony" and "Luna" count as the name, but only when set off by
     punctuation right after ("..., Luna?"), so "Looney Tunes is on." does not
     wake it. On the logged transcripts this would add 3 of 18 and 2 of 20
     misses, with 0 new false wakes.
   - After a bare "Loomy", a sentence that mentions the name without calling
     it ("Loomy is pretty smart for a truck.") is no longer taken as the
     follow-up request. That was the one broadband false wake.
5. **Bus noise at 0 dB(A) is beyond this front end.** The real fix is an
   acoustic wake-word detector that listens for the sound of "Loomy" rather
   than reading it from a transcript. sherpa-onnx's keyword spotter, which we
   ported to QNX 8.0 (the companion repository sherpa-onnx-qnx), does
   exactly that; adding it to voiced is the next step, along with a
   microphone array with beamforming on real hardware.

## Reproduce

```
make_noise_streams.py OUT --truck VISC_TRUCK_DIR --bus TBUS/ch01.wav \
    --name CLIPS/name --spanish CLIPS/spanish [--aweight] [--snr 10 5 0 -5] [--only truck]
tools/qnx/stack_up.sh
tools/noise/run_noise_test.sh OUT truck_0dBA ...
tools/noise/score_noise.py OUT truck_0dBA ...
```

The clips come from `tools/micbridge/make_wake_clips.py OUT name` and
`tools/spanish/make_spanish_clips.py`.
