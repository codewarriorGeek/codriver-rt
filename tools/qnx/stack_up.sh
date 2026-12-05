#!/usr/bin/env bash
# Copies every CoDriver RT service to the QNX VM and starts the stack under
# warden, which starts them in order (data/warden.conf), waits for each to be
# ready, and restarts any that dies. Logs: /tmp/<service>.log and
# /tmp/warden.log on the target.
#
#   tools/qnx/stack_up.sh [--no-copy] [--route FILE] [--parking FILE] [--conf FILE] [--env "VAR=VALUE"]
set -euo pipefail
cd "$(dirname "$0")/../.."
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
COPY=1 ROUTE=data/routes/money_shot.conf PARKING=data/parking/ohio_turnpike.csv CONF=data/warden.conf ENV=""
while (( $# )); do
  case $1 in
    --no-copy) COPY=0 ;;
    --route) ROUTE=$2; shift ;;
    --parking) PARKING=$2; shift ;;
    --conf) CONF=$2; shift ;;
    --env) ENV=$2; shift ;;     # e.g. "CODRIVER_FLAT_PRIO=10", passed to warden and every service
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
  shift
done
B=${QNX_BUILD:-build-qnx}
SERVICES="warden telemetryd voiced brain ttsd hosd guardian cabaudio vbusd"
"${S[@]}" "for s in $SERVICES; do slay -f \$s 2>/dev/null; done
i=0; while [ \$i -lt 30 ] && pidin -F '%N' | grep -qE '(^| |/)($(echo $SERVICES | tr ' ' '|')) *\$'; do sleep 0.5; i=\$((i+1)); done
mkdir -p /data/codriver/alerts; rm -f /tmp/*.log; true"
if (( COPY )); then
  scp -q -P 2222 "${O[@]}" $B/vbusd $B/guardian $B/cabaudio $B/cabctl $B/hosd $B/ttsd \
      $B/brain $B/ask $B/voiced $B/warden root@127.0.0.1:/data/codriver/
  for x in hog telemetryd; do [[ -f $B/$x ]] && scp -q -P 2222 "${O[@]}" $B/$x root@127.0.0.1:/data/codriver/; done
  scp -q -P 2222 "${O[@]}" assets/alerts/*.wav root@127.0.0.1:/data/codriver/alerts/
  scp -q -P 2222 "${O[@]}" "$CONF" root@127.0.0.1:/data/codriver/warden.conf
  [[ -f $ROUTE ]] && scp -q -P 2222 "${O[@]}" "$ROUTE" root@127.0.0.1:/data/codriver/route.conf
  [[ -f $PARKING ]] && scp -q -P 2222 "${O[@]}" "$PARKING" root@127.0.0.1:/data/codriver/parking.csv
fi
LAST=$(grep -vE '^\s*(#|$)' "$CONF" | tail -1 | cut -d'|' -f1 | cut -d: -f1 | tr -d ' ')
"${S[@]}" "cd /data/codriver
(env $ENV ./warden /data/codriver/warden.conf > /tmp/warden.log 2>&1 &)
i=0; while [ \$i -lt 90 ]; do grep -q '\"ev\":\"ready\",\"name\":\"$LAST\"' /tmp/warden.log 2>/dev/null && break; sleep 1; i=\$((i+1)); done
cat /tmp/warden.log"
