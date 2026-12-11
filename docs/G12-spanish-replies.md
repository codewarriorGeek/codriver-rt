# G12: Spanish questions get spoken Spanish answers

Before this step a Spanish-speaking driver was heard and the request was
routed (G6: 6 of 6), but Loomy answered in English. Now the answer is spoken
in Spanish, by a Spanish voice, on QNX 8.0, offline.

## How it works

1. **brain decides the language** of each request (`is_spanish()` in
   `src/brain/brain.cpp`): accents, ñ, ¿ ¡, or at least two common Spanish
   words outnumbering English ones. On the 6 Spanish transcripts and the 37
   English requests we test with (27 route-eval lines plus 10 more), it gets
   6 of 6 and 0 of 37 wrong.
2. **The model answers in Spanish.** For a Spanish request the user turn ends
   with "Answer in Spanish." The system prompt and its saved snapshot are
   unchanged, so English requests are processed exactly as before. The fact
   check is the same: every number spoken must come from the tools or the
   driver's words (Spanish "1.060" counts as 1060). If the model's answer
   fails it, a **Spanish template** is spoken instead ("Puedes manejar 2 horas
   y 30 minutos antes de tu descanso obligatorio de 30 minutos."). An answer
   cut off by a safety alert is repeated afterwards with "Antes preguntaste
   por ...". Clause streaming splits Spanish answers at Spanish joining words
   (antes, con, que, y, hasta, ...).
3. **Spanish text goes to ttsd tagged `[es] `.** ttsd speaks it with the
   Piper voice es_MX-ald-medium (vits-piper, 22,050 Hz) through the
   sherpa-onnx C API, from the companion port (sherpa-onnx-qnx). The audio is
   resampled to cabaudio's 24,000 Hz (`src/ttsd/resample.c`) and goes through
   the same queue, priority (SCHED_SPORADIC 12/4) and cut handling as the
   English voice, so a collision warning still cuts it off at once.
4. **Text to phonemes, on the target.** sherpa-onnx 2.0 no longer contains
   espeak-ng, and a Piper voice needs the phonemes its training used.
   `src/ttsd/es_g2p.c` (about 700 lines of C, no dependencies) writes them
   from rules: seseo and yeísmo (Latin American), b/d/g softened between
   sounds, n before b, p, f (m) and g (ŋ), stress from the written accent or
   the usual rule, unstressed function words, secondary stress on long words,
   the two stresses of "-mente" adverbs. Numbers become words with the right
   gender ("una hora", "veintiún minutos", "doscientas millas", "58 por
   ciento", "1,060" and "1.060" as "mil sesenta"). The Ohio Turnpike's plaza
   names ("Great Lakes", "Brady's Leap") have hand-written pronunciations, as a
   Spanish speaker says them.

QNX detail: the QNX dynamic linker did not expand `$ORIGIN` in onnxruntime's
own library search path, so onnxruntime could not find its protobuf library.
warden now accepts `NAME=value` words before a command, as a shell does, and
`data/warden.conf` gives ttsd `LD_LIBRARY_PATH=/data/sherpa/lib`; no other
service sees it.

## Results

**Pronunciation, compared with espeak-ng** (`tools/spanish/check_g2p.py`):

| Text | Words identical to espeak-ng es-419 |
|---|---|
| 30 CoDriver-style answers (`tools/spanish/g2p_corpus.txt`, used while writing the rules) | 366 of 370; the 4 differences are 3 place-name entries chosen on purpose ("Great Lakes", "Ohio") and espeak keeping "¿" |
| 15 general sentences, not used while writing the rules (`g2p_heldout.txt`) | 165 of 166 ("Chihuahua") |

Host tests: `tests/test_es_g2p.c`, 29 checks (numbers, sentences, place names,
resampling), clean under ASan/UBSan.

**End to end on QNX 8.0** (QEMU/KVM, 4 vCPU, full stack under warden,
2026-12-11): the six Spanish requests of the G6 test (synthetic voice, Kokoro
em_alex) spoken during `tools/drive-sim/scenarios/spanish_drive.json` (the
money-shot drive without its English line: hard braking ahead at 34 s).
Run 2, after the place-name fix (`docs/evidence/G12-spanish/qnx_logs_run2.txt`):

| # | Driver (Parakeet heard) | Tool | Loomy said (brain log) | Cab speaker, transcribed by Whisper small (es) |
|---|---|---|---|---|
| 1 | cuántas horas puedo manejar hoy? | hos | Puedes manejar 2 horas y 30 minutos más antes de que te requiera un descanso obligatorio. | Puedes manejar dos horas y 30 minutos más antes de que te requiera un descanso obligatorio |
| 2 | dónde puedo estacionar esta noche? | parking | Puedes estacionarte en el Great Lakes, a 10 millas adelante, pero no hay información sobre cuántos espacios están libres. | Puedes estacionarte en el Great Lakes a 10 millas adelante pero no hay información sobre cuántos ... (the next request replaced the rest, as designed) |
| 3 | cuánto combustible me queda. | fuel | Tiene 1060 millas de combustible con el nivel actual del 58%. | Tiene 1060 millas de combustible con el nivel actual del 58% |
| 4 | A qué velocidad voy? | vehicle | Estoy viajando a 62 millas por hora. (cut by the collision warning) | Estoy viajando ... |
| 4 again | | vehicle | Antes preguntaste por el camión. Estoy viajando a 37 millas por hora. | Antes preguntaste por el camión, estoy viajando a 37 millas por hora |
| 5 | cuando tengo que tomar mi descanso. | hos | Tienes 2 horas y 29 minutos de tiempo restante antes de tu descanso obligatorio. | Tienes dos horas y 29 minutos de tiempo restante antes de tu descanso obligatorio |
| 6 | hay una parada de camiones cerca. | parking | Hay una parada de camiones cerca: Great Lakes, a 9 millas adelante. | Hay una parada de camiones seca, Great Lakes a 9 millas adelante |

**6 of 6 Spanish requests answered in spoken Spanish**, all routed to the
right tool, every answer from the model (no template needed) and through the
fact check. The answer cut by the collision warning was repeated in Spanish
afterwards, with the speed at that moment (37 mph after braking). Whisper,
a recogniser independent of the one CoDriver listens with, wrote back the
spoken answers almost word for word; its only slips were "seca" for "cerca"
and, in run 1, before the place-name entries, "GRAT la que es" for "Great
Lakes".

Speed of the Spanish voice on QNX (12 clauses, ttsd log): real-time factor
0.05 to 0.10, first audio 121 to 414 ms after the text arrived (onnxruntime
built with `-Wa,--divide`, see the sherpa-onnx-qnx repository).

Recording of the cab speaker (run 2): `docs/evidence/G12-spanish/cab_speaker_run2.ogg`.

## Limits

- The model's Spanish is not always natural: it says "Estoy viajando" ("I am
  travelling") for "you are going", and switches between "tú" and "usted"
  (answers 3 and 5). The facts are right; the wording is a 2B model's.
- Test speech is synthetic (one Kokoro voice); real Spanish-speaking drivers
  and accents are not tested yet.
- Safety alerts stay English (pre-recorded clips); a Spanish set chosen by a
  driver setting is a small next step.
- Not yet run on the secure image: the security policy may need to allow
  ttsd to load libraries from `/data/sherpa/lib`.

## Reproduce

```
make test                                                   # includes test_es_g2p
tools/spanish/check_g2p.py tools/spanish/g2p_corpus.txt     # with a Python that has phonemizer + espeakng_loader
make BUILD=build-qnx ttsd brain warden CC="qcc -Vgcc_ntox86_64" CXX="q++ -Vgcc_ntox86_64_cxx" NETLIBS=-lsocket
tools/qnx/stack_up.sh
tools/demo/drive_and_talk.py tools/drive-sim/scenarios/spanish_drive.json OUT \
    --clip 3 es1.wav --clip 12 es2.wav --clip 21 es3.wav --clip 30 es4.wav --clip 64 es5.wav --clip 74 es6.wav
PYTHONPATH=~/hackathons/tools/stt-lib tools/spanish/transcribe_es.py OUT/speaker.wav
```

The Spanish clips come from `tools/spanish/make_spanish_clips.py`; the voice
from the sherpa-onnx release `vits-piper-es_MX-ald-medium`, copied to
`/data/sherpa/models/` on the target.
