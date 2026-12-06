#!/usr/bin/env bash
# Downloads the models CoDriver RT runs on QNX into MODELS_DIR (default
# ~/qnx/models) and checks them against the files the results were measured
# with. Phonon (TTS) comes through ptts / the Hugging Face cache instead:
#   pip install ptts==0.6.0 && ptts -m hf://gradium/phonon-31m-en -l en -v Trevor -o /tmp/t.wav "hello"
#
#   tools/models/fetch.sh [MODELS_DIR]
set -euo pipefail
D=${1:-$HOME/qnx/models}
mkdir -p "$D"
cd "$D"
get() { # name url sha256
  if [[ ! -f $1 ]]; then curl -fL --retry 3 -o "$1.part" "$2" && mv "$1.part" "$1"; fi
  echo "$3  $1" | sha256sum -c -
}
# Qwen3.5 2B Instruct, Q4_K_M (Apache-2.0). The unsloth file: the bartowski
# one fails on llama.cpp b9006 (docs/G0-llm-on-qnx.md).
get qwen35-2b-q4_k_m.gguf https://huggingface.co/unsloth/Qwen3.5-2B-GGUF/resolve/main/Qwen3.5-2B-Q4_K_M.gguf \
    aaf42c8b7c3cab2bf3d69c355048d4a0ee9973d48f16c731c0520ee914699223
# NVIDIA Parakeet TDT 0.6B v3, ggml q4_k (CC-BY-4.0)
get parakeet-v3-q4_k.bin https://huggingface.co/ggml-org/parakeet-GGUF/resolve/main/ggml-parakeet-tdt-0.6b-v3-q4_k.bin \
    8b205b8b39c6535e153de6fb11c51db46125d45c4f16ba496fe41a0fe71b885e
# Silero VAD v6.2.0, ggml (MIT)
get silero-v6.2.0.bin https://huggingface.co/ggml-org/whisper-vad/resolve/main/ggml-silero-v6.2.0.bin \
    2aa269b785eeb53a82983a20501ddf7c1d9c48e33ab63a41391ac6c9f7fb6987
echo "models ready in $D"
