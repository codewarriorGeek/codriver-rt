#!/usr/bin/env bash
# Streams each cab-noise test stream (make_noise_streams.py) into voiced on
# the QNX target while the full stack runs and the cruise scenario drives,
# and saves voiced's and brain's logs next to the stream.
#
#   tools/noise/run_noise_test.sh STREAMS_DIR [TAG...]    (default: all *.wav)
set -euo pipefail
cd "$(dirname "$0")/../.."
D=$1; shift
O="-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i $HOME/.ssh/id_ed25519"
S="ssh -p 2222 $O root@127.0.0.1"
tags=("$@"); [[ ${#tags[@]} -gt 0 ]] || tags=($(cd "$D" && ls *.wav | sed 's/\.wav$//'))
python3 tools/drive-sim/drivesim.py tools/drive-sim/scenarios/cruise.json --udp 127.0.0.1:47100 >/dev/null 2>&1 &
SIM=$!
trap 'kill $SIM 2>/dev/null || true' EXIT
sleep 3
for t in "${tags[@]}"; do
  $S ': > /tmp/voiced.log; : > /tmp/brain.log'
  echo "$(date +%T) $t"
  python3 tools/micbridge/micbridge.py "$D/$t.wav" --gap 0 >/dev/null
  sleep 12                       # last answer
  $S 'cat /tmp/voiced.log' > "$D/${t}_voiced.log"
  $S 'cat /tmp/brain.log' > "$D/${t}_brain.log"
done
echo "$(date +%T) done"
