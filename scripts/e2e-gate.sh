#!/usr/bin/env bash
# e2e gate (roadmap tests, point e2e-gate).
#
# Topology (started here, torn down by trap on exit):
#
#   pytest --https/2--> HAProxy (TLS, self-signed) --h2c--> restconf
#                                                           |
#                                                      sysrepo-plugind
#                                                       (oven plugin)
#
# Prerequisites: build/restconf built, scripts/bootstrap.sh run
# (sysrepo with ENABLE_SYSREPO_PLUGIND / ENABLE_EXAMPLES /
# ENABLE_SYSREPOCFG), cmake --install done (modules in the sysrepo repo).
# Override with BUILD_DIR / PREFIX / OVEN_SO / BACKEND_PORT / PROXY_PORT /
# E2E_PYTHON. The sysrepo repo/SHM in use are the installed dev ones
# (shared, like the integration tests); each test establishes the state
# it asserts.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PREFIX="${PREFIX:-$ROOT/build-ext/install}"
BUILD_DIR="${BUILD_DIR:-$ROOT/build}"
BACKEND_PORT="${BACKEND_PORT:-18081}"
PROXY_PORT="${PROXY_PORT:-18443}"
PYTHON="${E2E_PYTHON:-python3}"
OVEN_SO="${OVEN_SO:-$ROOT/build-ext/build/sysrepo/examples/oven.so}"

# CI exports BUILD_DIR/PREFIX relative to the repo root; the restconf
# launch below cd's into the workdir, so resolve every path to absolute
# first (otherwise "$BUILD_DIR/restconf" is looked up under $WORK).
abs_path() { (cd "$1" 2>/dev/null && pwd) || printf '%s' "$1"; }
BUILD_DIR="$(abs_path "$BUILD_DIR")"
PREFIX="$(abs_path "$PREFIX")"
OVEN_SO="$(abs_path "$OVEN_SO")"

# Same key material as the Criterion tests (test/test_datastores.c):
# written as hex to <workdir>/test-keys/<hex(iss)>/HS256_key-1, read by the server
# through the file keyring backend (RESTCONF_JWT_KEYRING=OFF).
KEY_HEX="00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"

export LD_LIBRARY_PATH="$PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

log() { echo; echo "=== e2e: $* ==="; }

for bin in "$BUILD_DIR/restconf" "$PREFIX/bin/sysrepoctl" \
	"$PREFIX/bin/sysrepo-plugind" "$PREFIX/bin/sysrepocfg" \
	"$OVEN_SO"; do
	if [ ! -x "$bin" ] && [ ! -f "$bin" ]; then
		echo "e2e-gate: prerequisite missing: $bin" >&2
		exit 1
	fi
done
for tool in haproxy openssl curl; do
	if ! command -v "$tool" >/dev/null 2>&1; then
		echo "e2e-gate: prerequisite missing: $tool" >&2
		exit 1
	fi
done

WORK="$(mktemp -d)"
PIDS=()
PLUGIND_PIDS=()
# sysrepo-plugind daemonizes (its parent exits 0), so its PIDs are
# captured as the set difference before/after start — never a global
# pkill, which would kill a plugind owned by another test/runner.
plugind_pids_now() { pgrep -x sysrepo-plugind 2>/dev/null || true; }
cleanup() {
	local pid
	for ((i = ${#PIDS[@]} - 1; i >= 0; i--)); do
		kill "${PIDS[$i]}" 2>/dev/null || true
	done
	for pid in "${PLUGIND_PIDS[@]}"; do
		kill "$pid" 2>/dev/null || true
	done
	rm -rf "$WORK"
}
trap cleanup EXIT

# Install the oven module and plugin once (idempotent on reruns).
log "install oven module and plugin"
if ! "$PREFIX/bin/sysrepoctl" -l 2>/dev/null | grep -q '^oven '; then
	"$PREFIX/bin/sysrepoctl" -i \
		"$ROOT/build-ext/src/sysrepo/examples/plugin/oven.yang" -p 0644
fi
mkdir -p "$PREFIX/lib/sysrepo-plugind/plugins"
cp -f "$OVEN_SO" "$PREFIX/lib/sysrepo-plugind/plugins/oven.so"

# Validate the PUT payload used by the tests against sysrepo first
# (candidate datastore, no commit): catches malformed JSON/XPath
# before any curl. Mirrors the workflow in AGENTS.md.
log "validate oven PUT payload with sysrepocfg"
cat > "$WORK/oven-put.json" <<'EOF'
{"oven:oven": {"turned-on": true, "temperature": 42}}
EOF
"$PREFIX/bin/sysrepocfg" -d candidate -f json --edit="$WORK/oven-put.json"

# Keyring file for the server (cwd is the workdir).
mkdir -p "$WORK/test-keys/6973737565722d61"
# Test-only key (same well-known value as the Criterion tests, in a
# mktemp workdir only) — owner-only permissions.
printf '%s\n' "$KEY_HEX" > "$WORK/test-keys/6973737565722d61/HS256_key-1"
chmod 0600 "$WORK/test-keys/6973737565722d61/HS256_key-1"

log "start sysrepo-plugind"
PLUGIND_BEFORE=$(plugind_pids_now)
"$PREFIX/bin/sysrepo-plugind" >"$WORK/plugind.log" 2>&1
for pid in $(plugind_pids_now); do
	case " $PLUGIND_BEFORE " in *" $pid "*) ;; *) PLUGIND_PIDS+=("$pid") ;; esac
done
ready=0
for _ in $(seq 1 30); do
	if "$PREFIX/bin/sysrepocfg" -d operational -f json -X \
		-x '/oven:oven-state' >/dev/null 2>&1; then
		ready=1
		break
	fi
	sleep 1
done
if [ "$ready" != "1" ]; then
	echo "e2e-gate: sysrepo-plugind did not come up" >&2
	cat "$WORK/plugind.log" >&2 || true
	exit 1
fi

log "start restconf on 127.0.0.1:$BACKEND_PORT"
(cd "$WORK" && exec "$BUILD_DIR/restconf" \
	--bind "tcp:127.0.0.1:$BACKEND_PORT") >"$WORK/restconf.log" 2>&1 &
PIDS+=($!)

log "start HAProxy (TLS :$PROXY_PORT -> h2c backend)"
# HAProxy wants a combined cert+key PEM; HTTP/2 on the frontend comes
# from the bind ALPN, h2c to the backend from 'proto h2' on the server.
openssl req -x509 -newkey rsa:2048 -nodes -days 1 \
	-keyout "$WORK/key.pem" -out "$WORK/cert.pem" \
	-subj "/CN=127.0.0.1" -addext "subjectAltName=IP:127.0.0.1" \
	>/dev/null 2>&1
cat "$WORK/key.pem" "$WORK/cert.pem" > "$WORK/combined.pem"
cat > "$WORK/haproxy.cfg" <<EOF
global
	maxconn 100

defaults
	mode http
	timeout connect 5s
	timeout client 30s
	timeout server 30s

frontend e2e
	bind 127.0.0.1:$PROXY_PORT ssl crt $WORK/combined.pem alpn h2,http/1.1
	use_backend restconf

backend restconf
	server rc 127.0.0.1:$BACKEND_PORT proto h2
EOF
haproxy -c -f "$WORK/haproxy.cfg"
haproxy -f "$WORK/haproxy.cfg" >"$WORK/haproxy.log" 2>&1 &
PIDS+=($!)

log "wait for proxy readiness"
code=000
for _ in $(seq 1 50); do
	code=$(curl -k -s --http2 -o /dev/null --max-time 1 -w '%{http_code}' \
		"https://127.0.0.1:$PROXY_PORT/.well-known/host-meta" || true)
	[ "$code" = "200" ] && break
	sleep 0.2
done
if [ "$code" != "200" ]; then
	echo "e2e-gate: proxy not ready (last HTTP $code)" >&2
	cat "$WORK/haproxy.log" "$WORK/restconf.log" >&2 || true
	exit 1
fi

log "run pytest"
RESTCONF_E2E_CA_FILE="$WORK/combined.pem" \
RESTCONF_E2E_BASE_URL="https://127.0.0.1:$PROXY_PORT" \
	RESTCONF_E2E_PORT="$PROXY_PORT" \
	"$PYTHON" -m pytest "$ROOT/test/e2e" -q

log "e2e gate passed"
