#!/bin/sh
# Local AFL++ campaign — deserialization harnesses in fuzz/, built with
# afl-clang-fast (coverage instrumentation, no libFuzzer runtime) and
# ASan+UBSan. Complement of scripts/fuzz.sh: libFuzzer is the fast
# gate (seconds), AFL++ is the long soak (5-10 min, background,
# periodic) whose havoc/mOpt mutators explore differently.
#
# Usage:
#   scripts/afl-fuzz.sh [bind|media|query|auth|parse|all] [seconds] [daemon]
#
# Default: all harnesses, 300 s each. With "daemon" as third argument
# the campaign detaches (nohup) and this script exits with its pid —
# intended for periodic background soaks:
#   scripts/afl-fuzz.sh auth 600 daemon
# Findings (crashes/hangs, queue) land in build-afl/out/<name>/ and
# the script exits non-zero if any crash OR hang was recorded (AFL++
# itself exits 0 on recorded hangs, so both directories are checked
# explicitly). Fail-closed: an afl-fuzz failure (fork server, bad
# input dir, ...) also aborts the run under set -e. Local only:
# not wired into CI. The versioned corpora in fuzz/corpus/ are copied
# into build-afl/in/ and never mutated in place.
#
# Auth: AFL_PYTHON_MODULE=fuzz/mutators/auth_mutator.py re-signs
# mutated JWTs in post_process() with the test-only key so valid
# tokens reach post-verification code; see the mutator header for
# the crypto boundary. Run from the repository root (test-keys/).

set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD_DIR="${BUILD_DIR:-$ROOT/build-afl}"
PREFIX="${PREFIX:-$ROOT/build-ext/install}"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

AFL_CC=${AFL_CC:-afl-clang-fast}
command -v "$AFL_CC" >/dev/null 2>&1 || {
	echo "afl-fuzz: $AFL_CC not found — install afl++ (afl-clang-fast)" >&2
	exit 1
}
command -v afl-fuzz >/dev/null 2>&1 || {
	echo "afl-fuzz: afl-fuzz not found — install afl++" >&2
	exit 1
}

TARGET=${1:-all}
SECS=${2:-300}

if [ "${3:-}" = daemon ]; then
	# Detach: re-exec without the daemon flag, log under build-afl/.
	mkdir -p "$BUILD_DIR"
	nohup "$0" "$TARGET" "$SECS" >"$BUILD_DIR/afl-$TARGET.log" 2>&1 &
	echo "afl-fuzz: detached pid $! (log: $BUILD_DIR/afl-$TARGET.log)"
	exit 0
fi

OBJ_DIR="$BUILD_DIR/obj"
BIN_DIR="$BUILD_DIR/bin"
mkdir -p "$OBJ_DIR" "$BIN_DIR"

export AFL_SKIP_CPUFREQ=1 AFL_I_DONT_CARE_ABOUT_MISSING_CRASHES=1
export ASAN_OPTIONS="detect_leaks=1:abort_on_error=1:symbolize=0"
export UBSAN_OPTIONS="halt_on_error=1:abort_on_error=1"

CFLAGS="-g -O1 -std=c11 -fPIE -fstack-protector-strong -fsanitize=address,undefined -fno-omit-frame-pointer -DAFL_STANDALONE"
DEFINES='-DRESTCONF_VERSION="0.1.0" -DRESTCONF_JWT_ALG="HS256" -DRESTCONF_JWT_KEYRING_ROOT="restconf" -DRESTCONF_JWT_MAX_SIZE=16384 -DRESTCONF_JWT_KEYRING=0 -DRESTCONF_JWT_FILE_KEY_DIR="test-keys"'
INCLUDES="-I$ROOT/src -isystem $PREFIX/include -isystem /usr/include/json-c"
JSONC_CFLAGS=$(pkg-config --cflags json-c)
LIBCONFIG_CFLAGS=$(pkg-config --cflags libconfig)
OPENSSL_CFLAGS=$(pkg-config --cflags openssl)
LIBS="-L$PREFIX/lib -lsysrepo -lyang -lnghttp2 -ljwt -lssl -lcrypto -ljson-c -lconfig -lpthread -lm -Wl,-rpath,$PREFIX/lib"

compile_src() {
	src="$1"
	obj="$OBJ_DIR/$(basename "$src" .c).o"
	if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
		# shellcheck disable=SC2086
		"$AFL_CC" $CFLAGS $DEFINES $INCLUDES $JSONC_CFLAGS $LIBCONFIG_CFLAGS \
			$OPENSSL_CFLAGS -c "$src" -o "$obj"
	fi
}

build_harness() {
	name="$1"
	shift
	# shellcheck disable=SC2086
	"$AFL_CC" $CFLAGS $DEFINES $INCLUDES $JSONC_CFLAGS $LIBCONFIG_CFLAGS \
		$OPENSSL_CFLAGS \
		-D"FUZZ_YANG_SEARCH=\"$PREFIX/share/yang/modules/libyang:$PREFIX/share/yang/modules/sysrepo:$ROOT/yang\"" \
		"$@" $LIBS -o "$BIN_DIR/afl_$name"
}

# Same sources as scripts/fuzz.sh (main.c excluded: the harness
# supplies main() via fuzz/fuzz_afl.h under AFL_STANDALONE).
for src in "$ROOT"/src/*.c; do
	case "$src" in
	*/main.c) continue ;;
	esac
	compile_src "$src"
done

ensure_test_keys() {
	# Test-only file keyring, same hex as TEST_KEY in test/test_auth.c.
	if [ ! -f "$ROOT/test-keys/6973737565722d61/HS256_key-1" ]; then
		mkdir -p "$ROOT/test-keys/6973737565722d61"
		printf '%s\n' "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff" \
			> "$ROOT/test-keys/6973737565722d61/HS256_key-1"
	fi
}

run_harness() {
	name="$1"
	shift
	# $DICTS is set by the caller case arm; default it so a direct call
	# cannot trip set -u on an unbound variable.
	DICTS="${DICTS:-}"
	build_harness "$name" "$@"
	in_dir="$BUILD_DIR/in/$name"
	out_dir="$BUILD_DIR/out/$name"
	if [ "${AFL_RESUME:-0}" != 1 ] || [ ! -d "$in_dir" ]; then
		rm -rf "$in_dir"
		mkdir -p "$in_dir"
		cp "$ROOT/fuzz/corpus/$name"/* "$in_dir/"
	fi
	# Fresh output unless resuming; a stale crash from a previous
	# campaign must not fail this one.
	if [ "${AFL_RESUME:-0}" != 1 ]; then
		rm -rf "$out_dir"
	fi
	mkdir -p "$out_dir"
	# Refuse a vacuous run: no seed means zero inputs, yet AFL++ exits 0.
	if [ -z "$(find "$in_dir" -type f -print -quit 2>/dev/null)" ]; then
		echo "afl-fuzz: empty input corpus for $name — refusing to run" >&2
		exit 1
	fi
	unset AFL_PYTHON_MODULE
	case "$name" in
	auth)
		ensure_test_keys
		# Resolve from the repo root, where test-keys/ lives.
		# AFL++ imports the mutator by module name, not by path.
		cd "$ROOT"
		PYTHONPATH="$ROOT/fuzz/mutators${PYTHONPATH:+:$PYTHONPATH}"
		AFL_PYTHON_MODULE="auth_mutator"
		export PYTHONPATH AFL_PYTHON_MODULE
		;;
	parse)
		cd "$ROOT"
		;;
	esac
	# $DICTS (e.g. "-x .../http.dict") is set by the caller case;
	# it belongs to afl-fuzz, before --, never to the compiler.
	# shellcheck disable=SC2086
	# -m none: a memory cap starves ASan's shadow-memory reservation
	# (RLIMIT_AS), the fork server then aborts before any input.
	# -t 1000+ bounds each input at 1 s (+25%); a hung input is saved
	# under out/hangs and AFL++ still exits 0 — check both dirs.
	rc=0
	afl-fuzz -i "$in_dir" -o "$out_dir" -V "$SECS" -t 1000+ -m none \
		$DICTS -- "$BIN_DIR/afl_$name" @@ || rc=$?
	if [ "$rc" -ne 0 ]; then
		echo "afl-fuzz: afl-fuzz failed for $name (exit $rc)" >&2
		exit "$rc"
	fi
	if [ -n "$(find "$out_dir" -path '*/crashes/*' -type f -print -quit 2>/dev/null)" ]; then
		echo "afl-fuzz: crashes recorded for $name under $out_dir/crashes" >&2
		exit 1
	fi
	if [ -n "$(find "$out_dir" -path '*/hangs/*' -type f -print -quit 2>/dev/null)" ]; then
		echo "afl-fuzz: hangs recorded for $name under $out_dir/hangs" >&2
		exit 1
	fi
	echo "afl-fuzz: $name clean ($SECS s)"
}

case "$TARGET" in
bind)   DICTS="-x $ROOT/fuzz/dict/http.dict"; run_harness bind "$ROOT/fuzz/fuzz_bind.c" "$OBJ_DIR/http.o" ;;
media)  DICTS="-x $ROOT/fuzz/dict/http.dict -x $ROOT/fuzz/dict/json.dict"; run_harness media "$ROOT/fuzz/fuzz_media.c" "$OBJ_DIR/encode.o" ;;
query)  DICTS="-x $ROOT/fuzz/dict/http.dict -x $ROOT/fuzz/dict/json.dict"; run_harness query "$ROOT/fuzz/fuzz_query.c" \
		"$OBJ_DIR/router.o" "$OBJ_DIR/store.o" "$OBJ_DIR/auth.o" \
		"$OBJ_DIR/encode.o" "$OBJ_DIR/nacm.o" "$OBJ_DIR/http.o" \
		"$OBJ_DIR/config.o" ;;
auth)   DICTS="-x $ROOT/fuzz/dict/http.dict"; run_harness auth "$ROOT/fuzz/fuzz_auth.c" "$OBJ_DIR/auth.o" ;;
parse)  DICTS="-x $ROOT/fuzz/dict/json.dict -x $ROOT/fuzz/dict/http.dict"; run_harness parse "$ROOT/fuzz/fuzz_parse.c" "$OBJ_DIR/encode.o" ;;
all)
	"$0" bind "$SECS"
	"$0" media "$SECS"
	"$0" query "$SECS"
	"$0" auth "$SECS"
	"$0" parse "$SECS"
	exit 0 ;;
*)
	echo "afl-fuzz: unknown target '$TARGET' (bind|media|query|auth|parse|all)" >&2
	exit 2 ;;
esac

cd "$ROOT"
