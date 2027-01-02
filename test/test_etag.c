/*
 * ETag du datastore (RFC 8040 §3.4.1.2) — format du tag pose sur les
 * lectures et les preconditions d'edition. La version est la date
 * monotone (CLOCK_MONOTONIC, ns) du dernier changement de configuration du
 * datastore, initialisee au demarrage du service : un ancien tag ne
 * redevient pas valide apres un redemarrage. Chaque representation
 * (JSON/XML) porte un tag distinct. Un ETag par noeud (si requis) sera
 * cumule avec le hash du noeud — non implemente pour l'instant.
 */
#include <criterion/criterion.h>
#include <stdint.h>
#include <string.h>
#include <sysrepo.h>
#include <time.h>

#include "encode.h"
#include "router.h"
#include "store.h"
#include "store_internal.h"

Test(Etag, format_running_json)
{
	char buf[64];

	rc_router_ds_etag(RC_DS_RUNNING, 1700000000123456789ull,
		RC_ENCODE_JSON, buf, sizeof(buf));
	cr_assert_str_eq(buf, "\"running-1700000000123456789-j\"",
		"running JSON tag");
}

Test(Etag, format_running_xml_distinct)
{
	char json[64], xml[64];

	rc_router_ds_etag(RC_DS_RUNNING, 42, RC_ENCODE_JSON, json,
		sizeof(json));
	rc_router_ds_etag(RC_DS_RUNNING, 42, RC_ENCODE_XML, xml, sizeof(xml));
	cr_assert_str_eq(json, "\"running-42-j\"", "JSON suffix -j");
	cr_assert_str_eq(xml, "\"running-42-x\"", "XML suffix -x");
	cr_assert_neq(strcmp(json, xml), 0, "representations distinctes");
}

Test(Etag, version_distinguishes_changes)
{
	char before[64], after[64];

	rc_router_ds_etag(RC_DS_RUNNING, 100, RC_ENCODE_JSON, before,
		sizeof(before));
	rc_router_ds_etag(RC_DS_RUNNING, 200, RC_ENCODE_JSON, after,
		sizeof(after));
	cr_assert_neq(strcmp(before, after), 0,
		"autre horodatage => tag different");
}

Test(Etag, format_other_datastores)
{
	char buf[64];

	rc_router_ds_etag(RC_DS_OPERATIONAL, 9, RC_ENCODE_JSON, buf,
		sizeof(buf));
	cr_assert_str_eq(buf, "\"operational-9-j\"", "operational tag");
	rc_router_ds_etag(RC_DS_STARTUP, 0, RC_ENCODE_JSON, buf, sizeof(buf));
	cr_assert_str_eq(buf, "\"startup-0-j\"", "startup tag");
}

Test(Etag, format_truncates_safely)
{
	char buf[8];

	rc_router_ds_etag(RC_DS_RUNNING, 999, RC_ENCODE_JSON, buf, sizeof(buf));
	cr_assert_eq(strlen(buf) < sizeof(buf), 1, "NUL-terminee");
}

/* Integration (real sysrepo dev repo): subscription creation, non-blocking
 * drain and the whole-datastore lock probe. Skipped only if sysrepo cannot
 * be connected at all (no repo in this environment). */
static void
etag_change_cb(void *priv)
{
	int *count = priv;

	(*count)++;
}

Test(Etag, running_subscription_and_lock_probe)
{
	rc_store_t *store = NULL;
	rc_store_sub_t *sub = NULL;
	int count = 0;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	cr_assert_eq(rc_store_running_locked(store), 0,
		"running free at startup");
	cr_assert_eq(rc_store_subscribe_running_changes(store, etag_change_cb,
		    &count, &sub), 0, "subscribe all implemented modules");
	cr_assert_not_null(sub, "subscription handle");
	cr_assert_eq(rc_store_process_change_events(sub), 0,
		"drain with no pending events");
	cr_assert_eq(count, 0, "no spurious change event");
	cr_assert_eq(rc_store_change_dropped(sub), 0, "nothing dropped");
	rc_store_sub_free(sub);
	rc_store_disconnect(store);
}

/* An external RUNNING edit from a second session must be acked by the
 * sysrepo worker thread (no SR_ERR_OK_CALLBACK_FAILED from the 5 s DONE
 * timeout) and delivered to the main loop through the SPSC ring when
 * drained. */
Test(Etag, external_change_delivered_via_ring)
{
	rc_store_t *store = NULL;
	rc_store_t *writer_store = NULL;
	rc_store_session_t *writer = NULL;
	rc_store_sub_t *sub = NULL;
	int count = 0;

	if ((rc_store_connect(&store) != 0) ||
	        (rc_store_connect(&writer_store) != 0)) {
		rc_store_disconnect(store);
		rc_store_disconnect(writer_store);
		cr_skip("sysrepo unavailable");
	}
	cr_assert_eq(rc_store_subscribe_running_changes(store, etag_change_cb,
		    &count, &sub), 0, "subscribe all implemented modules");
	cr_assert_eq(rc_store_session_start(writer_store, RC_DS_RUNNING,
		    &writer), 0, "writer session");
	/* Preset true first: if a previous test left enable-nacm=false,
	 * staging false below would be a no-op diff and deliver no DONE
	 * event to count. */
	cr_assert_eq(sr_set_item_str(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer),
		    "/ietf-netconf-acm:nacm/enable-nacm", "true", NULL,
		    SR_EDIT_DEFAULT),
		SR_ERR_OK, "preset enable-nacm=true");
	cr_assert_eq(sr_apply_changes(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer), 0),
		SR_ERR_OK, "preset apply");
	cr_assert_eq(sr_set_item_str(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer),
		    "/ietf-netconf-acm:nacm/enable-nacm", "false", NULL,
		    SR_EDIT_DEFAULT),
		SR_ERR_OK, "stage external change");
	cr_assert_eq(sr_apply_changes(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer), 0),
		SR_ERR_OK, "apply acked by worker, not OK_CALLBACK_FAILED");
	rc_store_session_stop(writer);
	/* The worker enqueues into the ring asynchronously after the
	 * apply ack, so poll the drain until the DONE event lands
	 * (same discipline as the main loop). */
	{
		struct timespec deadline, now;
		struct timespec pause = {0, 10000000L}; /* 10 ms */

		clock_gettime(CLOCK_MONOTONIC, &deadline);
		deadline.tv_sec += 30;
		while ((count == 0) && (clock_gettime(CLOCK_MONOTONIC,
			    &now) == 0) &&
		        ((now.tv_sec < deadline.tv_sec) ||
		        ((now.tv_sec == deadline.tv_sec) &&
		        (now.tv_nsec < deadline.tv_nsec)))) {
			cr_assert_eq(rc_store_process_change_events(sub), 0,
				"drain ring");
			if (count == 0) {
				nanosleep(&pause, NULL);
			}
		}
	}
	cr_assert_neq(count, 0, "external DONE event delivered");
	cr_assert_eq(rc_store_change_dropped(sub), 0, "nothing dropped");
	/* Restore the default so the shared dev repo stays sane. */
	cr_assert_eq(rc_store_session_start(writer_store, RC_DS_RUNNING,
		    &writer), 0, "restore session");
	cr_assert_eq(sr_set_item_str(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer),
		    "/ietf-netconf-acm:nacm/enable-nacm", "true", NULL,
		    SR_EDIT_DEFAULT),
		SR_ERR_OK, "stage restore");
	cr_assert_eq(sr_apply_changes(
		    ( sr_session_ctx_t * )rc_store_session_raw(writer), 0),
		SR_ERR_OK, "restore apply");
	rc_store_session_stop(writer);
	rc_store_sub_free(sub);
	rc_store_disconnect(store);
	rc_store_disconnect(writer_store);
}
