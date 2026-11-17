# Gate G0: an LLM running on QNX

Date: 2026-11-17. Result: **passed**.

## Setup
- QNX SDP 8.0 (8.0 Build 141), QEMU x86_64 image from `mkqnximage`, KVM, 4 vCPUs, 6 GB RAM.
- Host: AMD Ryzen AI 9 HX 370.
- llama.cpp b9006, cross-compiled with `qcc`/`q++` (toolchain file in `ports/llama.cpp/`). It uses the qnx-ports aports patches 0002 and 0003, plus two fixes:
  - **Memory query:** SDP 8.0 Build 141 has no `mem_info_t`, so the size of `/proc` is used as free RAM.
  - **Sockets:** link with `-lsocket`.
- Static build with AVX2, FMA and F16C, and no OpenMP.

## Results (`llama-bench -t 4 -p 256 -n 64 -r 2`)

| Model (licence) | File | Prompt t/s | Generate t/s |
|---|---|---:|---:|
| Qwen3.5 0.8B Q4_0 (Apache-2.0) | 527 MiB | 286 | 60 |
| Qwen3.5 2B Q4_K_M (Apache-2.0) | 1.18 GiB | 97 | 31 |
| Gemma 4 E2B Q4_0 (Apache-2.0) | 2.63 GiB | 78 | 21 |

Notes:
- The bartowski Qwen3.5-2B GGUF fails on b9006 (missing tensor `blk.24.ssm_conv1d.weight`). Use the unsloth file instead.
- In a sample HOS question, the 2B model answered wrongly ("take the break now", when about 20 minutes of driving were left). This supports the design: hosd computes the clocks deterministically, and the LLM only phrases them.
