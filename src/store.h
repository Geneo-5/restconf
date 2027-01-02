///
/// store — sysrepo backend boundary (RFC 8527 / NMDA datastores).
///
/// Profile: groupe sysrepo-8527 (session-lifecycle). This
/// layer owns every sr_* call and exposes no sysrepo or libyang type to the
/// rest of the server: trees are opaque handles dereferenced only here, and
/// the libyang context is an opaque pointer cast by the encode layer.
///
/// Data handles hold a CONTEXT READ LOCK (sysrepo semantics) until released
/// with rc_store_data_free() — never outlive the session that produced them.
///

#ifndef RESTCONF_STORE_H
#define RESTCONF_STORE_H

#include <stdint.h>
#include <time.h>

/// sysrepo datastores, mirrored as an independent enum (never leak
/// sr_datastore_t).
typedef enum {
	RC_DS_STARTUP = 0,
	RC_DS_RUNNING = 1,
	RC_DS_CANDIDATE = 2,
	RC_DS_OPERATIONAL = 3,
	RC_DS_FACTORY_DEFAULT = 4
} rc_store_ds_t;

/// Operational read flags, mirrored as independent constants (never leak
/// SR_OPER_*). Values mirror sysrepo_types.h — only the ones this server
/// uses are exposed.
#define RC_OPER_DEFAULT        0x00u   /* No special behaviour. */
#define RC_OPER_NO_STATE       0x01u   /* Return only configuration data. */
#define RC_OPER_NO_CONFIG      0x02u   /* Return only state data. */
#define RC_OPER_WITH_ORIGIN    0x10u   /* Return data with [origin attributes].
	                                */

/// Opaque handles — owned by the store layer, dereferenced only in store.c.
typedef struct rc_store rc_store_t;
typedef struct rc_store_session rc_store_session_t;
typedef struct rc_store_data rc_store_data_t;

/// Connect to the sysrepo datastore. Returns 0 on success, a sysrepo error
/// code otherwise.
int rc_store_connect(rc_store_t **out);

/// Disconnect and free. NULL-safe.
void rc_store_disconnect(rc_store_t *store);

/// Start a session on the given datastore. Returns 0 on success, a sysrepo
/// error code otherwise.
int rc_store_session_start(rc_store_t *store, rc_store_ds_t datastore,
	rc_store_session_t **out);

/// Stop the session and free it. NULL-safe.
void rc_store_session_stop(rc_store_session_t *session);

/// Set the event originator on a session in the netopeer2 format: channel
/// "netopeer2" (the only orig_name sysrepo special-cases — changed-by extracts
/// the JWT sub from chunk #2) plus two chunks — NCID (uint32 from the JWT
/// "nc-id" claim, 0 when absent — session-id then reads "0") and @p identity
/// (the JWT sub, NUL-terminé). Notification subscribers read both via
/// sr_session_get_orig_name/get_orig_data. Returns 0 on success, a sysrepo
/// error code otherwise.
int rc_store_session_set_orig(rc_store_session_t *session,
	const char *identity, uint32_t nc_id);

/// Retrieve a subtree via sr_get_data with an optional max_depth (0 =
/// unlimited,
/// 1 = no descendants; list keys are always returned) and operational flags
/// (SR_OPER_* — e.g. SR_OPER_WITH_ORIGIN, SR_OPER_NO_STATE, SR_OPER_NO_CONFIG;
/// 0 = defaults). *out holds a CONTEXT READ LOCK until rc_store_data_free().
/// Returns 0 on success, a sysrepo error code otherwise (SR_ERR_NOT_FOUND
/// included — the router maps it).
int rc_store_get_data(rc_store_session_t *session, const char *xpath,
	uint32_t max_depth,
	uint32_t oper_flags, rc_store_data_t **out);

/// Apply staged changes (sr_apply_changes). timeout_ms 0 = default. Returns 0
/// on success, a sysrepo error code otherwise.
int rc_store_apply_changes(rc_store_session_t *session, uint32_t timeout_ms);

/// Discard staged changes (sr_discard_changes). Always called after an edit —
/// netopeer pattern — to throw away anything not applied. Returns 0 on
/// success, a sysrepo error code otherwise.
int rc_store_discard_changes(rc_store_session_t *session);

/// Delete nodes matching an xpath (sr_delete_item). opts mirror SR_EDIT_* —
/// 0 = default (non-strict). Changes are staged; apply with
/// rc_store_apply_changes() and always rc_store_discard_changes() after.
/// Returns 0 on success, a sysrepo error code otherwise.
int rc_store_delete_item(rc_store_session_t *session, const char *path,
	uint32_t opts);

/// Send an RPC/action. input is an opaque libyang tree (cast to struct lyd_node
/// * in the encode layer) borrowed by sysrepo — ownership stays with the
/// caller. *out holds a CONTEXT READ LOCK until rc_store_data_free(). Returns 0
/// on success, a sysrepo error code otherwise.
int rc_store_rpc(rc_store_session_t *session, const void *input,
	rc_store_data_t **out);

/// Provide a prepared edit tree to be applied later. edit is an opaque libyang
/// tree borrowed by sysrepo — ownership stays with the caller.
/// default_operation
/// is "merge", "replace" or "none". Returns 0 on success, a sysrepo error code.
///
int rc_store_edit_batch(rc_store_session_t *session, const void *edit,
	const char *default_operation);

/// Push a prepared operational tree (capabilities announcement — owner
/// conseil).
/// edit is an opaque libyang tree borrowed by sysrepo — ownership passes to the
/// store, which frees it on every path. Stages via sr_edit_batch("merge") on a
/// dedicated OPERATIONAL session and applies. The session is RETAINED for the
/// process lifetime — stopping it would free the pushed operational data — and
/// is stopped by rc_store_disconnect(). A second push replaces the retained
/// session atomically. Returns 0 on success, a sysrepo error code otherwise.
int rc_store_push_oper(rc_store_t *store, const void *tree);

/// Convert a RESTCONF URI path (percent-encoded, e.g.
/// "/interfaces/interface=eth0/mtu") into a libyang XPath (e.g.
/// "/interfaces/interface[name='eth0']/mtu"). The router passes the RAW path —
/// this function owns the decoding, the ABNF validation, the schema resolution
/// and the predicate construction. Returns 0 on success (out filled, NUL-
/// terminated), -1 on any invalid input (bad ABNF, control bytes in a value,
/// quoting impossible, schema resolution failure, capacity exceeded).
int rc_store_uri_to_xpath(rc_store_t *store, const char *uri_path, char *out,
	size_t cap);

/// True when @p yang_path (a libyang XPath as produced by
/// rc_store_uri_to_xpath, e.g. "/interfaces/interface[name='eth0']/reset")
/// names an RPC or action node. Returns 1 when it is an operation,
/// 0 when it resolves to a data node (or does not resolve), -1 on
/// context failure. Used to route POSTs on operation URIs
/// (RFC 8040 §3.6) instead of editing data.
int rc_store_xpath_is_operation(rc_store_t *store, const char *yang_path);

/// Percent-decode a §4.8.6 point value and require it to be a path starting
/// with '/' (and at least 2 bytes). out is NUL-terminated with cap. Returns
/// 0 on success, -1 on any failure (bad escapes, capacity, not a path).
int rc_store_uri_point(const char *raw, char *out, size_t cap);

/// Access the tree of a data handle — cast to struct lyd_node * in the encode
/// layer. NULL if the handle is NULL.
const void *rc_store_data_tree(rc_store_data_t *data);

/// Mutable access to the tree of a data handle, for in-place NACM
/// filtering (rc_nacm_filter_data_read mutates and may free the root —
/// callers must re-read via rc_store_data_tree() afterwards). NULL if
/// the handle is NULL.
void *rc_store_data_tree_mut(rc_store_data_t *data);

/// Release a data handle (tree, context lock, structure). NULL-safe.
void rc_store_data_free(rc_store_data_t *data);

/// rc_store_session_raw() is declared in store_internal.h — the internal
/// store/nacm gateway, deliberately not visible through this public header.

/// Callback invoked (from rc_store_process_change_events, main loop only)
/// once per applied change batch on RUNNING. priv is the pointer passed to
/// rc_store_subscribe_running_changes().
typedef void (*rc_store_change_cb)(void *priv);

/// Opaque handle of a RUNNING module-change subscription (threaded).
typedef struct rc_store_sub rc_store_sub_t;

/// Subscribe to RUNNING changes of every implemented module, passive and
/// done-only (SR_SUBSCR_PASSIVE | SR_SUBSCR_DONE_ONLY). Threaded on
/// purpose: a NO_THREAD DONE_ONLY subscription would make every
/// sr_apply_changes() wait out the 5 s callback timeout, because the
/// only loop able to drain it is blocked inside the apply itself. All
/// modules share one subscription structure, so sysrepo starts exactly
/// one worker thread for the whole subscription; its callback only
/// enqueues into a lock-free SPSC ring (bounded 256, drop + counter).
/// The callback itself runs only when the caller drains the ring with
/// rc_store_process_change_events() — never from the worker thread.
/// Returns 0 on success, a sysrepo error code otherwise (non-fatal for
/// the router: it keeps serving, only the ETag freshness for external
/// writes is lost).
int rc_store_subscribe_running_changes(rc_store_t *store,
	rc_store_change_cb cb, void *priv, rc_store_sub_t **out);

/// Drain pending RUNNING change events from the ring and invoke the
/// callback (main loop only). Returns 0 on success, -1 for NULL.
int rc_store_process_change_events(rc_store_sub_t *sub);

/// Number of change events dropped because the ring was full (0 for
/// NULL). Dropped events only delay ETag freshness; they never affect
/// the datastore.
uint64_t rc_store_change_dropped(const rc_store_sub_t *sub);

/// Unsubscribe and free the subscription (NULL-safe).
void rc_store_sub_free(rc_store_sub_t *sub);

/// Whether the whole RUNNING datastore is locked (sr_get_lock, module_name
/// NULL — true only when all modules are locked by the same session).
/// Module-level locks surface as SR_ERR_LOCKED from sr_apply_changes and
/// are mapped to 409 lock-denied by the router. Returns 1 locked, 0 free,
/// -1 on error.
int rc_store_running_locked(rc_store_t *store);

/// Callback invoked (from rc_store_process_notif_events, main loop only)
/// once per published YANG notification (RFC 5277). tree is a duplicated
/// data tree (struct lyd_node *) owned by the callback: free it with
/// rc_encode_tree_free(). ts is the generation timestamp. priv is the
/// pointer passed to rc_store_subscribe_notifications().
typedef void (*rc_store_notif_cb)(void *priv, void *tree,
	const struct timespec *ts);

/// Opaque handle of a notification subscription (no-thread).
typedef struct rc_store_notif_sub rc_store_notif_sub_t;

/// Subscribe to the published notifications of every implemented module
/// that defines at least one notification (sr_notif_subscribe_tree,
/// SR_SUBSCR_NO_THREAD): callbacks are queued and delivered only when
/// the caller drains with rc_store_process_notif_events() — never from
/// a sysrepo thread. Returns 0 on success, a sysrepo error code
/// otherwise (non-fatal for the router: it keeps serving, only the
/// NETCONF stream stays empty).
int rc_store_subscribe_notifications(rc_store_t *store,
	rc_store_notif_cb cb, void *priv, rc_store_notif_sub_t **out);

/// Drain pending notification events (sr_subscription_process_events,
/// non-blocking). Returns 0 on success, a sysrepo error code otherwise.
int rc_store_process_notif_events(rc_store_notif_sub_t *sub);

/// Unsubscribe and free the subscription (NULL-safe).
void rc_store_notif_sub_free(rc_store_notif_sub_t *sub);

/// Acquire the process libyang context shared with sysrepo — cast to
/// const struct ly_ctx * in the encode layer. Release with
/// rc_store_release_context(). NULL on failure.
const void *rc_store_acquire_context(rc_store_t *store);

/// Release the libyang context acquired with rc_store_acquire_context().
/// NULL-safe.
void rc_store_release_context(rc_store_t *store);

#endif
