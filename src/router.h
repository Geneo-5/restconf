///
/// router — pure dispatch layer (method × URI → response).
///
/// Profile: doc/abstractions.md (router — aucune dépendance). Sees only our
/// layer contracts (http/auth/nacm/store/encode) — never nghttp2_*, jwt_*,
/// sr_*, sr_nacm_* or ly_*. Logic lives here, not in main.c.
///
/// Owns the per-request flux (thread 1): auth → session → NACM → dispatch →
/// encode → response. Discovery (host-meta, OPTIONS) answers before auth —
/// static metadata, no identity needed. Everything else requires a valid
/// Bearer token; any validation failure is a uniform 401.
///
/// Pure by construction: no sockets, no files, no globals beyond the owned
/// collaborators. Failures are expressed as uniforme error responses, not
/// return codes (the http layer turns a nonzero return into a 500).
///

#ifndef RESTCONF_ROUTER_H
#define RESTCONF_ROUTER_H

#include "encode.h"
#include "http.h"
#include "store.h"

typedef struct rc_router rc_router_t;

/// Flux detected from the URI path — drives the target datastore and the
/// read/edit semantics. Exported so the with-origin §3.2.2 rule can be
/// unit-tested.
typedef enum {
	RC_FLUX_DATA = 0,      /* {root}/data[/...] — operational reads (RFC
	                          8527) */
	RC_FLUX_DS_OPERATIONAL, /* {root}/ds/ietf-datastores:operational[/...]
	                         */
	RC_FLUX_DS_RUNNING,    /* {root}/ds/ietf-datastores:running[/...] */
	RC_FLUX_DS_CANDIDATE,  /* {root}/ds/ietf-datastores:candidate[/...] */
	RC_FLUX_DS_STARTUP,    /* {root}/ds/ietf-datastores:startup[/...] */
	RC_FLUX_DS_FACTORY_DEFAULT, /*
	                               {root}/ds/ietf-factory-default:factory-default[/...]
	                               — read-only */
	RC_FLUX_DS_INTENDED,   /* {root}/ds/ietf-datastores:intended[/...] —
	                          deferred */
	RC_FLUX_OTHER          /* outside the root — 404 */
} rc_flux_t;

/// RFC 8527 §3.2.2: with-origin is valid only on
/// {+restconf}/ds/ietf-datastores:operational or a datastore whose identity
/// derives from "operational". No such derived datastore is implemented yet,
/// so only RC_FLUX_DS_OPERATIONAL qualifies — notably NOT RC_FLUX_DATA, the
/// legacy RFC 8040 resource. Returns 1 if allowed, 0 otherwise.
int rc_router_with_origin_allowed(rc_flux_t flux);

/// root = the RESTCONF root path, e.g. "/restconf" (no trailing slash, must
/// start with '/'). Connects the store and initializes NACM (global RUNNING
/// session, netopeer pattern). Returns NULL on failure.
rc_router_t *rc_router_new(const char *root);

/// Parse the §4.8.5/§4.8.6 mutation query string (insert & point). Fills
/// *insert_out ("first", "last", "before", "after" or "" if absent) and
/// *point_out (percent-decoded URI path, "" if absent) — both NUL-terminated
/// with cap. The point is decoded and required to start with '/' (via the
/// store layer). Unknown keys, duplicate keys, empty values, invalid insert
/// values and invalid points all return -1. The cross-field rules (before/
/// after require point; point without before/after is rejected) are enforced
/// by the caller. Returns 0 on success, -1 on failure.
/// RFC 8040 §9.1 — capability URIs this server implements (static,
/// ownership stays with the caller). Sets *count when non-NULL.
const char * const *rc_router_capability_uris(size_t *count);

/// §3.4.1.2 — datastore entity-tag: "\"<ds>-<version>-<j|x>\"".
/// version is the CLOCK_MONOTONIC nanosecond timestamp of the last
/// configuration change of the datastore, seeded at service start (a
/// previous run's tag can never match again); the suffix distinguishes
/// representations.
void rc_router_ds_etag(rc_store_ds_t ds, uint64_t version,
	rc_encode_format_t fmt, char *buf, size_t cap);

/// Conditional-header matching (RFC 9110 §8.8): weak comparison for
/// If-None-Match, strong for If-Match. Returns 1 on match, 0 otherwise
/// (including NULL, oversize or unparseable input).
int rc_router_etag_matches(const char *inm, const char *etag);
int rc_router_etag_matches_strong(const char *inm, const char *etag);

/// Map a sysrepo error code (sr_error_t) to status + error-tag (RFC 8040
/// §7 table). Returns the status; *tag_out is a static string or NULL for
/// 500s (rc_router_error falls back to the §7 table by status).
int rc_router_edit_status(int ret, const char **tag_out);

/// §4.8.2/§4.8.3 — API / operations query: `fields=<expr>` and
/// `depth=<n|unbounded>` only, each at most once, any order. Fills
/// *fields (empty if absent) and *depth_out (-1 = unlimited/absent).
/// Returns 0 on success, -1 otherwise.
int rc_router_api_parse_query(const char *query, char *fields, size_t cap,
	int *depth_out);

int rc_router_parse_mutation_query(const char *query, char *insert_out,
	size_t insert_cap, char *point_out, size_t point_cap);

/// §4.8.5/§4.8.6 — method × query matrix for the data flux: insert/point
/// only on POST and PUT; a non-empty query on PATCH/DELETE and any
/// other parameter on every method are invalid (router → 400
/// invalid-value). Parses the query into insert_out / point_out and
/// enforces the cross-field rules. Returns 0 if usable, -1 otherwise.
int rc_router_edit_query_allowed(const char *method, const char *query,
	char *insert_out, size_t insert_cap, char *point_out, size_t point_cap);

/// Configure the external (proxy-visible) URL for absolute `location`
/// values (RFC 8040 §6.2), then push the monitoring announcement
/// (capabilities + NETCONF stream) into operational. NULL keeps
/// locations relative. Call once after rc_router_new(), before serving.
void rc_router_configure(rc_router_t *r, const char *external_url);

/// Pre-body gate (http body_gate hook): 1 = assemble the body, 0 = drop
/// it. GET/HEAD/OPTIONS bodies are dropped without validation;
/// body-bearing methods need a valid Bearer token. Advisory only —
/// rc_router_handle re-validates at dispatch. user = the rc_router_t.
int rc_router_body_gate(const rc_http_request_t *req, void *user);

/// Drain the no-thread notification subscription (main loop only —
/// wired as the http pump hook). Safe to call with no subscription.
void rc_router_pump(void *user);

/// Destroys NACM, stops the global session, disconnects the store.
void rc_router_free(rc_router_t *r);

/// Dispatch a request and fill resp (status, headers, malloc'd body — the
/// http layer owns and frees it). Always returns 0; unimplemented resources
/// answer 501 uniforme, discovery answers per RFC 8040 §3.1/§4.1.
int rc_router_handle(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp);

#endif
