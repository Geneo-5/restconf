#!/bin/sh
# Local libFuzzer campaign — deserialization harnesses in fuzz/.
#
# Usage:
#   scripts/fuzz.sh [bind|media|query|auth|parse|all] [runs]
#
# Default: all harnesses, 20000 runs each against the versioned
# corpora in fuzz/corpus/. Builds into build-fuzz/ (gitignored) with
# clang -fsanitize=fuzzer,address,undefined. Requires clang with a
# bundled libclang_rt.fuzzer and the dev build already bootstrapped
# (scripts/bootstrap.sh). Local only: not wired into CI (roadmap
# point fuzz-serialization, owner decision 2027-01-01).
#
# Auth harness: runs with the test-only file keyring backend
# (RESTCONF_JWT_KEYRING=0) from the repository root so test-keys/
# resolves, exactly like restconf-test. Parse harness: YANG search
# path baked from the install prefix + the source yang/ tree.
# A crash leaves a reproducer in build-fuzz/crashes/<name>/ — fix the
# bug, do not delete the reproducer silently.

set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BUILD_DIR="${BUILD_DIR:-$ROOT/build-fuzz}"
PREFIX="${PREFIX:-$ROOT/build-ext/install}"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"

CLANG=${CLANG:-clang}
command -v "$CLANG" >/dev/null 2>&1 || {
	echo "fuzz: $CLANG not found — install clang with libFuzzer" >&2
	exit 1
}

TARGET=${1:-all}
RUNS=${2:-20000}
OBJ_DIR="$BUILD_DIR/obj"
BIN_DIR="$BUILD_DIR/bin"
mkdir -p "$OBJ_DIR" "$BIN_DIR" "$BUILD_DIR/crashes"

CFLAGS="-g -O1 -std=c11 -fPIE -fstack-protector-strong -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer"
DEFINES='-DRESTCONF_VERSION="0.1.0" -DRESTCONF_JWT_ALG="HS256" -DRESTCONF_JWT_KEYRING_ROOT="restconf" -DRESTCONF_JWT_MAX_SIZE=16384 -DRESTCONF_JWT_KEYRING=0 -DRESTCONF_JWT_FILE_KEY_DIR="test-keys"'
INCLUDES="-I$ROOT/src -isystem $PREFIX/include -isystem /usr/include/json-c"
JSONC_CFLAGS=$(pkg-config --cflags json-c 2>/dev/null || true)
LIBCONFIG_CFLAGS=$(pkg-config --cflags libconfig 2>/dev/null || true)
OPENSSL_CFLAGS=$(pkg-config --cflags openssl 2>/dev/null || true)
LIBS="-L$PREFIX/lib -lsysrepo -lyang -lnghttp2 -ljwt -lssl -lcrypto -ljson-c -lconfig -lpthread -lm -Wl,-rpath,$PREFIX/lib"

compile_src() {
	src="$1"
	obj="$OBJ_DIR/$(basename "$src" .c).o"
	if [ ! -f "$obj" ] || [ "$src" -nt "$obj" ]; then
		# shellcheck disable=SC2086
		"$CLANG" $CFLAGS $DEFINES $INCLUDES $JSONC_CFLAGS $LIBCONFIG_CFLAGS $OPENSSL_CFLAGS -c "$src" -o "$obj"
	fi
}

build_harness() {
	name="$1"
	shift
	# shellcheck disable=SC2086
	"$CLANG" $CFLAGS $DEFINES $INCLUDES $JSONC_CFLAGS $LIBCONFIG_CFLAGS $OPENSSL_CFLAGS \
		-D"FUZZ_YANG_SEARCH=\"$PREFIX/share/yang/modules/libyang:$PREFIX/share/yang/modules/sysrepo:$ROOT/yang\"" \
		"$@" $LIBS -o "$BIN_DIR/fuzz_$name"
}

# Compile the server sources once (main.c excluded: harnais supply
# LLVMFuzzerTestOneInput; the tests' file-backend defines apply).
for src in "$ROOT"/src/*.c; do
	case "$src" in
	*/main.c) continue ;;
	esac
	compile_src "$src"
done

run_harness() {
	name="$1"
	mkdir -p "$BUILD_DIR/crashes/$name" "$BUILD_DIR/corpus/$name"
	# Run against a copy: libFuzzer writes interesting inputs back
	# into the corpus it is given, and the versioned corpora in
	# fuzz/corpus/ must stay exactly the hand-written seeds.
	if [ ! -d "$BUILD_DIR/corpus/$name/.seeded" ]; then
		rm -rf "$BUILD_DIR/corpus/$name"
		mkdir -p "$BUILD_DIR/corpus/$name"
		cp "$ROOT/fuzz/corpus/$name"/* "$BUILD_DIR/corpus/$name/"
		touch "$BUILD_DIR/corpus/$name/.seeded"
	fi
	"$BIN_DIR/fuzz_$name" "$BUILD_DIR/corpus/$name" \
		-max_total_time=0 -runs="$RUNS" \
		-artifact_prefix="$BUILD_DIR/crashes/$name/" 2>&1 | tail -3
}

case "$TARGET" in
bind)
	build_harness bind "$ROOT/fuzz/fuzz_bind.c" "$OBJ_DIR/http.o" ;;
media)
	build_harness media "$ROOT/fuzz/fuzz_media.c" "$OBJ_DIR/encode.o" ;;
query)
	build_harness query "$ROOT/fuzz/fuzz_query.c" \
		"$OBJ_DIR/router.o" "$OBJ_DIR/store.o" "$OBJ_DIR/auth.o" \
		"$OBJ_DIR/encode.o" "$OBJ_DIR/nacm.o" "$OBJ_DIR/http.o" \
		"$OBJ_DIR/config.o" ;;
auth)
	build_harness auth "$ROOT/fuzz/fuzz_auth.c" "$OBJ_DIR/auth.o" ;;
parse)
	build_harness parse "$ROOT/fuzz/fuzz_parse.c" "$OBJ_DIR/encode.o" ;;
all)
	"$0" bind "$RUNS"
	"$0" media "$RUNS"
	"$0" query "$RUNS"
	"$0" auth "$RUNS"
	"$0" parse "$RUNS"
	exit 0 ;;
*)
	echo "fuzz: unknown target '$TARGET' (bind|media|query|auth|parse|all)" >&2
	exit 2 ;;
esac

cd "$ROOT"
run_harness "$TARGET"
