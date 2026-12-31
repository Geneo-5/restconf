#!/bin/bash
# GCC 16 static-analysis pass over src/ and test/ — LOCAL ONLY.
#
# CI may use an older GCC, so no flag here is added to CMakeLists.txt or
# cmake/ANSSI.cmake. This script replays the compile commands recorded in
# compile_commands.json of an existing build directory with GCC 16's
# semantic analyzer (-fanalyzer) plus extra warnings, as -fsyntax-only.
# Any diagnostic fails the run (exit 1): findings are bugs to fix, not to
# silence. The only exception is a documented false positive, justified in
# a comment next to the code (never a bare -Wno-*).
#
# Usage: scripts/gcc16-analyze.sh [BUILD_DIR]   (default: build)
# Requires: GCC >= 16, python3, and a configured build (CMAKE_EXPORT_COMPILE_COMMANDS
# is ON by default in CMakeLists.txt).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${1:-$ROOT/build}"

# Pick a GCC >= 16: prefer gcc-16, fall back to gcc only if it is 16+.
CC=""
for cand in gcc-16 gcc; do
    if command -v "$cand" >/dev/null 2>&1; then
        major="$( "$cand" -dumpfullversion 2>/dev/null | cut -d. -f1 )"
        if [ "$major" -ge 16 ] 2>/dev/null; then CC="$cand"; break; fi
    fi
done
if [ -z "$CC" ]; then
    echo "gcc16-analyze: no GCC >= 16 found (CI may be older; this check is local-only)" >&2
    exit 1
fi
command -v python3 >/dev/null 2>&1 || { echo "gcc16-analyze: python3 required" >&2; exit 1; }

DB="$BUILD_DIR/compile_commands.json"
if [ ! -f "$DB" ]; then
    echo "gcc16-analyze: $DB not found — configure a build first:" >&2
    echo "  PKG_CONFIG_PATH=$ROOT/build-ext/install/lib/pkgconfig cmake -B $BUILD_DIR -S $ROOT -DCMAKE_PREFIX_PATH=$ROOT/build-ext/install" >&2
    exit 1
fi

# Extra diagnostics on top of the flags already recorded in the database.
EXTRA_FLAGS=(
    -fanalyzer
    -Wanalyzer-malloc-leak
    -Werror
    -Wvla
    -Wframe-larger-than=8192
    -Wcast-align=strict
    -Wstringop-overflow=4
    -Warray-bounds=2
    -Wrestrict
    -Wshadow=local
    -Werror=implicit-function-declaration
    -Werror=implicit-int
    -fno-omit-frame-pointer
    # _FORTIFY_SOURCE=3 (GCC 15+) for the analysis pass only; the driver
    # drops the recorded -D_FORTIFY_SOURCE=2 to avoid a redefinition.
    -D_FORTIFY_SOURCE=3
)

# Replay each src/ or test/ entry as -fsyntax-only with GCC 16 + EXTRA_FLAGS.
# (Newline-joined: "$EXTRA_FLAGS" on a bash array would keep only element 0.)
CC="$CC" DB="$DB" ROOT="$ROOT" \
    EXTRA_FLAGS="$(printf '%s\n' "${EXTRA_FLAGS[@]}")" python3 - <<'PYEOF'
import json, os, shlex, subprocess, sys

cc, db, root = os.environ["CC"], os.environ["DB"], os.environ["ROOT"]
extra = os.environ["EXTRA_FLAGS"].splitlines()
entries = json.load(open(db))

def drop_flag(args, name, takes_value=False):
    """Drop `name` (and `name=...`); if takes_value, drop the next token too."""
    out, skip = [], False
    for arg in args:
        if skip:
            skip = False
            continue
        if arg == name:
            skip = takes_value
            continue
        if arg.startswith(name + "="):
            continue
        out.append(arg)
    return out

failures = []
for entry in entries:
    path = os.path.abspath(entry["file"])
    if not (path.startswith(root + "/src/") or path.startswith(root + "/test/")):
        continue
    args = shlex.split(entry["command"]) if "command" in entry else entry["arguments"]
    args = args[1:]  # drop the original compiler
    args = drop_flag(args, "-o", takes_value=True)  # -fsyntax-only writes nothing
    args = drop_flag(args, "-c")
    args = drop_flag(args, "-D_FORTIFY_SOURCE")
    # The recorded command already ends with the source file; keep one copy.
    args = [a for a in args if a not in (entry["file"], path)]
    cmd = [cc, "-fsyntax-only"] + args + extra + [path]
    proc = subprocess.run(cmd, cwd=entry.get("directory", root),
                          capture_output=True, text=True)
    if proc.returncode != 0:
        failures.append(path)
        print(f"=== {path} ===")
        print(proc.stderr, end="")
        if proc.stdout:
            print(proc.stdout, end="")

if failures:
    print(f"gcc16-analyze: FAILED on {len(failures)} file(s): {', '.join(failures)}",
          file=sys.stderr)
    sys.exit(1)
print(f"gcc16-analyze: OK ({cc}) — all src/ and test/ files clean")
PYEOF
