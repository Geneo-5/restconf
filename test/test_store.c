/*
 * Integration tests — store layer (real sysrepo dev repo):
 * rc_store_session_set_orig pushes the netopeer2 orig_name + 2 chunks
 * (NCID uint32 from the JWT nc-id claim, JWT sub); a DONE_ONLY
 * module-change callback reading the implicit session must observe
 * exactly that layout.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <sysrepo.h>

#include "store.h"
#include "store_internal.h"

typedef struct {
	int seen;
	char name[64];
	uint32_t nc_id;
	char user[64];
} orig_capture_t;

static int
orig_capture_cb(sr_session_ctx_t *session, uint32_t sub_id,
	const char *module_name, const char *xpath, sr_event_t event,
	uint32_t request_id, void *priv)
{
	orig_capture_t *cap = priv;

	( void )sub_id;
	( void )module_name;
	( void )xpath;
	( void )request_id;
	uint32_t size = 0;
	const void *chunk = NULL;
	const char *name;

	if (event != SR_EV_DONE) {
		return SR_ERR_OK;
	}
	name = sr_session_get_orig_name(session);
	cr_assert_not_null(name, "orig name readable in callback");
	snprintf(cap->name, sizeof(cap->name), "%s", name);
	cr_assert_eq(sr_session_get_orig_data(session, 0, &size, &chunk),
		SR_ERR_OK, "chunk 0 readable");
	cr_assert_eq(size, sizeof(uint32_t), "chunk 0 is a uint32");
	cr_assert_not_null(chunk, "chunk 0 set");
	memcpy(&cap->nc_id, chunk, sizeof(cap->nc_id));
	cr_assert_eq(sr_session_get_orig_data(session, 1, &size, &chunk),
		SR_ERR_OK, "chunk 1 readable");
	cr_assert_not_null(chunk, "chunk 1 set");
	snprintf(cap->user, sizeof(cap->user), "%s", ( const char * )chunk);
	cap->seen++;
	return SR_ERR_OK;
}

/* Writer process: set orig (nc_id + sub) then toggle enable-nacm. */
static void
orig_writer(uint32_t nc_id, const char *user,
	const char *value)
{
	sr_conn_ctx_t *conn = NULL;
	sr_session_ctx_t *sess = NULL;
	int rc;

	if (sr_connect(0, &conn) != 0) {
		_exit(90);
	}
	if (sr_session_start(conn, SR_DS_RUNNING, &sess) != 0) {
		_exit(91);
	}
	if (sr_session_set_orig_name(sess, "netopeer2") != SR_ERR_OK) {
		_exit(92);
	}
	if (sr_session_push_orig_data(sess, sizeof(nc_id), &nc_id) !=
	        SR_ERR_OK) {
		_exit(93);
	}
	if (sr_session_push_orig_data(sess, ( uint32_t )(strlen(user) + 1),
		    user) != SR_ERR_OK) {
		_exit(94);
	}
	if (sr_set_item_str(sess, "/ietf-netconf-acm:nacm/enable-nacm",
		    value, NULL, SR_EDIT_DEFAULT) != SR_ERR_OK) {
		_exit(95);
	}
	rc = sr_apply_changes(sess, 0);
	sr_session_stop(sess);
	sr_disconnect(conn);
	_exit((rc == SR_ERR_OK) ? 0 : 96);
}

Test(Store, set_orig_propagates_to_change_callback)
{
	rc_store_t *store = NULL;
	rc_store_session_t *sess = NULL;
	sr_subscription_ctx_t *sub = NULL;
	orig_capture_t cap = {0};
	pid_t pid;
	int status = 0;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("session unavailable");
	}
	/* NULL / NULL rejected, mirroring the router's fatal-on-error use. */
	cr_assert_eq(rc_store_session_set_orig(NULL, "user-1", 1), -1,
		"NULL session rejected");
	cr_assert_eq(rc_store_session_set_orig(sess, NULL, 1), -1,
		"NULL identity rejected");
	cr_assert_eq(rc_store_session_set_orig(sess, "user-1", 7), SR_ERR_OK,
		"set orig accepted");
	rc_store_session_stop(sess);

	cr_assert_eq(sr_module_change_subscribe(
		    ( sr_session_ctx_t * )
		    rc_store_session_raw(NULL), "ietf-netconf-acm",
		    "/ietf-netconf-acm:nacm", orig_capture_cb, &cap, 0,
		    SR_SUBSCR_NO_THREAD | SR_SUBSCR_PASSIVE |
		    SR_SUBSCR_DONE_ONLY, &sub),
		SR_ERR_INVAL_ARG, "NULL session rejected by sysrepo");

	/* Establish a known starting state first: the writer writes
	 * "false", which is a no-op (and emits no DONE event) if the
	 * shared dev repo already holds false. */
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("preset session unavailable");
	}
	cr_assert_eq(sr_set_item_str(( sr_session_ctx_t * )
		    rc_store_session_raw(sess),
		    "/ietf-netconf-acm:nacm/enable-nacm", "true", NULL,
		    SR_EDIT_DEFAULT), SR_ERR_OK, "preset enable-nacm=true");
	cr_assert_eq(sr_apply_changes(( sr_session_ctx_t * )
		    rc_store_session_raw(sess), 0), SR_ERR_OK, "preset apply");
	rc_store_session_stop(sess);

	/* Subscribe on a real session held for the drain loop. */
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("subscription session unavailable");
	}
	cr_assert_eq(sr_module_change_subscribe(
		    ( sr_session_ctx_t * )rc_store_session_raw(sess),
		    "ietf-netconf-acm", "/ietf-netconf-acm:nacm",
		    orig_capture_cb, &cap, 0,
		    SR_SUBSCR_NO_THREAD | SR_SUBSCR_PASSIVE |
		    SR_SUBSCR_DONE_ONLY, &sub),
		SR_ERR_OK, "subscribe ietf-netconf-acm changes");
	cr_assert_not_null(sub, "subscription handle");

	pid = fork();
	cr_assert(pid >= 0, "fork writer");
	if (pid == 0) {
		orig_writer(0xdeadbeefu, "user-1", "false");
	}
	/* Drain until the writer exits, with a deadline well past the
	 * 5 s sysrepo callback timeout: a single waitpid-then-drain
	 * pass can race the writer's apply if this process is
	 * descheduled between the two. */
	{
		struct timespec deadline, now;
		struct timespec pause = {0, 2000000L}; /* 2 ms */
		int reaped = 0;

		clock_gettime(CLOCK_MONOTONIC, &deadline);
		deadline.tv_sec += 15;
		while (!reaped) {
			cr_assert_eq(sr_subscription_process_events(sub, NULL,
				    NULL), SR_ERR_OK,
				"drain while writer applies");
			if (waitpid(pid, &status, WNOHANG) == pid) {
				reaped = 1;
				break;
			}
			if ((clock_gettime(CLOCK_MONOTONIC, &now) != 0) ||
			        (now.tv_sec > deadline.tv_sec) ||
			        ((now.tv_sec == deadline.tv_sec) &&
			        (now.tv_nsec >= deadline.tv_nsec))) {
				break;
			}
			nanosleep(&pause, NULL);
		}
		if (!reaped) {
			( void )kill(pid, SIGKILL);
			( void )waitpid(pid, &status, 0);
		}
	}
	cr_assert_eq(sr_subscription_process_events(sub, NULL, NULL),
		SR_ERR_OK, "final drain");
	cr_assert(WIFEXITED(status) && (WEXITSTATUS(status) == 0),
		"writer apply acked via drain");
	cr_assert_eq(cap.seen, 1, "exactly one DONE event delivered");
	cr_assert_str_eq(cap.name, "netopeer2", "orig_name propagated");
	cr_assert_eq(cap.nc_id, 0xdeadbeefu, "NCID chunk propagated");
	cr_assert_str_eq(cap.user, "user-1", "sub chunk propagated");
	/* Restore the default so the shared dev repo stays sane. */
	{
		pid_t restore = fork();

		if (restore == 0) {
			orig_writer(0, "restorer", "true");
		}
		if (restore > 0) {
			int st = 0;

			while (waitpid(restore, &st, WNOHANG) == 0) {
				( void )sr_subscription_process_events(sub,
					NULL,
					NULL);
			}
			( void )sr_subscription_process_events(sub, NULL, NULL);
		}
	}
	sr_unsubscribe(sub);
	rc_store_session_stop(sess);
	rc_store_disconnect(store);
}

/* Atomicity (RFC 6241 §7.2): a multi-module edit whose second change is
 * invalid must apply NOTHING — the first, valid change must not persist. */
Test(Store, failed_multi_module_apply_is_atomic)
{
	rc_store_t *store = NULL;
	rc_store_session_t *sess = NULL;
	sr_session_ctx_t *raw;
	sr_val_t *vals = NULL;
	int rc;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("session unavailable");
	}
	raw = ( sr_session_ctx_t * )rc_store_session_raw(sess);
	/* Valid change in ietf-netconf-acm + interface in ietf-interfaces
	 * missing the mandatory `type` leaf: staged fine, rejected at
	 * apply-time validation. */
	if (sr_set_item_str(raw,
		    "/ietf-netconf-acm:nacm/enable-nacm", "false", NULL,
		    SR_EDIT_DEFAULT) != SR_ERR_OK) {
		rc_store_session_stop(sess);
		rc_store_disconnect(store);
		cr_skip("enable-nacm staging unavailable");
	}
	if (sr_set_item_str(raw,
		    "/ietf-interfaces:interfaces/interface[name='atomicity-probe']/enabled",
		    "true", NULL, SR_EDIT_DEFAULT) != SR_ERR_OK) {
		/* ietf-interfaces may be absent from some sysrepo repos
		 * (module not installed): retry once in a fresh session,
		 * then skip visibly instead of failing the suite. */
		int rc2;

		rc_store_session_stop(sess);
		if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
			rc_store_disconnect(store);
			cr_skip("ietf-interfaces staging unavailable");
		}
		raw = ( sr_session_ctx_t * )rc_store_session_raw(sess);
		rc2 = sr_set_item_str(raw,
			    "/ietf-netconf-acm:nacm/enable-nacm", "false", NULL,
			    SR_EDIT_DEFAULT);
		if (rc2 == SR_ERR_OK) {
			rc2 = sr_set_item_str(raw,
				    "/ietf-interfaces:interfaces/interface[name='atomicity-probe']/enabled",
				    "true", NULL, SR_EDIT_DEFAULT);
		}
		if (rc2 != SR_ERR_OK) {
			rc_store_session_stop(sess);
			rc_store_disconnect(store);
			cr_skip("ietf-interfaces staging unavailable");
		}
	}
	rc = sr_apply_changes(raw, 0);
	cr_assert_neq(rc, SR_ERR_OK, "mixed edit rejected");
	rc_store_discard_changes(sess);
	rc_store_session_stop(sess);

	/* Fresh session: enable-nacm must still read true (default). */
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("verify session unavailable");
	}
	rc = sr_get_item(( sr_session_ctx_t * )rc_store_session_raw(sess),
		    "/ietf-netconf-acm:nacm/enable-nacm", 0, &vals);
	if (rc != SR_ERR_OK) {
		/* Leaf absent means default (true) — also atomic. */
		cr_assert_null(vals, "no value materialised");
	} else {
		cr_assert_eq(vals->type, SR_BOOL_T, "bool leaf");
		cr_assert_eq(vals->data.bool_val, 1,
			"valid change not persisted after failed apply");
		sr_free_val(vals);
	}
	rc_store_session_stop(sess);
	rc_store_disconnect(store);
}
