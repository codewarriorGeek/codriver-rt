#!/usr/bin/env python3
"""Compares CoDriver's Spanish phonemizer (src/ttsd/es_g2p.c) with espeak-ng.

espeak-ng's "es-419" voice is what the Piper voice es_MX-ald-medium was
trained on, so it is the reference. Needs a Python with phonemizer and
espeakng_loader (for example ~/hackathons/tools/tts-venv) and the host test
binary (make build/test_es_g2p).

    check_g2p.py CORPUS.txt [--bin build/test_es_g2p] [-v]

Numbers are spelled out by our normaliser first and the same words are given
to espeak, so the comparison is about pronunciation only. Prints the share of
words written identically and, with -v, every difference.
"""
import argparse, subprocess, sys
from phonemizer.backend.espeak.wrapper import EspeakWrapper
import espeakng_loader
EspeakWrapper.set_library(espeakng_loader.get_library_path())
EspeakWrapper.set_data_path(espeakng_loader.get_data_path())
from phonemizer.backend import EspeakBackend
from phonemizer.separator import Separator


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("corpus")
    ap.add_argument("--bin", default="build/test_es_g2p")
    ap.add_argument("-v", action="store_true")
    a = ap.parse_args()
    lines = [l.strip() for l in open(a.corpus, encoding="utf-8") if l.strip()]
    ours = subprocess.run([a.bin, "--print"], input="\n".join(lines) + "\n", capture_output=True, text=True,
                          check=True).stdout.splitlines()
    # espeak sees the same words: give it our normalised text (digits as words)
    norm = subprocess.run([a.bin, "--normalize"], input="\n".join(lines) + "\n", capture_output=True,
                          text=True, check=True).stdout.splitlines()
    b = EspeakBackend("es-419", preserve_punctuation=True, with_stress=True)
    ref = b.phonemize(norm, strip=True, njobs=1, separator=Separator(word=" ", phone=""))
    same = total = 0
    for text, o, r in zip(lines, ours, ref):
        ow, rw = o.split(), r.split()
        if len(ow) != len(rw):
            print(f"WORD COUNT {len(ow)} vs {len(rw)}: {text}\n  ours   {o}\n  espeak {r}")
        for x, y in zip(ow, rw):
            total += 1
            if x == y:
                same += 1
            elif a.v:
                print(f"  {x:24} espeak {y:24} | {text[:60]}")
    print(f"{same} of {total} words identical to espeak-ng ({100.0 * same / max(total, 1):.1f}%)")


if __name__ == "__main__":
    sys.exit(main())
