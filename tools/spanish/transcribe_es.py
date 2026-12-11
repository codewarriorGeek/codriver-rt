#!/usr/bin/env python3
"""Transcribes a cab-speaker recording in Spanish, with timestamps, using
faster-whisper "small" (multilingual), a recogniser independent of the
Parakeet model CoDriver itself listens with.

    PYTHONPATH=~/hackathons/tools/stt-lib transcribe_es.py speaker.wav [OUT.txt]
"""
import sys, wave
import numpy as np
from faster_whisper import WhisperModel

path, out = sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else None
w = wave.open(path)
sr, ch = w.getframerate(), w.getnchannels()
a = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float32) / 32768
if ch > 1:
    a = a.reshape(-1, ch).mean(axis=1)
if sr != 16000:
    a = np.interp(np.arange(0, len(a), sr / 16000), np.arange(len(a)), a).astype(np.float32)
m = WhisperModel("small", device="cpu", compute_type="int8", cpu_threads=6)
segs, info = m.transcribe(a, language="es", vad_filter=True, beam_size=5)
lines = [f"[{s.start:6.1f} - {s.end:6.1f}] {s.text.strip()}" for s in segs]
text = "\n".join(lines)
if out:
    open(out, "w").write(text + "\n")
print(f"duration {info.duration:.1f} s, {len(lines)} segments")
print(text)
