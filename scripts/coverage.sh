#!/bin/bash
# Code coverage, local only (roadmap tests, point coverage-feedback).
#
# Builds a dedicated instrumented tree (build-coverage/, gitignored) with
# -DRESTCONF_COVERAGE=ON, runs the Criterion suite and then the e2e gate
# against that build, and finally aggregates gcov per src/*.c file into
# doc/coverage-YYYY-MM-DD.md. No CI threshold: this is a measurement to
# steer test strategy, not a gate (see the point in the roadmap).
#
# Usage: scripts/coverage.sh [BUILD_DIR]
# Requires: scripts/bootstrap.sh already run (incl. oven plugin build),
# gcov, haproxy, pytest (E2E_PYTHON, default python3).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${PREFIX:-$ROOT/build-ext/install}"
BUILD="${1:-$ROOT/build-coverage}"
DATE="$(date -u +%F)"

[ -d "$PREFIX" ] || { echo "coverage: $PREFIX missing — run scripts/bootstrap.sh first" >&2; exit 1; }
command -v gcov >/dev/null 2>&1 || { echo "coverage: gcov not found" >&2; exit 1; }

PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig" \
    cmake -B "$BUILD" -S "$ROOT" \
        -DCMAKE_PREFIX_PATH="$PREFIX" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        -DCMAKE_BUILD_TYPE=Release \
        -DRESTCONF_JWT_KEYRING=OFF \
        -DRESTCONF_COVERAGE=ON

cmake --build "$BUILD" -j"$(nproc)"
# Zero the counters before the measured runs so the report reflects only
# Criterion + e2e, not the build itself.
find "$BUILD" -name '*.gcda' -delete

ctest --test-dir "$BUILD" --no-tests=error --timeout 600 --output-on-failure
# e2e-gate takes BUILD_DIR/PREFIX; the instrumented binary must be the one
# under test so its .gcda files are produced by the e2e run too.
BUILD_DIR="$BUILD" PREFIX="$PREFIX" "$ROOT/scripts/e2e-gate.sh"

REPORT="$ROOT/doc/coverage-$DATE.md"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT

# gcov once per object directory (restconf and restconf-test compile the
# same src/*.c, counters merge per file); keep one summary per file.
for objdir in "$BUILD/CMakeFiles/restconf.dir" "$BUILD/CMakeFiles/restconf-test.dir"; do
    [ -d "$objdir" ] || continue
    dest="$OUT/$(basename "$objdir")"
    mkdir -p "$dest"
    for gcno in "$objdir/src/"*.gcno; do
        [ -f "$gcno" ] || continue
        base="$(basename "$gcno" .gcno)"
        # gcov prints the per-file summary on stdout (not in the .gcov
        # files); capture it for the aggregation below.
        (cd "$dest" && gcov -b -o "$objdir/src" "$base.gcno") >>"$dest/summary.txt" 2>&1 || continue
    done
done

# Aggregate the captured gcov summaries: one File block per source file.
python3 - "$OUT" "$DATE" "$REPORT" <<'PY'
import glob, os, re, sys
out, date, report = sys.argv[1], sys.argv[2], sys.argv[3]

# One entry per source file. gcov runs once per object set (restconf and
# restconf-test both compile src/*.c), so keep the best observed value.
stats = {}
for path in glob.glob(os.path.join(out, "**", "summary.txt"), recursive=True):
    cur = None  # full path of the File block being parsed
    with open(path, errors="replace") as fh:
        for line in fh:
            if m := re.match(r"File '([^']+)'", line):
                cur = m.group(1)
                continue
            if cur is None or "/src/" not in cur:
                continue
            st = stats.setdefault(os.path.basename(cur),
                                  {"pct": 0.0, "total": 0, "branch": None})
            if m := re.match(r"Lines executed:([\d.]+)% of (\d+)", line):
                st["pct"] = max(st["pct"], float(m.group(1)))
                st["total"] = max(st["total"], int(m.group(2)))
            elif m := re.match(r"Branches executed:([\d.]+)%", line):
                v = float(m.group(1))
                st["branch"] = v if st["branch"] is None else max(st["branch"], v)

rows = sorted(stats.items())
tot_lines = sum(st["total"] for _, st in rows)
tot_exec = sum(round(st["pct"] * st["total"] / 100.0) for _, st in rows)
overall = 100.0 * tot_exec / tot_lines if tot_lines else 0.0
with open(report, "w") as fh:
    fh.write(f"# Coverage report — {date}\n\n")
    fh.write("Measured locally with `scripts/coverage.sh`: instrumented build\n")
    fh.write("(`-DRESTCONF_COVERAGE=ON`, `build-coverage/`), Criterion suite\n")
    fh.write("(`ctest`) then the e2e gate against the instrumented binary.\n")
    fh.write("Per-file values are the maximum observed across the `restconf`\n")
    fh.write("and `restconf-test` object sets (gcov counters are per object).\n")
    fh.write(f"**Overall (line-weighted): {overall:.1f}%**\n\n")
    fh.write("| File | Lines % | Lines | Branches % |\n")
    fh.write("|---|---|---:|---:|\n")
    for name, st in rows:
        br = f"{st['branch']:.1f}" if st["branch"] is not None else "—"
        fh.write(f"| `{name}` | {st['pct']:.1f} | {st['total']} | {br} |\n")
print(f"coverage: {overall:.1f}% overall, report written to {report}")
PY
