# G2: voice-out on QNX

**Goal.** Get spoken audio out of the QNX target, so the co-driver can talk.

**Result: done.** The QNX target streams 16-bit PCM over UDP to a listener
that plays it. Verified end to end on the QNX 8.0 VM: a Trevor speech clip was
streamed from QNX to the host and arrived byte for byte, all 276 packets, zero
loss.

## The approach, and why

The QNX image built for the demo (`mkqnximage`) has no audio stack: no
`io-audio`, no `deva-ctrl-*` driver, no ALSA. Driving QEMU's emulated sound
card from QNX is a known rabbit hole and proves nothing about the product, so
voice-out is split the way real hardware already splits it:

- **QNX produces the samples.** The co-driver synthesises speech and emits raw
  PCM. That is the part that has to run on the target, and it does.
- **A codec consumes the samples.** On a real cab that is the head-unit audio
  codec. In the VM there is no codec, so the samples are streamed to the host
  and the host speaker plays them.

This keeps the QNX side free of any sound driver and makes the audio path the
same shape in the demo and on real hardware: synthesise, then hand PCM to
whatever plays it.

## Wire format

`src/audio/pcm_wire.h`, little endian, one UDP packet per message:

| field | bytes | notes |
|---|---|---|
| magic `VA`, version | 3 | |
| type | 1 | START / DATA / END |
| seq | 4 | counts every packet in the stream from 0 |
| sample_rate | 4 | START |
| channels, bits | 2 | START (16-bit) |
| n_bytes | 2 | DATA: PCM bytes that follow |
| PCM | n_bytes | DATA only, up to 1024 per packet |

A stream is START, then DATA packets in sequence, then END. `sayout` paces the
DATA packets to real time (`chunk_frames / rate`) so a slow link does not have
to buffer the whole clip.

## Pieces

- `src/audio/pcm_wire.{h,c}` — the format, pure C11, shared by the streamer and
  the host tests. Round-tripped by `tests/test_pcm_wire.c` (4 tests).
- `src/audio/sayout.c` — QNX side: reads a 16-bit PCM WAV, streams it. Sockets
  are in `libsocket` on QNX (`-lsocket`).
- `tools/playout/playout.py` — host side: receives a stream and plays it with
  `aplay` or `pw-play`, or saves it to a WAV for verification.

## How it was checked

- `make test` on the host: the 4 `pcm_wire` round-trip checks pass, alongside
  the existing HOS, duty-log, J1939 and drive-sim suites.
- `sayout.c` builds clean under `clang -fsanitize=address,undefined`.
- Host loopback: `sayout` to `playout --save`, received PCM equals the source
  byte for byte (280320 bytes).
- On QNX: `sayout` built with `qcc -Vgcc_ntox86_64 ... -lsocket`, copied to the
  VM, streamed the Trevor clip to the host at `10.0.2.2:47200`. The host
  received 280320 bytes, all 276 packets in order, byte-for-byte equal to the
  source; RMS 1927, peak 18655 (real speech, not silence).

## What produces the PCM

The clip used here (Trevor, 24 kHz mono) was rendered off-target with Phonon.
Live synthesis on the QNX target is the next step: the Phonon engine is Rust
and builds for `x86_64-pc-nto-qnx800`, which needs the Rust toolchain
installed. Until that is in place, pre-rendered phrases stream through this
exact path, so voice-out is already a working, demonstrable leg.
