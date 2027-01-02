/*
 * router — pure dispatch layer + per-request flux. See router.h for the
 * contract.
 *
 * Wired today:
 *   GET /.well-known/host-meta → 200 application/xrd+xml (§3.1, no auth)
 *   OPTIONS <any>              → 204 Allow + Accept-Patch (§4.1, no auth)
 *   GET/HEAD <root>            → 200 conceptual API resource (§3.3, JWT
 *   required)
 *   HEAD/GET <root>/data/...   → auth → operational session → NACM(sub) →
 *                                get_subtree → encode → 200 (§4.3)
 *   POST/PUT/PATCH <root>/data/... → auth → running session → NACM(sub) →
 *                                select input → parse → sr_edit_batch →
 *                                sr_apply_changes → sr_discard_changes
 *   (§4.4-4.6)
 *   DELETE <root>/data/...     → auth → running session → sr_delete_item →
 *                                sr_apply_changes → sr_discard_changes (§4.7)
 *   POST <root>/ds/ietf-datastores:operational/... → auth → operational session
 *   →
 *                                NACM(sub) → check_operation → sr_rpc_send_tree
 *   (§4.4.2)
 * Everything else answers 404/405/501 uniforme.
 *
 * Read query parameters (§4.8): depth + with-defaults + content + with-origin
 * are honoured on GET/HEAD (plus fields on reads and the API resource);
 * every other parameter answers 400 invalid-value (insert/point différés —
 * consigné ; start-time/stop-time relèvent des notifications). Mutation flux
 * answers 400 to ANY query (insert/point différés — consigné ; pas de devinette
 * maison).
 */

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "auth.h"
#include "encode.h"
#include "nacm.h"
#include "router.h"
#include "store.h"

/* rc_flux_t is defined in router.h (exported for the §3.2.2 unit test). */

#define RC_SSE_MAX_SUBS 16    /* open NETCONF streams (stream pool bound) */
#define RC_SSE_QUEUE_CAP 64   /* bounded per-subscriber backlog */
#define RC_SSE_HEARTBEAT_S 15 /* idle comment interval (§6.4 keepalive) */

typedef struct {
	void *tree; /* owned data tree (encode-layer handle) */
	struct timespec ts;
} rc_sse_event_t;

typedef struct rc_sse_sub {
	rc_router_t *router;
	rc_store_session_t *session; /* dedicated RUNNING session carrying
	                                this subscriber's NACM user (RFC 8341
	                                §3.4.5): every fanout event is
	                                filtered for this subscriber alone.
	                                Stopped by on_close. */
	rc_sse_event_t queue[RC_SSE_QUEUE_CAP];
	size_t head;  /* index of the oldest queued event */
	size_t count;
	int dropped;  /* queue overflow — close cleanly */
	struct timespec last_sent; /* last chunk emitted (heartbeat clock) */
} rc_sse_sub_t;

struct rc_router {
	char root[RC_HTTP_PATH_MAX];
	char external_url[RC_HTTP_PATH_MAX]; /* "" = none → relative location */
	rc_store_t *store;
	rc_store_session_t *nacm_session; /* global RUNNING — NACM init only */
	rc_nacm_sub_t *nacm_sub;        /* opaque, never dereferenced */
	uint64_t etag_ver[5];          /* entity-tag version par datastore :
	                                   horloge monotone (ns) du dernier
	                                   changement de configuration,
	                                       initialisee
	                                   au demarrage du service (§3.4.1.1) */
	rc_store_sub_t *change_sub;    /* RUNNING module-change (1 worker) */
	rc_store_notif_sub_t *notif_sub; /* published notifications, no thread
	                                  */
	rc_sse_sub_t *sse_subs[RC_SSE_MAX_SUBS];
	time_t last_modified[5];       /* timestamp par datastore (§3.4.1.1) */
};

/* The capability URIs this server implements (RFC 8040 §9.1 / RFC 8527
 * §3.2): defaults MUST (§9.1.2, basic-mode=explicit — absent
 * with-defaults prints no defaults, verified in wd_flag tests) plus only
 * features wired end-to-end. NOT announced: filter / replay (no event
 * streams yet), with-immutability (RFC 10099 backend residue — never
 * announce without implementation), start-time / stop-time (covered by
 * replay, no standalone capability). */
const char * const *
rc_router_capability_uris(size_t *count)
{
	static const char * const uris[] = {
		"urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=explicit",
		"urn:ietf:params:restconf:capability:depth:1.0",
		"urn:ietf:params:restconf:capability:with-defaults:1.0",
		"urn:ietf:params:restconf:capability:with-operational-defaults:1.0",
		"urn:ietf:params:restconf:capability:with-origin:1.0",
		"urn:ietf:params:restconf:capability:fields:1.0",
	};

	if (count) {
		*count = sizeof(uris) / sizeof(uris[0]);
	}
	return uris;
}

/* Monotone clock in nanoseconds — entity-tag version source. Strictly
 * increasing even when two changes land in the same tick (clamped above
 * the previous value by the caller). */
static uint64_t
rc_router_monotonic_ns(void)
{
	struct timespec ts;

	if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
		return ( uint64_t )time(NULL) * 1000000000ull;
	}
	return ( uint64_t )ts.tv_sec * 1000000000ull + ( uint64_t )ts.tv_nsec;
}

/* §3.4/§3.4.1.1 — seed the per-datastore entity-tag versions and
 * Last-Modified timestamps: every datastore starts at the service start
 * time (wall clock for Last-Modified, monotone clock for the tag version),
 * so a tag issued before a restart can never match again — the version
 * domain is the process lifetime itself. */
static void
rc_router_init_datastores(rc_router_t *r)
{
	time_t now = time(NULL);
	uint64_t ver = rc_router_monotonic_ns();
	int i;

	for (i = 0; i < 5; i++) {
		r->etag_ver[i] = ver;
		r->last_modified[i] = now;
	}
}

/* Move a datastore's entity-tag version forward: strictly monotone, at
 * least 1 ns past the previous version. */
static void
rc_router_etag_bump(rc_router_t *r, rc_store_ds_t ds)
{
	uint64_t ver = rc_router_monotonic_ns();

	r->etag_ver[ds] = (ver <= r->etag_ver[ds]) ? r->etag_ver[ds] + 1 : ver;
	r->last_modified[ds] = time(NULL);
}

/* RUNNING change callback (drained via rc_store_process_change_events in
 * rc_router_handle, main loop only) : any applied batch — from another
 * client, not our own edits, which already bump in edit_pose_success —
 * produces a new entity-tag and Last-Modified (§3.4.1). */
static void
rc_router_etag_bump_cb(void *priv)
{
	rc_router_etag_bump(priv, RC_DS_RUNNING);
}

/* External RUNNING writes must move the ETag too (§3.4.1). Non-fatal if
 * sysrepo refuses the subscription: own edits still bump. */
static void
rc_router_subscribe_changes(rc_router_t *r)
{
	if (rc_store_subscribe_running_changes(r->store,
		    rc_router_etag_bump_cb, r, &r->change_sub) != 0) {
		fprintf(stderr,
			"restconf: running-change subscription failed — ETag "
			"will track only own edits\n");
		r->change_sub = NULL;
	}
}

/* ------------------------------------------------------------------ */
/* NETCONF stream (RFC 8040 §6) — published notifications via SSE      */
/* ------------------------------------------------------------------ */

/* Absolute SSE entry point for the NETCONF stream: external URL when
 * configured (the proxy's public base, §6.2), else the relative
 * {root}/data/... path. */
static int
rc_router_cat(char *buf, size_t cap, const char *piece)
{
	size_t used = strlen(buf);
	size_t n = strlen(piece);

	if (used + n >= cap) {
		return -1;
	}
	memcpy(buf + used, piece, n + 1);
	return 0;
}

static void
rc_router_stream_location(rc_router_t *r, char *buf, size_t cap)
{
	buf[0] = '\0';
	if (r->external_url[0]) {
		( void )rc_router_cat(buf, cap, r->external_url);
	}
	( void )rc_router_cat(buf, cap, r->root);
	( void )rc_router_cat(buf, cap, "/data/restconf-state/streams/NETCONF");
}

static void
rc_router_sse_sub_free(rc_sse_sub_t *sub)
{
	size_t i;

	if (!sub) {
		return;
	}
	for (i = 0; i < sub->count; i++) {
		rc_encode_tree_free(sub->queue[(sub->head + i) %
			RC_SSE_QUEUE_CAP].tree);
	}
	free(sub);
}

/* Queue one notification copy for one subscriber, filtered for that
 * subscriber's NACM user (RFC 8341 §3.4.5). Fail-closed: a filter error
 * or a fully-filtered (NULL) tree drops the event for this subscriber
 * only; other subscribers are unaffected. */
static void
rc_router_sse_queue_filtered(rc_sse_sub_t *sub, void *tree,
	const struct timespec *ts)
{
	void *copy = NULL;

	if (sub->count >= RC_SSE_QUEUE_CAP) {
		sub->dropped = 1;
		return;
	}
	if (rc_encode_tree_dup(tree, &copy) != 0) {
		sub->dropped = 1;
		return;
	}
	if ((rc_nacm_filter_data_read(sub->session, &copy) != 0) || !copy) {
		rc_encode_tree_free(copy);
		return;
	}
	sub->queue[(sub->head + sub->count) % RC_SSE_QUEUE_CAP].tree = copy;
	sub->queue[(sub->head + sub->count) % RC_SSE_QUEUE_CAP].ts = *ts;
	sub->count++;
}

/* http pump hook: drain the no-thread notification subscription in
 * the main loop, then fan events out to every open subscriber — one
 * NACM-filtered copy each. The incoming tree is never queued directly
 * (each subscriber gets its own filtered dup), so it is freed here. */
static void
rc_router_notif_fanout(rc_router_t *r, void *tree,
	const struct timespec *ts)
{
	size_t i;

	if (!tree) {
		return;
	}
	for (i = 0; i < RC_SSE_MAX_SUBS; i++) {
		rc_sse_sub_t *sub = r->sse_subs[i];

		if (sub && sub->session) {
			rc_router_sse_queue_filtered(sub, tree, ts);
		}
	}
	rc_encode_tree_free(tree);
}

static void
rc_router_notif_cb(void *priv, void *tree, const struct timespec *ts)
{
	rc_router_notif_fanout(priv, tree, ts);
}

static void
rc_router_subscribe_notifications(rc_router_t *r)
{
	if (rc_store_subscribe_notifications(r->store, rc_router_notif_cb, r,
		    &r->notif_sub) != 0) {
		fprintf(stderr,
			"restconf: notification subscription failed — NETCONF "
			"stream stays empty\n");
		r->notif_sub = NULL;
	}
}

/* Drain pending notification events (main loop only, via http pump).
 * Errors are logged, not swallowed: a failed drain leaves events
 * queued for the next pump, but a silent failure would hide a
 * wedged subscription behind an empty stream. */
void
rc_router_pump(void *user)
{
	rc_router_t *r = ( rc_router_t * )user;
	int ret;

	if (r && r->notif_sub) {
		ret = rc_store_process_notif_events(r->notif_sub);
		if (ret != 0) {
			fprintf(stderr,
				"restconf: notification drain failed (ret=%d) — "
				"events stay queued for the next pump\n", ret);
		}
	}
}

static int
rc_router_sse_next(void *user, unsigned char **buf, size_t *len)
{
	rc_sse_sub_t *sub = ( rc_sse_sub_t * )user;
	struct timespec now;
	char *chunk = NULL;

	if (!sub || sub->dropped) {
		return -1;
	}
	if (sub->count > 0) {
		rc_sse_event_t *ev =
		        &sub->queue[sub->head];
		void *tree = ev->tree;
		struct timespec ts = ev->ts;

		sub->head = (sub->head + 1) % RC_SSE_QUEUE_CAP;
		sub->count--;
		if (rc_encode_sse_event(tree, &ts, &chunk) != 0) {
			rc_encode_tree_free(tree);
			return 0; /* drop the bad event, keep the stream */
		}
		rc_encode_tree_free(tree);
		*buf = ( unsigned char * )chunk;
		*len = strlen(chunk);
		clock_gettime(CLOCK_MONOTONIC, &sub->last_sent);
		return 1;
	}
	/* idle: heartbeat comment so proxies do not reap the stream */
	if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
		return 0;
	}
	if ((now.tv_sec - sub->last_sent.tv_sec) < RC_SSE_HEARTBEAT_S) {
		return 0;
	}
	chunk = strdup(": heartbeat\n\n");
	if (!chunk) {
		return 0;
	}
	*buf = ( unsigned char * )chunk;
	*len = strlen(chunk);
	sub->last_sent = now;
	return 1;
}

static void
rc_router_sse_on_close(void *user)
{
	rc_sse_sub_t *sub = ( rc_sse_sub_t * )user;
	size_t i;

	if (!sub || !sub->router) {
		if (sub) {
			rc_store_session_stop(sub->session);
		}
		rc_router_sse_sub_free(sub);
		return;
	}
	for (i = 0; i < RC_SSE_MAX_SUBS; i++) {
		if (sub->router->sse_subs[i] == sub) {
			sub->router->sse_subs[i] = NULL;
		}
	}
	rc_store_session_stop(sub->session);
	rc_router_sse_sub_free(sub);
}

/* Allocate a subscriber slot and bind its dedicated NACM session to
 * @p user (the verified JWT sub). Returns NULL (slot untouched) when
 * the registry is full or the session cannot be prepared — the caller
 * then refuses the stream. */
static rc_sse_sub_t *
rc_router_sse_sub_alloc(rc_router_t *r, const char *user)
{
	size_t i;
	rc_sse_sub_t *sub;
	int ret;

	for (i = 0; i < RC_SSE_MAX_SUBS; i++) {
		if (!r->sse_subs[i]) {
			sub = calloc(1, sizeof(*sub));
			if (!sub) {
				return NULL;
			}
			sub->router = r;
			ret = rc_store_session_start(r->store, RC_DS_RUNNING,
				    &sub->session);
			if ((ret != 0) ||
			        (rc_nacm_set_user(sub->session, user) != 0)) {
				rc_store_session_stop(sub->session);
				free(sub);
				return NULL;
			}
			clock_gettime(CLOCK_MONOTONIC, &sub->last_sent);
			r->sse_subs[i] = sub;
			return sub;
		}
	}
	return NULL; /* registry full — the stream pool bound already
	                      refuses, but never over-allocate */
}

rc_router_t *
rc_router_new(const char *root)
{
	rc_router_t *r;
	int ret;

	if (!root || (root[0] != '/') || (root[1] == '\0')) {
		return NULL;
	}
	r = calloc(1, sizeof(*r));
	if (!r) {
		return NULL;
	}
	snprintf(r->root, sizeof(r->root), "%s", root);
	{
		size_t len = strlen(r->root);

		if ((len > 1) && (r->root[len - 1] == '/')) {
			r->root[len - 1] = '\0';
		}
	}

	ret = rc_store_connect(&r->store);
	if (ret != 0) {
		free(r);
		return NULL;
	}
	ret = rc_store_session_start(r->store, RC_DS_RUNNING, &r->nacm_session);
	if (ret != 0) {
		rc_store_disconnect(r->store);
		free(r);
		return NULL;
	}
	ret = rc_nacm_init(r->nacm_session, &r->nacm_sub);
	if (ret != 0) {
		rc_store_session_stop(r->nacm_session);
		rc_store_disconnect(r->store);
		free(r);
		return NULL;
	}
	rc_router_init_datastores(r);
	rc_router_subscribe_changes(r);
	rc_router_subscribe_notifications(r);
	return r;
}

/* Configure the external (proxy-visible) URL used for absolute
 * `location` values (§6.2), then push the monitoring announcement
 * (capabilities + NETCONF stream) into operational. NULL keeps
 * locations relative. Trailing slashes are stripped. */
void
rc_router_configure(rc_router_t *r, const char *external_url)
{
	const char * const *uris;
	size_t count = 0;
	const void *ctx;
	void *tree = NULL;
	char location[RC_HTTP_PATH_MAX];

	if (!r) {
		return;
	}
	r->external_url[0] = '\0';
	if (external_url) {
		snprintf(r->external_url, sizeof(r->external_url), "%s",
			external_url);
		while ((strlen(r->external_url) > 1) &&
		        (r->external_url[strlen(r->external_url) - 1] == '/')) {
			r->external_url[strlen(r->external_url) - 1] = '\0';
		}
	}
	uris = rc_router_capability_uris(&count);
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		fprintf(stderr,
			"restconf: capabilities push: no context — skipped\n");
		return;
	}
	rc_router_stream_location(r, location, sizeof(location));
	if (rc_encode_monitoring_tree(ctx, uris, count, location, &tree) !=
	        0) {
		fprintf(stderr,
			"restconf: capabilities push: build failed — skipped\n");
		rc_store_release_context(r->store);
		return;
	}
	rc_store_release_context(r->store);
	if (rc_store_push_oper(r->store, tree) != 0) {
		fprintf(stderr,
			"restconf: capabilities push: apply failed — skipped\n");
	}
}

void
rc_router_free(rc_router_t *r)
{
	size_t i;

	if (!r) {
		return;
	}
	for (i = 0; i < RC_SSE_MAX_SUBS; i++) {
		rc_router_sse_sub_free(r->sse_subs[i]);
		r->sse_subs[i] = NULL;
	}
	rc_store_sub_free(r->change_sub);
	rc_store_notif_sub_free(r->notif_sub);
	/* Unsubscribe BEFORE destroy: sysrepo requires the NACM
	 * subscription handle to be gone before sr_nacm_destroy(). */
	rc_nacm_unsubscribe(r->nacm_sub);
	rc_nacm_destroy();
	rc_store_session_stop(r->nacm_session);
	rc_store_disconnect(r->store);
	free(r);
}

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */

static const char *
rc_router_find_header(const rc_http_request_t *req, const char *name)
{
	size_t i;

	for (i = 0; i < req->header_count; i++) {
		if (strcasecmp(req->headers[i].name, name) == 0) {
			return req->headers[i].value;
		}
	}
	return NULL;
}

/* §4.8.5/§4.8.6 — parse the mutation query string. Split on '&'; each
 * segment is key=value (first '=' splits). Keys: "insert" and "point".
 * insert ∈ first|last|before|after; point is percent-decoded and required
 * to start with '/' (via rc_store_uri_point). Unknown keys, duplicate
 * keys, empty values, invalid insert values and invalid points → -1.
 * Cross-field rules (before/after require point; point without
 * before/after) are enforced by the caller. */
static int
rc_router_parse_insert_segment(const char *eq, size_t vlen,
	int *seen, char *out, size_t cap)
{
	char val[16];

	if (*seen) {
		return -1;
	}
	if ((vlen == 0) || (vlen >= sizeof(val))) {
		return -1;
	}
	memcpy(val, eq + 1, vlen);
	val[vlen] = '\0';
	if ((strcmp(val, "first") != 0) &&
	        (strcmp(val, "last") != 0) &&
	        (strcmp(val, "before") != 0) &&
	        (strcmp(val, "after") != 0)) {
		return -1;
	}
	if (strlen(val) >= cap) {
		return -1;
	}
	strcpy(out, val);
	*seen = 1;
	return 0;
}

static int
rc_router_parse_point_segment(const char *eq, size_t vlen,
	int *seen, char *out, size_t cap)
{
	char raw[2048];

	if (*seen) {
		return -1;
	}
	if ((vlen == 0) || (vlen >= sizeof(raw))) {
		return -1;
	}
	memcpy(raw, eq + 1, vlen);
	raw[vlen] = '\0';
	if (rc_store_uri_point(raw, out, cap) != 0) {
		return -1;
	}
	*seen = 1;
	return 0;
}

static int
rc_router_parse_one_segment(const char *seg, size_t seg_len,
	int *insert_seen, int *point_seen,
	char *insert_out, size_t insert_cap,
	char *point_out, size_t point_cap)
{
	const char *eq;
	size_t klen, vlen;

	if (seg_len == 0) {
		return -1;
	}
	eq = ( const char * )memchr(seg, '=', seg_len);
	if (!eq) {
		return -1;
	}
	klen = ( size_t )(eq - seg);
	vlen = ( size_t )(seg + seg_len - eq - 1);
	if (klen == 0) {
		return -1;
	}
	if ((klen == 6) && (memcmp(seg, "insert", 6) == 0)) {
		return rc_router_parse_insert_segment(eq, vlen, insert_seen,
			    insert_out, insert_cap);
	}
	if ((klen == 5) && (memcmp(seg, "point", 5) == 0)) {
		return rc_router_parse_point_segment(eq, vlen, point_seen,
			    point_out, point_cap);
	}
	return -1;
}

static int
rc_router_parse_all_segments(const char *query,
	char *insert_out, size_t insert_cap,
	char *point_out, size_t point_cap)
{
	size_t qlen = strlen(query);
	size_t pos = 0;
	int insert_seen = 0;
	int point_seen = 0;

	if (qlen >= 2048) {
		return -1;
	}
	while (pos < qlen) {
		const char *amp = ( const char * )memchr(query + pos, '&',
			    qlen - pos);
		const char *seg_end = amp ? amp : query + qlen;
		int ret = rc_router_parse_one_segment(query + pos,
			    ( size_t )(seg_end - (query + pos)),
			    &insert_seen, &point_seen,
			    insert_out, insert_cap,
			    point_out, point_cap);

		if (ret != 0) {
			return -1;
		}
		if (!amp) {
			break;
		}
		pos = ( size_t )(amp - query) + 1;
	}
	return 0;
}

int
rc_router_parse_mutation_query(const char *query, char *insert_out,
	size_t insert_cap, char *point_out, size_t point_cap)
{
	if (!insert_out || (insert_cap == 0) || !point_out ||
	        (point_cap == 0)) {
		return -1;
	}
	insert_out[0] = '\0';
	point_out[0] = '\0';
	if (!query || !query[0]) {
		return 0;
	}
	return rc_router_parse_all_segments(query, insert_out, insert_cap,
		    point_out, point_cap);
}

/* Cross-field rules for insert/point (§4.8.5/§4.8.6): point without
 * insert=before|after → invalid; before/after without point → invalid.
 * Returns 1 if the pair is usable, 0 otherwise. */
static int
rc_router_mutation_query_valid(const char *insert, const char *point)
{
	int before_after;

	before_after = (strcmp(insert, "before") == 0) ||
	        (strcmp(insert, "after") == 0);
	if (before_after && !point[0]) {
		return 0;
	}
	if (!before_after && point[0]) {
		return 0;
	}
	return 1;
}

/* §4.8.5/§4.8.6 — method × query matrix for the data flux: insert/point
 * are accepted only on POST and PUT (create / replace); a non-empty
 * query on any other method (PATCH, DELETE) is invalid, and any other
 * parameter is invalid on every method. Parses the query (filling
 * insert_out / point_out) and enforces the cross-field rules. Returns
 * 0 if the query is usable for @p method, -1 otherwise. */
int
rc_router_edit_query_allowed(const char *method, const char *query,
	char *insert_out, size_t insert_cap, char *point_out, size_t point_cap)
{
	if (!method) {
		return -1;
	}
	if (query && query[0] && (strcmp(method, "POST") != 0) &&
	        (strcmp(method, "PUT") != 0)) {
		return -1;
	}
	if (rc_router_parse_mutation_query(query, insert_out, insert_cap,
		    point_out, point_cap) != 0) {
		return -1;
	}
	if (!rc_router_mutation_query_valid(insert_out, point_out)) {
		return -1;
	}
	return 0;
}

/* Split "/a/b?x=1" into path "/a/b" and query "x=1" (query may be empty). */
static void
rc_router_split_path(const char *raw, char *path, size_t path_cap, char *query,
	size_t query_cap)
{
	const char *q = strchr(raw, '?');
	size_t plen;

	if (q) {
		plen = ( size_t )(q - raw);
	} else {
		plen = strlen(raw);
	}
	if (plen >= path_cap) {
		plen = path_cap - 1;
	}
	memcpy(path, raw, plen);
	path[plen] = '\0';

	if (q && (query && (query_cap > 0))) {
		snprintf(query, query_cap, "%s", q + 1);
	} else if (query && (query_cap > 0)) {
		query[0] = '\0';
	}
}

static int
rc_router_add_header(rc_http_response_t *resp, const char *name,
	const char *value)
{
	rc_http_header_t *h;

	if (resp->header_count >= RC_HTTP_MAX_RESP_HEADERS) {
		return -1;
	}
	h = &resp->headers[resp->header_count++];
	snprintf(h->name, sizeof(h->name), "%s", name);
	snprintf(h->value, sizeof(h->value), "%s", value);
	return 0;
}

/* §4.8 — lecture : chaque param au plus une fois, clés vides/valeurs
    vides/segments
 * vides → -1 ; param inattendu → -1 (router → 400 invalid-value). depth :
 *   entier
 * 1..65535 OU "unbounded" (défaut illimité). wd_value reçoit la valeur RFC
 *   telle
 * quelle (explicit|trim|report-all|report-all-tagged) ; vide si absent.
 * content : config|nonconfig|all (défaut all) — câblé via
 *   SR_OPER_NO_STATE/NO_CONFIG.
 * with-origin : flag booléen — câblé via SR_OPER_WITH_ORIGIN (RFC 8527 §3.2.2).
 * fields : valeur brute §4.8.3 (grammaire validée par encode — 400 si
 *   invalide).
 */
typedef struct {
	int depth;             /* -1 = illimité (défaut ou "unbounded") */
	char wd_value[32];     /* vide si absent */
	int content;           /* 0 = all, 1 = config, 2 = nonconfig */
	int with_origin;       /* 0/1 */
	char fields[512];      /* vide si absent — valeur brute §4.8.3 */
} rc_router_read_opts_t;

static int
rc_router_parse_depth(const char *s, int *out)
{
	char *end;
	long v;

	if (!s || (s[0] < '0') || (s[0] > '9')) {
		if ((s != NULL) && (strcmp(s, "unbounded") == 0)) {
			*out = -1;
			return 0;
		}
		return -1;
	}
	v = strtol(s, &end, 10);
	if ((end == s) || (*end != '\0') || (v < 1) || (v > 65535)) {
		return -1;
	}
	*out = ( int )v;
	return 0;
}

static int
rc_router_parse_depth_param(char *rest, int *depth_seen, int *depth_out)
{
	if (*depth_seen) {
		return -1; /* chaque param au plus une fois */
	}
	if (rc_router_parse_depth(rest, depth_out) != 0) {
		return -1;
	}
	*depth_seen = 1;
	return 0;
}

static int
rc_router_parse_wd_param(char *rest, int *wd_seen, char *wd_value,
	size_t wd_cap)
{
	if (*wd_seen) {
		return -1;
	}
	if (strlen(rest) >= wd_cap) {
		return -1;
	}
	snprintf(wd_value, wd_cap, "%s", rest);
	*wd_seen = 1;
	return 0;
}

static int
rc_router_parse_content_param(char *rest, int *content_seen, int *content_out)
{
	if (*content_seen) {
		return -1;
	}
	if (strcmp(rest, "config") == 0) {
		*content_out = 1;
	} else if (strcmp(rest, "nonconfig") == 0) {
		*content_out = 2;
	} else if (strcmp(rest, "all") == 0) {
		*content_out = 0;
	} else {
		return -1;
	}
	*content_seen = 1;
	return 0;
}

static int
rc_router_parse_with_origin_param(const char *rest, int *wo_seen, int *wo_out)
{
	if (*wo_seen) {
		return -1;
	}
	/* §4.8 — with-origin est un flag : aucune valeur attendue ; une valeur
	 * inattendue → -1 (RFC 8527 : valeur inattendue → 400). */
	if (rest[0] != '\0') {
		return -1;
	}
	*wo_out = 1;
	*wo_seen = 1;
	return 0;
}

static int
rc_router_parse_fields_param(char *rest, int *fields_seen, char *fields,
	size_t fields_cap)
{
	if (*fields_seen) {
		return -1;      /* chaque param au plus une fois */
	}
	if (strlen(rest) >= fields_cap) {
		return -1;
	}
	snprintf(fields, fields_cap, "%s", rest);
	*fields_seen = 1;
	return 0;
}

/* Integer-valued read params: depth / content / with-origin. */
static int
rc_router_parse_read_kv_int(char *key, char *val, int *depth_seen,
	rc_router_read_opts_t *opts, int *content_seen, int *wo_seen)
{
	size_t klen = strlen(key);

	if ((klen == 5) && (strcmp(key, "depth") == 0)) {
		return rc_router_parse_depth_param(val, depth_seen,
			    &opts->depth);
	}
	if ((klen == 7) && (strcmp(key, "content") == 0)) {
		return rc_router_parse_content_param(val, content_seen,
			    &opts->content);
	}
	if ((klen == 11) && (strcmp(key, "with-origin") == 0)) {
		return rc_router_parse_with_origin_param(val, wo_seen,
			    &opts->with_origin);
	}
	return -1;
}

/* String-valued read params: with-defaults / fields. */
static int
rc_router_parse_read_kv_str(char *key, char *val, int *wd_seen,
	int *fields_seen, rc_router_read_opts_t *opts)
{
	size_t klen = strlen(key);

	if ((klen == 13) && (strcmp(key, "with-defaults") == 0)) {
		return rc_router_parse_wd_param(val, wd_seen, opts->wd_value,
			    sizeof(opts->wd_value));
	}
	if ((klen == 6) && (strcmp(key, "fields") == 0)) {
		return rc_router_parse_fields_param(val, fields_seen,
			    opts->fields,
			    sizeof(opts->fields));
	}
	return -1;
}

/* Dispatch a key/value segment to its parser. seg is split in place at '='. */
static int
rc_router_parse_read_kv(char *key, char *val, int *depth_seen, int *wd_seen,
	int *content_seen, int *wo_seen, int *fields_seen,
	rc_router_read_opts_t *opts)
{
	int ret = rc_router_parse_read_kv_int(key, val, depth_seen,
		    opts, content_seen, wo_seen);

	if (ret != -1) {
		return ret;
	}
	return rc_router_parse_read_kv_str(key, val, wd_seen, fields_seen,
		    opts);
}

static int
rc_router_parse_read_segment(char *seg, int *depth_seen, int *wd_seen,
	int *content_seen,
	int *wo_seen, int *fields_seen, rc_router_read_opts_t *opts)
{
	char *eq = strchr(seg, '=');

	if (!eq || (eq == seg)) {
		/* with-origin peut arriver sans '=' — clé nue valide */
		if (strcmp(seg, "with-origin") == 0) {
			return rc_router_parse_with_origin_param("", wo_seen,
				    &opts->with_origin);
		}
		return -1; /* segment vide, clé nue autre que with-origin */
	}
	*eq = '\0';
	return rc_router_parse_read_kv(seg, eq + 1, depth_seen, wd_seen,
		    content_seen, wo_seen, fields_seen, opts);
}

static int
rc_router_parse_read_query(const char *query, rc_router_read_opts_t *opts)
{
	char buf[256];
	size_t len;
	char *save, *seg;
	int depth_seen = 0, wd_seen = 0, content_seen = 0, wo_seen = 0,
	        fields_seen = 0;

	memset(opts, 0, sizeof(*opts));
	opts->depth = -1;
	if (!query) {
		return -1;
	}
	len = strlen(query);
	if (len == 0) {
		return 0;
	}
	if (len >= sizeof(buf)) {
		return -1;
	}
	memcpy(buf, query, len + 1);

	save = buf;
	for ( ;; ) {
		seg = save;
		save = strchr(seg, '&');
		if (save) {
			*save++ = '\0';
		}
		if (rc_router_parse_read_segment(seg, &depth_seen, &wd_seen,
			    &content_seen, &wo_seen, &fields_seen, opts) != 0) {
			return -1;
		}
		if (!save) {
			break;
		}
	}
	if (!wd_seen) {
		opts->wd_value[0] = '\0';
	}
	return 0;
}

/* Strip the root + flux prefix and percent-decode → YANG path.
 * Fills *flux (never OTHER for a matched flux) and out (leading '/').
 * Returns 0 on success, -1 if outside the root or malformed. */

/* Detect the /data flux — bare "/data" or "/data/...". Advances *rem past
 * the matched prefix. Returns 0 on a match, -1 otherwise. */
static int
rc_router_ds_match_data(const char **rem_io, rc_flux_t *flux)
{
	const char *rem = *rem_io;

	if ((strcmp(rem, "/data") == 0) || (strcmp(rem, "/data/") == 0)) {
		*flux = RC_FLUX_DATA;
		*rem_io = "/";
		return 0;
	}
	if (strncmp(rem, "/data/", 6) == 0) {
		*flux = RC_FLUX_DATA;
		*rem_io = rem + 5; /* "/data/x" → "/x" — keep the leading '/' */
		return 0;
	}
	return -1;
}

/* Detect a /ds/ietf-datastores:<name> flux via a static spec table. Advances
 * *rem past the matched prefix. Returns 0 on a match, -1 otherwise. */
static int
rc_router_ds_match_ds(const char **rem_io, rc_flux_t *flux)
{
	const char *rem = *rem_io;

	static const struct {
		const char *prefix;
		rc_flux_t flux;
	} specs[] = {
		{"/ds/ietf-datastores:operational", RC_FLUX_DS_OPERATIONAL},
		{"/ds/ietf-datastores:running", RC_FLUX_DS_RUNNING},
		{"/ds/ietf-datastores:candidate", RC_FLUX_DS_CANDIDATE},
		{"/ds/ietf-datastores:startup", RC_FLUX_DS_STARTUP},
		/* RFC 8808 §4: identity factory-default derives from the
		 * ietf-factory-default module, not ietf-datastores. */
		{
			"/ds/ietf-factory-default:factory-default",
			RC_FLUX_DS_FACTORY_DEFAULT
		},
		{"/ds/ietf-datastores:intended", RC_FLUX_DS_INTENDED},
	};
	size_t i;

	for (i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
		size_t len = strlen(specs[i].prefix);

		if ((strncmp(rem, specs[i].prefix, len) == 0) &&
		        ((rem[len] == '\0') || (rem[len] == '/'))) {
			*flux = specs[i].flux;
			*rem_io = rem + len;
			return 0;
		}
	}
	return -1;
}

/* Detect the flux from the remainder after the root and advance *rem past
 * the matched prefix. Returns 0 on a matched flux, -1 otherwise. */
static int
rc_router_ds_match(const char **rem_io, rc_flux_t *flux)
{
	if (rc_router_ds_match_data(rem_io, flux) == 0) {
		return 0;
	}
	if (rc_router_ds_match_ds(rem_io, flux) == 0) {
		return 0;
	}
	*flux = RC_FLUX_OTHER;
	return -1;
}

/* Copy the remainder into out with a leading '/'. The path is kept RAW —
 * decoding, ABNF validation and predicate construction belong to
 * rc_store_uri_to_xpath (the router hands sysrepo an XPath, not a URI).
 * Empty remainder → "/". Returns 0 on success, -1 if it does not fit. */
static int
rc_router_ds_normalize(const char *rem, char *out, size_t cap)
{
	size_t rem_len;

	if (rem[0] == '\0') {
		if (cap < 2) {
			return -1;
		}
		out[0] = '/';
		out[1] = '\0';
		return 0;
	}
	rem_len = strlen(rem);
	if (rem[0] != '/') {
		if (rem_len + 2 > cap) {
			return -1;
		}
		out[0] = '/';
		memcpy(out + 1, rem, rem_len + 1);
	} else {
		if (rem_len + 1 > cap) {
			return -1;
		}
		memcpy(out, rem, rem_len + 1);
	}
	return (out[0] == '/') ? 0 : -1;
}

static int
rc_router_ds_path(rc_router_t *r, const char *path, rc_flux_t *flux, char *out,
	size_t cap)
{
	size_t root_len = strlen(r->root);
	const char *rem;

	if (strncmp(path, r->root, root_len) != 0) {
		*flux = RC_FLUX_OTHER;
		return -1;
	}
	rem = path + root_len;
	if ((rem[0] != '/') && (rem[0] != '\0')) {
		*flux = RC_FLUX_OTHER;
		return -1; /* "/restconffoo" — not under the root */
	}
	if (rc_router_ds_match(&rem, flux) != 0) {
		return -1;
	}
	if (rc_router_ds_normalize(rem, out, cap) != 0) {
		*flux = RC_FLUX_OTHER;
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* discovery (no auth — static metadata)                               */
/* ------------------------------------------------------------------ */

/* §3.1 — exactly one "restconf" relation, corps XRD XML fixe. */
static void
rc_router_host_meta(rc_router_t *r, rc_http_response_t *resp)
{
	char body[512];
	int len;

	len = snprintf(body, sizeof(body),
		    "<XRD xmlns='http://docs.oasis-open.org/ns/xri/xrd-1.0'>\n"
		    "    <Link rel='restconf' href='%s'/>\n"
		    "</XRD>\n", r->root);
	if ((len < 0) || (( size_t )len >= sizeof(body))) {
		resp->status = 500;
		return;
	}

	resp->status = 200;
	resp->body = malloc(( size_t )len);
	if (!resp->body) {
		resp->status = 500;
		resp->body_len = 0;
		return;
	}
	memcpy(resp->body, body, ( size_t )len);
	resp->body_len = ( size_t )len;
	( void )rc_router_add_header(resp, "content-type",
		"application/xrd+xml");
}

/* §4.1 — MUST implement OPTIONS; Accept-Patch MUST be returned (RFC 5789).
 * Plain patch (§4.6.1) : corps yang-data+xml|json — les deux médias sont
 * annoncés. YANG Patch (RFC 8072) n'est PAS supporté — non annoncé. */
static void
rc_router_options(rc_http_response_t *resp)
{
	resp->status = 204;
	( void )rc_router_add_header(resp, "allow",
		"GET, HEAD, OPTIONS, POST, PUT, PATCH, DELETE");
	( void )rc_router_add_header(resp, "accept-patch",
		"application/yang-data+json, application/yang-data+xml");
}

/* Response-side header lookup (case-insensitive). */
static const char *
rc_router_resp_find_header(const rc_http_response_t *resp, const char *name)
{
	size_t i;

	for (i = 0; i < resp->header_count; i++) {
		if (strcasecmp(resp->headers[i].name, name) == 0) {
			return resp->headers[i].value;
		}
	}
	return NULL;
}

/* Remove a response header by name (compaction). No-op if absent. */
static void
rc_router_resp_remove_header(rc_http_response_t *resp, const char *name)
{
	size_t i = 0;

	while (i < resp->header_count) {
		if (strcasecmp(resp->headers[i].name, name) == 0) {
			memmove(&resp->headers[i], &resp->headers[i + 1],
				(resp->header_count - i - 1) *
				sizeof(resp->headers[0]));
			resp->header_count--;
		} else {
			i++;
		}
	}
}

/* FNV-1a — cache validator only, not a security primitive (§5.5). */
static uint64_t
rc_router_fnv1a(const unsigned char *data, size_t len)
{
	uint64_t h = 1469598103934665603ULL;
	size_t i;

	for (i = 0; i < len; i++) {
		h ^= data[i];
		h *= 1099511628211ULL;
	}
	return h;
}

/* Pose an ETag derived from the body (quoted-string, RFC 7232) — static
   metadata only (api_resource), not a datastore. */
static void
rc_router_pose_etag(rc_http_response_t *resp, const unsigned char *body,
	size_t len)
{
	char etag[32];

	snprintf(etag, sizeof(etag), "\"%016llx\"",
		( unsigned long long )rc_router_fnv1a(body, len));
	( void )rc_router_add_header(resp, "etag", etag);
}

/* §3.4 — entity-tag réel du datastore : compteur monotone pose en ETag
   (quoted-string, RFC 7232) ; tout changement du datastore en produit un
   nouveau. Chaque représentation porte un tag distinct (RFC 8040 §3.4.1.2). */
static const char *
rc_router_ds_name(rc_store_ds_t ds)
{
	switch (ds) {
	case RC_DS_STARTUP:
		return "startup";
	case RC_DS_RUNNING:
		return "running";
	case RC_DS_CANDIDATE:
		return "candidate";
	case RC_DS_OPERATIONAL:
		return "operational";
	case RC_DS_FACTORY_DEFAULT:
		return "factory-default";
	}
	return "datastore";
}

/* §3.4.1.2 — tag du datastore pour une représentation : version = horloge
 * monotone (ns) du dernier changement de configuration du datastore,
 * initialisée au démarrage du service — un ancien tag ne redevient pas
 * valide après restart. Chaque représentation porte un suffixe distinct.
 * Exporté pour les tests. */
void
rc_router_ds_etag(rc_store_ds_t ds, uint64_t version, rc_encode_format_t fmt,
	char *buf, size_t cap)
{
	snprintf(buf, cap, "\"%s-%llu-%s\"", rc_router_ds_name(ds),
		( unsigned long long )version,
		(fmt == RC_ENCODE_XML) ? "x" : "j");
}

static void
rc_router_pose_etag_ds(rc_http_response_t *resp, rc_store_ds_t ds,
	uint64_t version, rc_encode_format_t fmt)
{
	char etag[64];

	rc_router_ds_etag(ds, version, fmt, etag, sizeof(etag));
	( void )rc_router_add_header(resp, "etag", etag);
}

/* Skip leading spaces and tabs. */
static const char *
rc_router_skip_ws(const char *p)
{
	while ((*p == ' ') || (*p == '\t')) {
		p++;
	}
	return p;
}

/* Value is exactly "*" (after trimming ws) — the any-representation marker
 * (§13.1.1/§13.1.2). */
static int
rc_router_eq_is_star(const char *v)
{
	const char *p = rc_router_skip_ws(v);
	const char *end = p + 1;

	if (*p != '*') {
		return 0;
	}
	while ((*end == ' ') || (*end == '\t') || (*end == '\r') ||
	        (*end == '\n')) {
		end++;
	}
	return *end == '\0';
}

/* Strip trailing spaces, tabs and commas, then surrounding quotes. */
static void
rc_router_etag_trim(char *dst)
{
	size_t n = strlen(dst);

	while ((n > 0) &&
	        ((dst[n - 1] == ' ') || (dst[n - 1] == '\t') ||
	        (dst[n - 1] == ','))) {
		dst[--n] = '\0';
	}
	if ((n >= 2) && (dst[0] == '\"') && (dst[n - 1] == '\"')) {
		dst[n - 1] = '\0';
		memmove(dst, dst + 1, n - 2);
	}
}

/* Normalize an ETag item: strip weak prefix and surrounding quotes.
 * Returns 1 if the item was weak (W/ prefix), 0 otherwise. */
static int
rc_router_etag_item(char *dst, size_t cap, const char *item)
{
	const char *p = rc_router_skip_ws(item);
	int weak = 0;

	if (((p[0] == 'W') || (p[0] == 'w')) && (p[1] == '/')) {
		weak = 1;
		p = rc_router_skip_ws(p + 2);
	}
	snprintf(dst, cap, "%s", p);
	rc_router_etag_trim(dst);
	return weak;
}

/* One list item vs the wanted tag — strong comparison requires a strong
 * item (weak entries can never match). '*' matches any representation. */
static int
rc_router_etag_item_match(const char *norm, const char *want, int strong,
	int item_weak)
{
	if (strong && item_weak) {
		return 0;
	}
	if (strcmp(norm, "*") == 0) {
		return 1;
	}
	return strcmp(norm, want) == 0;
}

/* Shared walk — @p strong selects the strong comparison function. */
static int
rc_router_etag_matches_kind(const char *inm, const char *etag, int strong)
{
	char buf[512];
	char want_buf[64];
	char *save = NULL;
	char *item;
	int want_weak;

	if (!inm || !etag || (strlen(inm) >= sizeof(buf))) {
		return 0;
	}
	want_weak = rc_router_etag_item(want_buf, sizeof(want_buf), etag);
	if (strong && want_weak) {
		return 0; /* current representation weak — strong match
		             impossible */
	}
	strcpy(buf, inm);
	item = strtok_r(buf, ",", &save);
	while (item) {
		char norm[64];
		int item_weak = rc_router_etag_item(norm, sizeof(norm), item);

		if (rc_router_etag_item_match(norm, want_buf, strong,
			    item_weak)) {
			return 1;
		}
		item = strtok_r(NULL, ",", &save);
	}
	return 0;
}

/* Weak comparison (If-None-Match) — opaque tags match regardless of weak
 * prefixes. '*' matches any existing representation. Exported so the
 * conditional-header surface is fuzzable (fuzz/fuzz_query.c). */
int
rc_router_etag_matches(const char *inm, const char *etag)
{
	return rc_router_etag_matches_kind(inm, etag, 0);
}

/* RFC 9110 §8.8.3.2 — strong comparison (If-Match): both tags must be
 * strong and their opaque tags must match character-by-character.
 * Exported for fuzzing, as above. */
int
rc_router_etag_matches_strong(const char *inm, const char *etag)
{
	return rc_router_etag_matches_kind(inm, etag, 1);
}

/* Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's
 * algorithm) — timegm() is not portable here (_POSIX_C_SOURCE). */
static long
rc_router_ymd_to_days(int y, int mo, int d)
{
	int era = (y >= 0 ? y : y - 399) / 400;
	unsigned yoe = ( unsigned )(y - era * 400);
	unsigned doy = (153u * (mo <= 2 ? ( unsigned )(mo + 9) :
	        ( unsigned )(mo - 3)) + 2u) / 5 +
	        ( unsigned )(d - 1);
	unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

	return ( long )era * 146097 + ( long )doe;
}

/* RFC 9110 §5.6.7 — weekday/month tables (informational weekday validated
 * against the fixed-width layout; month is load-bearing). */
static int
rc_router_http_weekday(const char *s)
{
	static const char *dow_tbl[7] = {
		"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
	};
	int i;

	for (i = 0; i < 7; i++) {
		if (strncmp(s, dow_tbl[i], 3) == 0) {
			return 1;
		}
	}
	return 0;
}

static int
rc_router_http_month(const char *s)
{
	static const char *mon_tbl[12] = {
		"Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
	};
	int i;

	for (i = 0; i < 12; i++) {
		if (strncmp(s, mon_tbl[i], 3) == 0) {
			return i + 1;
		}
	}
	return 0;
}

static int
rc_router_http_digits(const char *s, int pos)
{
	if (!isdigit(( unsigned char )s[pos]) ||
	        !isdigit(( unsigned char )s[pos + 1])) {
		return -1;
	}
	return (s[pos] - '0') * 10 + (s[pos + 1] - '0');
}

static int
rc_router_http_year(const char *s, int pos)
{
	if (!isdigit(( unsigned char )s[pos]) ||
	        !isdigit(( unsigned char )s[pos + 1]) ||
	        !isdigit(( unsigned char )s[pos + 2]) ||
	        !isdigit(( unsigned char )s[pos + 3])) {
		return -1;
	}
	return (s[pos] - '0') * 1000 + (s[pos + 1] - '0') * 100 +
	       (s[pos + 2] - '0') * 10 + (s[pos + 3] - '0');
}

static int
rc_router_http_structure(const char *s)
{
	return s[3] == ',' && s[4] == ' ' && s[7] == ' ' && s[11] == ' ' &&
	       s[16] == ' ' && s[19] == ':' && s[22] == ':' && s[25] == ' ';
}

static int
rc_router_http_components(const char *s, int *day, int *year,
	int *hour, int *min, int *sec)
{
	*day = rc_router_http_digits(s, 5);
	*year = rc_router_http_year(s, 12);
	*hour = rc_router_http_digits(s, 17);
	*min = rc_router_http_digits(s, 20);
	*sec = rc_router_http_digits(s, 23);
	if ((*day < 0) || (*year < 0) || (*hour < 0) || (*min < 0) ||
	        (*sec < 0)) {
		return -1;
	}
	return 0;
}

static int
rc_router_http_valid_parts(int day, int year, int hour, int min, int sec)
{
	return day >= 1 && day <= 31 && hour <= 23 && min <= 59 &&
	       sec <= 59 && year >= 1970;
}

/* RFC 9110 §5.6.7 HTTP-date — strict parse of the 29-char fixed-width
 * form ("Sun, 06 Nov 1994 08:49:37 GMT"). Returns 0 and fills *out
 * (seconds since epoch, UTC) on success, -1 otherwise. */
static int
rc_router_parse_http_date(const char *s, time_t *out)
{
	int day, year, hour, min, sec, month;

	if (!s || (strlen(s) != 29)) {
		return -1;
	}
	if (!rc_router_http_structure(s)) {
		return -1;
	}
	if (!rc_router_http_weekday(s)) {
		return -1;
	}
	month = rc_router_http_month(s + 8);
	if (month == 0) {
		return -1;
	}
	if (rc_router_http_components(s, &day, &year, &hour, &min, &sec) != 0) {
		return -1;
	}
	if (strncmp(s + 26, "GMT", 3) != 0) {
		return -1;
	}
	if (!rc_router_http_valid_parts(day, year, hour, min, sec)) {
		return -1;
	}
	*out = rc_router_ymd_to_days(year, month, day) * 86400 +
	        ( time_t )hour * 3600 + ( time_t )min * 60 + sec;
	return 0;
}

static const char *rc_router_dow[7] = {
	"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};
static const char *rc_router_mon[12] = {
	"Jan", "Feb", "Mar", "Apr", "May", "Jun",
	"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

/* RFC 9110 §5.6.7 — format a timestamp as an HTTP-date (GMT). NUL-terminated.
 */
static void
rc_router_format_http_date(time_t t, char *out, size_t cap)
{
	const struct tm *tm;

	tm = gmtime(&t);
	if (!tm) {
		out[0] = '\0';
		return;
	}
	snprintf(out, cap, "%s, %02d %s %04d %02d:%02d:%02d GMT",
		rc_router_dow[tm->tm_wday], tm->tm_mday,
		rc_router_mon[tm->tm_mon], tm->tm_year + 1900,
		tm->tm_hour, tm->tm_min, tm->tm_sec);
}

/* §3.4.1.1 — pose the datastore Last-Modified timestamp (§3.5.1 fallback:
 * data resources reuse the datastore timestamp). */
static void
rc_router_pose_last_modified(rc_http_response_t *resp, time_t ts)
{
	char out[32];

	rc_router_format_http_date(ts, out, sizeof(out));
	if (out[0] != '\0') {
		( void )rc_router_add_header(resp, "last-modified", out);
	}
}

/* §13.2.2 step 1/2 — If-Match (strong) ou, si absent, If-Unmodified-Since.
 * Returns 0 (continue) or 1 (412). */
static int
rc_router_step_1_2(const rc_http_request_t *req, const char *etag,
	time_t modified)
{
	const char *if_match;
	const char *ius;
	time_t since;

	if_match = rc_router_find_header(req, "if-match");
	if (if_match) {
		/* §13.1.1 — "*" → true (we have a representation); sinon strong
		   comparison; false → 412 */
		if (!rc_router_eq_is_star(if_match) &&
		        (!etag || !rc_router_etag_matches_strong(if_match,
				    etag))) {
			return 1;
		}
		return 0;
	}
	ius = rc_router_find_header(req, "if-unmodified-since");
	if (ius && (modified != ( time_t )-1) &&
	        (rc_router_parse_http_date(ius, &since) == 0) &&
	        (modified > since)) {
		/* §13.1.4 — false → 412 */
		return 1;
	}
	return 0;
}

/* §13.2.2 step 3 — If-None-Match (weak comparison). Returns 0 (perform),
 * 1 (412) or 2 (304); -1 means the header is absent (caller proceeds to
 * step 4). */
static int
rc_router_step_3(const rc_http_request_t *req, const char *etag,
	int is_get_head)
{
	const char *inm = rc_router_find_header(req, "if-none-match");

	if (!inm) {
		return -1;
	}
	/* §13.1.2 — false if "*" (we have a representation) or any listed
	   tag weak-matches; false → 304 (GET/HEAD) / 412 */
	if (rc_router_eq_is_star(inm)) {
		return is_get_head ? 2 : 1;
	}
	if (etag && rc_router_etag_matches(inm, etag)) {
		return is_get_head ? 2 : 1;
	}
	return 0;
}

/* §13.2.2 step 4 — GET/HEAD + If-Modified-Since (If-None-Match absent).
 * Returns 0 (perform) or 2 (304). */
static int
rc_router_step_4(const rc_http_request_t *req, time_t modified,
	int is_get_head)
{
	const char *ims;
	time_t since;

	if (!is_get_head || (modified == ( time_t )-1)) {
		return 0;
	}
	ims = rc_router_find_header(req, "if-modified-since");
	if (ims && (rc_router_parse_http_date(ims, &since) == 0) &&
	        (modified <= since)) {
		/* §13.1.3 — false → 304 */
		return 2;
	}
	return 0;
}

/* §13.2.2 step 3/4 — If-None-Match (weak) ; si absent, GET/HEAD +
 * If-Modified-Since. Returns 0 (perform), 1 (412) or 2 (304). */
static int
rc_router_step_3_4(const rc_http_request_t *req, const char *etag,
	time_t modified, int is_get_head)
{
	int step3;

	step3 = rc_router_step_3(req, etag, is_get_head);
	if (step3 >= 0) {
		return step3;
	}
	return rc_router_step_4(req, modified, is_get_head);
}

/* RFC 9110 §13.2.2 — evaluate the request preconditions against the current
 * datastore state. Returns:
 *   0 — perform the method unchanged
 *   1 — 412 Precondition Failed (must not perform the method)
 *   2 — 304 Not Modified (GET/HEAD only) */
static int
rc_router_preconditions(const rc_http_request_t *req, const char *method,
	const char *etag, time_t modified, int is_get_head)
{
	int pre;

	( void )method;
	pre = rc_router_step_1_2(req, etag, modified);
	if (pre == 1) {
		return 1;
	}
	return rc_router_step_3_4(req, etag, modified, is_get_head);
}

static void rc_router_error(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int status, const char *error_tag,
	int is_head);

/* §5.5 — Cache-Control obligatoire sur chaque réponse ; §13.2.2 —
 * préconditions (GET/HEAD post-hoc — les éditions sont évaluées avant
 * application dans rc_router_edit_flux). */
static void
rc_router_finish(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	const char *etag;
	const char *last_modified;
	time_t modified = ( time_t )-1;
	int is_get_head;
	int pre;

	if (!rc_router_resp_find_header(resp, "cache-control")) {
		( void )rc_router_add_header(resp, "cache-control", "no-cache");
	}
	if ((resp->status < 200) || (resp->status >= 300)) {
		return; /* préconditions ne s'appliquent pas aux échecs */
	}
	is_get_head = (strcmp(req->method, "GET") == 0) ||
	        (strcmp(req->method, "HEAD") == 0);
	if (!is_get_head) {
		return; /* édition — préconditions déjà évaluées avant
		           application */
	}
	etag = rc_router_resp_find_header(resp, "etag");
	last_modified = rc_router_resp_find_header(resp, "last-modified");
	if (last_modified &&
	        (rc_router_parse_http_date(last_modified, &modified) != 0)) {
		modified = ( time_t )-1;
	}
	pre = rc_router_preconditions(req, req->method, etag, modified, 1);
	if (pre == 0) {
		return;
	}
	free(resp->body);
	resp->body = NULL;
	resp->body_len = 0;
	rc_router_resp_remove_header(resp, "content-length");
	if (pre == 2) {
		/* 304 — etag/last-modified/cache-control conservés (§15.4.5) */
		resp->status = 304;
		return;
	}
	/* 412 — la représentation ne correspond plus ; en-têtes d'origine
	   retirés, corps d'erreur posé. is_head = vrai seulement pour HEAD —
	   un GET reçoit le corps d'erreur. */
	rc_router_resp_remove_header(resp, "etag");
	rc_router_resp_remove_header(resp, "last-modified");
	rc_router_error(r, req, resp, 412, "operation-failed",
		(strcmp(req->method, "HEAD") == 0));
}

/* §3.9/§7.1 — corps d'erreur générique. Politique (structured-errors) :
 * - 4xx sauf 403 → corps errors (error-type=protocol + error-tag de la
 *   table §7, pas de message ni de chemin — info générique, pas de fuite
 *   d'interne) ; 401 inclus (§7.1 — l'exception est 403, pas 401) ;
 * - 403 → pas de corps (§7.1) ; 5xx → pas de corps (corps MAY, §5.4) ;
 * - encodage selon Accept si sélectionnable, sinon JSON (défaut serveur) ;
 * - HEAD → en-têtes conservés (content-length explicite), corps jeté. */
static void
rc_router_error_pose(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *error_tag, int is_head)
{
	const void *ctx;
	rc_encode_format_t fmt = RC_ENCODE_JSON;
	char *out = NULL;
	size_t out_len;

	( void )rc_encode_select_output(rc_router_find_header(req, "accept"),
		&fmt);
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return; /* statut seul — pas de corps */
	}
	if (!error_tag) {
		error_tag = rc_encode_error_tag(resp->status);
	}
	if (!error_tag) {
		rc_store_release_context(r->store);
		return; /* statut seul */
	}
	if (rc_encode_error_body(ctx, "protocol", error_tag, NULL, fmt,
		    &out) != 0) {
		rc_store_release_context(r->store);
		return; /* statut seul — pas de corps */
	}
	rc_store_release_context(r->store);
	out_len = strlen(out);
	/* remplace le content-type éventuel de la réponse d'origine (ex.
	   application/yang-data+json d'un GET) — une seule valeur par en-tête
	 */
	rc_router_resp_remove_header(resp, "content-type");
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	if (is_head) {
		char cl[24];

		snprintf(cl, sizeof(cl), "%zu", out_len);
		( void )rc_router_add_header(resp, "content-length", cl);
		free(out);
	} else {
		resp->body = ( unsigned char * )out;
		resp->body_len = out_len;
	}
}

static void
rc_router_error(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp,
	int status, const char *error_tag, int is_head)
{
	resp->status = status;
	if ((status >= 500) || (status == 403)) {
		return; /* 5xx MAY (uniforme, pas de fuite) ; 403 §7.1 */
	}
	rc_router_error_pose(r, req, resp, error_tag, is_head);
}

/* ------------------------------------------------------------------ */
/* flux                                                                */
/* ------------------------------------------------------------------ */

/* Challenge pose — profil JWT règle 7 / RFC 6750 §3.1 : sans token,
 * `WWW-Authenticate: Bearer` sans `error` ; token présent mais invalide,
 * `error="invalid_token"` ajouté. Jamais de cause cryptographique. */
static void
rc_router_pose_bearer_challenge(rc_http_response_t *resp, int token_present)
{
	if (token_present) {
		( void )rc_router_add_header(resp, "www-authenticate",
			"Bearer, error=\"invalid_token\"");
	} else {
		( void )rc_router_add_header(resp, "www-authenticate",
			"Bearer");
	}
}

/* Auth-only motif — no session. Fills resp (401 + challenge) and returns -1
 * on failure; fills *id and returns 0 on success. Caller frees id. */
static int
rc_router_auth_only(rc_router_t *r, const rc_http_request_t *req,
	rc_identity_t *id, rc_http_response_t *resp)
{
	const char *auth = rc_router_find_header(req, "authorization");

	memset(id, 0, sizeof(*id));
	if (!auth) {
		rc_router_error(r, req, resp, 401, "unauthorized", 0);
		rc_router_pose_bearer_challenge(resp, 0);
		rc_identity_free(id);
		return -1;
	}
	if (rc_auth_validate(auth, id) != 0) {
		rc_router_error(r, req, resp, 401, "unauthorized", 0);
		rc_router_pose_bearer_challenge(resp, 1);
		rc_identity_free(id);
		return -1;
	}
	return 0;
}

/* Pre-body gate (http body_gate hook): 1 = assemble the body, 0 = drop
 * it. GET/HEAD/OPTIONS never carry a meaningful request body here, so
 * the body is dropped without any validation — that also stops public
 * routes (OPTIONS, host-meta) from assembling up to max_body of
 * unauthenticated bytes. Body-bearing methods need a valid Bearer
 * token. Advisory only — rc_router_handle re-validates
 * authoritatively at dispatch and answers the uniform 401 (with the
 * RFC 6750 challenge) for a dropped request; the gate's extra
 * validation is the deliberate price of not buffering unauthenticated
 * bodies, and the global body budget bounds the rest. */
int
rc_router_body_gate(const rc_http_request_t *req, void *user)
{
	const char *auth;
	rc_identity_t id;

	if (!req || !user) {
		return 0;
	}
	if ((strcmp(req->method, "GET") == 0) ||
	        (strcmp(req->method, "HEAD") == 0) ||
	        (strcmp(req->method, "OPTIONS") == 0)) {
		return 0; /* bodyless method: drop, no token consulted */
	}
	auth = rc_router_find_header(req, "authorization");
	if (!auth) {
		return 0;
	}
	memset(&id, 0, sizeof(id));
	if (rc_auth_validate(auth, &id) != 0) {
		rc_identity_free(&id);
		return 0;
	}
	rc_identity_free(&id);
	return 1;
}

/* Auth + session on the given datastore + NACM user. Fills resp (401/500)
 * and returns -1 on failure; fills id/session and returns 0 on success. */
static int
rc_router_flux_begin(rc_router_t *r, const rc_http_request_t *req,
	rc_store_ds_t ds,
	rc_identity_t *id, rc_store_session_t **sess_out,
	rc_http_response_t *resp)
{
	int ret;

	*sess_out = NULL;

	if (rc_router_auth_only(r, req, id, resp) != 0) {
		return -1;
	}
	ret = rc_store_session_start(r->store, ds, sess_out);
	if (ret != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		rc_identity_free(id);
		return -1;
	}
	ret = rc_nacm_set_user(*sess_out, id->sub);
	if (ret != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		rc_store_session_stop(*sess_out);
		*sess_out = NULL;
		rc_identity_free(id);
		return -1;
	}
	/* Audit propagation: identity travels with every event this session
	 * emits (notification subscribers read changed-by from chunk #2).
	 * Fatal like NACM — losing the origin silently would be worse than
	 * rejecting the request. */
	ret = rc_store_session_set_orig(*sess_out, id->sub, id->nc_id);
	if (ret != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		rc_store_session_stop(*sess_out);
		*sess_out = NULL;
		rc_identity_free(id);
		return -1;
	}
	return 0;
}

static void
rc_router_flux_end(rc_identity_t *id, rc_store_session_t *session)
{
	if (session) {
		rc_store_session_stop(session);
	}
	rc_identity_free(id);
}

/* Appliquer fields (§4.8.3) à l’arbre lu : *print_tree reçoit soit l’arbre
 * d’origine (pas de fields), soit un NOUVEAU arbre élagué (*pruned_out non
 * NULL — le caller le libère). Retourne 0 succès, 1 grammaire (→ 400),
 * 2 arbre (→ 500). */
static int
rc_router_apply_fields(const void *tree, const char *fields,
	const void **print_tree, void **pruned_out)
{
	int ret;

	*print_tree = tree;
	*pruned_out = NULL;
	if (!fields || (fields[0] == '\0')) {
		return 0;
	}
	ret = rc_encode_prune_fields(tree, fields, pruned_out);
	if (ret == 0) {
		*print_tree = *pruned_out;
		return 0;
	}
	return (ret == -1) ? 1 : 2;
}

/* Release data + context and pose an error. */
static void
rc_router_read_fail(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_data_t *data, void *pruned,
	int is_head, int status, const char *err)
{
	if (pruned) {
		rc_encode_tree_free(pruned);
	}
	if (data) {
		rc_store_data_free(data);
	}
	rc_store_release_context(r->store);
	rc_router_error(r, req, resp, status, err, is_head);
}

/* Fill the 200 response: status, content-type, etag, last-modified, HEAD
 * content-length / body. Frees *out either way. */
static void
rc_router_pose_read(rc_http_response_t *resp, int is_head,
	rc_encode_format_t fmt, char *out, size_t out_len,
	rc_store_ds_t ds, uint64_t etag_ver, time_t modified)
{
	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	rc_router_pose_etag_ds(resp, ds, etag_ver, fmt);
	rc_router_pose_last_modified(resp, modified);
	if (is_head) {
		char cl[24];

		snprintf(cl, sizeof(cl), "%zu", out_len);
		( void )rc_router_add_header(resp, "content-length", cl);
		free(out);
	} else {
		resp->body = ( unsigned char * )out;
		resp->body_len = out_len;
	}
}

/* Acquire ctx + fetch data. Fills *data_out. Returns 0 on success (ctx stays
 * acquired — caller releases), 1 ctx fail, 2 get fail, 3 not found. */
static int
rc_router_read_fetch(rc_router_t *r, rc_store_session_t *session,
	const char *yang_path, int depth, uint32_t oper_flags,
	rc_store_data_t **data_out)
{
	const void *ctx;
	int ret;

	*data_out = NULL;
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return 1;
	}
	ret = rc_store_get_data(session, yang_path,
		    (depth < 0) ? 0u : ( uint32_t )depth, oper_flags, data_out);
	if ((ret != 0) && (ret != 5)) {  /* 5 = SR_ERR_NOT_FOUND */
		rc_store_release_context(r->store);
		return 2;
	}
	if ((ret == 5) || (!*data_out)) {
		rc_store_release_context(r->store);
		return 3;
	}
	return 0;
}

/* Filter a fetched data tree in place for the session's NACM user
 * (sr_get_data does not filter). Returns 0 on success, -1 on filter
 * error. The caller must re-read rc_store_data_tree() afterwards:
 * filtering may free the root. */
static int
rc_router_filter_tree(rc_store_session_t *session, rc_store_data_t *data)
{
	void *tree = rc_store_data_tree_mut(data);

	if (!tree) {
		return 0;
	}
	return (rc_nacm_filter_data_read(session, &tree) == 0) ? 0 : -1;
}

/* Pose a fetched tree: §4.3 XML multi-instance check, fields pruning,
 * print, 200 fill. Frees data + ctx on every path. Returns 0 / -1
 * (error posed). */
static int
rc_router_flux_read_pose(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_data_t *data, const void *tree,
	const char *yang_path, rc_encode_format_t fmt, int is_head,
	unsigned int wd_flags, rc_store_ds_t ds, uint64_t etag_ver,
	const char *fields)
{
	const void *print_tree;
	void *pruned = NULL;
	char *out = NULL;
	int ret;
	size_t out_len;

	if ((fmt == RC_ENCODE_XML) &&
	        (rc_encode_multi_instance_count(tree, yang_path) == 2)) {
		rc_router_read_fail(r, req, resp, data, NULL, is_head, 400,
			"invalid-value");
		return -1;
	}
	ret = rc_router_apply_fields(tree, fields, &print_tree, &pruned);
	if (ret == 1) {
		rc_router_read_fail(r, req, resp, data, pruned, is_head,
			400, "invalid-value");
		return -1;
	}
	if (ret == 2) {
		rc_router_read_fail(r, req, resp, data, pruned, is_head,
			500, NULL);
		return -1;
	}
	if (rc_encode_print(print_tree, fmt, wd_flags, &out) != 0) {
		rc_router_read_fail(r, req, resp, data, pruned, is_head,
			500, NULL);
		return -1;
	}
	if (pruned) {
		rc_encode_tree_free(pruned);
	}
	out_len = strlen(out);
	rc_router_pose_read(resp, is_head, fmt, out, out_len, ds, etag_ver,
		r->last_modified[ds]);
	rc_store_data_free(data);
	rc_store_release_context(r->store);
	return 0;
}

/* get_data → (fields) → print → fill 200 (or 404/500). HEAD keeps headers,
 * drops body. */
static void
rc_router_flux_read(rc_router_t *r, const rc_http_request_t *req,
	rc_store_session_t *session,
	const char *yang_path, rc_encode_format_t fmt, int is_head, int depth,
	const char *fields, unsigned int wd_flags,
	uint32_t oper_flags, rc_http_response_t *resp,
	rc_store_ds_t ds, uint64_t etag_ver)
{
	rc_store_data_t *data = NULL;
	const void *tree;
	int ret;

	ret = rc_router_read_fetch(r, session, yang_path, depth, oper_flags,
		    &data);
	if ((ret == 1) || (ret == 2)) {
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	if (ret == 3) {
		rc_router_error(r, req, resp, 404, "unknown-element", is_head);
		return;
	}
	/* NACM read filter (RFC 8341 §3.4.5): sr_get_data returns the
	 * unfiltered tree; drop inaccessible nodes for this user before
	 * anything is printed. A fully-filtered tree is a silent 404. */
	if (rc_router_filter_tree(session, data) != 0) {
		rc_router_read_fail(r, req, resp, data, NULL, is_head, 500,
			NULL);
		return;
	}
	tree = rc_store_data_tree(data);
	if (!tree) {
		rc_router_error(r, req, resp, 404, "unknown-element", is_head);
		rc_store_data_free(data);
		rc_store_release_context(r->store);
		return;
	}
	/* RFC 8040 §3.5.4: an absent leaf/leaf-list target with a YANG
	 * default is materialized first, so default_wd_flags below sees
	 * it and forces report-all (basic-mode ignored). */
	{
		unsigned int eff_wd = rc_encode_default_wd_flags(wd_flags,
			    rc_encode_find_target(tree, yang_path));

		( void )rc_encode_materialize_leaf_default(( void * )tree,
			yang_path);
		/* report-all / report-all-tagged (incl. leaf-target forcing):
		 * materialize implicit defaults under the whole subtree
		 * (RFC 8527 §3.2.1) — the printer only shows LYD_DEFAULT
		 * nodes already present in the tree. */
		if (rc_encode_wd_is_report_all(eff_wd)) {
			( void )rc_encode_materialize_defaults(( void * )tree);
		}
		/* Re-filter AFTER materialization: defaults added above
		 * were never filtered and could reintroduce a node the
		 * user may not read. */
		if (rc_router_filter_tree(session, data) != 0) {
			rc_router_read_fail(r, req, resp, data, NULL,
				is_head, 500, NULL);
			return;
		}
		tree = rc_store_data_tree(data);
		if (!tree) {
			rc_router_error(r, req, resp, 404,
				"unknown-element", is_head);
			rc_store_data_free(data);
			rc_store_release_context(r->store);
			return;
		}
		( void )rc_router_flux_read_pose(r, req, resp, data, tree,
			yang_path, fmt, is_head, eff_wd, ds, etag_ver, fields);
	}

}

int
rc_router_with_origin_allowed(rc_flux_t flux)
{
	/* RFC 8527 §3.2.2 — only operational (and datastores derived from the
	 * "operational" identity, none implemented yet). RC_FLUX_DATA is the
	 * legacy RFC 8040 resource, not a /ds datastore: reject. */
	return flux == RC_FLUX_DS_OPERATIONAL;
}

/* Map a detected flux to its read datastore. Returns 0 on success with
 * *ds set, -1 for fluxes answered 404 (intended — not in the sysrepo
 * enum, a backend gap ; OTHER — outside the root). */
static int
rc_router_flux_ds(rc_flux_t flux, rc_store_ds_t *ds)
{
	switch (flux) {
	case RC_FLUX_DATA:
	case RC_FLUX_DS_OPERATIONAL:
		*ds = RC_DS_OPERATIONAL;
		return 0;
	case RC_FLUX_DS_RUNNING:
		*ds = RC_DS_RUNNING;
		return 0;
	case RC_FLUX_DS_CANDIDATE:
		*ds = RC_DS_CANDIDATE;
		return 0;
	case RC_FLUX_DS_STARTUP:
		*ds = RC_DS_STARTUP;
		return 0;
	case RC_FLUX_DS_FACTORY_DEFAULT:
		*ds = RC_DS_FACTORY_DEFAULT;
		return 0;
	default:
		return -1; /* INTENDED (backend gap) / OTHER — 404 uniforme */
	}
}

/* Map a detected flux to its write datastore. Returns 0 with *ds set
 * for writable datastores (running, candidate, startup), -1 for
 * read-only ones (operational — RFC 8527 §3.2 ; factory-default —
 * RFC 8808 §3), which the mutation dispatch answers 405. */
static int
rc_router_flux_write_ds(rc_flux_t flux, rc_store_ds_t *ds)
{
	switch (flux) {
	case RC_FLUX_DS_RUNNING:
		*ds = RC_DS_RUNNING;
		return 0;
	case RC_FLUX_DS_CANDIDATE:
		*ds = RC_DS_CANDIDATE;
		return 0;
	case RC_FLUX_DS_STARTUP:
		*ds = RC_DS_STARTUP;
		return 0;
	default:
		return -1; /* OPERATIONAL / FACTORY_DEFAULT (lecture seule) */
	}
}

/* Map parsed read options to sysrepo operational flags. */
static uint32_t
rc_router_read_oper_flags(const rc_router_read_opts_t *opts)
{
	uint32_t flags = RC_OPER_DEFAULT;

	if (opts->content == 1) {
		flags |= RC_OPER_NO_STATE; /* config — configuration only */
	} else if (opts->content == 2) {
		flags |= RC_OPER_NO_CONFIG; /* nonconfig — state only */
	}
	if (opts->with_origin) {
		flags |= RC_OPER_WITH_ORIGIN;
	}
	return flags;
}

/* Validate the read query string: parse, map with-defaults, and enforce
 * RFC 8527 §3.2.2 (with-origin only on the operational /ds flux). Poses the
 * 400 error on failure. Returns 0 on success (ropts + wd_flags filled), -1
 *   otherwise. */
static int
rc_router_flux_validate_query(rc_router_t *r, const rc_http_request_t *req,
	const char *query,
	rc_flux_t flux, rc_router_read_opts_t *ropts, unsigned int *wd_flags,
	int is_head, rc_http_response_t *resp)
{
	if (rc_router_parse_read_query(query, ropts) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return -1;
	}
	*wd_flags = 0;
	if (ropts->wd_value[0] != '\0') {
		if (rc_encode_wd_flag(ropts->wd_value, wd_flags) != 0) {
			rc_router_error(r, req, resp, 400, "invalid-value",
				is_head);
			return -1;
		}
	}
	if (ropts->with_origin && !rc_router_with_origin_allowed(flux)) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return -1;
	}
	if ((ropts->fields[0] != '\0') &&
	        (rc_encode_fields_validate(ropts->fields) != 0)) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return -1;
	}
	return 0;
}

static void
rc_router_flux_get(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int is_head)
{
	char path[RC_HTTP_PATH_MAX];
	char query[256];
	char yang_path[RC_HTTP_PATH_MAX];
	char xpath[2 * RC_HTTP_PATH_MAX];
	rc_flux_t flux;
	rc_store_ds_t ds;
	rc_router_read_opts_t ropts;
	rc_identity_t id;
	rc_store_session_t *session = NULL;
	rc_encode_format_t fmt;
	unsigned int wd_flags = 0;
	int accept_rc;

	memset(&id, 0, sizeof(id));
	/* Authenticate before any path/query/schema judgement: an
	 * unauthenticated caller must see only the uniform 401, never a
	 * 400/404/405 oracle about modules and paths (RFC 6750 §2.1).
	 * flux_begin re-validates authoritatively when it opens the
	 * session. */
	if (rc_router_auth_only(r, req, &id, resp) != 0) {
		return;
	}
	rc_identity_free(&id);
	rc_router_split_path(req->path, path, sizeof(path), query,
		sizeof(query));

	if (rc_router_ds_path(r, path, &flux, yang_path,
		    sizeof(yang_path)) != 0) {
		rc_router_error(r, req, resp, 404, "unknown-element", is_head);
		return;
	}
	if (rc_router_flux_ds(flux, &ds) != 0) {
		rc_router_error(r, req, resp, 404, "unknown-element", is_head); /*
		                                                                   intended
		                                                                   différé
		                                                                   /
		                                                                   hors
		                                                                   racine
		                                                                 */
		return;
	}
	if (rc_router_flux_validate_query(r, req, query, flux, &ropts,
		    &wd_flags, is_head, resp) != 0) {
		return;
	}
	/* URI → XPath : la conversion possède le décodage, la validation ABNF
	 * et la construction des prédicats. Échec → 400 invalid-value. */
	if (rc_store_uri_to_xpath(r->store, yang_path, xpath,
		    sizeof(xpath)) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if (rc_router_flux_begin(r, req, ds, &id, &session, resp) != 0) {
		return;
	}
	accept_rc = rc_encode_select_output(rc_router_find_header(req,
		    "accept"), &fmt);
	if (accept_rc != 0) {
		rc_router_error(r, req, resp, 406, "invalid-value", is_head);
		rc_router_flux_end(&id, session);
		return;
	}
	rc_router_flux_read(r, req, session, xpath, fmt, is_head,
		ropts.depth, ropts.fields, wd_flags,
		rc_router_read_oper_flags(&ropts), resp,
		ds, r->etag_ver[ds]);
	rc_router_flux_end(&id, session);
}

/* ------------------------------------------------------------------ */
/* mutation flux (édition + RPC)                                        */
/* ------------------------------------------------------------------ */

/* Map a sysrepo failure to status + error-tag (RFC 8040 §7 table, errata
 * EID 7311 for missing-element handled by the caller; no error-path, no
 * error-message — generic info, no internals leak). Shared by edits and
 * RPC invocations. Codes are the sr_error_t enum values (sysrepo_types.h):
 * 1 INVAL_ARG, 2 LY, 3 SYS, 4 NO_MEMORY, 5 NOT_FOUND, 6 EXISTS, 7
 * INTERNAL, 8 UNSUPPORTED, 9 VALIDATION_FAILED, 10 OPERATION_FAILED,
 * 11 UNAUTHORIZED, 12 LOCKED, 13 TIME_OUT, 14/15 CALLBACK_*. */
int
rc_router_edit_status(int ret, const char **tag_out)
{
	switch (ret) {
	case 1: /* INVAL_ARG */
	case 9: /* VALIDATION_FAILED */
		*tag_out = "invalid-value";
		return 400;
	case 5: /* NOT_FOUND */
		*tag_out = "unknown-element";
		return 404;
	case 6: /* EXISTS */
		*tag_out = "resource-denied";
		return 409;
	case 8: /* UNSUPPORTED */
		*tag_out = "operation-not-supported";
		return 501;
	case 11: /* UNAUTHORIZED */
		*tag_out = "access-denied";
		return 403;
	case 12: /* LOCKED */
		*tag_out = "lock-denied";
		return 409;
	default:
		*tag_out = NULL;
		return 500; /*
		               LY/SYS/NO_MEMORY/INTERNAL/OPERATION_FAILED/TIME_OUT/CALLBACK
		             */
	}
}

/* Select the input media type and parse the body into an opaque tree.
 * Returns 0 on success (fmt_out + tree_out filled), a status otherwise —
 * the caller poses the error. ctx is acquired/released here. */
static int
rc_router_edit_prepare(rc_router_t *r, const rc_http_request_t *req,
	rc_encode_format_t *fmt_out, void **tree_out)
{
	const char *ct = rc_router_find_header(req, "content-type");
	rc_encode_format_t fmt;
	const void *ctx;

	if (rc_encode_select_input(ct, &fmt) != 0) {
		return 415;
	}
	if (req->body_len == 0) {
		return 400; /* missing-element (EID 7311) — see caller */
	}
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return 500;
	}
	if (rc_encode_parse(ctx, ( const char * )req->body, req->body_len, fmt,
		    tree_out) != 0) {
		rc_store_release_context(r->store);
		return 400;
	}
	rc_store_release_context(r->store);
	*fmt_out = fmt;
	return 0;
}

/* Apply the staged edit (or delete) then ALWAYS discard (netopeer pattern).
 * Fills resp and returns -1 on failure; returns 0 on success. */
static int
rc_router_edit_apply(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp,
	rc_store_session_t *session, const char *yang_path, void *tree,
	const char *defop, int is_delete)
{
	int ret;
	const char *tag;

	if (is_delete) {
		ret = rc_store_delete_item(session, yang_path, 0);
	} else {
		ret = rc_store_edit_batch(session, tree, defop);
	}
	if (ret == 0) {
		ret = rc_store_apply_changes(session, 0);
	}
	/* The RUNNING change subscription is threaded, so the DONE ack
	 * comes from sysrepo's worker independently of this apply — no
	 * SR_ERR_OK_CALLBACK_FAILED for our own subscription, and no
	 * drain here: the ring is fed at the top of rc_router_handle. */
	( void )rc_store_discard_changes(session);  /* netopeer pattern — always
	                                             */
	if (ret != 0) {
		int status = rc_router_edit_status(ret, &tag);

		rc_router_error(r, req, resp, status, tag, 0);
		return -1;
	}
	return 0;
}

/* §4.4.1/§4.5 — pose statut + Location sur succès d'édition ; bump du tag
   du datastore (§3.4 — changement → nouveau tag). @p location est la
   référence relative de la ressource créée (POST) ou NULL — la pose du
   header ne se fait que si la référence tient dans la borne header. */
static void
rc_router_edit_pose_success(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *location, int put_create)
{
	rc_router_etag_bump(r, RC_DS_RUNNING);
	if (strcmp(req->method, "POST") == 0) {
		resp->status = 201;
		/* §4.4.1 — Location MUST identifiant la ressource créée (§5.1,
		   référence relative admise — RFC 9110 §10.2.2) */
		if (location && (strlen(location) < RC_HTTP_VALUE_MAX)) {
			( void )rc_router_add_header(resp, "location",
				location);
		}
	} else if ((strcmp(req->method, "PUT") == 0) && put_create) {
		resp->status = 201; /* §4.5 — création */
	} else {
		resp->status = 204; /* modification / PATCH / DELETE */
	}
}

/* Extrait le nom du module du dernier segment d'un chemin URI (le parent
 * d'un corps POST). Chaîne vide si pas de ':' — le encodeur préfixe alors
 * toujours (conservateur). */
static void
rc_router_parent_module(const char *yang_path, char *out, size_t cap)
{
	const char *last = strrchr(yang_path, '/');
	const char *seg = last ? last + 1 : yang_path;
	const char *colon = strchr(seg, ':');
	size_t n;

	if (!colon) {
		if (cap > 0) {
			out[0] = '\0';
		}
		return;
	}
	n = ( size_t )(colon - seg);
	if (n >= cap) {
		n = cap - 1;
	}
	memcpy(out, seg, n);
	out[n] = '\0';
}

/* §4.6/§4.6.1 — lecture préalable pour PATCH : la cible ne DOIT PAS être
 * créée. NOT_FOUND (ou arbre vide) → poser 404 invalid-value et retourner -1 ;
 * toute autre erreur → retourner 0 (laisser apply décider — pas de devinette) ;
 * sinon vérifier la compatibilité corps/cible (leaf-list : même valeur ; liste
 *   :
 * clés identiques à l'URI) — incompatible → 400 invalid-value ; erreur interne
 *   →
 * 500. Data libéré sur tous les chemins. */
static int
rc_router_patch_precheck(rc_router_t *r, const rc_http_request_t *req,
	rc_store_session_t *session, const char *yang_path,
	const void *body_tree,
	rc_http_response_t *resp)
{
	rc_store_data_t *data = NULL;
	const void *target;
	int ret;
	int compat;

	ret = rc_store_get_data(session, yang_path, 0, RC_OPER_DEFAULT, &data);
	if ((ret == 5) || ((ret == 0) && !data)) {  /* SR_ERR_NOT_FOUND */
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return -1;
	}
	if (ret != 0) {
		return 0; /* autre erreur — laisser apply décider */
	}
	/* Filter before judging existence: a target masked by NACM must
	 * not be treated as present (nor as absent — let apply decide
	 * on filter error). */
	if (rc_router_filter_tree(session, data) != 0) {
		rc_store_data_free(data);
		return 0;
	}
	if (!rc_store_data_tree(data)) {
		rc_store_data_free(data);
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return -1;
	}
	rc_store_data_free(data);
	/* §4.6.1 — la vérification inspecte la cible elle-même : naviguer le
	 * corps jusqu'à la cible (haut-niveau du corps = conteneur racine, pas
	 *   la
	 * cible). Cible absente du corps → clés corps ≠ clés de l'URI → 400. */
	target = rc_encode_find_target(body_tree, yang_path);
	if (!target) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	compat = rc_encode_patch_compatible(target, yang_path);
	if (compat < 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		return -1;
	}
	if (compat == 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	return 0;
}

static int rc_router_put_is_create(rc_store_session_t *session,
	const char *yang_path);

/* Lecture préalable selon la méthode : PUT → création ? (*put_create_out
 * rempli) ; PATCH → refus uniforme (cible introuvable / leaf-list) ; sinon
 * *put_create_out = 0. Retourne 0 en succès, -1 si l'erreur est posée. */
static int
rc_router_edit_precheck(rc_router_t *r, const rc_http_request_t *req,
	rc_store_session_t *session, const char *yang_path,
	const void *body_tree,
	rc_http_response_t *resp, int *put_create_out)
{
	if (strcmp(req->method, "PUT") == 0) {
		int compat;

		*put_create_out = rc_router_put_is_create(session, yang_path);
		/* §4.5 — instance de liste : clés du corps MUST être identiques
		   aux clés de l'URI (MUST NOT changer les clés) */
		compat = rc_encode_patch_compatible(body_tree, yang_path);
		if (compat < 0) {
			rc_router_error(r, req, resp, 500, NULL, 0);
			return -1;
		}
		if (compat == 0) {
			rc_router_error(r, req, resp, 400, "invalid-value", 0);
			return -1;
		}
		return 0;
	}
	if (strcmp(req->method, "PATCH") == 0) {
		*put_create_out = 0;
		return rc_router_patch_precheck(r, req, session, yang_path,
			    body_tree, resp);
	}
	*put_create_out = 0;
	return 0;
}

/* §4.5 — lecture préalable : seul NOT_FOUND (ret == 5) signifie création.
   Arbre vide ≠ preuve d'absence (une cible masquée par NACM peut renvoyer
   un arbre vide) ; toute autre erreur → modification (laisser apply
   décider — pas de devinette). */
static int
rc_router_put_is_create(rc_store_session_t *session, const char *yang_path)
{
	rc_store_data_t *data = NULL;
	int ret;

	ret = rc_store_get_data(session, yang_path, 0, RC_OPER_DEFAULT, &data);
	if (ret == 5) {  /* SR_ERR_NOT_FOUND */
		return 1;
	}
	if (data) {
		rc_store_data_free(data);
	}
	return 0;
}

/* POST — construire le segment de l'enfant (§3.5.3) + la référence
 * relative de la ressource créée (Location §4.4.1) ; vérifier l'absence
 * de l'enfant (409 resource-denied si existante). Le segment est écrit
 * dans @p segment ; la référence dans @p location ; @p location_out
 * reçoit la référence. Retourne 0 en succès (location_out posé), -1
 * sinon — l'erreur est posée par la fonction. */
static int
rc_router_edit_post_prepare(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, const char *raw_path, const void *tree,
	char *segment, size_t seg_cap, char *location, size_t loc_cap,
	const char **location_out)
{
	char parent_module[64];
	char child_uri[3 * RC_HTTP_PATH_MAX];
	char child_xpath[3 * RC_HTTP_PATH_MAX];

	rc_router_parent_module(yang_path, parent_module,
		sizeof(parent_module));
	if (rc_encode_child_segment(tree, parent_module, segment,
		    seg_cap) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	if (strcmp(yang_path, "/") == 0) {
		snprintf(child_uri, sizeof(child_uri), "/%s", segment);
	} else {
		snprintf(child_uri, sizeof(child_uri), "%s/%s",
			yang_path, segment);
	}
	/* Existence — seule une lecture réussie (ret == 0) avec
	   un arbre non vide prouve l'existence ; toute autre issue
	   laisse apply décider. */
	if (rc_store_uri_to_xpath(r->store, child_uri, child_xpath,
		    sizeof(child_xpath)) == 0) {
		rc_store_data_t *data = NULL;

		if (rc_store_get_data(session, child_xpath, 0,
			    RC_OPER_DEFAULT, &data) == 0) {
			const void *tree_child;

			/* Existence must be judged on the NACM-filtered
			 * tree: a child masked for this user is not proof
			 * of existence — let apply decide (write check). */
			if (rc_router_filter_tree(session, data) != 0) {
				rc_store_data_free(data);
				data = NULL;
			}
			tree_child = data ? rc_store_data_tree(data) : NULL;
			if (tree_child) {
				rc_store_data_free(data);
				rc_router_error(r, req, resp, 409,
					"resource-denied", 0);
				return -1;
			}
			rc_store_data_free(data);
		}
	}
	/* Location = raw_path + "/" + segment (référence relative) */
	if (strcmp(raw_path, "/") == 0) {
		snprintf(location, loc_cap, "/%s", segment);
	} else {
		snprintf(location, loc_cap, "%s/%s", raw_path,
			segment);
	}
	*location_out = location;
	return 0;
}

/* POST/PUT/PATCH — pré-vol avant application : POST construit le segment
 * de l'enfant (Location §4.4.1) et vérifie son absence (409) ; PUT
 * distingue création (201) de modification (204) et vérifie clés corps
 * ≡ clés URI ; PATCH refuse si la cible n'existe pas ou est une leaf-list.
 * Retourne 0 en succès, -1 sinon — l'erreur est posée par la fonction. */
static int
rc_router_edit_preflight(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, const char *raw_path, const void *tree,
	char *segment, size_t seg_cap, char *location, size_t loc_cap,
	const char **location_out, int *put_create_out)
{
	if (strcmp(req->method, "POST") == 0) {
		if (rc_router_edit_post_prepare(r, req, resp, session,
			    yang_path, raw_path, tree, segment,
			    seg_cap, location, loc_cap,
			    location_out) != 0) {
			return -1;
		}
	}
	if (rc_router_edit_precheck(r, req, session, yang_path, tree,
		    resp, put_create_out) != 0) {
		return -1;
	}
	return 0;
}

/* §13.2.2 — préconditions d'édition (ETag courant du datastore running).
 * Returns 0 (perform) or -1 (réponse 412 posée, caller termine). */
static int
rc_router_edit_preconditions(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	char etag_j[64], etag_x[64];
	int pre;

	/* §3.4.1.2 — chaque représentation porte un tag distinct ; le client
	   peut avoir lu l'une ou l'autre, donc les deux sont acceptés. */
	rc_router_ds_etag(RC_DS_RUNNING, r->etag_ver[RC_DS_RUNNING],
		RC_ENCODE_JSON, etag_j, sizeof(etag_j));
	rc_router_ds_etag(RC_DS_RUNNING, r->etag_ver[RC_DS_RUNNING],
		RC_ENCODE_XML, etag_x, sizeof(etag_x));
	pre = rc_router_preconditions(req, req->method, etag_j,
		    r->last_modified[RC_DS_RUNNING], 0);
	if (pre == 1) {
		pre = rc_router_preconditions(req, req->method, etag_x,
			    r->last_modified[RC_DS_RUNNING], 0);
	}
	if (pre == 1) {
		rc_router_error(r, req, resp, 412, "operation-failed", 0);
		return -1;
	}
	return 0;
}

/* Prepare the tree for a non-delete edit. Returns 0 on success (fmt, tree,
 * defop filled); 1 on failure (response already set by rc_router_error —
 * caller ends the flux and returns). */
static int
rc_router_edit_prepare_tree(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_encode_format_t *fmt, void **tree,
	const char **defop)
{
	int prep;

	prep = rc_router_edit_prepare(r, req, fmt, tree);
	if (prep != 0) {
		const char *tag = NULL;

		if ((prep == 400) && (req->body_len == 0)) {
			tag = "missing-element"; /* EID 7311 */
		}
		rc_router_error(r, req, resp, prep, tag, 0);
		return 1;
	}
	*defop = (strcmp(req->method, "PUT") == 0) ? "replace" : "merge";
	return 0;
}

/* Strip the last segment of @p xpath into @p out ("" = top level). */
static int
rc_router_parent_xpath(const char *xpath, char *out, size_t cap)
{
	const char *slash;

	if (!xpath || !out || (cap == 0)) {
		return -1;
	}
	slash = strrchr(xpath, '/');
	if (!slash) {
		out[0] = '\0';
		return 0;
	}
	if (( size_t )(slash - xpath) >= cap) {
		return -1;
	}
	memcpy(out, xpath, ( size_t )(slash - xpath));
	out[slash - xpath] = '\0';
	return 0;
}

/* Copy the last segment of @p xpath into @p out. */
static int
rc_router_last_segment(const char *xpath, char *out, size_t cap)
{
	const char *seg;
	size_t len;

	if (!xpath || !out || (cap == 0)) {
		return -1;
	}
	seg = strrchr(xpath, '/');
	seg = seg ? seg + 1 : xpath;
	len = strlen(seg);
	if (len >= cap) {
		return -1;
	}
	memcpy(out, seg, len + 1);
	return 0;
}

/* Read the parent node of @p parent_xpath ("" = top-level chain root).
 * On success fills @p *data_out (caller frees with rc_store_data_free)
 * and @p *node_out (borrowed from the data tree). Returns 0 / -1. */
static int
rc_router_read_parent_node(rc_store_session_t *session,
	const char *parent_xpath, rc_store_data_t **data_out,
	const void **node_out)
{
	rc_store_data_t *data = NULL;
	const void *tree;
	int ret;

	*data_out = NULL;
	*node_out = NULL;
	ret = rc_store_get_data(session, parent_xpath[0] ? parent_xpath : "/*",
		    0, RC_OPER_DEFAULT, &data);
	if ((ret != 0) || !data) {
		return -1;
	}
	tree = rc_store_data_tree(data);
	if (!tree) {
		rc_store_data_free(data);
		return -1;
	}
	if (!parent_xpath[0]) {
		*node_out = tree;
		*data_out = data;
		return 0;
	}
	*node_out = rc_encode_find_instance(tree, parent_xpath);
	if (!*node_out) {
		rc_store_data_free(data);
		return -1;
	}
	*data_out = data;
	return 0;
}

/* Resolve a @p point URI (RFC 8040 §4.8.6) to the anchor predicate of
 * its instance. Returns 0 on success, -1 if the point or its parent
 * cannot be resolved (no error posed — caller decides 400 vs 409). */
static int
rc_router_point_anchor_quiet(rc_router_t *r, rc_store_session_t *session,
	const char *point, char *anchor_out, size_t cap)
{
	char point_xpath[2 * RC_HTTP_PATH_MAX];
	char parent[RC_HTTP_PATH_MAX];
	char last[RC_HTTP_PATH_MAX];
	rc_store_data_t *data = NULL;
	const void *node = NULL;
	const void *inst;
	int ret;

	if (rc_store_uri_to_xpath(r->store, point, point_xpath,
		    sizeof(point_xpath)) != 0) {
		return -1;
	}
	if (rc_router_parent_xpath(point_xpath, parent, sizeof(parent)) != 0) {
		return -1;
	}
	if (rc_router_last_segment(point_xpath, last, sizeof(last)) != 0) {
		return -1;
	}
	if (rc_router_read_parent_node(session, parent, &data, &node) != 0) {
		return -1;
	}
	inst = parent[0] ? rc_encode_find_child_instance(node, last) :
	        rc_encode_find_top_instance(node, last);
	if (!inst) {
		rc_store_data_free(data);
		return -1;
	}
	ret = rc_encode_userord_anchor(inst, anchor_out, cap);
	rc_store_data_free(data);
	return ret;
}

/* Probe the predecessor of the target @p yang_path in its parent.
 * Returns 0 on success (anchor_out + *first_out filled), -1 otherwise
 * (no error posed — caller decides). */
static int
rc_router_probe_target_quiet(rc_store_session_t *session,
	const char *yang_path, char *anchor_out, size_t cap, int *first_out)
{
	char parent[RC_HTTP_PATH_MAX];
	char last[RC_HTTP_PATH_MAX];
	rc_store_data_t *data = NULL;
	const void *node = NULL;
	int ret;

	if (rc_router_parent_xpath(yang_path, parent, sizeof(parent)) != 0) {
		return -1;
	}
	if (rc_router_last_segment(yang_path, last, sizeof(last)) != 0) {
		return -1;
	}
	if (rc_router_read_parent_node(session, parent, &data, &node) != 0) {
		return -1;
	}
	ret = rc_encode_probe_predecessor(node, last, anchor_out, cap,
		    first_out);
	rc_store_data_free(data);
	return ret;
}

/* Stage an explicit insert/point (§4.8.5/§4.8.6) on @p tree. Fills
 * @p staged_anchor (anchor used, "" for first/last) and @p *anchored.
 * Returns 0 on success, -1 with the error posed. */
static int
rc_router_stage_explicit(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session, void *tree,
	const char *insert, const char *point, char *staged_anchor,
	size_t cap, int *anchored)
{
	*anchored = 0;
	staged_anchor[0] = '\0';
	if (rc_encode_userord_kind(tree) == RC_USERORD_NONE) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	if ((strcmp(insert, "first") == 0) || (strcmp(insert, "last") == 0)) {
		if (rc_encode_stage_insert(tree, insert, NULL) != 0) {
			rc_router_error(r, req, resp, 500, NULL, 0);
			return -1;
		}
		*anchored = 1;
		return 0;
	}
	/* before/after — point required (cross-checked in mutation) */
	if (!point || !point[0]) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	if (rc_router_point_anchor_quiet(r, session, point, staged_anchor,
		    cap) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	if (rc_encode_stage_insert(tree, insert, staged_anchor) != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		return -1;
	}
	*anchored = 1;
	return 0;
}

/* Stage the implicit EID 6277 replacement for a PUT on an existing
 * instance without insert/point: first if the target is first, else
 * after its current predecessor. No-op for non-user-ordered targets.
 * Fills @p staged_anchor, @p *first_out and @p *anchored. */
static int
rc_router_stage_implicit(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, void *tree, char *staged_anchor, size_t cap,
	int *anchored, int *first_out)
{
	*anchored = 0;
	*first_out = 0;
	staged_anchor[0] = '\0';
	if (rc_encode_userord_kind(tree) == RC_USERORD_NONE) {
		return 0;
	}
	if (rc_router_probe_target_quiet(session, yang_path, staged_anchor,
		    cap, first_out) != 0) {
		rc_router_error(r, req, resp, 409, "resource-denied", 0);
		return -1;
	}
	if (rc_encode_stage_insert(tree, *first_out ? "first" : "after",
		    *first_out ? NULL : staged_anchor) != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		return -1;
	}
	*anchored = 1;
	return 0;
}

/* Stage insert/point for POST/PUT (§4.8.5/§4.8.6 + EID 6277). Explicit
 * insert wins; PUT without query on an existing instance stages the
 * current predecessor. Other methods: no-op. Fills @p staged_anchor,
 * @p *anchored and @p *first_out. Returns 0 / -1 (error posed). */
static int
rc_router_edit_stage_insert(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, void *tree, const char *insert,
	const char *point, int put_create, char *staged_anchor, size_t cap,
	int *anchored, int *first_out)
{
	if ((strcmp(req->method, "POST") != 0) &&
	        (strcmp(req->method, "PUT") != 0)) {
		return 0;
	}
	if (insert[0] != '\0') {
		return rc_router_stage_explicit(r, req, resp, session, tree,
			    insert, point, staged_anchor, cap, anchored);
	}
	if ((strcmp(req->method, "PUT") == 0) && !put_create) {
		return rc_router_stage_implicit(r, req, resp, session,
			    yang_path, tree, staged_anchor, cap, anchored,
			    first_out);
	}
	return 0;
}

/* Concurrency sonde: re-read the anchor just before apply and compare
 * with the staged one — a moved target must not be silently re-anchored
 * (409 resource-denied). first/last carry no anchor: no-op. */
static int
rc_router_edit_insert_sonde(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, const char *insert, int staged_first,
	const char *point, const char *staged_anchor)
{
	char anchor[RC_HTTP_PATH_MAX];
	int first = 0;
	int ret;

	if ((strcmp(insert, "first") == 0) || (strcmp(insert, "last") == 0)) {
		return 0;
	}
	if ((strcmp(insert, "before") == 0) || (strcmp(insert, "after") == 0)) {
		ret = rc_router_point_anchor_quiet(r, session, point, anchor,
			    sizeof(anchor));
		if ((ret != 0) || (strcmp(anchor, staged_anchor) != 0)) {
			rc_router_error(r, req, resp, 409, "resource-denied",
				0);
			return -1;
		}
		return 0;
	}
	/* implicit EID 6277 staging */
	if (rc_router_probe_target_quiet(session, yang_path, anchor,
		    sizeof(anchor), &first) != 0) {
		rc_router_error(r, req, resp, 409, "resource-denied", 0);
		return -1;
	}
	if ((first != staged_first) || (strcmp(anchor, staged_anchor) != 0)) {
		rc_router_error(r, req, resp, 409, "resource-denied", 0);
		return -1;
	}
	return 0;
}

/* Re-root a nested body under its parent path for sr_edit_batch.
 * @p *graft_out is set to the new top-level tree on success, or left
 * as @p tree on failure (caller frees it). Returns 0 / -1. */
static int
rc_router_edit_reroot(rc_router_t *r, const char *yang_path, void *tree,
	void **graft_out)
{
	char parent[RC_HTTP_PATH_MAX];
	const void *ctx;
	int ret;

	*graft_out = tree;
	if (!rc_encode_is_nested(tree)) {
		return 0;
	}
	if (rc_router_parent_xpath(yang_path, parent, sizeof(parent)) != 0) {
		return -1;
	}
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return -1;
	}
	ret = rc_encode_re_root(ctx, parent, tree, graft_out);
	rc_store_release_context(r->store);
	if (ret != 0) {
		*graft_out = tree;
	}
	return ret;
}

/* Stage insert/point (§4.8.5/§4.8.6 + EID 6277), run the anchor sonde,
 * then re-root a nested body. On success *tree_out holds the tree to
 * apply (possibly a fresh parent chain); on failure *tree_out is the
 * untouched body (caller frees) and the error is posed. Returns 0 / -1. */
static int
rc_router_edit_stage_and_reroot(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, void **tree_out, const char *insert,
	const char *point, int put_create)
{
	char staged_anchor[RC_HTTP_PATH_MAX];
	int anchored = 0;
	int staged_first = 0;
	void *tree = *tree_out;

	if (rc_router_edit_stage_insert(r, req, resp, session, yang_path,
		    tree, insert, point, put_create, staged_anchor,
		    sizeof(staged_anchor), &anchored,
		    &staged_first) != 0) {
		return -1;
	}
	if (anchored && (rc_router_edit_insert_sonde(r, req, resp, session,
		    yang_path, insert, staged_first, point,
		    staged_anchor) != 0)) {
		return -1;
	}
	if (rc_router_edit_reroot(r, yang_path, tree, tree_out) != 0) {
		rc_router_error(r, req, resp, 500, NULL, 0);
		*tree_out = tree;
		return -1;
	}
	return 0;
}

/* §3.4.1 — running locked by another client: refuse the edit (409
 * lock-denied). Module-level locks surface as SR_ERR_LOCKED from
 * sr_apply_changes (mapped 409 lock-denied by rc_router_edit_status).
 * Returns 0 to continue, -1 after answering and ending the flux. */
static int
rc_router_edit_refuse_locked(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_identity_t *id,
	rc_store_session_t *session)
{
	if (rc_store_running_locked(r->store) != 1) {
		return 0;
	}
	rc_router_error(r, req, resp, 409, "lock-denied", 0);
	rc_router_flux_end(id, session);
	return -1;
}

/* Prepare the edit tree (non-DELETE) and stage + reroot it. On failure the
 * error response is already posed and the tree freed; returns 1 only when
 * the edit is ready for rc_router_edit_apply(). */
static int
rc_router_edit_prepare_and_stage(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_store_session_t *session,
	const char *yang_path, const char *raw_path, const char *insert,
	const char *point, int is_delete, rc_encode_format_t *fmt, void **tree,
	const char **defop, char *segment, size_t segment_cap, char *location,
	size_t location_cap, const char **location_out, int *put_create)
{
	if (!is_delete &&
	        (rc_router_edit_prepare_tree(r, req, resp, fmt, tree,
			    defop) != 0)) {
		return 0;
	}
	if (is_delete) {
		*defop = NULL; /* pas d'arbre — sr_delete_item */
		return 1;
	}
	if (rc_router_edit_preflight(r, req, resp, session, yang_path,
		    raw_path, *tree, segment, segment_cap, location,
		    location_cap, location_out, put_create) != 0) {
		/* Preflight failure: the caller returns without
		 * applying, so the tree must be freed here. */
		rc_encode_tree_free(*tree);
		*tree = NULL;
		return 0;
	}
	if (rc_router_edit_stage_and_reroot(r, req, resp, session, yang_path,
		    tree, insert, point, *put_create) != 0) {
		rc_encode_tree_free(*tree);
		*tree = NULL;
		return 0;
	}
	return 1;
}

static void
rc_router_edit_flux(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp,
	const char *raw_path, const char *yang_path, rc_store_ds_t ds,
	int is_delete, const char *insert, const char *point)
{
	rc_identity_t id;
	rc_store_session_t *session = NULL;
	rc_encode_format_t fmt = RC_ENCODE_JSON;
	void *tree = NULL;
	const char *defop;
	int ret;
	int put_create = 0;
	/* POST — référence relative de la ressource créée (Location §4.4.1) */
	char segment[RC_HTTP_PATH_MAX] = "";
	char location[3 * RC_HTTP_PATH_MAX] = "";
	const char *location_out = NULL;

	memset(&id, 0, sizeof(id));
	if (rc_router_flux_begin(r, req, ds, &id, &session, resp) != 0) {
		return;
	}
	if (rc_router_edit_refuse_locked(r, req, resp, &id, session) != 0) {
		return;
	}
	/* §13.2.2 — préconditions AVANT toute application (§13.1.1/§13.1.4 :
	   MUST NOT perform si false). ETag = tag courant du datastore (avant
	   changement). */
	if (rc_router_edit_preconditions(r, req, resp) != 0) {
		rc_router_flux_end(&id, session);
		return;
	}
	if (!rc_router_edit_prepare_and_stage(r, req, resp, session,
		    yang_path, raw_path, insert, point, is_delete, &fmt, &tree,
		    &defop, segment, sizeof(segment), location,
		    sizeof(location), &location_out, &put_create)) {
		rc_router_flux_end(&id, session);
		return;
	}
	ret = rc_router_edit_apply(r, req, resp, session, yang_path, tree,
		    defop, is_delete);
	if (tree) {
		rc_encode_tree_free(tree);
	}
	if (ret != 0) {
		rc_router_flux_end(&id, session);
		return;
	}
	rc_router_edit_pose_success(r, req, resp, location_out, put_create);
	rc_router_flux_end(&id, session);
}

/* POST sur /ds/ietf-datastores:operational — actions YANG uniquement (RFC
    8527).
 * Fills resp and returns nothing. */
static void
rc_router_rpc_fail(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp,
	rc_identity_t *id, rc_store_session_t *session, int status,
	const char *tag)
{
	rc_router_error(r, req, resp, status, tag, 0);
	rc_router_flux_end(id, session);
}

/* Sélection de sortie du flux RPC (§5.2) : retourne 0 en succès (out_fmt posé),
 * non-zéro sinon — le caller pose l'erreur. Sans Accept : format d'input
 * (SHOULD consigné — pas de préférence serveur quand un input existe). */
static int
rc_router_rpc_select_output(const rc_http_request_t *req,
	rc_encode_format_t input_fmt, rc_encode_format_t *out_fmt)
{
	const char *accept = rc_router_find_header(req, "accept");

	*out_fmt = input_fmt;
	if (!accept || (accept[0] == '\0')) {
		return 0;
	}
	return rc_encode_select_output(accept, out_fmt);
}

/* Print the RPC output and pose 200 (corps) ou 204 (vide). Libère data + ctx.
 * Retourne 0 en succès, -1 sinon — l'appelant pose l'erreur. */
static int
rc_router_rpc_pose(rc_router_t *r, rc_http_response_t *resp,
	rc_store_data_t *data, rc_encode_format_t fmt)
{
	const void *ctx;
	const void *out_tree;
	char *out = NULL;
	size_t out_len;

	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		rc_store_data_free(data);
		return -1;
	}
	if (!data) {
		/* No output tree: the operation has no output section
		 * (or an empty one) -- 204 with no body (RFC 8040 SS3.6.2). */
		rc_store_release_context(r->store);
		resp->status = 204;
		return 0;
	}
	out_tree = rc_store_data_tree(data);
	if (!out_tree || (rc_encode_print(out_tree, fmt, 0, &out) != 0)) {
		rc_store_data_free(data);
		rc_store_release_context(r->store);
		return -1;
	}
	rc_store_data_free(data);
	rc_store_release_context(r->store);
	out_len = strlen(out);
	if (out_len == 0) {
		free(out);
		resp->status = 204;
		return 0;
	}
	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	rc_router_pose_etag(resp, ( const unsigned char * )out, out_len);
	resp->body = ( unsigned char * )out;
	resp->body_len = out_len;
	return 0;
}

/* Parse the invocation body anchored at @p op_xpath. No body
 * (RFC 8040 SS3.6.1: the operation has no input section) -> empty
 * operation node. Returns 0 on success, 404 (unknown operation),
 * 415 (bad Content-Type), 400 (parse failure) or 500. */
static int
rc_router_operation_prepare(rc_router_t *r, const rc_http_request_t *req,
	const char *op_xpath, rc_encode_format_t *fmt_out, void **tree_out)
{
	rc_encode_format_t fmt;
	const void *ctx;
	int prep;

	if (req->body_len == 0) {
		*fmt_out = RC_ENCODE_JSON;
		ctx = rc_store_acquire_context(r->store);
		if (!ctx) {
			return 500;
		}
		prep = rc_encode_new_operation(ctx, op_xpath, tree_out);
		rc_store_release_context(r->store);
		return (prep == 1) ? 404 : (prep == 0) ? 0 : 500;
	}
	if (rc_encode_select_input(rc_router_find_header(req,
		    "content-type"), &fmt) != 0) {
		return 415;
	}
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return 500;
	}
	prep = rc_encode_parse_operation(ctx, ( const char * )req->body,
		    req->body_len, fmt, op_xpath, tree_out);
	rc_store_release_context(r->store);
	if (prep == 1) {
		return 404;
	}
	if (prep != 0) {
		return 400;
	}
	*fmt_out = fmt;
	return 0;
}

/* Status for a failed rc_nacm_check_operation pre-check: only
 * SR_ERR_UNAUTHORIZED (11) is an access denial (§3.4.4); any other
 * check error is internal, not a 403. */
static int
rc_router_rpc_precheck_status(int ret)
{
	return (ret == 11) ? 403 : 500;
}

/* Operation invocation (RFC 8040 SS3.6): the URI -- not the body --
 * names the RPC/action, so the invocation is anchored at @p op_xpath
 * ("/module:rpc" for /operations, the converted data path for
 * /data/<...>/<action> and /ds/...:operational/<...>/<action>).
 * Fills resp and returns nothing. */
static void
rc_router_operation_flux(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *query, const char *op_xpath)
{
	rc_identity_t id;
	rc_store_session_t *session = NULL;
	rc_encode_format_t fmt = RC_ENCODE_JSON;
	rc_encode_format_t out_fmt = RC_ENCODE_JSON;
	void *tree = NULL;
	rc_store_data_t *data = NULL;
	int prep;
	int ret;

	if (query[0] != '\0') {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return;
	}
	memset(&id, 0, sizeof(id));
	if (rc_router_flux_begin(r, req, RC_DS_OPERATIONAL, &id, &session,
		    resp) != 0) {
		return;
	}
	prep = rc_router_operation_prepare(r, req, op_xpath, &fmt, &tree);
	if (prep != 0) {
		const char *tag = (prep == 404) ? "unknown-element" :
		        "invalid-value";

		rc_router_rpc_fail(r, req, resp, &id, session, prep, tag);
		return;
	}
	/* Selection de sortie (SS5.2) -- voir helper. Echec -> 406. */
	if (rc_router_rpc_select_output(req, fmt, &out_fmt) != 0) {
		rc_encode_tree_free(tree);
		rc_router_rpc_fail(r, req, resp, &id, session, 406,
			"invalid-value");
		return;
	}
	ret = rc_nacm_check_operation(session, tree);
	if (ret != 0) {
		int status = rc_router_rpc_precheck_status(ret);

		rc_encode_tree_free(tree);
		rc_router_rpc_fail(r, req, resp, &id, session, status,
			(status == 403) ? "access-denied" : NULL);
		return;
	}
	ret = rc_store_rpc(session, tree, &data);
	rc_encode_tree_free(tree);
	if (ret != 0) {
		const char *tag = NULL;
		int status = rc_router_edit_status(ret, &tag);

		rc_router_rpc_fail(r, req, resp, &id, session, status, tag);
		return;
	}
	if (rc_router_rpc_pose(r, resp, data, out_fmt) != 0) {
		rc_router_rpc_fail(r, req, resp, &id, session, 500, NULL);
		return;
	}
	rc_router_flux_end(&id, session);
}

/* DATA-flux query handling: insert/point (§4.8.5/§4.8.6) is POST/PUT
 * only — a query on PATCH/DELETE is invalid. Fills @p insert and
 * @p point (empty when no query). Returns 0 / -1 (error posed). */
static int
rc_router_mutation_data_query(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *query, char *insert,
	size_t insert_cap, char *point, size_t point_cap)
{
	if (rc_router_edit_query_allowed(req->method, query, insert, insert_cap,
		    point, point_cap) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	return 0;
}

/* Match "{root}/operations/<segment>" -- exactly one segment, no
 * further '/'. Fills @p seg with the raw (still percent-encoded)
 * segment. Returns 1 on a shape match, 0 otherwise. */
static int
rc_router_match_operations_uri(rc_router_t *r, const char *path,
	char *seg, size_t seg_cap)
{
	size_t root_len = strlen(r->root);
	const char *rem;
	size_t len;

	if (strncmp(path, r->root, root_len) != 0) {
		return 0;
	}
	rem = path + root_len;
	if (strncmp(rem, "/operations/", 12) != 0) {
		return 0;
	}
	rem += 12;
	len = strlen(rem);
	if ((len == 0) || (len >= seg_cap) || (strchr(rem, '/') != NULL)) {
		return 0;
	}
	memcpy(seg, rem, len + 1);
	return 1;
}

/* Handle a POST on {root}/operations/<rpc>. Returns 1 when the URI
 * has the shape (answer posed, success or 404), 0 otherwise. */
static int
rc_router_try_operations_uri(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *path, const char *query,
	char *xpath, size_t xpath_cap)
{
	char seg[RC_HTTP_PATH_MAX];
	char seg_uri[RC_HTTP_PATH_MAX + 2];

	if (rc_router_match_operations_uri(r, path, seg, sizeof(seg)) == 0) {
		return 0;
	}
	snprintf(seg_uri, sizeof(seg_uri), "/%s", seg);
	if (rc_store_uri_to_xpath(r->store, seg_uri, xpath, xpath_cap) != 0) {
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return 1;
	}
	if (rc_store_xpath_is_operation(r->store, xpath) != 1) {
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return 1;
	}
	rc_router_operation_flux(r, req, resp, query, xpath);
	return 1;
}

/* Handle a POST whose converted target is an action (RFC 8040
 * SS3.6 / RFC 8527 SS3.2). Returns 1 when @p xpath names an
 * operation (answer posed, success or 405), 0 when it names data. */
static int
rc_router_try_action(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *query, rc_flux_t flux,
	const char *xpath)
{
	if (rc_store_xpath_is_operation(r->store, xpath) != 1) {
		return 0;
	}
	if ((strcmp(req->method, "POST") != 0) ||
	        ((flux != RC_FLUX_DATA) &&
	        (flux != RC_FLUX_DS_OPERATIONAL))) {
		rc_router_error(r, req, resp, 405,
			"operation-not-supported", 0);
		return 1;
	}
	rc_router_operation_flux(r, req, resp, query, xpath);
	return 1;
}

/* Resolve the write datastore for a data edit, or pose 405 for
 * read-only fluxes (operational — RFC 8527 §3.1/§3.2; factory-default
 * — RFC 8808 §3). Returns 0 with *ds set, 1 when the answer was posed. */
static int
rc_router_mutation_write_ds(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, rc_flux_t flux, rc_store_ds_t *ds)
{
	if (flux == RC_FLUX_DS_OPERATIONAL) {
		rc_router_error(r, req, resp, 405, "operation-not-supported",
			0);
		return 1;
	}
	if (rc_router_flux_write_ds(flux, ds) != 0) {
		rc_router_error(r, req, resp, 405, "operation-not-supported",
			0);
		return 1;
	}
	return 0;
}

static int rc_router_is_stream_path(rc_router_t *r, const char *path);

/* Authenticate before URI-shape, schema and datastore judgements
 * (same oracle rule as the read flux), split the path and reject
 * stream paths. Returns 0 when the mutation flux may proceed. */
/* Resolve the data path to (flux, xpath) for a mutation, posing
 * 404 for unknown/read-only fluxes and 400 for a bad URI. */
static int
rc_router_mutation_resolve(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *path, char *yang_path,
	size_t yang_cap, char *xpath, size_t xpath_cap, rc_flux_t *flux_out)
{
	rc_flux_t flux;

	if (rc_router_ds_path(r, path, &flux, yang_path, yang_cap) != 0) {
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return -1;
	}
	if ((flux == RC_FLUX_DS_INTENDED) || (flux == RC_FLUX_OTHER)) {
		rc_router_error(r, req, resp, 404, "unknown-element", 0);
		return -1;
	}
	/* URI -> XPath : meme politique que la lecture -- la conversion
	 * possede le decodage, la validation ABNF et la construction des
	 * predicats. Echec -> 400 invalid-value. */
	if (rc_store_uri_to_xpath(r->store, yang_path, xpath, xpath_cap) !=
	        0) {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	*flux_out = flux;
	return 0;
}

static int
rc_router_mutation_precheck(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, char *path, size_t path_cap,
	char *query, size_t query_cap)
{
	rc_identity_t gate_id;

	memset(&gate_id, 0, sizeof(gate_id));
	if (rc_router_auth_only(r, req, &gate_id, resp) != 0) {
		return -1;
	}
	rc_identity_free(&gate_id);
	rc_router_split_path(req->path, path, path_cap, query, query_cap);
	if (rc_router_is_stream_path(r, path)) {
		rc_router_error(r, req, resp, 405, "operation-not-supported",
			0);
		return -1;
	}
	return 0;
}

/* Mutation dispatch — édition (datastore writable) ou RPC (operational,
 * POST uniquement). */
static void
rc_router_mutation(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int is_delete)
{
	char path[RC_HTTP_PATH_MAX];
	char query[256];
	char yang_path[RC_HTTP_PATH_MAX];
	char xpath[2 * RC_HTTP_PATH_MAX];
	char insert[16];
	char point[2048];
	rc_flux_t flux;
	rc_store_ds_t ds;

	if (rc_router_mutation_precheck(r, req, resp, path,
		    sizeof(path), query, sizeof(query)) != 0) {
		return;
	}
	if ((strcmp(req->method, "POST") == 0) &&
	        (rc_router_try_operations_uri(r, req, resp, path, query,
			    xpath, sizeof(xpath)) != 0)) {
		return;
	}
	if (rc_router_mutation_resolve(r, req, resp, path, yang_path,
		    sizeof(yang_path), xpath, sizeof(xpath), &flux) != 0) {
		return;
	}
	if (rc_router_try_action(r, req, resp, query, flux, xpath) != 0) {
		return;
	}
	if (rc_router_mutation_write_ds(r, req, resp, flux, &ds) != 0) {
		return;
	}
	if (rc_router_mutation_data_query(r, req, resp, query, insert,
		    sizeof(insert), point, sizeof(point)) != 0) {
		return;
	}
	rc_router_edit_flux(r, req, resp, path, xpath, ds, is_delete,
		insert, point);
}

/* §4.8.2/§4.8.3 — parse the API / operations query: only `fields=<expr>`
 * and `depth=<n|unbounded>` segments, each at most once, in any order.
 * Fills *fields (NUL-terminated, cap 512; empty if absent) and *depth_out
 * (-1 = unlimited/absent). Returns 0 on success, -1 otherwise (router →
 * 400 invalid-value). */
static int
rc_router_api_parse_fields_seg(const char *key, const char *val,
	int *fields_seen, char *fields, size_t cap)
{
	if ((strlen(key) != 6) || (strcmp(key, "fields") != 0) ||
	        *fields_seen || (strlen(val) >= cap)) {
		return -1;
	}
	snprintf(fields, cap, "%s", val);
	*fields_seen = 1;
	return 0;
}

static int
rc_router_api_parse_depth_seg(const char *key, const char *val,
	int *depth_seen, int *depth_out)
{
	if ((strlen(key) != 5) || (strcmp(key, "depth") != 0) || *depth_seen ||
	        (rc_router_parse_depth(val, depth_out) != 0)) {
		return -1;
	}
	*depth_seen = 1;
	return 0;
}

/* Handle one `key=value` segment (split in place at '='). */
static int
rc_router_api_parse_segment(char *seg, int *fields_seen, char *fields,
	size_t cap, int *depth_seen, int *depth_out)
{
	char *eq = strchr(seg, '=');

	if (!eq || (eq == seg) || (eq[1] == '\0')) {
		return -1;   /* bare key, empty key or empty value */
	}
	*eq = '\0';
	if (rc_router_api_parse_fields_seg(seg, eq + 1, fields_seen, fields,
		    cap) == 0) {
		return 0;
	}
	return rc_router_api_parse_depth_seg(seg, eq + 1, depth_seen,
		    depth_out);
}

int
rc_router_api_parse_query(const char *query, char *fields, size_t cap,
	int *depth_out)
{
	char buf[512];
	char *save, *seg;
	int fields_seen = 0, depth_seen = 0;

	*depth_out = -1;
	fields[0] = '\0';
	if (!query || (query[0] == '\0')) {
		return 0;
	}
	if (strlen(query) >= sizeof(buf)) {
		return -1;
	}
	memcpy(buf, query, strlen(query) + 1);
	save = buf;
	for ( ;; ) {
		seg = save;
		save = strchr(seg, '&');
		if (save) {
			*save++ = '\0';
		}
		if (rc_router_api_parse_segment(seg, &fields_seen, fields, cap,
			    &depth_seen, depth_out) != 0) {
			return -1;
		}
		if (!save) {
			break;
		}
	}
	return 0;
}

/* Apply §4.8.2 depth then §4.8.3 fields to a synthetic tree. Sets
 * *print_tree to src, *depth_tree or *pruned (caller frees both when
 * non-NULL). Returns 0 on success, 1 on fields grammar failure (→ 400),
 * 2 on tree failure (→ 500). */
static int
rc_router_apply_query_prunes(const void *src, int depth, const char *fields,
	const void **print_tree, void **depth_tree, void **pruned)
{
	const void *base = src;
	int ret;

	*depth_tree = NULL;
	*pruned = NULL;
	*print_tree = src;
	if (depth > 0) {
		ret = rc_encode_prune_depth(src, depth, depth_tree);
		if (ret != 0) {
			return 2;
		}
		base = *depth_tree;
	}
	if (fields[0] != '\0') {
		ret = rc_encode_prune_fields(base, fields, pruned);
		if (ret == -1) {
			return 1;
		}
		if (ret != 0) {
			return 2;
		}
		*print_tree = *pruned;
	} else {
		*print_tree = base;
	}
	return 0;
}

/* Acquire ctx, build the conceptual API tree, optionally prune it, print it.
 * Fills *out (caller frees). Returns 0 success, 1 grammaire (→ 400), 2 build
 * (→ 500). */
static int
rc_router_api_build(rc_router_t *r, const char *fields, int depth,
	rc_encode_format_t fmt, char **out)
{
	const void *ctx;
	void *tree = NULL;
	void *depth_tree = NULL;
	void *pruned = NULL;
	const void *print_tree;
	int ret;

	*out = NULL;
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		return 2;
	}
	if (rc_encode_api_resource_tree(ctx, NULL, &tree) != 0) {
		rc_store_release_context(r->store);
		return 2;
	}
	rc_store_release_context(r->store);
	ret = rc_router_apply_query_prunes(tree, depth, fields, &print_tree,
		    &depth_tree, &pruned);
	if (ret != 0) {
		rc_encode_tree_free(depth_tree);
		rc_encode_tree_free(pruned);
		rc_encode_tree_free(tree);
		return ret;
	}
	if (rc_encode_print_api(print_tree, fmt, out) != 0) {
		rc_encode_tree_free(depth_tree);
		rc_encode_tree_free(pruned);
		rc_encode_tree_free(tree);
		return 2;
	}
	rc_encode_tree_free(depth_tree);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(tree);
	return 0;
}

/* Build + print the operations tree. Fills @p out (caller frees).
 * Returns 0 success, 1 grammar (→ 400), 2 build (→ 500). */
static int
rc_router_operations_build(rc_router_t *r, const char *fields, int depth,
	rc_encode_format_t fmt, char **out)
{
	const void *ctx;
	void *tree = NULL;
	void *depth_tree = NULL;
	void *pruned = NULL;
	const void *print_tree;
	int ret;

	*out = NULL;
	ctx = rc_store_acquire_context(r->store);
	if (!ctx || (rc_encode_operations_tree(ctx, &tree) != 0)) {
		if (ctx) {
			rc_store_release_context(r->store);
		}
		return 2;
	}
	rc_store_release_context(r->store);
	ret = rc_router_apply_query_prunes(tree, depth, fields, &print_tree,
		    &depth_tree, &pruned);
	if (ret != 0) {
		rc_encode_tree_free(depth_tree);
		rc_encode_tree_free(pruned);
		rc_encode_tree_free(tree);
		return ret;
	}
	if (rc_encode_print_api(print_tree, fmt, out) != 0) {
		rc_encode_tree_free(depth_tree);
		rc_encode_tree_free(pruned);
		rc_encode_tree_free(tree);
		return 2;
	}
	rc_encode_tree_free(depth_tree);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(tree);
	return 0;
}

/* §3.3.2 — {+restconf}/operations listing. JWT required, like the
 * API resource. depth + fields allowed (§4.8.2/§4.8.3); other
 * parameters -> 400. */
static void
rc_router_operations_resource(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int is_head)
{
	rc_identity_t id;
	char path[RC_HTTP_PATH_MAX];
	char query[256];
	char fields[512];
	int depth;
	rc_encode_format_t fmt;
	char *out = NULL;
	size_t out_len;
	int ret;

	if (rc_router_auth_only(r, req, &id, resp) != 0) {
		return;
	}
	rc_identity_free(&id);
	rc_router_split_path(req->path, path, sizeof(path), query,
		sizeof(query));
	if (rc_router_api_parse_query(query, fields, sizeof(fields),
		    &depth) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if ((fields[0] != '\0') &&
	        (rc_encode_fields_validate(fields) != 0)) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if (rc_encode_select_output(rc_router_find_header(req, "accept"),
		    &fmt) != 0) {
		rc_router_error(r, req, resp, 406, "invalid-value", is_head);
		return;
	}
	ret = rc_router_operations_build(r, fields, depth, fmt, &out);
	if (ret == 1) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if (ret != 0) {
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	out_len = strlen(out);
	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	rc_router_pose_etag(resp, ( const unsigned char * )out, out_len);
	if (is_head) {
		char cl[24];

		snprintf(cl, sizeof(cl), "%zu", out_len);
		( void )rc_router_add_header(resp, "content-length", cl);
		free(out);
	} else {
		resp->body = ( unsigned char * )out;
		resp->body_len = out_len;
	}
}

/* §3.3 — conceptual API resource: data + operations + yang-library-version.
 * JWT required (propriétaire, 2026-12-27) — answered after auth, like any
 * protected resource. §4.8.2/§4.8.3 allow depth and fields on it;
 * any other parameter → 400 invalid-value. */
static void
rc_router_api_resource(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int is_head)
{
	rc_identity_t id;
	char path[RC_HTTP_PATH_MAX];
	char query[256];
	char fields[512];
	int depth;
	rc_encode_format_t fmt;
	char *out = NULL;
	size_t out_len;
	int ret;

	if (rc_router_auth_only(r, req, &id, resp) != 0) {
		return;
	}
	rc_identity_free(&id); /* static metadata — identity not needed */
	rc_router_split_path(req->path, path, sizeof(path), query,
		sizeof(query));
	if (rc_router_api_parse_query(query, fields, sizeof(fields),
		    &depth) != 0) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if ((fields[0] != '\0') && (rc_encode_fields_validate(fields) != 0)) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if (rc_encode_select_output(rc_router_find_header(req, "accept"),
		    &fmt) != 0) {
		rc_router_error(r, req, resp, 406, "invalid-value", is_head);
		return;
	}
	ret = rc_router_api_build(r, fields, depth, fmt, &out);
	if (ret == 1) {
		rc_router_error(r, req, resp, 400, "invalid-value", is_head);
		return;
	}
	if (ret != 0) {
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	out_len = strlen(out);

	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	rc_router_pose_etag(resp, ( const unsigned char * )out, out_len);
	if (is_head) {
		char cl[24];

		snprintf(cl, sizeof(cl), "%zu", out_len);
		( void )rc_router_add_header(resp, "content-length", cl);
		free(out);
	} else {
		resp->body = ( unsigned char * )out;
		resp->body_len = out_len;
	}
}

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

/* §6.2/§9.2 — GET/HEAD {root}/data/restconf-state/streams: the stream
 * list (NETCONF only). Same JSON/XML selection as other reads. */
static void
rc_router_streams_resource(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, int is_head)
{
	rc_identity_t id;
	const void *ctx;
	void *tree = NULL;
	char *out = NULL;
	size_t out_len;
	rc_encode_format_t fmt;
	char location[RC_HTTP_PATH_MAX];

	if (rc_router_auth_only(r, req, &id, resp) != 0) {
		return;
	}
	rc_identity_free(&id); /* static metadata — identity not needed */
	if (rc_encode_select_output(rc_router_find_header(req, "accept"),
		    &fmt) != 0) {
		rc_router_error(r, req, resp, 406, "invalid-value", is_head);
		return;
	}
	ctx = rc_store_acquire_context(r->store);
	if (!ctx) {
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	rc_router_stream_location(r, location, sizeof(location));
	if (rc_encode_streams_tree(ctx, location, &tree) != 0) {
		rc_store_release_context(r->store);
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	rc_store_release_context(r->store);
	if (rc_encode_print(tree, fmt, 0, &out) != 0) {
		rc_encode_tree_free(tree);
		rc_router_error(r, req, resp, 500, NULL, is_head);
		return;
	}
	rc_encode_tree_free(tree);
	out_len = strlen(out);
	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		rc_encode_media_type(fmt));
	if (is_head) {
		char cl[24];

		snprintf(cl, sizeof(cl), "%zu", out_len);
		( void )rc_router_add_header(resp, "content-length", cl);
		free(out);
	} else {
		resp->body = ( unsigned char * )out;
		resp->body_len = out_len;
	}
}

/* Query + Accept gate for the NETCONF stream: no query parameters
 * yet (start-time / stop-time / filter belong to the replay step);
 * XML only when Accept is present. Returns 0 when usable, -1 with
 * resp already set (400/406). */
static int
rc_router_sse_validate(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	char query[256];
	char path[1];
	const char *accept = rc_router_find_header(req, "accept");
	rc_encode_format_t fmt;

	rc_router_split_path(req->path, path, sizeof(path), query,
		sizeof(query));
	if (query[0] != '\0') {
		rc_router_error(r, req, resp, 400, "invalid-value", 0);
		return -1;
	}
	if (accept &&
	        ((rc_encode_select_output(accept, &fmt) != 0) ||
	        (fmt != RC_ENCODE_XML))) {
		rc_router_error(r, req, resp, 406, "invalid-value", 0);
		return -1;
	}
	return 0;
}

/* §6.3.1/§6.4 — GET {root}/data/restconf-state/streams/NETCONF: open
 * the SSE stream. XML only; no query parameters yet (start-time /
 * stop-time / filter belong to the replay step). The http layer
 * drives the provider; each subscriber gets a dedicated NACM
 * session bound to its JWT sub, and every fanout event is filtered
 * for that subscriber before queueing (RFC 8341 §3.4.5). */
static void
rc_router_sse_open(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	rc_identity_t id;
	rc_sse_sub_t *sub;
	rc_http_stream_t *provider;

	if (rc_router_auth_only(r, req, &id, resp) != 0) {
		return;
	}
	if (strcmp(req->method, "HEAD") == 0) {
		rc_router_error(r, req, resp, 405, "operation-not-supported",
			1);
		rc_identity_free(&id);
		return;
	}
	if (rc_router_sse_validate(r, req, resp) != 0) {
		rc_identity_free(&id);
		return;
	}
	/* Keep the identity until the subscriber's NACM session is bound
	 * to its sub — per-event filtering needs the user. */
	sub = rc_router_sse_sub_alloc(r, id.sub);
	rc_identity_free(&id);
	if (!sub) {
		rc_router_error(r, req, resp, 503, "operation-failed", 0);
		return;
	}
	provider = malloc(sizeof(*provider));
	if (!provider) {
		size_t i;

		for (i = 0; i < RC_SSE_MAX_SUBS; i++) {
			if (r->sse_subs[i] == sub) {
				r->sse_subs[i] = NULL;
			}
		}
		rc_router_sse_sub_free(sub);
		rc_router_error(r, req, resp, 500, NULL, 0);
		return;
	}
	provider->user = sub;
	provider->next = rc_router_sse_next;
	provider->on_close = rc_router_sse_on_close;
	resp->status = 200;
	( void )rc_router_add_header(resp, "content-type",
		"text/event-stream");
	( void )rc_router_add_header(resp, "cache-control", "no-cache");
	resp->stream = provider;
}

/* GET/HEAD : discovery racine ou flux lecture. */
static void
rc_router_get_dispatch(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *path)
{
	int is_head = strcmp(req->method, "HEAD") == 0;

	if (strcmp(path, r->root) == 0) {
		rc_router_api_resource(r, req, resp, is_head);
	} else if ((strncmp(path, r->root, strlen(r->root)) == 0) &&
	        (strcmp(path + strlen(r->root), "/operations") == 0)) {
		rc_router_operations_resource(r, req, resp, is_head);
	} else if ((strncmp(path, r->root, strlen(r->root)) == 0) &&
	        (strcmp(path + strlen(r->root),
			    "/data/restconf-state/streams") == 0)) {
		rc_router_streams_resource(r, req, resp, is_head);
	} else if ((strncmp(path, r->root, strlen(r->root)) == 0) &&
	        (strcmp(path + strlen(r->root),
			    "/data/restconf-state/streams/NETCONF") == 0)) {
		rc_router_sse_open(r, req, resp);
	} else {
		rc_router_flux_get(r, req, resp, is_head);
	}
}

static int
rc_router_is_stream_path(rc_router_t *r, const char *path)
{
	const char *tail;

	if (strncmp(path, r->root, strlen(r->root)) != 0) {
		return 0;
	}
	tail = path + strlen(r->root);
	return (strcmp(tail, "/data/restconf-state/streams") == 0) ||
	       (strcmp(tail, "/data/restconf-state/streams/NETCONF") == 0);
}

/* Mutation methods (POST/PUT/PATCH/DELETE) — else uniforme 501. */
static void
rc_router_mutation_dispatch(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	if ((strcmp(req->method, "POST") == 0) || (strcmp(req->method,
		    "PUT") == 0) ||
	        (strcmp(req->method, "PATCH") == 0) || (strcmp(req->method,
			    "DELETE") == 0)) {
		rc_router_mutation(r, req, resp,
			strcmp(req->method, "DELETE") == 0);
		return;
	}
	rc_router_error(r, req, resp, 501, NULL, 0);  /* uniforme — autres
	                                                 méthodes */
}

/* Dispatch par méthode — chaque branche pose son statut. */
static void
rc_router_route(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp, const char *path)
{
	if ((strcmp(req->method, "GET") == 0) && (strcmp(path,
		    "/.well-known/host-meta") == 0)) {
		rc_router_host_meta(r, resp);
		return;
	}
	if (strcmp(req->method, "OPTIONS") == 0) {
		rc_router_options(resp);
		return;
	}
	if ((strcmp(req->method, "GET") == 0) || (strcmp(req->method,
		    "HEAD") == 0)) {
		rc_router_get_dispatch(r, req, resp, path);
		return;
	}
	rc_router_mutation_dispatch(r, req, resp);
}

int
rc_router_handle(rc_router_t *r, const rc_http_request_t *req,
	rc_http_response_t *resp)
{
	char path[RC_HTTP_PATH_MAX];

	if (!r || !req || !resp) {
		return -1;
	}

	memset(resp, 0, sizeof(*resp));
	/* Drain external RUNNING changes before serving: ETags and
	 * Last-Modified must be current for preconditions (§3.4.1). The
	 * worker thread enqueues DONE events into a lock-free ring; this
	 * is the only place the ring is drained, in the main loop. */
	if (r->change_sub) {
		int ret = rc_store_process_change_events(r->change_sub);

		if (ret != 0) {
			fprintf(stderr,
				"restconf: change drain failed (ret=%d) — "
				"ETags may lag until the next drain\n", ret);
		}
	}
	/* Drain NACM config changes before serving: checks below must
	 * see fresh rules. No-thread subscription — fed here only, in
	 * the main loop, like the change subscription above. A failed
	 * drain is logged (rules stay as last applied); it does not
	 * fail the request, but it must never be silent. */
	if (r->nacm_sub) {
		int ret = rc_nacm_process_events(r->nacm_sub);

		if (ret != 0) {
			fprintf(stderr,
				"restconf: NACM drain failed (ret=%d) — "
				"checks use last-applied rules\n", ret);
		}
	}
	rc_router_split_path(req->path, path, sizeof(path), NULL, 0);
	rc_router_route(r, req, resp, path);
	rc_router_finish(r, req, resp);
	return 0;
}
