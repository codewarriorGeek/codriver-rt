#!/usr/bin/env bash
# Copies the safety-path binaries and clips to the QNX VM and (re)starts
# vbusd, cabaudio, guardian and (when built) ttsd. Logs go to /tmp/{vbusd,cabaudio,guardian}.log
# on the target.
#
#   tools/qnx/safety_up.sh [--no-copy] [-- extra cabaudio args, e.g. -n]
set -euo pipefail
cd "$(dirname "$0")/../.."
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
COPY=1
if [[ ${1:-} == --no-copy ]]; then COPY=0; shift; fi
[[ ${1:-} == -- ]] && shift
CABARGS="$*"

"${S[@]}" 'slay -f guardian 2>/dev/null; slay -f vbusd 2>/dev/null; slay -f cabaudio 2>/dev/null; sleep 0.5; mkdir -p /data/codriver/alerts; true'
if (( COPY )); then
  B=${QNX_BUILD:-build-qnx}
  scp -q -P 2222 "${O[@]}" $B/vbusd $B/guardian $B/cabaudio $B/cabctl root@127.0.0.1:/data/codriver/
  scp -q -P 2222 "${O[@]}" assets/alerts/*.wav root@127.0.0.1:/data/codriver/alerts/
  [[ -f $B/ttsd ]] && { "${S[@]}" 'slay -f ttsd 2>/dev/null; sleep 0.5; true'; scp -q -P 2222 "${O[@]}" $B/ttsd root@127.0.0.1:/data/codriver/; }
fi
"${S[@]}" "cd /data/codriver && (./vbusd > /tmp/vbusd.log 2>&1 &); (./cabaudio $CABARGS > /tmp/cabaudio.log 2>&1 &); sleep 0.5; (./guardian > /tmp/guardian.log 2>&1 &); if [ -x ttsd ]; then slay -f ttsd 2>/dev/null; (./ttsd > /tmp/ttsd.log 2>&1 &); sleep 3; fi; sleep 0.5; cat /tmp/vbusd.log /tmp/cabaudio.log /tmp/guardian.log /tmp/ttsd.log 2>/dev/null"
