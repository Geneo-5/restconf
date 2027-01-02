#!/usr/bin/env bash
# Install/update the restconf YANG modules in sysrepo.
#
# Required environment variables: RC_MODULE_DIR, RC_MODULE_PERMS,
# SR_MODULE_DIR, SYSREPOCTL_EXECUTABLE. Optional: RC_MODULE_OWNER,
# RC_MODULE_GROUP, RC_DISABLE_RUNNING.
#
# No eval anywhere: every sysrepoctl invocation is built as an argument
# array, so integrator-supplied paths/owners cannot inject commands.
# DESTDIR is refused: sysrepoctl writes into the live sysrepo
# repository, which a staging DESTDIR cannot confine (see CMakeLists.txt
# install(CODE), which skips this script under DESTDIR instead).
set -euo pipefail

if [ -n "${DESTDIR:-}" ]; then
    echo "setup.sh: refusing to run under DESTDIR=$DESTDIR (sysrepoctl writes to the live repository, not the staging tree)" >&2
    exit 1
fi
if [ -z "${RC_MODULE_DIR:-}" ] || [ -z "${RC_MODULE_PERMS:-}" ] || [ -z "${SR_MODULE_DIR:-}" ]; then
    echo "Required environment variables not defined!" >&2
    exit 1
fi
if ! [[ "$RC_MODULE_PERMS" =~ ^[0-7]{3,4}$ ]]; then
    echo "setup.sh: RC_MODULE_PERMS must be octal permissions, got '$RC_MODULE_PERMS'" >&2
    exit 1
fi
for _v in "${RC_MODULE_OWNER:-}" "${RC_MODULE_GROUP:-}"; do
    if [ -n "$_v" ] && ! [[ "$_v" =~ ^[A-Za-z0-9._-]+$ ]]; then
        echo "setup.sh: invalid owner/group name '$_v'" >&2
        exit 1
    fi
done

# import functions and modules arrays
script_directory=$(dirname "$0")
# shellcheck source=common.sh
source "${script_directory}/common.sh"

# get path to sysrepoctl executable, this will be stored in $SYSREPOCTL
SYSREPOCTL_GET_PATH

PERMS=${RC_MODULE_PERMS}
OWNER=${RC_MODULE_OWNER:-}
GROUP=${RC_MODULE_GROUP:-}
DISABLE_RUNNING=${RC_DISABLE_RUNNING:-}

# the install command is accumulated as an argument array
CMD_INSTALL=()

trim() {
    local s=$1
    s=${s#"${s%%[![:space:]]*}"}
    s=${s%"${s##*[![:space:]]}"}
    printf '%s' "$s"
}

# Look up an installed module (flag "I") in $SCTL_MODULES. On success
# sets SCTL_REVISION/SCTL_OWNER/SCTL_GROUP/SCTL_PERMS/SCTL_FEATURES.
installed_module_info() {
    local wanted=$1 line f1 f2 f3 f4 f5 f6 _f4
    while IFS= read -r line; do
        # sysrepoctl -l rows are pipe-separated; skip header/separator
        [[ "$line" == *'|'* ]] || continue
        IFS='|' read -r f1 f2 f3 f4 f5 f6 _rest <<< "$line"
        [ "$(trim "$f1")" = "$wanted" ] || continue
        [ "$(trim "$f3")" = "I" ] || continue
        SCTL_REVISION=$(trim "$f2")
        _f4=$(trim "$f4")
        SCTL_OWNER=${_f4%%:*}
        SCTL_GROUP=${_f4##*:}
        SCTL_PERMS=$(trim "$f5")
        SCTL_FEATURES=" $(trim "$f6") "
        return 0
    done <<< "$SCTL_MODULES"
    return 1
}

# Append one -i invocation to CMD_INSTALL (one combined sysrepoctl -s
# call installs every new module, as before).
queue_install() {
    local module_dir=$1 file=$2
    if [ "${#CMD_INSTALL[@]}" -eq 0 ]; then
        CMD_INSTALL=("$SYSREPOCTL" -s "$module_dir" -v2)
    fi
    CMD_INSTALL+=(-i "$module_dir/$file" -p "$PERMS")
    if [ -n "$DISABLE_RUNNING" ]; then
        CMD_INSTALL+=(-m 'running:')
    fi
    if [ -n "$OWNER" ]; then
        CMD_INSTALL+=(-o "$OWNER")
    fi
    if [ -n "$GROUP" ]; then
        CMD_INSTALL+=(-g "$GROUP")
    fi
}

update_module() {
    if ! "$SYSREPOCTL" -U "$1/$2" -s "$1" -v2; then
        echo "setup.sh: failed to update $2" >&2
        exit 1
    fi
}

change_perms() {
    local args=("$SYSREPOCTL" -c "$1" -p "$PERMS" -v2)
    if [ -n "$OWNER" ]; then
        args+=(-o "$OWNER")
    fi
    if [ -n "$GROUP" ]; then
        args+=(-g "$GROUP")
    fi
    if ! "${args[@]}"; then
        echo "setup.sh: failed to change permissions of $1" >&2
        exit 1
    fi
}

enable_feature() {
    if ! "$SYSREPOCTL" -c "$1" -e "$2" -v2; then
        echo "setup.sh: failed to enable feature $2 on $1" >&2
        exit 1
    fi
}

setup_cmd() {
    local module_dir=$1
    shift
    local spec file name revision tokens idx token feature
    for spec in "$@"; do
        # validate the spec before it reaches any command line
        if ! [[ "$spec" =~ ^[A-Za-z0-9_@.-]+\.yang( -e [A-Za-z0-9_.-]+)*$ ]]; then
            echo "setup.sh: invalid module spec '$spec'" >&2
            exit 1
        fi
        read -ra tokens <<< "$spec"
        file=${tokens[0]}
        name=${file%%@*}
        if ! installed_module_info "$name"; then
            queue_install "$module_dir" "$file"
            continue
        fi

        revision=${file#*@}
        revision=${revision%.yang}
        if [[ "$SCTL_REVISION" < "$revision" ]]; then
            update_module "$module_dir" "$file"
        fi

        if [ "$SCTL_PERMS" != "$PERMS" ] \
            || { [ -n "$OWNER" ] && [ "$SCTL_OWNER" != "$OWNER" ]; } \
            || { [ -n "$GROUP" ] && [ "$SCTL_GROUP" != "$GROUP" ]; }; then
            change_perms "$name"
        fi

        # enable every requested -e feature not already enabled
        idx=1
        while [ "$idx" -lt "${#tokens[@]}" ]; do
            if [ "${tokens[$idx]}" != "-e" ] || [ "$((idx + 1))" -ge "${#tokens[@]}" ]; then
                echo "setup.sh: malformed feature list in '$spec'" >&2
                exit 1
            fi
            feature=${tokens[$((idx + 1))]}
            case "$SCTL_FEATURES" in
                *" $feature "*) ;;
                *) enable_feature "$name" "$feature" ;;
            esac
            idx=$((idx + 2))
        done
    done
}

# get current modules
if ! SCTL_MODULES=$("$SYSREPOCTL" -l); then
    echo "setup.sh: sysrepoctl -l failed" >&2
    exit 1
fi

# setup the commands for install, modules are listed in common.sh
setup_cmd "$RC_MODULE_DIR" "${RC_MODULES[@]}"
setup_cmd "$SR_MODULE_DIR" "${SR_MODULES[@]}"

# install all the new modules
if [ "${#CMD_INSTALL[@]}" -gt 0 ]; then
    if ! "${CMD_INSTALL[@]}"; then
        echo "setup.sh: module installation failed" >&2
        exit 1
    fi
fi
