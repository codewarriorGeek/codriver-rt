# Claims and how to reproduce them

Every number this project states, with the command that reproduces it. A claim that is not here is not made.
Target: QNX 8.0 (SDP 8.0, Build 141) on QEMU x86_64, 4 CPUs, 6 GB RAM, built with `qcc -Vgcc_ntox86_64`.

## Measured

| Claim | Result | Reproduce | Evidence |
|---|---|---|---|
| Host test suite passes | 72 tests and 16 fact-check cases, 0 failures (9 suites); clean under ASan/UBSan | `make test` | console output |
| Small LLM generates on QNX | Qwen3.5 2B at 31 tokens/s, 0.8B at 60 tokens/s, Gemma 4 E2B at 21 tokens/s (4 threads) | see `docs/G0-llm-on-qnx.md` | `docs/G0-llm-on-qnx.md` |
| Speech recognition on QNX | Parakeet TDT 0.6B v3 q4_k: 6 of 6 test lines exact, about 0.5 s per line | see `docs/G1-asr-on-qnx.md` | `docs/G1-asr-on-qnx.md` |
| Voice pipeline end to end on QNX | 7 of 7 conversation lines handled as expected, clean and with road noise; ASR 320-450 ms for 2.5-3.5 s of speech | see `docs/G3-voiced-on-qnx.md` | `docs/evidence/G3-voiced/voiced_clean.log`, `voiced_noisy.log` |
| Wake by name alone ("Loomy, ...", "..., Loomy?") | woke on 40 of 40 (4 voices, clean and noisy, synthetic speech); false wakes 0 of 48 (mentions and sound-alikes) | `make_wake_clips.py OUT name`, `parakeet-cli` on QNX, `tools/wakecheck` | `docs/evidence/G3-voiced/wake_name_only.txt` |
| Wake with a greeting ("Hey Loomy") | woke on 22 of 24 (4 voices, clean and noisy); false wakes 0 of 8 | see `docs/G3-voiced-on-qnx.md` | `docs/evidence/G3-voiced/wake_loomy.txt` |
| Safety alert path on QNX (single runs) | money-shot drive: FCW at t=35.70 s (TTC 2.63 s), first alert audio 383 µs after the vehicle frame arrived (second run 128 µs); 11,705 frames, 0 lost | `tools/qnx/safety_up.sh`, then `drivesim.py scenarios/money_shot.json --udp 127.0.0.1:47100` | `docs/evidence/G4-safety/money_shot_qnx.log` |
| Alert preempts the assistant | reply cut after exactly 3.000 s, alert intact sample for sample, sent 75 µs after the request | see `docs/G4-safety-path-on-qnx.md` | `docs/evidence/G4-safety/preempt_test.txt` |
| Live text to speech on QNX (Phonon, Trevor) | first audio 124-211 ms after the text arrives, real-time factor 0.24-0.25 (generic x86-64 build, 2 threads); AVX2 build about 110 ms and 0.21; spoken answer transcribed back word for word | `ports/phonon/build.sh`, `make ttsd`, `echo TEXT > /dev/tts` | `docs/G5-live-tts-on-qnx.md` |
| Assistant picks the right tool (brain, Qwen3.5 2B on QNX) | 27 of 27 requests; route 571 ms mean | `brain -m qwen35-2b-q4_k_m.gguf --eval tests/brain/route_eval.tsv` on QNX with the stack running | `docs/evidence/G6-brain/route_eval_qwen35_2b.txt` |
| Model's answers pass the fact check | 22 of 22 answers that needed a number (4 Dec, with the earlier, looser check: numbers only); phrase 1.45 s mean | same run | same file |
| Spoken question to spoken answer on QNX | 3 of 3 voice questions answered correctly; an answer refused during the collision warning was repeated after it ("Earlier you asked about fuel...") | `tools/qnx/stack_up.sh`, `tools/demo/drive_and_talk.py` (see `docs/G6-brain-on-qnx.md`) | `docs/evidence/G6-brain/voice_loop_*` |
| Spanish requests | 6 of 6 Spanish requests (synthetic voice) heard and routed to the right tool (answers were English then; spoken Spanish answers: next row); the first run heard 5 of 6, fixed in the wake matcher | `tools/qnx/stack_up.sh`, `drivesim.py money_shot`, `micbridge.py es1.wav ... es6.wav --gap 7` | `docs/evidence/G6-brain/spanish_requests.txt` |
| Spanish answers, spoken in Spanish on QNX | 6 of 6 Spanish requests answered by the Spanish voice (Piper es_MX via sherpa-onnx), all routed right and through the fact check; the answer cut by the collision warning was repeated in Spanish; an independent recogniser (Whisper small) wrote the answers back almost word for word; Spanish voice real-time factor 0.05 to 0.10, first audio 121 to 414 ms | `tools/qnx/stack_up.sh`, `drive_and_talk.py scenarios/spanish_drive.json OUT --clip ...`, `tools/spanish/transcribe_es.py` (see `docs/G12-spanish-replies.md`) | `docs/evidence/G12-spanish/` |
| Spanish pronunciation rules match espeak-ng | 366 of 370 words on CoDriver-style answers (the 4 differences are deliberate place names and "¿"), 165 of 166 on held-out sentences | `tools/spanish/check_g2p.py tools/spanish/g2p_corpus.txt` | `docs/evidence/G12-spanish/check_g2p_*.txt` |
| Requests in real truck and bus noise (A-weighted SNR, 26 per stream) | with the 200 Hz high-pass: truck 10 dB(A) 23 of 26 heard, 5 dB(A) 17, 0 dB(A) 10, -5 dB(A) 0; bus 0 dB(A) 1; without it truck 5 dB(A) 1, 0 dB(A) 0 | `make_noise_streams.py --aweight`, `run_noise_test.sh`, `score_noise.py` (see `docs/G11-cab-noise.md`) | `docs/evidence/G11-noise/aweighted_*.txt` |
| Requests in noise, broadband SNR | truck 10 to 0 dB and bus 10 to 5 dB: 26 of 26 heard; bus 0 dB: 23 of 26 | same, without `--aweight` | `docs/evidence/G11-noise/broadband_no_filter.txt` |
| Heard requests go to the right tool, in noise | 195 of 195 across 18 noise streams | same runs | same files |
| False wakes in noise | noise alone: 0 of 108 slots woke Loomy; mentions and sound-alikes: 1 of 432 (the follow-up case, fixed since) | same runs | same files |
| Response time, end of speech to first word of the answer | about 3.5 to 4 s (single runs) | same | `docs/evidence/G6-brain/voice_loop_money_shot_qnx.log` |
| Crashed safety monitor recovers fast | guardian killed with SIGSEGV mid-drive: restarted after 1 ms, ready 48 ms after the crash; the collision warning 15 s later fired normally (137 µs) | `tools/qnx/stack_up.sh`, then `slay -s SIGSEGV guardian` during `drivesim.py money_shot` | `docs/evidence/G7-warden/fault_money_shot_qnx.log` |
| Crashed assistant recovers | brain killed mid-answer: back in 12.9 s (model reload), "Assistant restarted" spoken; safety path unaffected | same run | same file |
| Assistant sandboxed by the QNX security policy | running brain refused 400 of 400 forbidden actions (CAN send, network, start a program, signal guardian; 100 each); without the policy 400 of 400 got through (4 Dec, brain as root, before telemetryd and the Spanish voice) | `tools/qnx/secure_rebuild.sh`, then `ask --probe 100` | `docs/evidence/G8-secpol/probe_results.txt` |
| The assistant cannot cancel or imitate a safety alert | the speaker service refuses SAFETY and COMPLIANCE requests from anyone but root: probe "cancel safety alerts on the speaker" refused 100 of 100 on the open image (no policy needed) | `tools/qnx/stack_up.sh`, then `ask --probe 100` | `docs/evidence/G8-secpol/probe_cabaudio_11dec.txt` |
| Speaker service crash during a drive | cabaudio killed with SIGSEGV: back in 27 ms, guardian reconnected, the collision warning 15 s later reached the speaker 320 µs after the frame | `slay -s SIGSEGV cabaudio` during `drivesim.py money_shot` | `docs/evidence/G7-warden/cabaudio_crash_11dec.txt` |
| Fact check catches wrong answers | 16 of 16 host cases, including six wrong answers a security review found (wrong clock, unit swapped, number words, the driver's own number) | `make test` (`tests/test_factcheck.cpp`) | console output |
| Normal operation under the policy | voice run 3 of 3 answered, collision warning 216 µs, guardian crash recovered in 48 ms | `tools/demo/drive_and_talk.py` on the secure image | `docs/evidence/G8-secpol/voice_loop_and_crash_under_policy.log` |
| Alert latency under load (harness, about 3,000 hazards each) | 2,999 to 3,000 of 3,000 hazards alerted; median frame-to-audio 104 µs idle, 198 µs with the LLM generating, 64 µs with every CPU saturated; p99 at most 427 µs | `tools/harness/run_latency.py OUT --seconds 180` | `docs/evidence/G9-latency/summary.md` |
| Without the priority design | same software at one priority: median 19.0 ms, p99 27.9 ms, 30 of 3,000 hazards never alerted | same run, config "naive" | same file |
| Voice-out stream QNX to host | 276 packets, 0 lost, byte-for-byte identical | see `docs/G2-voiceout-on-qnx.md` | `docs/G2-voiceout-on-qnx.md` |

## Planned (not yet measured; do not quote until moved up)

- Replay of a real public truck J1939/CAN log through the bus manager.
- Word accuracy on speech mixed with real truck cab noise recordings.

## What is real and what is simulated

- **Real:** QNX 8.0 running in QEMU; all models, the voice pipeline and the safety processes run on QNX itself.
- **Simulated:** the vehicle bus traffic comes from `tools/drive-sim/drivesim.py` (until the real-log replay above is done); the microphone and speaker are on the host and stream audio over UDP, because the QEMU image has no audio stack; test speech is synthesised.
