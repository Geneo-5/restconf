///
/// nacm — NACM enforcement (RFC 8341) behind the sysrepo boundary.
///
/// Profile: groupe nacm-8341. sysrepo applies NACM natively
/// (sr_nacm_*); this layer owns every call and exposes no sysrepo or libyang
/// type to the rest of the server. Trees (operation, data) are opaque void*
/// built by the store/encode layers and only dereferenced here.
///
/// Identity mapping (owner, 2026-12-16): the JWT "sub" claim is passed to
/// sr_nacm_set_user as-is — no maison mapping, no roles source of truth.
/// An empty sub is rejected by rc_nacm_set_user(): it must never reach
/// sysrepo, where it could collide with the recovery-user handling.
///
/// This layer is the only one that sees sr_nacm_* / sr_session_ctx_t.
/// Sessions are the store layer's handles (rc_store_session_t) — dereferenced
/// here via rc_store_session_raw(), never exposed further.
///

#ifndef RESTCONF_NACM_H
#define RESTCONF_NACM_H

#include "store.h"

/// Target of a request, driving the RFC 8341 §3.2.3 RESTCONF→NETCONF table.
typedef enum {
	RC_NACM_TARGET_DATA,   /* a data node */
	RC_NACM_TARGET_DATASTORE, /* a datastore (running/intended) */
	RC_NACM_TARGET_OPERATION /* an RPC/operation */
} rc_nacm_target_t;

/// NACM operation kinds derived from the §3.2.3 table. Bit flags: a
/// single request may require several kinds at once (PUT on a data node
/// is both a create and an update — RFC 8341 §3.2.3, RESTCONF PUT row).
typedef enum {
	RC_NACM_OP_NONE = 0, /* OPTIONS, unknown — no control */
	RC_NACM_OP_READ = 1 << 0, /* HEAD/GET */
	RC_NACM_OP_CREATE = 1 << 1, /* POST(data), PUT(data) */
	RC_NACM_OP_UPDATE = 1 << 2, /* PUT(datastore), PATCH, PUT(data) */
	RC_NACM_OP_DELETE = 1 << 3, /* DELETE */
	RC_NACM_OP_EXECUTE = 1 << 4, /* POST(operation) */
	RC_NACM_OP_CREATE_UPDATE = RC_NACM_OP_CREATE | RC_NACM_OP_UPDATE
} rc_nacm_op_t;

/// Opaque subscription handle — owned by sysrepo, never dereferenced here.
typedef struct rc_nacm_sub rc_nacm_sub_t;

/// Pure mapping: HTTP method × target → NACM operation kind(s) (§3.2.3).
/// Operations (RPC/action nodes) are only invocable by POST; PUT/PATCH/
/// DELETE on an operation target map to RC_NACM_OP_NONE — the router
/// owns the 405/501 decision, this layer only classifies. OPTIONS and
/// unknown methods likewise map to RC_NACM_OP_NONE.
rc_nacm_op_t rc_nacm_map_op(const char *method, rc_nacm_target_t target);

/// All wrappers return 0 (SR_ERR_OK) on success, a sysrepo error code
/// otherwise — the router maps denials to 403 and leaves the rest to 500.

/// Initialize NACM for the process (once, after store connects). session is
/// the global RUNNING session (netopeer pattern) — switched to RUNNING by
/// sysrepo internally.
///
/// Threading: sysrepo accepts ONLY SR_SUBSCR_NO_THREAD here (any other
/// flag is rejected) and forwards it to both internal subscriptions
/// (ietf-netconf-acm module-change + sysrepo-monitoring oper get), so no
/// sysrepo worker thread is ever created. The config-change callback is
/// therefore queued in the subscription's event pipe and runs only when
/// the caller drains it with rc_nacm_process_events() in the main loop —
/// undrained, NACM rule changes stay invisible until restart. The oper
/// callback only reads in-memory counters, so it is safe to run inline
/// when sr_get_data() asks for it. sr_nacm_glob_stats_subscribe() is
/// deliberately NOT used: its oper callback performs a nested blocking
/// sr_get_data(), which would stall the single-thread loop.
///
/// Caveat of DONE_ONLY: an sr_apply_changes() issued by THIS process
/// against ietf-netconf-acm waits for the callback ack that only
/// rc_nacm_process_events() can produce, so it times out. NACM config
/// writes must come from another process while the main loop drains
/// (router does so at the top of every request).
int rc_nacm_init(rc_store_session_t *session, rc_nacm_sub_t **sub_out);

/// Drain pending NACM subscription events (sr_subscription_process_events,
/// non-blocking, main loop only). Returns 0 on success, -1 for NULL.
int rc_nacm_process_events(rc_nacm_sub_t *sub);

/// Unsubscribe the NACM subscription (NULL-safe). MUST be called before
/// rc_nacm_destroy() — sysrepo frees the NACM state on destroy and the
/// subscription handle must already be gone.
void rc_nacm_unsubscribe(rc_nacm_sub_t *sub);

/// Destroy NACM (after rc_nacm_unsubscribe).
void rc_nacm_destroy(void);

/// Set the NACM user for a session (the verified JWT "sub"). NULL clears
/// it; an empty string is rejected (SR_ERR_INVAL_ARG). NULL session is
/// rejected as well.
int rc_nacm_set_user(rc_store_session_t *session, const char *user);

/// Check an operation before edit/RPC. op is an opaque libyang tree.
int rc_nacm_check_operation(rc_store_session_t *session, const void *op);

/// Filter a data tree in place for the session's NACM user — inaccessible
/// data is dropped silently, never errored. *data may be set to NULL when
/// the whole tree is inaccessible; the caller must re-read the handle
/// afterwards (the filtered pointer is authoritative). sr_get_data()
/// does NOT filter on its own (verified in sysrepo sources: only edit
/// diffs and RPC inputs are checked there), so every read path must call
/// this explicitly. NULL session is rejected.
int rc_nacm_filter_data_read(rc_store_session_t *session, void **data);

#endif
