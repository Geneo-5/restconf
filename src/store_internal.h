///
/// store_internal — internal store/nacm boundary only.
///
/// rc_store_session_raw() is the single gateway from the nacm layer to the
/// sysrepo session handle owned by store. It is declared here, NOT in the
/// public store.h, so that only nacm.c (and unit tests) can include it: the
/// router, http, auth and encode layers never see the raw sysrepo handle.
/// Enforced by scripts/layer-check.sh.
///

#ifndef RESTCONF_STORE_INTERNAL_H
#define RESTCONF_STORE_INTERNAL_H

#include "store.h"

/// Opaque raw handle of a session — dereferenced ONLY by the nacm layer
/// (cast to sr_session_ctx_t * there). NULL-safe. Never escapes further.
const void *rc_store_session_raw(rc_store_session_t *session);

#endif
