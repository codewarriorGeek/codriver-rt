#!/usr/bin/env bash
# Copies every CoDriver RT service to the QNX VM and (re)starts the stack, in
# dependency order: vbusd, cabaudio, guardian, hosd, ttsd, brain, voiced.
# Logs: /tmp/<service>.log on the target.
#
#   tools/qnx/stack_up.sh [--no-copy] [--route FILE] [--parking FILE] [--brain-args "..."]
set -euo pipefail
cd "$(dirname "$0")/../.."
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
COPY=1 ROUTE=data/routes/money_shot.conf PARKING=data/parking/ohio_turnpike.csv BRAIN_ARGS=""
while (( $# )); do
  case $1 in
    --no-copy) COPY=0 ;;
    --route) ROUTE=$2; shift ;;
    --parking) PARKING=$2; shift ;;
    --brain-args) BRAIN_ARGS=$2; shift ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
B=${QNX_BUILD:-build-qnx}
SERVICES="voiced brain ttsd hosd guardian cabaudio vbusd"
"${S[@]}" "for s in $SERVICES; do slay -f \$s 2>/dev/null; done; sleep 1; mkdir -p /data/codriver/alerts; true"
if (( COPY )); then
  scp -q -P 2222 "${O[@]}" $B/vbusd $B/guardian $B/cabaudio $B/cabctl $B/hosd $B/ttsd \
      $B/brain $B/ask $B/voiced root@127.0.0.1:/data/codriver/
  scp -q -P 2222 "${O[@]}" assets/alerts/*.wav root@127.0.0.1:/data/codriver/alerts/
  [[ -f $ROUTE ]] && scp -q -P 2222 "${O[@]}" "$ROUTE" root@127.0.0.1:/data/codriver/route.conf
  [[ -f $PARKING ]] && scp -q -P 2222 "${O[@]}" "$PARKING" root@127.0.0.1:/data/codriver/parking.csv
fi
"${S[@]}" "cd /data/codriver
(./vbusd > /tmp/vbusd.log 2>&1 &)
(./cabaudio > /tmp/cabaudio.log 2>&1 &)
sleep 0.5
(./guardian > /tmp/guardian.log 2>&1 &)
(./hosd > /tmp/hosd.log 2>&1 &)
(./ttsd > /tmp/ttsd.log 2>&1 &)
sleep 3
(./brain -m /data/models/qwen35-2b-q4_k_m.gguf $BRAIN_ARGS > /tmp/brain.log 2>&1 &)
(./voiced -m /data/models/parakeet-v3-q4_k.bin -v /data/models/silero-v6.2.0.bin -t 4 -o 127.0.0.1:47400 > /tmp/voiced.log 2>&1 &)
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20; do grep -q brain_ready /tmp/brain.log 2>/dev/null && grep -q listening /tmp/voiced.log 2>/dev/null && break; sleep 1; done
for s in vbusd cabaudio guardian hosd ttsd brain voiced; do echo \"== \$s\"; head -4 /tmp/\$s.log; done"
