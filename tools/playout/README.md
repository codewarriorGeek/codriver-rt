# Voice-out: PCM from QNX to a speaker

CoDriver RT synthesises speech on the QNX target and streams the raw PCM to a
listener over UDP. On a real cab that listener is the audio codec; the QNX
image in the demo VM has no sound driver, so the host plays the samples
instead. The QNX side never touches a sound device: it only produces samples
and puts them on a socket.

```
QNX  sayout  --UDP (VA packets)-->  host  playout.py  -->  aplay / pw-play
```

The wire format is [`src/audio/pcm_wire.h`](../../src/audio/pcm_wire.h): a
`START` packet with the sample rate, channels and bit depth, then `DATA`
packets of 16-bit little-endian PCM in sequence, then `END`. `sayout` paces
the `DATA` packets to real time so a slow or lossy link does not have to
buffer the whole clip.

## Run it

Host, listening and playing:

```
python3 tools/playout/playout.py --port 47200 --player aplay
```

QNX target, streaming a clip to the host (`10.0.2.2` is the QEMU gateway, i.e.
the host):

```
./sayout trevor_test.wav 10.0.2.2 47200
```

`playout.py --save out.wav` writes the received PCM to a WAV instead of
playing it, which the loopback check uses to compare the stream against the
source byte for byte.

## Build

```
# host
make sayout
# QNX (sockets live in libsocket)
make sayout CC="qcc -Vgcc_ntox86_64" NETLIBS=-lsocket
```
