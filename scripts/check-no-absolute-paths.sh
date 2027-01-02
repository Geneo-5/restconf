#!/bin/sh
# Fail if a machine-specific absolute path (user home, /Users, /root) leaks
# into tracked sources, docs or scripts. Use repository-relative paths
# (e.g. build-ext/src/..., src/...) or $PWD/${{ github.workspace }} instead.
# /tmp in test code is fine: mkdtemp/socket fixtures, not the project root.
# The script excludes itself: it necessarily contains the banned patterns.
set -eu

cd "$(git rev-parse --show-toplevel)"

# Character classes keep the banned literals out of this file itself;
# --exclude on the script name is a second guard.
if grep -rn -I -E -e '/U[s]ers/' -e '/ho[m]e/' -e '/ro[o]t/' \
        --exclude-dir=.git \
        --exclude-dir=build --exclude-dir=build-* \
        --exclude-dir=__pycache__ \
        --exclude=check-no-absolute-paths.sh \
        --exclude='*.pyc' .
then
    echo "check-no-absolute-paths: FAIL - absolute machine-specific path found above" >&2
    echo "Use repository-relative paths instead." >&2
    exit 1
fi

echo "check-no-absolute-paths: OK"
