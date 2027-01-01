#!/bin/bash
# Bootstrap runtime dependencies into build-ext/install (dev prefix).
# Idempotent: clones only what is missing, rebuilds only when asked.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="$ROOT/build-ext/install"
SRC="$ROOT/build-ext/src"
BUILD="$ROOT/build-ext/build"
mkdir -p "$PREFIX" "$BUILD" "$SRC"
log() { echo; echo "=== $* ==="; }

# Pinned dependencies: name|url|tag
DEPS=(
  "libyang|https://github.com/CESNET/libyang|v6.5.2"
  "nghttp2|https://github.com/nghttp2/nghttp2|v1.71.0"
  "libjwt|https://github.com/benmcollins/libjwt|v3.8.0"
  "sysrepo|https://github.com/sysrepo/sysrepo|v5.5.2"
)

log clone
for dep in "${DEPS[@]}"; do
  IFS='|' read -r name url tag <<< "$dep"
  if [ ! -d "$SRC/$name/.git" ]; then
    git clone --depth 1 --branch "$tag" "$url" "$SRC/$name"
  fi
done

log libyang
cmake -G Ninja -B "$BUILD/libyang" -S "$SRC/libyang" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DENABLE_TOOLS=OFF \
  -DENABLE_YANGLINT_INTERACTIVE=OFF \
  -DENABLE_COMMON_TARGETS=OFF \
&& cmake --build "$BUILD/libyang" \
&& cmake --install "$BUILD/libyang"

log nghttp2
cmake -G Ninja -B "$BUILD/nghttp2" -S "$SRC/nghttp2" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DENABLE_LIB_ONLY=1 \
&& cmake --build "$BUILD/nghttp2" \
&& cmake --install "$BUILD/nghttp2"

log libjwt
cmake -G Ninja -B "$BUILD/libjwt" -S "$SRC/libjwt" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DWITH_JSON_C=ON \
  -DWITH_TESTS=OFF \
  -DWITH_GNUTLS=OFF \
  -DWITH_OPENSSL=ON \
&& cmake --build "$BUILD/libjwt" \
&& cmake --install "$BUILD/libjwt"

log sysrepo
# Start from a clean repository: a cached install (CI) may carry repo/SHM
# state from previous test runs, and setup_repo_shm.sh (sysrepoctl -L)
# does not reset it — stale SHM makes sysrepoctl fail on fresh installs.
rm -rf "$PREFIX/sysrepo-repo" "$PREFIX/shm"
# Examples + plugind: oven plugin for the e2e gate (test/e2e,
# scripts/e2e-gate.sh). sysrepocfg: payload validation against the
# sysrepo repo before curling (see AGENTS.md / roadmap 01-tests).
# SYSTEMD_UNIT_DIR: plugind systemd unit stays inside the prefix
# (no root in dev/CI).
cmake -G Ninja -B "$BUILD/sysrepo" -S "$SRC/sysrepo" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DCMAKE_PREFIX_PATH="$PREFIX" \
  -DENABLE_EXAMPLES=ON \
  -DENABLE_TESTS=OFF \
  -DENABLE_SYSREPOCFG=ON \
  -DENABLE_SYSREPO_PLUGIND=ON \
  -DENABLE_SYSREPO_NOTIFD=OFF \
  -DENABLE_DS_MONGO=OFF \
  -DENABLE_DS_REDIS=OFF \
  -DREPO_SHM_SETUP=ON \
  -DNOTIFD_SETUP=OFF \
  -DINSTALL_SYSCTL_CONF=OFF \
  -DSYSTEMD_UNIT_DIR="$PREFIX/lib/systemd/system" \
  -DREPO_PATH="$PREFIX/sysrepo-repo" \
  -DSHM_DIR="$PREFIX/shm" \
&& cmake --build "$BUILD/sysrepo" \
&& cmake --install "$BUILD/sysrepo"

log "lizard (cyclomatic complexity gate)"
if ! command -v python3 >/dev/null 2>&1; then
  echo "WARNING: python3 not found — skipping lizard venv (complexity gate unavailable)"
elif [ ! -x "$ROOT/build-ext/lizard-venv/bin/lizard" ]; then
  python3 -m venv "$ROOT/build-ext/lizard-venv"
  "$ROOT/build-ext/lizard-venv/bin/pip" install --quiet lizard
fi

log ALL_DEPS_DONE
