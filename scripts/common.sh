# common.sh - contains common functions and variables for the scripts

# arrays of modules to (un)install, from our own module directory (RC_MODULE_DIR)
RC_MODULES=(
"ietf-restconf-monitoring@2017-01-26.yang"
"ietf-restconf-subscribed-notifications@2019-11-17.yang"
)

# arrays of modules to (un)install, from the sysrepo module directory (SR_MODULE_DIR)
SR_MODULES=(
"ietf-restconf@2017-01-26.yang"
"ietf-subscribed-notifications@2019-09-09.yang"
)

# get path to the sysrepoctl executable
function SYSREPOCTL_GET_PATH() {
    if [ -n "$SYSREPOCTL_EXECUTABLE" ]; then
        # from env
        SYSREPOCTL="$SYSREPOCTL_EXECUTABLE"
    elif [ $(id -u) -eq 0 ] && [ -n "$USER" ] && [ $(command -v su) ]; then
        # running as root, avoid problems with sudo PATH
        SYSREPOCTL=$(su -c 'command -v sysrepoctl' -l "$USER")
    else
        # normal user
        SYSREPOCTL=$(command -v sysrepoctl)
    fi

    if [ -z "$SYSREPOCTL" ]; then
        echo "$0: Unable to find sysrepoctl executable." >&2
        exit 1
    fi
}
