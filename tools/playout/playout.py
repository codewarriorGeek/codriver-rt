#!/usr/bin/env python3
"""Play CoDriver voice-out streamed from the QNX target over UDP.

The QNX side (src/audio/sayout.c) has no sound driver, so it ships raw PCM;
this receiver plays it on the host speaker. On START it opens a player with
the stream's format, feeds DATA payloads to it, and closes on END. The wire
format is src/audio/pcm_wire.h.

  playout.py [--port 47200] [--player aplay|pw-play]

With --save FILE it writes the received PCM to a WAV instead of playing it,
which the self-test uses to check the stream byte-for-byte.
"""
import argparse
import shutil
import socket
import struct
import subprocess
import sys
import time
import wave

PCM_MAGIC = b"VA"
PCM_START, PCM_DATA, PCM_END = 1, 2, 3


def decode(buf):
    if len(buf) < 16 or buf[0:2] != PCM_MAGIC or buf[2] != 1:
        return None
    typ = buf[3]
    seq = struct.unpack_from("<I", buf, 4)[0]
    if typ == PCM_START:
        rate = struct.unpack_from("<I", buf, 8)[0]
        ch, bits = buf[12], buf[13]
        return ("start", seq, rate, ch, bits)
    if typ == PCM_END:
        return ("end", seq)
    if typ == PCM_DATA:
        n = struct.unpack_from("<H", buf, 14)[0]
        if len(buf) != 16 + n:
            return None
        return ("data", seq, buf[16:16 + n])
    return None


def open_player(player, rate, ch, bits):
    if player == "aplay":
        fmt = {16: "S16_LE", 8: "U8"}.get(bits, "S16_LE")
        cmd = ["aplay", "-q", "-t", "raw", "-f", fmt, "-r", str(rate), "-c", str(ch)]
    else:  # pw-play / pipewire
        fmt = {16: "s16", 8: "u8"}.get(bits, "s16")
        cmd = ["pw-play", "--format", fmt, "--rate", str(rate), "--channels", str(ch), "-"]
    return subprocess.Popen(cmd, stdin=subprocess.PIPE)


def write_wav(path, fmt, saved):
    rate, ch, bits = fmt
    with wave.open(path, "wb") as w:
        w.setnchannels(ch)
        w.setsampwidth(bits // 8)
        w.setframerate(rate)
        w.writeframes(bytes(saved))
    print(f"playout: wrote {path} ({len(saved)} bytes)", file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=47200)
    ap.add_argument("--bind", default="127.0.0.1",
                    help="address to listen on (default localhost: the QEMU VM reaches it as 10.0.2.2)")
    ap.add_argument("--player", choices=["aplay", "pw-play"], default="aplay")
    ap.add_argument("--save", help="write received PCM to this WAV instead of playing")
    ap.add_argument("--once", action="store_true", help="exit after the first stream")
    ap.add_argument("--seconds", type=float, default=0,
                    help="with --save: stop after this many seconds of a continuous stream")
    a = ap.parse_args()

    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((a.bind, a.port))
    print(f"playout: listening on udp/{a.port}", file=sys.stderr)

    proc = None
    saved = bytearray()
    fmt = None
    next_seq = 0
    while True:
        buf, _ = sock.recvfrom(2048)
        msg = decode(buf)
        if not msg:
            continue
        kind = msg[0]
        if kind == "start":
            _, seq, rate, ch, bits = msg
            if fmt == (rate, ch, bits):
                next_seq = seq + 1  # a continuous stream repeats START as a beacon
                continue
            fmt = (rate, ch, bits)
            t_start = time.monotonic()
            saved = bytearray()
            next_seq = seq + 1
            print(f"playout: stream {rate} Hz {ch} ch {bits}-bit", file=sys.stderr)
            if not a.save:
                proc = open_player(a.player, rate, ch, bits)
        elif kind == "data" and fmt:
            _, seq, pcm = msg
            if seq != next_seq:
                print(f"playout: gap (seq {seq}, expected {next_seq})", file=sys.stderr)
            next_seq = seq + 1
            if a.save:
                saved += pcm
                if a.seconds and time.monotonic() - t_start >= a.seconds:
                    write_wav(a.save, fmt, saved)
                    return 0
            elif proc:
                proc.stdin.write(pcm)
                proc.stdin.flush()
        elif kind == "end" and fmt:
            rate, ch, bits = fmt
            if a.save:
                write_wav(a.save, fmt, saved)
            elif proc:
                proc.stdin.close()
                proc.wait()
                proc = None
            fmt = None
            if a.once:
                return 0


if __name__ == "__main__":
    sys.exit(main())
