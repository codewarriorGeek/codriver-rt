#!/usr/bin/env bash
# Rebuilds the enforcing QNX image with secpol/codriver.pol, boots it, copies
# the models and starts the stack. The image builder recreates the whole disk,
# so /data is provisioned again each time.
#
#   tools/qnx/secure_rebuild.sh [VM_DIR]      (default ~/qnx/vm-secure)
set -euo pipefail
cd "$(dirname "$0")/../.."
VM=${1:-$HOME/qnx/vm-secure}
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
python3 secpol/make_policy.py
[[ -f $VM/output/qemu.pid ]] && kill "$(cat "$VM/output/qemu.pid")" 2>/dev/null || true
sleep 2
mkdir -p "$VM"
distrobox enter qnx2404 -- bash -lc "source ~/qnx800/qnxsdp-env.sh >/dev/null && cd '$VM' && mkqnximage --type=qemu --arch=x86_64 \
  --cpu=4 --data-size=8000 --hostname=codriver --python=yes --ram=6G --ssh-ident=\$HOME/.ssh/id_ed25519.pub \
  --secpol=secure --policy=$PWD/secpol/codriver.pol --build 2>&1 | tail -1"
[[ -x $VM/run.sh ]] || sed 's#Boot the QNX 8.0 VM#Boot the QNX 8.0 VM with the enforced CoDriver security policy#' "$HOME/qnx/vm/run.sh" > "$VM/run.sh"
chmod +x "$VM/run.sh"
"$VM/run.sh"
for i in $(seq 1 60); do "${S[@]}" -o ConnectTimeout=2 true 2>/dev/null && break; sleep 2; done
tools/qnx/provision.sh >/dev/null
tools/qnx/stack_up.sh | grep -E '"ready"|died|failed'
