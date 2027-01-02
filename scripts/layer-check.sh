#!/bin/sh
# Layer-boundary gate (roadmap point `couches`).
#
# Verifies that no external dependency symbol escapes its layer in src/:
#   nghttp2_*  -> http only      jwt_* / keyutils / json-c -> auth only
#   sr_nacm_*  -> nacm only      sr_* -> store / nacm only
#   libyang    -> encode (print/parse), store (URI resolution, dup)
# rc_store_session_raw() is declared only in src/store_internal.h and
# called only from src/nacm.c in src/ (unit tests may include it).
# Comment lines are ignored: naming a foreign symbol in a comment is fine.
# Usage: scripts/layer-check.sh [SRC_DIR]   (default: ./src)
set -u

SRC_DIR="${1:-src}"
fail=0
# Fail closed on a vacuous pass: if the directory holds no sources
# (typo, wrong cwd), every check below would trivially succeed.
checked=0
for file in "$SRC_DIR"/*.c "$SRC_DIR"/*.h; do
	[ -e "$file" ] && checked=$((checked + 1))
done
if [ "$checked" -eq 0 ]; then
	echo "layer-check: no .c/.h files under $SRC_DIR — refusing to pass" >&2
	exit 1
fi

# code_lines FILE: drop comment-only lines (/* ... */, * ..., // ...).
code_lines() {
	grep -vE '^[[:space:]]*(\*|/\*|//)' "$1"
}

# check_pattern PATTERN ALLOWED_GLOB...  — fail on a match in any other file.
check_pattern() {
	pattern="$1"
	shift
	for file in "$SRC_DIR"/*.c "$SRC_DIR"/*.h; do
		[ -e "$file" ] || continue
		base=$(basename "$file")
		allowed=0
		for pat in "$@"; do
			case "$base" in $pat) allowed=1 ;; esac
		done
		[ "$allowed" = 1 ] && continue
		if code_lines "$file" | grep -qE "$pattern"; then
			echo "layer-check: $pattern used outside its layer in $base" >&2
			code_lines "$file" | grep -nE "$pattern" >&2
			fail=1
		fi
	done
}

check_pattern '\bnghttp2_[a-z]' 'http.c' 'http.h'
check_pattern '\bjwt_[a-z]' 'auth.c' 'auth.h'
check_pattern 'sr_nacm_' 'nacm.c' 'nacm.h'
check_pattern '\bsr_[a-z]' 'store.c' 'store.h' 'nacm.c' 'nacm.h' 'store_internal.h'
check_pattern '#include <libyang/' 'encode.c' 'store.c'
check_pattern '#include <sysrepo' 'store.c' 'nacm.c'
check_pattern '#include <nghttp2/' 'http.c'
check_pattern '#include <(jwt|keyutils|json-c)/' 'auth.c'

# rc_store_session_raw: declaration only in store_internal.h, calls only in nacm.c.
if code_lines "$SRC_DIR/store.h" | grep -q 'rc_store_session_raw'; then
	echo "layer-check: rc_store_session_raw leaked into public store.h" >&2
	fail=1
fi
for file in "$SRC_DIR"/*.c; do
	base=$(basename "$file")
	# store.c defines it; nacm.c is its only caller.
	case "$base" in nacm.c|store.c) continue ;; esac
	if code_lines "$file" | grep -q 'rc_store_session_raw'; then
		echo "layer-check: rc_store_session_raw called outside nacm.c in $base" >&2
		fail=1
	fi
done

if [ "$fail" != 0 ]; then
	echo "layer-check: FAILED" >&2
	exit 1
fi
echo "layer-check: OK (src/ layer boundaries respected)"
