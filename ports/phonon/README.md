# Phonon text-to-speech on QNX 8.0

[Phonon](https://github.com/gradium-ai/xn-ptts) (Gradium, MIT or Apache-2.0)
is a small on-device text-to-speech model with a Rust runtime and a C
interface (`ptts-ffi`). This folder builds that C interface for QNX 8.0
x86_64, so `ttsd` (`src/ttsd/ttsd.c`) can speak on the target itself.

```
ports/phonon/build.sh prepare            # on the host: clone, patch, configure
source ~/qnx800/qnxsdp-env.sh
ports/phonon/build.sh build              # in the SDP shell; V3=1 for AVX2/FMA
make BUILD=build-qnx ttsd CC="qcc -Vgcc_ntox86_64"       # links the library into ttsd
```

Tested with Rust nightly 1.102.0 (2026-12-03), xn-ptts at `389ae22`, QNX SDP 8.0.

## What the port needed

| Problem | Fix |
|---|---|
| Rust's QNX 8 target is `x86_64-pc-qnx` (renamed from `x86_64-pc-nto-qnx800`) and is tier 3: no prebuilt standard library | build it with `-Zbuild-std` on nightly with `rust-src`; link with `qcc` (`cargo-config.toml`) |
| `getrandom` 0.3 does not know `target_os = "qnx"` | `--cfg getrandom_backend="rdrand"`: the CPU's RDRAND instruction (x86 only) |
| `libc` 0.2.186 (the version Phonon locks) has no QNX 8 bindings | `cargo update -p libc --precise 0.2.191`, the version Rust's own standard library uses |
| `memmap2` calls `madvise`, which `libc` does not declare for QNX | `memmap2-0.9.10-qnx.patch`: call QNX's `posix_madvise` with the POSIX advice values (they differ from Linux's) and set `errno` from its return value |
| Upstream builds with `target-cpu=native` | dropped: the default build runs on any x86-64 CPU; `V3=1` targets x86-64-v3 (AVX2, FMA) |

No change to Phonon's own code was needed.

## Results on QNX (QEMU/KVM, 4 vCPU, 2 synthesis threads)

| Build | First audio | Real-time factor |
|---|---|---|
| generic x86-64 | 124-249 ms (warm) | 0.24-0.28 |
| x86-64-v3 (AVX2, FMA) | 101-127 ms | 0.20-0.22 |

Real-time factor is synthesis time divided by audio length: 0.25 means a
4-second answer takes 1 second to make. The first utterance after loading
is slower (about 850 ms to first audio), so `ttsd` speaks a silent warm-up
sentence at start-up.

Round trip: text spoken by Phonon on QNX and transcribed by Parakeet on QNX
came back word for word ("You can drive for 5 hours and 20 minutes before
your next break. The next truck stop with open parking is 42 miles ahead.").
