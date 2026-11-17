#!/usr/bin/env python3
"""Stream cab microphone audio to voiced on the QNX target over UDP.

The QNX image in the demo VM has no audio stack, so the microphone lives on
the host and its PCM is sent to voiced in the voice-out wire format
(src/audio/pcm_wire.h): START at 16 kHz mono 16-bit, DATA packets of 512
samples (32 ms, one VAD frame), END.

  micbridge.py talk1.wav talk2.wav --gap 1.5     replay WAV files, in real time
  micbridge.py --mic                             live microphone (arecord), Ctrl-C to stop

WAV input is mixed to mono and resampled to 16 kHz. Files are separated by
--gap seconds of silence, with silence before the first and after the last
so the endpointer can close the final utterance.
"""
import argparse
import array
import socket
import struct
import subprocess
import sys
import time
import wave

RATE = 16000
FRAME = 512  # samples per packet: one 32 ms VAD frame
START, DATA, END = 1, 2, 3


def pkt(typ, seq, rate=0, ch=0, bits=0, pcm=b""):
    head = struct.pack("<2sBBIIBBH", b"VA", 1, typ, seq, rate, ch, bits, len(pcm))
    return head + pcm


def load_16k(path):
    """Returns the WAV as 16 kHz mono int16 samples."""
    with wave.open(path) as w:
        if w.getsampwidth() != 2:
            raise SystemExit(f"{path}: need 16-bit PCM")
        ch, rate = w.getnchannels(), w.getframerate()
        s = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        s.byteswap()
    if ch > 1:
        s = array.array("h", (sum(s[i:i + ch]) // ch for i in range(0, len(s), ch)))
    if rate == RATE:
        return s
    n = int(len(s) * RATE / rate)
    out = array.array("h", bytes(2 * n))
    step = rate / RATE
    for i in range(n):  # linear interpolation
        x = i * step
        j = int(x)
        f = x - j
        a = s[j]
        b = s[j + 1] if j + 1 < len(s) else a
        out[i] = int(a + (b - a) * f)
    return out


def stream(sock, dest, chunks, pace=1.0):
    """Sends START, one DATA per 512-sample chunk (paced), END."""
    seq = 0
    sock.sendto(pkt(START, seq, RATE, 1, 16), dest)
    seq += 1
    t0 = time.monotonic()
    sent = 0
    for c in chunks:
        if sys.byteorder == "big":
            c = array.array("h", c)
            c.byteswap()
        sock.sendto(pkt(DATA, seq, pcm=c.tobytes()), dest)
        seq += 1
        sent += len(c)
        if pace > 0:
            due = t0 + sent / RATE / pace
            d = due - time.monotonic()
            if d > 0:
                time.sleep(d)
    sock.sendto(pkt(END, seq), dest)
    return seq + 1, sent / RATE


def file_chunks(paths, gap, lead=0.5, trail=1.5):
    audio = array.array("h", bytes(2 * int(lead * RATE)))
    for i, p in enumerate(paths):
        if i:
            audio.extend(array.array("h", bytes(2 * int(gap * RATE))))
        audio.extend(load_16k(p))
    audio.extend(array.array("h", bytes(2 * int(trail * RATE))))
    for i in range(0, len(audio), FRAME):
        yield audio[i:i + FRAME]


def mic_chunks():
    cmd = ["arecord", "-q", "-t", "raw", "-f", "S16_LE", "-r", str(RATE), "-c", "1"]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE)
    try:
        while True:
            b = p.stdout.read(FRAME * 2)
            if not b:
                break
            c = array.array("h")
            c.frombytes(b[: len(b) // 2 * 2])
            yield c
    except KeyboardInterrupt:
        pass
    finally:
        p.terminate()


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("wavs", nargs="*")
    ap.add_argument("--to", default="127.0.0.1:47300", help="voiced HOST:PORT")
    ap.add_argument("--gap", type=float, default=1.5, help="seconds of silence between files")
    ap.add_argument("--pace", type=float, default=1.0, help="1 = real time, 0 = no pacing")
    ap.add_argument("--mic", action="store_true", help="live microphone via arecord")
    a = ap.parse_args()
    if not a.mic and not a.wavs:
        ap.error("give WAV files or --mic")

    host, port = a.to.rsplit(":", 1)
    dest = (host, int(port))
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    chunks = mic_chunks() if a.mic else file_chunks(a.wavs, a.gap)
    n, secs = stream(sock, dest, chunks, 1.0 if a.mic else a.pace)
    print(f"micbridge: {secs:.1f} s of audio, {n} packets -> {a.to}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
