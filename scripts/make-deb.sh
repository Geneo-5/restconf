#!/usr/bin/env bash
# Build the restconf .deb from an existing build tree.
#
# Usage: scripts/make-deb.sh <build-dir> <output.deb>
#
# The build tree must have been configured with
# -DRESTCONF_SYSREPO_SETUP=OFF and -DCMAKE_INSTALL_PREFIX=/usr (or any
# prefix: the install below re-targets to /usr with --prefix). The
# sysrepo provisioning that cmake --install would normally run is
# deferred to the package postinst, where it runs as root against the
# real sysrepo instead of a DESTDIR staging tree.
#
# Requires dpkg-deb (Debian/Ubuntu). The unit is shipped disabled:
# postinst never enables it.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "usage: $0 <build-dir> <output.deb>" >&2
    exit 2
fi
BUILD_DIR=$1
OUT=$2
SRC_DIR=$(cd "$(dirname "$0")/.." && pwd)

if [ ! -x "$BUILD_DIR/restconf" ]; then
    echo "error: $BUILD_DIR/restconf not found (build first)" >&2
    exit 1
fi
if ! command -v dpkg-deb >/dev/null 2>&1; then
    echo "error: dpkg-deb not found" >&2
    exit 1
fi
# With a /usr prefix, relative etc/ and var/ would land under /usr/etc
# and /usr/var: the deb build needs the absolute deployment paths.
for pair in 'RESTCONF_SYSCONFDIR:STRING=/etc/restconf' \
            'RESTCONF_STATE_DIR:STRING=/var/lib/restconf'; do
    if ! grep -q "^$pair\$" "$BUILD_DIR/CMakeCache.txt" 2>/dev/null; then
        echo "error: build must be configured with -D$pair (got:" >&2
        grep "^${pair%%:*}" "$BUILD_DIR/CMakeCache.txt" >&2 || true
        echo "error: reconfigure with the absolute deployment paths" >&2
        exit 1
    fi
done
if grep -q '^RESTCONF_SYSREPO_SETUP:BOOL=ON' "$BUILD_DIR/CMakeCache.txt" 2>/dev/null; then
    echo "error: build was configured with RESTCONF_SYSREPO_SETUP=ON;" >&2
    echo "       reconfigure with -DRESTCONF_SYSREPO_SETUP=OFF so the" >&2
    echo "       sysrepo provisioning runs in postinst, not at build time" >&2
    exit 1
fi

# sysrepoctl etc. live in the bootstrap prefix; the installed binary
# resolves its libraries there too.
export LD_LIBRARY_PATH=$(ldd "$BUILD_DIR/restconf" \
    | sed -n 's/.*=> \([^ ]*libsysrepo[^ ]*\).*/\1/p' | head -1 \
    | xargs -r dirname)${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}

STAGE=$(mktemp -d)
trap 'rm -rf "$STAGE"' EXIT

DESTDIR="$STAGE" cmake --install "$BUILD_DIR" --prefix /usr >/dev/null

# systemd unit into the unit directory (the shared copy installed by
# CMake stays under /usr/share/restconf/systemd/).
mkdir -p "$STAGE/usr/lib/systemd/system"
cp "$SRC_DIR/packaging/systemd/restconf.service" \
    "$STAGE/usr/lib/systemd/system/restconf.service"

VERSION=$("$BUILD_DIR/restconf" --version | awk '{print $2}')
ARCH=$(dpkg --print-architecture)
mkdir -p "$STAGE/DEBIAN"
sed -e "s/@VERSION@/$VERSION/" -e "s/@ARCH@/$ARCH/" \
    "$SRC_DIR/packaging/debian/control" > "$STAGE/DEBIAN/control"
cp "$SRC_DIR/packaging/debian/conffiles" "$STAGE/DEBIAN/conffiles"
cp "$SRC_DIR/packaging/debian/postinst" "$STAGE/DEBIAN/postinst"
chmod 0755 "$STAGE/DEBIAN/postinst"

dpkg-deb --root-owner-group --build "$STAGE" "$OUT" >/dev/null
echo "built $OUT"
