#!/usr/bin/env python3
"""Render the Spanish driver requests (tools/spanish/lines.txt) as WAV clips
with Kokoro v1.0 (voice em_alex), for the Spanish test in docs/G6-brain-on-qnx.md.

  make_spanish_clips.py KOKORO_MODEL_DIR OUT_DIR tools/spanish/lines.txt

Needs kokoro-onnx (pip). Writes OUT_DIR/es1.wav ... es6.wav; stream them with
tools/micbridge/micbridge.py es1.wav ... es6.wav --gap 7.
"""
import sys, wave, numpy as np
from kokoro_onnx import Kokoro
md, out = sys.argv[1], sys.argv[2]
k = Kokoro(f"{md}/kokoro-v1.0.onnx", f"{md}/voices-v1.0.bin")
lines = [l.rstrip("\n") for l in open(sys.argv[3]) if l.strip()]
for i, text in enumerate(lines):
    s, sr = k.create(text, voice="em_alex", speed=1.0, lang="es")
    pcm = (np.clip(s, -1, 1) * 32767).astype(np.int16)
    with wave.open(f"{out}/es{i+1}.wav", "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(sr); w.writeframes(pcm.tobytes())
    print(i + 1, round(len(s) / sr, 2), text)
