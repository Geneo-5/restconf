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

#include "encode.h"
#include "router.h"
#include "store.h"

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
	rc_store_sub_free(sub);
	rc_store_disconnect(store);
}
