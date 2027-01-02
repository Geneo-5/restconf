#!/usr/bin/env bash
# Packaging test: configure a throwaway build with
# RESTCONF_SYSREPO_SETUP=OFF (provisioning deferred to the deb
# postinst), stage a DESTDIR install with prefix /usr, assert the
# deployment layout, then build and inspect the .deb. No system
# state is touched.
#
# Usage: test/test_packaging.sh <source-dir>
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "usage: $0 <source-dir>" >&2
    exit 2
fi
SRC_DIR=$1

fail() { echo "packaging FAIL: $*" >&2; exit 1; }
need() { [ -e "$1" ] || fail "missing $1"; }

# CMake only registers this test when dpkg-deb was found at configure
# time; if it vanished since, fail instead of passing vacuously.
command -v dpkg-deb >/dev/null 2>&1 || fail "dpkg-deb absent — refusing to pass without the .deb checks"
[ -d "$SRC_DIR/build-ext/install" ] || fail "build-ext/install absent (run scripts/bootstrap.sh)"

export PKG_CONFIG_PATH="$SRC_DIR/build-ext/install/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export LD_LIBRARY_PATH="$SRC_DIR/build-ext/install/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
PBD="$WORK/build"

# KEYRING=OFF: the packaging layout is independent of the JWT key backend,
# and CI runners have no kernel keyring nor libkeyutils-dev installed.
cmake -S "$SRC_DIR" -B "$PBD" -DCMAKE_PREFIX_PATH="$SRC_DIR/build-ext/install" \
    -DRESTCONF_SYSREPO_SETUP=OFF -DRESTCONF_TESTS=OFF \
    -DRESTCONF_JWT_KEYRING=OFF \
    -DRESTCONF_SYSCONFDIR=/etc/restconf \
    -DRESTCONF_STATE_DIR=/var/lib/restconf >/dev/null
cmake --build "$PBD" --target restconf -j"$(nproc)" >/dev/null
[ -x "$PBD/restconf" ] || fail "restconf not built"

# 1. Deployment layout under a /usr prefix.
DESTDIR="$WORK" cmake --install "$PBD" --prefix /usr >/dev/null
[ -x "$WORK/usr/sbin/restconf" ] || fail "binary not in sbindir"
need "$WORK/usr/share/yang/modules/restconf"
[ "$(find "$WORK/usr/share/yang/modules/restconf" -name '*.yang' | wc -l)" -ge 2 ] \
    || fail "YANG modules not installed"
need "$WORK/usr/share/restconf/scripts/setup.sh"
[ -x "$WORK/usr/share/restconf/scripts/setup.sh" ] \
    || fail "setup.sh not executable"
need "$WORK/usr/share/restconf/scripts/common.sh"
need "$WORK/usr/share/restconf/systemd/restconf.service"
need "$WORK/usr/share/restconf/haproxy/restconf.cfg"
need "$WORK/etc/restconf/restconf.conf"
grep -q '^bind = "tcp:127.0.0.1:8080";' "$WORK/etc/restconf/restconf.conf" \
    || fail "default config missing bind"
[ -d "$WORK/var/lib/restconf" ] || fail "state directory not created"

# 2. Unit file: generated from the template with the configured
#    deployment paths, syntax (with the staged root) when
#    systemd-analyze supports --root, plus the server contract.
UNIT="$WORK/usr/share/restconf/systemd/restconf.service"
grep -q '^ExecStart=/usr/sbin/restconf --config /etc/restconf/restconf.conf$' "$UNIT" \
    || fail "unit ExecStart contract broken"
grep -q '^ReadWritePaths=/var/lib/restconf$' "$UNIT" \
    || fail "unit ReadWritePaths must match RESTCONF_STATE_DIR"
grep -q '@RESTCONF_' "$UNIT" && fail "unrendered placeholder left in unit"
grep -q '^User=restconf$' "$UNIT" || fail "unit must run unprivileged"
if command -v systemd-analyze >/dev/null 2>&1; then
    # verify --root looks units up in usr/lib/systemd/system under
    # the root, not at an arbitrary path: stage the unit there.
    mkdir -p "$WORK/usr/lib/systemd/system"
    cp "$WORK/usr/share/restconf/systemd/restconf.service" \
        "$WORK/usr/lib/systemd/system/restconf.service"
    # Older systemd (255, Ubuntu 24.04) resolves the dependency graph
    # strictly inside --root and fails on the missing basic targets;
    # newer versions fall back to the host. Stage minimal stubs so
    # the check is deterministic across versions.
    for tgt in sysinit.target basic.target multi-user.target \
            network.target; do
        printf '[Unit]\nDescription=stub for verify\n' \
            > "$WORK/usr/lib/systemd/system/$tgt"
    done
    printf '[Unit]\nDescription=stub sysrepo-plugind\n\n[Service]\nType=simple\nExecStart=/usr/bin/true\n' \
        > "$WORK/usr/lib/systemd/system/sysrepo-plugind.service"
    systemd-analyze verify --root="$WORK" restconf.service \
        >/dev/null 2>&1 || fail "systemd-analyze verify rejected the unit"
fi

# 2b. HAProxy example: TLS-termination contract, and syntax when
#     haproxy is available (generate a throwaway self-signed cert).
HP="$SRC_DIR/packaging/haproxy/restconf.cfg"
grep -q 'ssl crt .* alpn h2,http/1.1' "$HP" || fail "haproxy example missing TLS+ALPN bind"
grep -q 'proto h2' "$HP" || fail "haproxy example missing h2c backend"
grep -q 'early-data' "$HP" && grep -q 'never add' "$HP" \
    || fail "haproxy example must warn against 0-RTT"
if command -v haproxy >/dev/null 2>&1; then
    HPWORK="$WORK/haproxy-check"
    mkdir -p "$HPWORK"
    openssl req -x509 -newkey rsa:2048 -nodes -days 1 \
        -keyout "$HPWORK/key.pem" -out "$HPWORK/cert.pem" \
        -subj "/CN=restconf.example.com" >/dev/null 2>&1
    cat "$HPWORK/key.pem" "$HPWORK/cert.pem" > "$HPWORK/combined.pem"
    sed "s|/etc/haproxy/certs/restconf.pem|$HPWORK/combined.pem|" "$HP" \
        > "$HPWORK/restconf.cfg"
    haproxy -c -f "$HPWORK/restconf.cfg" >/dev/null 2>&1 \
        || fail "haproxy -c rejected the shipped example"
fi

# 3. Script syntax and .deb assembly.
bash -n "$SRC_DIR/scripts/make-deb.sh"
bash -n "$SRC_DIR/packaging/debian/postinst"
bash -n "$SRC_DIR/scripts/setup.sh"

# make-deb.sh must refuse the KEYRING=OFF (test-only) build above.
if "$SRC_DIR/scripts/make-deb.sh" "$PBD" "$WORK/restconf-testonly.deb" >/dev/null 2>&1; then
    fail "make-deb.sh accepted a non-production build"
fi
[ ! -e "$WORK/restconf-testonly.deb" ] || fail "make-deb.sh produced a deb from a test-only build"

# Production build for the .deb: keyring backend on, no sanitizers or
# coverage, absolute deployment paths (as make-deb.sh requires).
PPBD="$WORK/pbuild"
cmake -S "$SRC_DIR" -B "$PPBD" -DCMAKE_PREFIX_PATH="$SRC_DIR/build-ext/install" \
    -DRESTCONF_SYSREPO_SETUP=OFF -DRESTCONF_TESTS=OFF \
    -DRESTCONF_JWT_KEYRING=ON -DRESTCONF_SANITIZE=OFF -DRESTCONF_COVERAGE=OFF \
    -DRESTCONF_SYSCONFDIR=/etc/restconf \
    -DRESTCONF_STATE_DIR=/var/lib/restconf >/dev/null \
    || fail "production configure failed"
cmake --build "$PPBD" --target restconf -j"$(nproc)" >/dev/null \
    || fail "production build failed"
if ! readelf -d "$PPBD/restconf" 2>/dev/null | grep -q 'NEEDED.*libkeyutils'; then
    echo "packaging: production binary DT_NEEDED (diagnostic):" >&2
    readelf -d "$PPBD/restconf" >&2 || true
    grep -E '^(RESTCONF_JWT_KEYRING|KEYUTILS_FOUND):' "$PPBD/CMakeCache.txt" >&2 || true
    fail "production binary lacks libkeyutils"
fi

"$SRC_DIR/scripts/make-deb.sh" "$PPBD" "$WORK/restconf.deb" >/dev/null
[ "$(dpkg-deb -f "$WORK/restconf.deb" Package)" = "restconf" ] \
    || fail "deb package name wrong"
CONTENTS=$(dpkg-deb --contents "$WORK/restconf.deb")
for path in ./usr/sbin/restconf \
            ./usr/share/yang/modules/restconf/ietf-restconf-monitoring@2017-01-26.yang \
            ./usr/share/restconf/scripts/setup.sh \
            ./usr/share/restconf/systemd/restconf.service \
            ./usr/share/restconf/haproxy/restconf.cfg \
            ./etc/restconf/restconf.conf \
            ./var/lib/restconf; do
    grep -qF "$path" <<<"$CONTENTS" || fail "deb missing $path"
done
# Unit directory: ./lib/... on non-merged-usr, ./usr/lib/... merged.
grep -qE '\./(usr/)?lib/systemd/system/restconf\.service' <<<"$CONTENTS" \
    || fail "deb missing the systemd unit"
# -e extracts the control archive (DEBIAN/); -x only extracts the payload.
dpkg-deb -e "$WORK/restconf.deb" "$WORK/extract"
[ -x "$WORK/extract/postinst" ] || fail "postinst not executable"
[ -f "$WORK/extract/conffiles" ] || fail "conffiles missing"
grep -q '^/etc/restconf/restconf.conf$' "$WORK/extract/conffiles" \
    || fail "conffiles must list the default config"
grep -q '^Depends:.*sysrepo,' "$WORK/extract/control" \
    || fail "control must depend on sysrepo (sysrepoctl + plugind)"
grep -q 'libkeyutils1' "$WORK/extract/control" \
    || fail "control must depend on libkeyutils1 (keyring backend)"
grep -q 'sysrepoctl not found' "$WORK/extract/postinst" \
    || fail "postinst must fail loudly when sysrepoctl is missing"

echo "packaging: OK"
