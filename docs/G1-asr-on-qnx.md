# Gate G1 (part 1): speech recognition on QNX

Date: 2026-11-17. Result: **ASR and VAD pass on QNX**; TTS is still open.

## Build
- whisper.cpp from qnx-ports, commit `caae177d` (the source of the aports recipe). It is cross-compiled with the same toolchain file as llama.cpp (`ports/llama.cpp/qnx-x86_64.cmake`), as a static build with AVX2 and `-lsocket`.
- One patch, `ports/whisper.cpp/0001-qnx-phys-pages.patch`: QNX has no `_SC_PHYS_PAGES`, so the size of `/proc` is used as free RAM.
- This build also has `parakeet-cli` (NVIDIA Parakeet TDT 0.6B v3) and the Silero VAD.

## Test clips
- Three driver questions spoken by Phonon (Trevor), at 16 kHz mono, about 3.5 s each.
- Each clip in two versions: clean, and mixed with brown noise as cab road noise.

## Results on QNX (QEMU/KVM, 4 threads)

| Engine | Model | Correct (6 clips) | Compute per clip (model resident) | Model load |
|---|---|---|---|---|
| **Parakeet TDT 0.6B v3** | q4_k, 416 MB | **6/6 exact, incl. "Co-Driver"** | about 0.5 s (encode 230-350 ms) | 2.2-2.5 s |
| Whisper base.en | q5_1, 60 MB, `-ac 256` | words 6/6, wake word mangled 3/6 ("coderiver") | about 0.26 s | 2.9 s |
| Whisper small.en | q5_1, 190 MB, `-ac 256` | words 6/6, wake word mangled 2/6 | about 0.55 s encode | about 3.5 s |
| Silero VAD v6.2 | 0.9 MB | 2 speech segments found in a noisy 4.3 s clip | 178 ms per 4.3 s of audio | - |

Notes:
- Without `-ac 256`, Whisper encodes a full 30 s window (4-7 s per clip). With it, Whisper base is the fastest option.
- Model load dominates a one-shot CLI run, so `voiced` must keep the model resident.
- **Choice:** Parakeet for the transcript, because it is exact and fast enough for a reply after the end of speech. Whisper base (`-ac 256`) is the fallback if CPU is short while the LLM runs.

## Open: text to speech on QNX
- Plan: port Phonon (`gradium-ai/xn-ptts`, MIT/Apache-2.0, pure Rust on the `xn` tensor library) through its C API (`ptts-ffi`, streaming PCM callback) to the Rust target `x86_64-pc-nto-qnx800`. This needs a nightly Rust toolchain with `rust-src` (build-std), and the `hf` feature must be switched off (load the model from local files).
- Fallbacks: Kokoro or Piper on onnxruntime (aports has an onnxruntime 1.24.4 recipe for QNX), or pre-rendered phrase audio.
