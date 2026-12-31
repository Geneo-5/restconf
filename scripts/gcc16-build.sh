#!/bin/bash
# Local-only hardened build with GCC >= 16 — never used by CI.
#
# CI may use an older GCC, so no flag here is added to CMakeLists.txt or
# cmake/ANSSI.cmake. Everything is passed through CFLAGS/LDFLAGS to a
# dedicated build directory (build-gcc16/, gitignored), on top of the
# ANSSI set already applied by cmake/ANSSI.cmake:
#
#   -O2                         optimization so _FORTIFY_SOURCE bites
#   -fstack-protector-all       every function, not just those with arrays
#   -ftrivial-auto-var-init=pattern
#                               uninitialized stack variables poisoned with a
#                               recognizable pattern (catches use-before-init
#                               at runtime; pairs with ASan below)
#   -fno-omit-frame-pointer     gdb-friendly backtraces
#   -fsanitize=address,undefined,bounds-strict,pointer-compare,pointer-subtract
#                               (pointer-* require ASan: -DRESTCONF_SANITIZE=ON)
#
# Then runs the test suite and the -fanalyzer pass (gcc16-analyze.sh).
# _FORTIFY_SOURCE=3 is covered by gcc16-analyze.sh only: ANSSI.cmake already
# defines _FORTIFY_SOURCE=2 for the build, and a second -D would redefine it.
#
# Usage: scripts/gcc16-build.sh
# Requires: GCC >= 16, scripts/bootstrap.sh already run.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="$ROOT/build-ext/install"
BUILD="$ROOT/build-gcc16"

for cand in gcc-16 gcc; do
    if command -v "$cand" >/dev/null 2>&1 && \
       [ "$("$cand" -dumpfullversion 2>/dev/null | cut -d. -f1)" -ge 16 ] 2>/dev/null; then
        CC="$cand"; break
    fi
done
[ -n "${CC:-}" ] || { echo "gcc16-build: no GCC >= 16 found (local-only check)" >&2; exit 1; }
[ -d "$PREFIX" ] || { echo "gcc16-build: $PREFIX missing — run scripts/bootstrap.sh first" >&2; exit 1; }

export CC
export CFLAGS="-O2 -fstack-protector-all -ftrivial-auto-var-init=pattern \
    -fno-omit-frame-pointer \
    -fsanitize=address,undefined,bounds-strict,pointer-compare,pointer-subtract"
export LDFLAGS="-fsanitize=address,undefined,bounds-strict,pointer-compare,pointer-subtract"

PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" \
    cmake -B "$BUILD" -S "$ROOT" \
        -DCMAKE_PREFIX_PATH="$PREFIX" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_BUILD_TYPE=RelWithDebInfo \
        -DRESTCONF_SANITIZE=ON

cmake --build "$BUILD" -j"$(nproc)"
ctest --test-dir "$BUILD" --output-on-failure
"$ROOT/scripts/gcc16-analyze.sh" "$BUILD"
echo "gcc16-build: OK ($CC) — build, tests and -fanalyzer all clean"
