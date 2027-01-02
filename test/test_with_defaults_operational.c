/*
 * Integration tests — RFC 8527 §3.2.1 with-defaults on the operational
 * datastore: real operational data pushed via rc_store_push_oper
 * (ietf-restconf-monitoring stream, leaf replay-support, default false,
 * config false) read through rc_router_handle on
 * /ds/ietf-datastores:operational.
 *
 * Semantics (§3.2.1): no parameter / explicit / report-all /
 * report-all-tagged return the "in use" values (tagged adds the
 * `default` annotation); trim drops values equal to the default;
 * unsupported values answer 400 invalid-value. The capability
 * with-operational-defaults:1.0 is announced (test_query.c).
 *
 * All pushes live in one test: the pushed operational state is global
 * to the sysrepo repo, so concurrent tests must not race on it.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <errno.h>
#include <jwt.h>
#include <libyang/libyang.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sysrepo.h>
#include <sysrepo/netconf_acm.h>
#include <unistd.h>

#include "auth.h"
#include "encode.h"
#include "http.h"
#include "router.h"
#include "store.h"

static const unsigned char TEST_KEY[32] = {
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
};

static void
ensure_keys(void)
{
	char tmp[256];
	FILE *f;

	if ((mkdir("test-keys", 0755) != 0) && (errno != EEXIST)) {
		perror("mkdir test-keys");
	}
	if ((mkdir("test-keys/6973737565722d61", 0755) != 0) &&
	        (errno != EEXIST)) {
		perror("mkdir test-keys/hex(issuer-a)");
	}
	snprintf(tmp, sizeof(tmp),
		"test-keys/6973737565722d61/.HS256_key-1.%d.tmp", getpid());
	f = fopen(tmp, "w");
	cr_assert_not_null(f, "open key temp file");
	for (size_t i = 0; i < sizeof(TEST_KEY); i++) {
		fprintf(f, "%02x", TEST_KEY[i]);
	}
	fprintf(f, "\n");
	fclose(f);
	cr_assert_eq(rename(tmp, "test-keys/6973737565722d61/HS256_key-1"), 0,
		"rename key file");
}

static char *
mint_token(void)
{
	jwk_set_t *ring = jwks_create_fromkey(( const char * )TEST_KEY,
		    sizeof(TEST_KEY), JWK_KEY_TRY_HMAC);
	const jwk_item_t *item;
	jwt_builder_t *b;
	jwt_value_t issv;
	char *tok;

	if (!ring) {
		return NULL;
	}
	item = jwks_item_get(ring, 0);
	b = jwt_builder_new();
	if (!item || !b) {
		if (ring) {
			jwks_free(ring);
		}
		if (b) {
			jwt_builder_free(b);
		}
		return NULL;
	}
	jwt_builder_setkey(b, JWT_ALG_HS256, item);
	jwt_builder_settyp(b, "at+jwt");
	{
		jwt_value_t kidv;

		jwt_set_SET_STR(&kidv, "kid", "key-1");
		kidv.replace = 1;
		jwt_builder_header_set(b, &kidv);
	}
	{
		jwt_value_t audv;

		jwt_set_SET_STR(&audv, "aud", "restconf");
		audv.replace = 1;
		jwt_builder_claim_set(b, &audv);
	}
	jwt_set_SET_STR(&issv, "iss", "issuer-a");
	issv.replace = 1;
	jwt_builder_claim_set(b, &issv);
	{
		jwt_value_t subv;

		/* Recovery user (unrestricted, RFC 8341 §3.3.3). */
		jwt_set_SET_STR(&subv, "sub",
			sr_nacm_get_recovery_user());
		subv.replace = 1;
		jwt_builder_claim_set(b, &subv);
	}
	jwt_builder_time_offset(b, JWT_CLAIM_EXP, 3600);
	tok = jwt_builder_generate(b);
	jwt_builder_free(b);
	jwks_free(ring);
	return tok;
}

static void
do_req(rc_router_t *r, const char *method, const char *path,
	const char *token, rc_http_response_t *resp)
{
	rc_http_request_t req;
	char auth[1024];

	memset(&req, 0, sizeof(req));
	snprintf(req.method, sizeof(req.method), "%s", method);
	snprintf(req.path, sizeof(req.path), "%s", path);
	if (token) {
		snprintf(auth, sizeof(auth), "Bearer %s", token);
		snprintf(req.headers[0].name, sizeof(req.headers[0].name),
			"authorization");
		snprintf(req.headers[0].value, sizeof(req.headers[0].value),
			"%s", auth);
		req.header_count = 1;
	}
	cr_assert_eq(rc_router_handle(r, &req, resp), 0, "handle");
}

static void
resp_free(rc_http_response_t *resp)
{
	free(resp->body);
	resp->body = NULL;
	resp->body_len = 0;
}

/* Push an operational restconf-state/streams tree whose NETCONF stream
 * carries replay-support=@p value explicitly (plus the mandatory
 * access/encoding). Returns 0 on success. */
static int
push_replay_support(rc_store_t *store, const char *value)
{
	const void *ctx = rc_store_acquire_context(store);
	struct lyd_node *root = NULL, *stream = NULL;
	LY_ERR ret;

	if (!ctx) {
		return -1;
	}
	ret = lyd_new_path2(NULL, ( const struct ly_ctx * )ctx,
		    "/ietf-restconf-monitoring:restconf-state/streams/"
		    "stream[name='NETCONF']/access[encoding='xml']",
		    "xml", 0, 0, 0, &root, NULL);
	if (ret != LY_SUCCESS) {
		rc_store_release_context(store);
		return -1;
	}
	if (lyd_find_path(root,
		    "/ietf-restconf-monitoring:restconf-state/streams/"
		    "stream[name='NETCONF']", 0, &stream) != LY_SUCCESS) {
		rc_encode_tree_free(root);
		rc_store_release_context(store);
		return -1;
	}
	if (value && (lyd_new_term(stream, NULL, "replay-support", value,
		    0, NULL) != LY_SUCCESS)) {
		rc_encode_tree_free(root);
		rc_store_release_context(store);
		return -1;
	}
	rc_store_release_context(store);
	return rc_store_push_oper(store, root);
}

/* GET the operational streams container with @p query ("" for none)
 * and return the body via @p resp (caller frees with resp_free). */
static void
get_streams(rc_router_t *r, const char *query, const char *token,
	rc_http_response_t *resp)
{
	char path[RC_HTTP_PATH_MAX];

	memset(resp, 0, sizeof(*resp));
	snprintf(path, sizeof(path),
		"/restconf/ds/ietf-datastores:operational/"
		"ietf-restconf-monitoring:restconf-state/streams%s%s",
		*query ? "?" : "", query);
	do_req(r, "GET", path, token, resp);
	cr_assert_eq(resp->status, 200, "GET streams %s", query);
	cr_assert_not_null(resp->body, "GET streams %s has a body", query);
}

static void
assert_has(rc_http_response_t *resp, const char *needle, const char *what)
{
	cr_assert_not_null(strstr(( const char * )resp->body, needle),
		"%s present (%s)", needle, what);
}

static void
assert_lacks(rc_http_response_t *resp, const char *needle, const char *what)
{
	cr_assert_null(strstr(( const char * )resp->body, needle),
		"%s absent (%s)", needle, what);
}

Test(WithDefaultsOperational, semantics_on_real_operational_data)
{
	rc_router_t *r;
	rc_store_t *store = NULL;
	char *token;
	rc_http_response_t resp;

	ensure_keys();
	token = mint_token();
	cr_assert_not_null(token, "mint token");
	if (rc_store_connect(&store) != 0) {
		free(token);
		cr_skip("sysrepo unavailable");
	}
	r = rc_router_new("/restconf");
	cr_assert_not_null(r, "router up");

	/* No replay-support pushed: only the YANG default (false)
	 * exists implicitly. Basic modes hide it, report-all shows it,
	 * tagged annotates it. */
	cr_assert_eq(push_replay_support(store, NULL), 0,
		"push stream without replay-support");
	get_streams(r, "", token, &resp);
	assert_lacks(&resp, "\"replay-support\"", "no parameter");
	resp_free(&resp);
	get_streams(r, "with-defaults=explicit", token, &resp);
	assert_lacks(&resp, "\"replay-support\"", "explicit");
	resp_free(&resp);
	get_streams(r, "with-defaults=trim", token, &resp);
	assert_lacks(&resp, "\"replay-support\"", "trim");
	resp_free(&resp);
	get_streams(r, "with-defaults=report-all", token, &resp);
	assert_has(&resp, "\"replay-support\"", "report-all");
	assert_lacks(&resp, "\"default\"", "report-all untagged");
	resp_free(&resp);
	get_streams(r, "with-defaults=report-all-tagged", token, &resp);
	assert_has(&resp, "\"replay-support\"", "report-all-tagged");
	assert_has(&resp, "ietf-netconf-with-defaults:default",
		"report-all-tagged annotation");
	resp_free(&resp);

	/* Explicitly true != default: trim and explicit keep it. */
	cr_assert_eq(push_replay_support(store, "true"), 0,
		"push replay-support=true");
	get_streams(r, "with-defaults=trim", token, &resp);
	assert_has(&resp, "\"replay-support\"", "trim keeps non-default");
	resp_free(&resp);
	get_streams(r, "with-defaults=explicit", token, &resp);
	assert_has(&resp, "\"replay-support\"", "explicit keeps set value");
	resp_free(&resp);

	/* Explicitly false == default but explicitly set: explicit
	 * keeps it, trim drops it (RFC 8527 §3.2.1). */
	cr_assert_eq(push_replay_support(store, "false"), 0,
		"push replay-support=false");
	get_streams(r, "with-defaults=explicit", token, &resp);
	assert_has(&resp, "\"replay-support\"", "explicit keeps set value");
	resp_free(&resp);
	get_streams(r, "with-defaults=trim", token, &resp);
	assert_lacks(&resp, "\"replay-support\"", "trim drops default-valued");
	resp_free(&resp);

	/* Unsupported value: 400 invalid-value. */
	{
		char path[RC_HTTP_PATH_MAX];

		memset(&resp, 0, sizeof(resp));
		snprintf(path, sizeof(path),
			"/restconf/ds/ietf-datastores:operational/"
			"ietf-restconf-monitoring:restconf-state/streams?"
			"with-defaults=bogus");
		do_req(r, "GET", path, token, &resp);
		cr_assert_eq(resp.status, 400, "bogus with-defaults");
		cr_assert_not_null(resp.body, "400 has an error body");
		assert_has(&resp, "invalid-value", "bogus with-defaults tag");
		resp_free(&resp);
	}
	rc_router_free(r);
	rc_store_disconnect(store);
	free(token);
}
