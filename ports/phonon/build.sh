#!/usr/bin/env bash
# Builds Phonon's C interface (ptts-ffi) for QNX 8.0 x86_64 from source.
#
# Needs Rust nightly with rust-src (rustup) and the QNX SDP 8.0. Two steps,
# because the SDP often lives in a container without git or patch:
#
#   ports/phonon/build.sh prepare [WORKDIR]   on the host: clone, patch, configure
#   source ~/qnx800/qnxsdp-env.sh             then, in the SDP shell:
#   ports/phonon/build.sh build [WORKDIR]     compile (V3=1 for an AVX2/FMA build)
#
# WORKDIR defaults to ~/qnx/rust. Output:
# WORKDIR/xn-ptts/target/x86_64-pc-qnx/release/libptts_ffi.a, which
# `make BUILD=build-qnx ttsd PHONON=WORKDIR/xn-ptts` links.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
STEP=${1:-}
WORK=${2:-$HOME/qnx/rust}
REV=389ae22334b6308ef91bea6268c767ecd466a17d   # gradium-ai/xn-ptts, tested 2026-12-04
CARGO=${CARGO:-$HOME/.cargo/bin/cargo}

prepare() {
  mkdir -p "$WORK"
  cd "$WORK"
  # 1. Phonon source at the tested revision
  [[ -d xn-ptts ]] || git clone -q https://github.com/gradium-ai/xn-ptts.git
  git -C xn-ptts checkout -q -- . 2>/dev/null || true
  git -C xn-ptts checkout -q "$REV"
  # 2. libc 0.2.191 is the first release that knows target_os = "qnx" (QNX 8)
  "$CARGO" update -q --manifest-path xn-ptts/Cargo.toml -p libc --precise 0.2.191
  "$CARGO" fetch -q --manifest-path xn-ptts/Cargo.toml
  # 3. memmap2 with QNX posix_madvise (the libc crate has no madvise for QNX)
  rm -rf patches/memmap2
  mkdir -p patches
  cp -r "$(ls -d "$HOME"/.cargo/registry/src/*/memmap2-0.9.10 | head -1)" patches/memmap2
  patch -s -d patches/memmap2 -p1 < "$HERE/memmap2-0.9.10-qnx.patch"
  printf '\n# QNX 8 port: memmap2 with posix_madvise\n[patch.crates-io]\nmemmap2 = { path = "../patches/memmap2" }\n' >> xn-ptts/Cargo.toml
  # 4. QNX target settings (replaces upstream's host-only target-cpu=native)
  cp "$HERE/cargo-config.toml" xn-ptts/.cargo/config.toml
  echo "prepared $WORK/xn-ptts at $REV; now run '$0 build $WORK' in the SDP shell"
}

build() {
  command -v qcc >/dev/null || { echo "qcc not found: source qnxsdp-env.sh first" >&2; exit 1; }
  cd "$WORK/xn-ptts"
  # x86_64-pc-qnx is a tier-3 target: the standard library is built from source too.
  # getrandom 0.3 does not know QNX yet: use the CPU's RDRAND instruction.
  local flags='--cfg getrandom_backend="rdrand"'
  [[ ${V3:-0} == 1 ]] && flags="$flags -C target-cpu=x86-64-v3"
  RUSTFLAGS="$flags" "$CARGO" +nightly build --release -Zbuild-std --target x86_64-pc-qnx -p ptts-ffi
  ls -l target/x86_64-pc-qnx/release/libptts_ffi.a
}

case "$STEP" in
  prepare) prepare ;;
  build) build ;;
  *) sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
