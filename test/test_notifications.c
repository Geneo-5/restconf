/*
 * Notifications RFC 8040 §6 — NETCONF stream: streams tree (§6.2),
 * SSE framing with eventTime (§6.4) and the sysrepo notification
 * subscription (sr_notif_subscribe_tree, no thread).
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <libyang/libyang.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sysrepo.h>
#include <unistd.h>

#include "encode.h"
#include "store.h"
#include "store_internal.h"

static const char *YANG =
        "module test-sse {\n"
        "  namespace \"urn:test:sse\";\n"
        "  prefix ts;\n"
        "  revision 2026-12-31;\n"
        "  notification test-notif {\n"
        "    leaf msg { type string; }\n"
        "  }\n"
        "}\n";

/* Fresh ctx with only the test-sse module loaded. */
static struct ly_ctx *
sse_setup(void)
{
	char tmpl[] = "/tmp/rc-sse-XXXXXX";
	char *dir;
	FILE *f;
	struct ly_ctx *ctx = NULL;
	char path[512];
	char search[512];

	dir = mkdtemp(tmpl);
	if (!dir) {
		return NULL;
	}
	snprintf(path, sizeof(path), "%s/test-sse.yang", dir);
	f = fopen(path, "w");
	if (!f) {
		return NULL;
	}
	fputs(YANG, f);
	fclose(f);
	snprintf(search, sizeof(search), "%s:%s", dir,
		RESTCONF_TEST_YANG_DIR);
	if (ly_ctx_new(search, 0, &ctx) != LY_SUCCESS) {
		return NULL;
	}
	if (ly_ctx_compile(ctx) != LY_SUCCESS) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	if (!ly_ctx_load_module(ctx, "test-sse", NULL, NULL)) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

Test(Notifications, streams_tree_contains_netconf)
{
	struct ly_ctx *ctx = NULL;
	void *tree = NULL;
	char *out = NULL;
	char search[1024];

	snprintf(search, sizeof(search), "%s:%s:%s",
		RESTCONF_TEST_YANG_DIR, RESTCONF_TEST_SR_YANG_DIR,
		RESTCONF_TEST_RC_YANG_DIR);
	cr_assert_eq(ly_ctx_new(search, 0, &ctx), LY_SUCCESS, "ctx");
	cr_assert_eq(ly_ctx_compile(ctx), LY_SUCCESS, "compiled");
	cr_assert_not_null(ly_ctx_load_module(ctx, "ietf-inet-types", NULL,
		    NULL), "inet-types loaded");
	cr_assert_not_null(ly_ctx_load_module(ctx,
		    "ietf-restconf-monitoring", NULL, NULL),
		"monitoring loaded");
	cr_assert_eq(rc_encode_streams_tree(ctx,
		    "https://proxy.example/restconf/data/restconf-state/streams/NETCONF",
		    &tree), 0, "streams tree built");
	cr_assert_not_null(tree, "tree set");
	cr_assert_eq(rc_encode_print(tree, RC_ENCODE_JSON, 0, &out), 0,
		"printed");
	cr_assert_not_null(strstr(out, "\"NETCONF\""),
		"NETCONF stream (§6.3.1)");
	cr_assert_not_null(strstr(out, "proxy.example"),
		"absolute location (§6.2)");
	cr_assert_not_null(strstr(out, "\"encoding\""), "access encoding");
	cr_assert_not_null(strstr(out, "\"xml\""), "xml access only");
	free(out);
	rc_encode_tree_free(tree);
	ly_ctx_destroy(ctx);
}

Test(Notifications, streams_tree_requires_location)
{
	struct ly_ctx *ctx = NULL;
	void *tree = NULL;

	cr_assert_eq(ly_ctx_new(RESTCONF_TEST_YANG_DIR, 0, &ctx), LY_SUCCESS,
		"ctx");
	cr_assert_eq(rc_encode_streams_tree(ctx, NULL, &tree), -1,
		"NULL location rejected");
	cr_assert_eq(rc_encode_streams_tree(NULL, "https://h/x", &tree), -1,
		"NULL ctx rejected");
	ly_ctx_destroy(ctx);
}

Test(Notifications, sse_event_frames_notification)
{
	struct ly_ctx *ctx = sse_setup();
	struct lyd_node *tree = NULL;
	char *out = NULL;
	struct timespec ts = {1700000000, 0};

	cr_assert_not_null(ctx, "setup");
	cr_assert_eq(lyd_new_path(NULL, ctx,
		    "/test-sse:test-notif/msg", "hello", 0, &tree),
		LY_SUCCESS, "notification tree built");
	cr_assert_eq(rc_encode_sse_event(tree, &ts, &out), 0, "framed");
	cr_assert_not_null(strstr(out, "data: <notification"),
		"notification envelope");
	cr_assert_not_null(strstr(out, "<eventTime>2023-11-14T22:13:20Z"),
		"eventTime RFC 3339 (§6.4)");
	cr_assert_not_null(strstr(out, "<test-notif"), "content present");
	cr_assert_not_null(strstr(out, "hello"), "leaf value present");
	cr_assert_not_null(strstr(out, "data: </notification>\n\n"),
		"blank line terminates the event");
	cr_assert_null(strstr(out, "\nevent:"), "no event field (§6.4)");
	cr_assert_null(strstr(out, "\nid:"), "no id field (§6.4)");
	free(out);
	lyd_free_tree(tree);
	ly_ctx_destroy(ctx);
}

Test(Notifications, sse_event_rejects_null)
{
	char *out = NULL;
	void *dup = NULL;

	cr_assert_eq(rc_encode_sse_event(NULL, NULL, &out), -1,
		"NULL tree rejected");
	cr_assert_eq(rc_encode_tree_dup(NULL, &dup), -1,
		"NULL dup rejected");
}

/* Integration (real sysrepo dev repo): subscribe to published
 * notifications, publish one, drain and verify delivery. */
static void
notif_cb(void *priv, void *tree, const struct timespec *ts)
{
	int *count = priv;

	cr_assert_not_null(tree, "notification tree delivered");
	cr_assert_not_null(ts, "timestamp delivered");
	rc_encode_tree_free(tree);
	(*count)++;
}

Test(Notifications, subscribe_publish_drain)
{
	rc_store_t *store = NULL;
	rc_store_notif_sub_t *sub = NULL;
	rc_store_session_t *pub_sess = NULL;
	sr_val_t values[2];
	int count = 0;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	cr_assert_eq(rc_store_subscribe_notifications(store, notif_cb,
		    &count, &sub), 0, "subscribe implemented modules");
	cr_assert_not_null(sub, "subscription handle");
	cr_assert_eq(rc_store_process_notif_events(sub), 0,
		"drain with no pending events");
	cr_assert_eq(count, 0, "no spurious notification");

	if (rc_store_session_start(store, RC_DS_RUNNING, &pub_sess) != 0) {
		cr_skip("publish session unavailable");
	}
	memset(values, 0, sizeof(values));
	values[0].xpath =
	        ( char * )
	        "/ietf-netconf-notifications:netconf-session-start/username";
	values[0].type = SR_STRING_T;
	values[0].data.string_val = ( char * )"tester";
	values[1].xpath =
	        ( char * )
	        "/ietf-netconf-notifications:netconf-session-start/session-id";
	values[1].type = SR_UINT32_T;
	values[1].data.uint32_val = 0;
	/* wait=0: with SR_SUBSCR_NO_THREAD there is no worker to ack a
	 * synchronous publish — it would time out and drop the event.
	 * The pump drains the event pipe instead. */
	cr_assert_eq(sr_notif_send(( sr_session_ctx_t * )
		    rc_store_session_raw(pub_sess),
		    "/ietf-netconf-notifications:netconf-session-start",
		    values, 2, 0, 0), SR_ERR_OK, "notification published");
	rc_store_session_stop(pub_sess);
	cr_assert_eq(rc_store_process_notif_events(sub), 0, "drain");
	if (count == 0) {
		/* queued event may need a second pass */
		cr_assert_eq(rc_store_process_notif_events(sub), 0,
			"second drain");
	}
	cr_assert_eq(count, 1, "exactly one notification delivered");
	rc_store_notif_sub_free(sub);
	rc_store_disconnect(store);
}
