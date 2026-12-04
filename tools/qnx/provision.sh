#!/usr/bin/env bash
# Copies the models CoDriver RT needs onto a fresh QNX VM's /data:
#   /data/models/qwen35-2b-q4_k_m.gguf      brain (Qwen3.5 2B, Apache-2.0)
#   /data/models/parakeet-v3-q4_k.bin        voiced ASR (Parakeet TDT 0.6B v3, CC-BY-4.0)
#   /data/models/silero-v6.2.0.bin           voiced VAD (Silero, MIT)
#   /data/models/phonon-31m-en/              ttsd (Phonon 31M, Apache-2.0) + voices/
#
#   tools/qnx/provision.sh [MODELS_DIR]     (default ~/qnx/models)
# Phonon comes from the Hugging Face cache (ptts downloads it on first use).
set -euo pipefail
M=${1:-$HOME/qnx/models}
KEY=${QNX_KEY:-$HOME/.ssh/id_ed25519}
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o IdentitiesOnly=yes -o LogLevel=ERROR -i "$KEY")
S=(ssh -p 2222 "${O[@]}" root@127.0.0.1)
H=$HOME/.cache/huggingface/hub
PH=$H/models--gradium--phonon-31m-en/snapshots/$(cat $H/models--gradium--phonon-31m-en/refs/main)
VO=$(ls -d $H/models--gradium--phonon-voices/snapshots/*/ | head -1)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
for n in Trevor Alfie Hugh Hadley; do
  f=$(python3 -c "import json;[print(d['filename']) for d in map(json.loads,open('$VO/voices.jsonl')) if d['name']=='$n' and d.get('language')=='en']" | head -1)
  cp "$VO/$f" "$T/$n.safetensors"
done
"${S[@]}" 'mkdir -p /data/models/phonon-31m-en/voices /data/codriver/alerts'
scp -q -P 2222 "${O[@]}" "$M/qwen35-2b-q4_k_m.gguf" "$M/parakeet-v3-q4_k.bin" "$M/silero-v6.2.0.bin" root@127.0.0.1:/data/models/
scp -q -P 2222 "${O[@]}" "$PH"/* root@127.0.0.1:/data/models/phonon-31m-en/
scp -q -P 2222 "${O[@]}" "$T"/*.safetensors root@127.0.0.1:/data/models/phonon-31m-en/voices/
"${S[@]}" 'ls -l /data/models /data/models/phonon-31m-en/voices; df -h /data | tail -1'
