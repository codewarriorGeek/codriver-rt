# Mic bridge: cab microphone to voiced

The QNX image in the demo VM has no audio stack, so the microphone is on the
host. `micbridge.py` streams its PCM to `voiced` on the QNX target in the
voice-out packet format (`src/audio/pcm_wire.h`): 16 kHz mono 16-bit, 512
samples (one 32 ms VAD frame) per packet.

```
python3 tools/micbridge/micbridge.py talk.wav            # replay a WAV in real time
python3 tools/micbridge/micbridge.py a.wav b.wav --gap 2 # several, with pauses
python3 tools/micbridge/micbridge.py --mic               # live microphone (arecord)
```

By default the audio goes to `127.0.0.1:47300`, which the VM forwards to
`voiced`. Input WAVs are mixed to mono and resampled to 16 kHz.

`make_convo.py OUT` renders the G3 test conversation in Trevor's voice with
Phonon: `convo_clean.wav`, `convo_noisy.wav` (road noise at -10 dB) and
`expected.json`. See `docs/G3-voiced-on-qnx.md`.

`make_wake_clips.py OUT [greeting|name]` renders the wake-word test clips
in four voices, clean and noisy. Transcribe them with `parakeet-cli` on QNX
and score the text with `tools/wakecheck/wakecheck.c`, which runs the same
`src/voiced/wake.c` as `voiced`.
