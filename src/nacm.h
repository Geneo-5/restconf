/*
 * nacm — NACM enforcement (RFC 8341) behind the sysrepo boundary.
 *
 * Profile: doc/roadmap/groups/00-nacm-8341.md. sysrepo applies NACM natively
 * (sr_nacm_*); this layer owns every call and exposes no sysrepo or libyang
 * type to the rest of the server. Trees (operation, data) are opaque void*
 * built by the store/encode layers and only dereferenced here.
 *
 * Identity mapping (owner, 2026-12-16): the JWT "sub" claim is passed to
 * sr_nacm_set_user as-is — no maison mapping, no roles source of truth.
 *
 * This layer is the only one that sees sr_nacm_* / sr_session_ctx_t.
 * Sessions are the store layer's handles (rc_store_session_t) — dereferenced
 * here via rc_store_session_raw(), never exposed further.
 */

#ifndef RESTCONF_NACM_H
#define RESTCONF_NACM_H

#include "store.h"

/* Target of a request, driving the RFC 8341 §3.2.3 RESTCONF→NETCONF table. */
typedef enum {
    RC_NACM_TARGET_DATA,       /* a data node */
    RC_NACM_TARGET_DATASTORE,  /* a datastore (running/intended) */
    RC_NACM_TARGET_OPERATION   /* an RPC/operation */
} rc_nacm_target_t;

/* NACM operation kinds derived from the §3.2.3 table. */
typedef enum {
    RC_NACM_OP_READ,     /* HEAD/GET */
    RC_NACM_OP_CREATE,   /* POST(data), PUT(data) — create+update */
    RC_NACM_OP_UPDATE,   /* PUT(datastore), PATCH */
    RC_NACM_OP_DELETE,   /* DELETE */
    RC_NACM_OP_EXECUTE,  /* POST(operation) */
    RC_NACM_OP_NONE      /* OPTIONS, unknown — no control */
} rc_nacm_op_t;

/* Opaque subscription handle — owned by sysrepo, never dereferenced here. */
typedef struct rc_nacm_sub rc_nacm_sub_t;

/* Pure mapping: HTTP method × target → NACM operation kind (§3.2.3).
 * OPTIONS and unknown methods map to RC_NACM_OP_NONE — the router owns the
 * 405/501 decision, this layer only classifies. */
rc_nacm_op_t rc_nacm_map_op(const char *method, rc_nacm_target_t target);

/* All wrappers return 0 (SR_ERR_OK) on success, a sysrepo error code
 * otherwise — the router maps denials to 403 and leaves the rest to 500. */

/* Initialize NACM for the process (once, after store connects). session is
 * the global RUNNING session (netopeer pattern) — switched to RUNNING by
 * sysrepo internally. */
int rc_nacm_init(rc_store_session_t *session, rc_nacm_sub_t **sub_out);

/* Destroy NACM (after all subscriptions are gone). */
void rc_nacm_destroy(void);

/* Set the NACM user for a session (the verified JWT "sub"). NULL clears it. */
int rc_nacm_set_user(rc_store_session_t *session, const char *user);

/* Check an operation before edit/RPC. op is an opaque libyang tree. */
int rc_nacm_check_operation(rc_store_session_t *session, const void *op);

/* Filter data read silently — inaccessible data is dropped, not errored. */
int rc_nacm_filter_data_read(rc_store_session_t *session, void **data);

#endif
