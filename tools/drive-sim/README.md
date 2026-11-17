# drive-sim

Replays a scripted drive to the QNX target as SAE J1939 frames, plus duty status changes and text markers, over UDP. The packet layout and the signal scaling are defined in [`src/vbus/j1939.h`](../../src/vbus/j1939.h).

| PGN | Signal | Period |
|---|---|---|
| EEC1 0xF004 | engine speed | 20 ms |
| VDC2 0xF009 | longitudinal acceleration | 20 ms (10 ms in J1939-71) |
| CCVS1 0xFEF1 | wheel-based vehicle speed | 100 ms |
| EBC1 0xF001 | brake pedal position | 100 ms |
| ACC1 0xFE6F | forward vehicle speed and distance (radar) | 100 ms |

```sh
# On QNX: ./vbusdump        (listens on udp/47100; the VM forwards 127.0.0.1:47100)
python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/money_shot.json --udp 127.0.0.1:47100
python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/break_due.json --udp 127.0.0.1:47100 --rate 4
python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/money_shot.json --fast --log drive.log
```

A scenario is JSON:
- `start_utc`: the scenario's clock.
- `duration`: in seconds.
- `history`: duty changes before the start, in hours ago.
- `keyframes`: linearly interpolated `speed_kmh`, `brake_pct`, `lead_kmh` and `lead_m`.
- `events`: `duty` changes and `mark` text at time `t`.

`say:` marks are lines for the driver to speak. `truth:` marks are ground truth for tests.

The output is deterministic. `tests/test_drivesim.py` checks it, and `tests/test_j1939.c` decodes the vectors in `tests/vectors/j1939.txt` (written by `drivesim.py --vectors`), so the Python encoder and the C decoder stay in sync.
