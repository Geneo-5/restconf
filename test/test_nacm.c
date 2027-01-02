/*
 * Unit tests — nacm layer pure mapping (RFC 8341 §3.2.3 RESTCONF→NETCONF).
 * Plus one integration test (real sysrepo dev repo): sr_nacm_init in
 * SR_SUBSCR_NO_THREAD mode, config-change drain and the
 * unsubscribe-before-destroy contract.
 */

#include <criterion/criterion.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sysrepo.h>
#include <time.h>
#include <unistd.h>

#include "nacm.h"
#include "store.h"

Test(Nacm, options_is_none)
{
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_DATA),
		RC_NACM_OP_NONE, "OPTIONS data");
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_NONE, "OPTIONS datastore");
	cr_assert_eq(rc_nacm_map_op("OPTIONS", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_NONE, "OPTIONS operation");
}

Test(Nacm, head_and_get_are_read)
{
	cr_assert_eq(rc_nacm_map_op("HEAD", RC_NACM_TARGET_DATA),
		RC_NACM_OP_READ, "HEAD data");
	cr_assert_eq(rc_nacm_map_op("GET", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_READ, "GET datastore");
	cr_assert_eq(rc_nacm_map_op("GET", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_READ, "GET operation");
}

Test(Nacm, post_data_and_datastore_are_create)
{
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_DATA),
		RC_NACM_OP_CREATE, "POST data");
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_CREATE, "POST datastore");
}

Test(Nacm, post_operation_is_execute)
{
	cr_assert_eq(rc_nacm_map_op("POST", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_EXECUTE, "POST operation");
}

Test(Nacm, put_data_is_create_and_update)
{
	/* RFC 8341 §3.2.3: PUT on a data node is create-or-update. */
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_DATA),
		RC_NACM_OP_CREATE_UPDATE, "PUT data");
}

Test(Nacm, put_datastore_is_update_operation_is_none)
{
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_UPDATE, "PUT datastore");
	/* Operations are POST-only: PUT on an operation is not a
	 * NACM-classifiable request. */
	cr_assert_eq(rc_nacm_map_op("PUT", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_NONE, "PUT operation");
}

Test(Nacm, patch_is_update)
{
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_DATA),
		RC_NACM_OP_UPDATE, "PATCH data");
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_UPDATE, "PATCH datastore");
	cr_assert_eq(rc_nacm_map_op("PATCH", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_NONE, "PATCH operation");
}

Test(Nacm, delete_is_delete)
{
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_DATA),
		RC_NACM_OP_DELETE, "DELETE data");
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_DATASTORE),
		RC_NACM_OP_DELETE, "DELETE datastore");
	cr_assert_eq(rc_nacm_map_op("DELETE", RC_NACM_TARGET_OPERATION),
		RC_NACM_OP_NONE, "DELETE operation");
}

Test(Nacm, wrappers_reject_bad_args)
{
	void *tree = NULL;

	cr_assert_neq(rc_nacm_set_user(NULL, "alice"), SR_ERR_OK,
		"NULL session rejected");
	cr_assert_neq(rc_nacm_set_user(NULL, NULL), SR_ERR_OK,
		"NULL session rejected even when clearing");
	cr_assert_neq(rc_nacm_check_operation(NULL, &tree), SR_ERR_OK,
		"NULL session check rejected");
	cr_assert_neq(rc_nacm_filter_data_read(NULL, &tree), SR_ERR_OK,
		"NULL session filter rejected");
	cr_assert_neq(rc_nacm_filter_data_read(NULL, NULL), SR_ERR_OK,
		"NULL session+data rejected");
}

/* Integration: empty user never reaches sysrepo, and filtering a real
 * fetched tree with a user set returns OK (rules may drop it, that is
 * still SR_ERR_OK — only errors fail). */
Test(Nacm, set_user_and_filter_integration)
{
	rc_store_t *store = NULL;
	rc_store_session_t *sess = NULL;
	rc_nacm_sub_t *sub = NULL;
	rc_store_data_t *data = NULL;
	void *tree = NULL;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_session_start(store, RC_DS_RUNNING, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("session unavailable");
	}
	if (rc_nacm_init(sess, &sub) != 0) {
		rc_store_session_stop(sess);
		rc_store_disconnect(store);
		cr_skip("nacm init unavailable");
	}
	cr_assert_neq(rc_nacm_set_user(sess, ""), SR_ERR_OK,
		"empty user rejected");
	cr_assert_eq(rc_nacm_set_user(sess, "alice"), SR_ERR_OK,
		"user set");
	if (rc_store_get_data(sess, "/ietf-netconf-acm:nacm", 0,
		    RC_OPER_DEFAULT, &data) != 0) {
		cr_skip("ietf-netconf-acm not readable in dev repo");
	}
	tree = rc_store_data_tree_mut(data);
	if (!tree) {
		rc_store_data_free(data);
		rc_nacm_unsubscribe(sub);
		rc_nacm_destroy();
		rc_store_session_stop(sess);
		rc_store_disconnect(store);
		cr_skip("no stored nacm data in dev repo — set_user covered");
	}
	cr_assert_eq(rc_nacm_filter_data_read(sess, &tree), SR_ERR_OK,
		"filter returns OK (tree may be dropped by rules)");
	rc_store_data_free(data);
	rc_nacm_unsubscribe(sub);
	rc_nacm_destroy();
	rc_store_session_stop(sess);
	rc_store_disconnect(store);
}

Test(Nacm, unknown_and_null_are_none)
{
	cr_assert_eq(rc_nacm_map_op("FOO", RC_NACM_TARGET_DATA),
		RC_NACM_OP_NONE, "unknown method");
	cr_assert_eq(rc_nacm_map_op(NULL, RC_NACM_TARGET_DATA), RC_NACM_OP_NONE,
		"NULL method");
}

/* Integration (real sysrepo dev repo): NACM initialised with
 * SR_SUBSCR_NO_THREAD must create its subscription without a worker
 * thread, deliver config changes only via rc_nacm_process_events(),
 * and accept unsubscribe before destroy. */
Test(Nacm, init_no_thread_drain_unsubscribe)
{
	rc_store_t *store = NULL;
	rc_store_session_t *nacm_sess = NULL;
	rc_nacm_sub_t *sub = NULL;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_session_start(store, RC_DS_RUNNING, &nacm_sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("session unavailable");
	}
	cr_assert_eq(rc_nacm_init(nacm_sess, &sub), SR_ERR_OK,
		"nacm init (NO_THREAD)");
	cr_assert_not_null(sub, "subscription handle");
	cr_assert_eq(rc_nacm_process_events(NULL), -1, "NULL drain rejected");
	cr_assert_eq(rc_nacm_process_events(sub), SR_ERR_OK,
		"drain with no pending events");

	/* A change to ietf-netconf-acm must be applied by a DIFFERENT
	 * process: the subscription is DONE_ONLY, so sr_apply_changes()
	 * waits for the callback ack, and with SR_SUBSCR_NO_THREAD only
	 * rc_nacm_process_events() in this process can ack it. Editing
	 * from this same thread would deadlock until SR_ERR_TIMEOUT.
	 * Fork a writer; drain until it exits — the apply succeeding is
	 * proof the drain delivered the change. */
	{
		pid_t pid = fork();

		cr_assert(pid >= 0, "fork writer");
		if (pid == 0) {
			sr_conn_ctx_t *conn = NULL;
			sr_session_ctx_t *sess = NULL;
			int rc;

			if (sr_connect(0, &conn) != 0) {
				_exit(90);
			}
			if (sr_session_start(conn, SR_DS_RUNNING, &sess) != 0) {
				_exit(91);
			}
			if (sr_set_item_str(sess,
				    "/ietf-netconf-acm:nacm/enable-nacm",
				    "false", NULL, SR_EDIT_DEFAULT) !=
			        SR_ERR_OK) {
				_exit(92);
			}
			rc = sr_apply_changes(sess, 30000); /* 30 s, not the 5 s
			                                       default: the DONE
			                                       ack is delivered
			                                       by the parent
			                                       drain below,
			                                       which a loaded
			                                       runner can
			                                       starve. */
			sr_session_stop(sess);
			sr_disconnect(conn);
			_exit((rc == SR_ERR_OK) ? 0 : 93);
		}
		{
			struct timespec deadline, now;
			struct timespec pause = {0, 2000000L}; /* 2 ms */
			int status = 0;
			int drained = 0;
			int reaped = 0;

			clock_gettime(CLOCK_MONOTONIC, &deadline);
			deadline.tv_sec += 45;
			while (!reaped) {
				cr_assert_eq(rc_nacm_process_events(sub),
					SR_ERR_OK,
					"drain while writer applies");
				drained++;
				if (waitpid(pid, &status, WNOHANG) == pid) {
					reaped = 1;
					break;
				}
				if ((clock_gettime(CLOCK_MONOTONIC,
					    &now) != 0) ||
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
			( void )rc_nacm_process_events(sub);
			cr_assert(WIFEXITED(status) &&
				(WEXITSTATUS(status) == 0),
				"writer apply acked via drain");
			cr_assert(drained > 0, "drain ran during apply");
		}
		/* Restore the default so the shared dev repo stays sane. */
		pid = fork();
		if (pid == 0) {
			sr_conn_ctx_t *conn = NULL;
			sr_session_ctx_t *sess = NULL;
			int rc;

			if (sr_connect(0, &conn) != 0) {
				_exit(90);
			}
			if (sr_session_start(conn, SR_DS_RUNNING, &sess) != 0) {
				_exit(91);
			}
			if (sr_set_item_str(sess,
				    "/ietf-netconf-acm:nacm/enable-nacm",
				    "true", NULL, SR_EDIT_DEFAULT) !=
			        SR_ERR_OK) {
				_exit(92);
			}
			rc = sr_apply_changes(sess, 30000); /* 30 s, not the 5 s
			                                       default: the DONE
			                                       ack is delivered
			                                       by the parent
			                                       drain below,
			                                       which a loaded
			                                       runner can
			                                       starve. */
			sr_session_stop(sess);
			sr_disconnect(conn);
			_exit((rc == SR_ERR_OK) ? 0 : 93);
		}
		if (pid > 0) {
			struct timespec deadline, now;
			struct timespec pause = {0, 2000000L}; /* 2 ms */
			int status = 0;
			int reaped = 0;

			clock_gettime(CLOCK_MONOTONIC, &deadline);
			deadline.tv_sec += 45;
			while (!reaped) {
				( void )rc_nacm_process_events(sub);
				if (waitpid(pid, &status, WNOHANG) == pid) {
					reaped = 1;
					break;
				}
				if ((clock_gettime(CLOCK_MONOTONIC,
					    &now) != 0) ||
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
			( void )rc_nacm_process_events(sub);
		}
	}
	rc_nacm_unsubscribe(sub);
	rc_nacm_unsubscribe(NULL); /* NULL-safe */
	rc_nacm_destroy();
	rc_store_session_stop(nacm_sess);
	rc_store_disconnect(store);
}
