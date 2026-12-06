#!/usr/bin/env bash
# One entry point for judges: reproduce every CoDriver RT result on a QNX 8.0
# VM. Each step prints what it shows and where the evidence is.
#
#   tools/judge/demo.sh build      cross-build every QNX service (SDP 8.0 in a distrobox "qnx2404")
#   tools/judge/demo.sh up         copy to the VM and start the stack under warden
#   tools/judge/demo.sh voice      money-shot drive with three spoken questions (Trevor's voice
#                                  into the mic bridge); records the cab speaker to OUT/speaker.wav
#   tools/judge/demo.sh fault      crash guardian and brain mid-drive; warden restarts them
#   tools/judge/demo.sh latency    the latency harness, 4 configurations (about 15 min; open VM)
#   tools/judge/demo.sh probe      the security probe in the running brain (enforced policy on
#                                  ~/qnx/vm-secure, built with tools/qnx/secure_rebuild.sh)
#   tools/judge/demo.sh dashboard  the cab display at http://127.0.0.1:8088
#
# Prerequisites: a QNX 8.0 VM booted (see README, "Reproduce"), models fetched
# (tools/models/fetch.sh) and copied (tools/qnx/provision.sh), Phonon built
# (ports/phonon/build.sh).
set -euo pipefail
cd "$(dirname "$0")/../.."
OUT=${OUT:-$HOME/qnx/judge}
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
PY=${PY:-$HOME/hackathons/tools/tts-venv/bin/python}   # any Python with ptts installed
mkdir -p "$OUT"

case "${1:-}" in
build)
  distrobox enter qnx2404 -- bash -lc "cd '$PWD' && source ~/qnx800/qnxsdp-env.sh >/dev/null && \
    make BUILD=build-qnx safety hosd ttsd brain voiced warden hog telemetryd \
      CC='qcc -Vgcc_ntox86_64' CXX='q++ -Vgcc_ntox86_64_cxx' NETLIBS=-lsocket"
  make test ;;
up)
  for k in 1 2 3; do tools/qnx/stack_up.sh && break; sleep 5; done ;;
voice)
  "$PY" tools/demo/drive_and_talk.py tools/drive-sim/scenarios/money_shot.json "$OUT/voice" \
    --line 3 "Loomy, how long can I still drive today?" \
    --line 12 "Loomy, where can I park tonight?" \
    --line 30 "What's my fuel range, Loomy?" --tail 15
  "${S[@]}" 'grep -E "\"command\"" /tmp/voiced.log; grep -E "speak|interrupted" /tmp/brain.log; grep fcw /tmp/guardian.log'
  echo "speaker recording: $OUT/voice/speaker.wav  (compare docs/evidence/G6-brain/)" ;;
fault)
  python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/money_shot.json --udp 127.0.0.1:47100 >/dev/null 2>&1 &
  sleep 20; "${S[@]}" 'slay -s SIGSEGV guardian'
  sleep 13; "${S[@]}" 'slay -s SIGSEGV brain'
  sleep 25; wait
  "${S[@]}" 'grep -E "died|restarted|recovered" /tmp/warden.log; grep fcw /tmp/guardian.log; grep SAFETY /tmp/cabaudio.log'
  echo "compare docs/evidence/G7-warden/" ;;
latency)
  python3 tools/harness/run_latency.py "$OUT/latency" --seconds "${SECONDS_PER_CONFIG:-180}"
  echo "compare docs/evidence/G9-latency/" ;;
probe)
  "${S[@]}" '/data/codriver/ask --probe 100; sleep 4; grep probe /tmp/brain.log'
  echo "on the enforced image all four forbidden actions are refused; compare docs/evidence/G8-secpol/" ;;
dashboard)
  echo "open http://127.0.0.1:8088 (Ctrl-C to stop)"
  python3 tools/dashboard/server.py ;;
*)
  sed -n '2,18p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
