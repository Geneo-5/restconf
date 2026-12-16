# YANG modules

Only modules **missing** from the libyang/sysrepo install are kept here. Everything else is provided by the dependencies and must not be duplicated:

- `ietf-restconf@2017-01-26` — shipped by sysrepo
- `ietf-subscribed-notifications@2019-09-09` — shipped by sysrepo
- `ietf-network-instance@2019-01-21`, `ietf-interfaces@2018-02-20`, `ietf-ip@2018-02-22`, `ietf-yang-schema-mount@2019-01-14`, `ietf-netconf-acm@2018-02-14` — shipped by sysrepo
- `ietf-inet-types@2025-12-22`, `ietf-yang-types@2025-12-22`, `ietf-datastores@2018-02-14`, `ietf-yang-library@2019-01-04` — shipped by libyang (and sysrepo)
- `ietf-origin@2018-02-14` — shipped by sysrepo (with-origin, RFC 8527)

## Copied modules

| File | Source | Revision | Imports (all shipped) |
|---|---|---|---|
| `ietf-restconf-monitoring@2017-01-26.yang` | YangModels/yang, `standard/ietf/RFC/` | 2017-01-26 | `ietf-yang-types`, `ietf-inet-types` |
| `ietf-restconf-subscribed-notifications@2019-11-17.yang` | YangModels/yang, `standard/ietf/RFC/` | 2019-11-17 | `ietf-subscribed-notifications`, `ietf-inet-types` |

Source repository: <https://github.com/YangModels/yang> (branch `main`, files pinned by their embedded revision in the filename). The repository carries no separate LICENSE file; each module embeds its IETF Trust copyright header. Files are copied verbatim — do not edit.

## Installation

`yang/` is installed by CMake into `RESTCONF_YANG_MODULE_DIR`
(default: `<prefix>/share/yang/modules/restconf`). At install time,
`share/restconf/scripts/setup.sh` registers the modules with the sysrepo
database via `sysrepoctl` (slug `install-packaging`, group `ansi-deployment`). Modules already shipped by libyang/sysrepo are
NOT copied here — `setup.sh` installs only the modules listed in
`scripts/common.sh` (`RC_MODULES` + `SR_MODULES`); imports are stored
recursively by `sysrepoctl -i`.
