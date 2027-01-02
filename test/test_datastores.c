/*
 * Integration tests — RFC 8527 /ds datastores (real router + sysrepo dev
 * repo): every sysrepo datastore is reachable, writes land in their own
 * datastore, factory-default is read-only (405), intended is a backend
 * gap (404).
 *
 * Router-level via rc_router_handle: JWT minted in-test against the
 * file-backend keyring (test-keys), like test_auth.c. Each test uses a
 * unique interface name so criterion parallelism stays safe.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <errno.h>
#include <jwt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sysrepo.h>
#include <sysrepo/netconf_acm.h>
#include <unistd.h>

#include "auth.h"
#include "http.h"
#include "router.h"
#include "store.h"
#include "store_internal.h"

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

		/* Recovery user (unrestricted, RFC 8341 §3.3.3): the dev
		 * repo has no NACM rules, so any other sub is denied. */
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

/* One request through the router. body (JSON string) optional. */
static void
do_req(rc_router_t *r, const char *method, const char *path,
	const char *body, const char *token, rc_http_response_t *resp)
{
	rc_http_request_t req;
	char auth[1024];

	memset(&req, 0, sizeof(req));
	snprintf(req.method, sizeof(req.method), "%s", method);
	snprintf(req.path, sizeof(req.path), "%s", path);
	if (token) {
		snprintf(auth, sizeof(auth), "Bearer %s", token);
		req.headers[0].name[0] = 'a';
		snprintf(req.headers[0].name, sizeof(req.headers[0].name),
			"authorization");
		snprintf(req.headers[0].value, sizeof(req.headers[0].value),
			"%s", auth);
		req.header_count = 1;
	}
	if (body) {
		req.body = ( unsigned char * )strdup(body);
		req.body_len = strlen(body);
		req.headers[req.header_count].name[0] = 'c';
		snprintf(req.headers[req.header_count].name,
			sizeof(req.headers[req.header_count].name),
			"content-type");
		snprintf(req.headers[req.header_count].value,
			sizeof(req.headers[req.header_count].value),
			"application/yang-data+json");
		req.header_count++;
	}
	cr_assert_eq(rc_router_handle(r, &req, resp), 0, "handle");
	free(req.body);
}

static void
resp_free(rc_http_response_t *resp)
{
	free(resp->body);
	resp->body = NULL;
	resp->body_len = 0;
}

/* PUT enable-nacm=@p value into a datastore, then GET the leaf back
 * from the same datastore and expect the same value. */
static void
put_and_get(rc_router_t *r, const char *ds_prefix, const char *value,
	const char *token)
{
	rc_http_response_t resp;
	char path[RC_HTTP_PATH_MAX];
	char body[128];

	snprintf(body, sizeof(body),
		"{\"ietf-netconf-acm:nacm\":{\"enable-nacm\":%s}}", value);
	memset(&resp, 0, sizeof(resp));
	snprintf(path, sizeof(path),
		"/restconf%s/ietf-netconf-acm:nacm/enable-nacm", ds_prefix);
	do_req(r, "PUT", path, body, token, &resp);
	if ((resp.status != 201) && (resp.status != 204)) {
		fprintf(stderr, "PUT %s=%s -> %d body=%.*s\n", ds_prefix,
			value, resp.status, ( int )resp.body_len,
			resp.body ? ( const char * )resp.body : "");
	}
	cr_assert(resp.status == 201 || resp.status == 204,
		"PUT %s", ds_prefix);
	resp_free(&resp);
	memset(&resp, 0, sizeof(resp));
	do_req(r, "GET", path, NULL, token, &resp);
	cr_assert_eq(resp.status, 200, "GET %s", ds_prefix);
	cr_assert_not_null(resp.body, "GET %s has a body", ds_prefix);
	cr_assert_not_null(strstr(( const char * )resp.body, value),
		"enable-nacm=%s in %s", value, ds_prefix);
	resp_free(&resp);
}

Test(Datastores, candidate_and_startup_writable)
{
	rc_router_t *r;
	char *token;

	ensure_keys();
	token = mint_token();
	cr_assert_not_null(token, "mint token");
	r = rc_router_new("/restconf");
	cr_assert_not_null(r, "router up");
	/* Establish a known startup state first (dev repo is shared). */
	put_and_get(r, "/ds/ietf-datastores:startup", "true", token);
	put_and_get(r, "/ds/ietf-datastores:candidate", "false", token);
	/* Isolation: the candidate write must not leak into startup. */
	{
		rc_http_response_t resp;
		char path[RC_HTTP_PATH_MAX];

		memset(&resp, 0, sizeof(resp));
		snprintf(path, sizeof(path),
			"/restconf/ds/ietf-datastores:startup/ietf-netconf-acm:nacm/enable-nacm");
		do_req(r, "GET", path, NULL, token, &resp);
		cr_assert_eq(resp.status, 200, "startup read");
		cr_assert_not_null(strstr(( const char * )resp.body, "true"),
			"startup untouched by candidate write");
		resp_free(&resp);
	}
	put_and_get(r, "/ds/ietf-datastores:startup", "false", token);
	rc_router_free(r);
	free(token);
}

Test(Datastores, factory_default_read_only_405)
{
	rc_router_t *r;
	char *token;
	rc_http_response_t resp;
	char path[RC_HTTP_PATH_MAX];

	ensure_keys();
	token = mint_token();
	cr_assert_not_null(token, "mint token");
	r = rc_router_new("/restconf");
	cr_assert_not_null(r, "router up");
	/* Write into factory-default: 405 operation-not-supported
	 * (RFC 8527 §3.2 — read-only by nature, RFC 8808 §3). */
	memset(&resp, 0, sizeof(resp));
	snprintf(path, sizeof(path),
		"/restconf/ds/ietf-factory-default:factory-default/ietf-netconf-acm:nacm/enable-nacm");
	do_req(r, "PUT", path,
		"{\"ietf-netconf-acm:nacm\":{\"enable-nacm\":false}}", token,
		&resp);
	cr_assert_eq(resp.status, 405, "factory-default write refused");
	/* Error body needs ietf-restconf installed in the sysrepo repo
	 * (CI installs it via cmake --install / setup.sh); a missing body
	 * must fail here, not segfault in strstr. */
	cr_assert_not_null(resp.body, "factory-default 405 has an error body");
	cr_assert_not_null(strstr(( const char * )resp.body,
		    "operation-not-supported"),
		"operation-not-supported tag");
	resp_free(&resp);
	/* Read of the empty datastore answers 200 with an empty body,
	 * not 405. */
	memset(&resp, 0, sizeof(resp));
	snprintf(path, sizeof(path),
		"/restconf/ds/ietf-factory-default:factory-default/ietf-interfaces:interfaces");
	do_req(r, "GET", path, NULL, token, &resp);
	cr_assert_eq(resp.status, 200, "factory-default read succeeds");
	resp_free(&resp);
	rc_router_free(r);
	free(token);
}

Test(Datastores, intended_is_backend_gap_404)
{
	rc_router_t *r;
	char *token;
	rc_http_response_t resp;

	ensure_keys();
	token = mint_token();
	cr_assert_not_null(token, "mint token");
	r = rc_router_new("/restconf");
	cr_assert_not_null(r, "router up");
	memset(&resp, 0, sizeof(resp));
	do_req(r, "GET",
		"/restconf/ds/ietf-datastores:intended/ietf-interfaces:interfaces",
		NULL, token, &resp);
	cr_assert_eq(resp.status, 404, "intended read: backend gap");
	resp_free(&resp);
	rc_router_free(r);
	free(token);
}

/* Store-level: factory-default rejects edits directly (sysrepo). */
Test(Datastores, store_factory_default_rejects_edit)
{
	rc_store_t *store = NULL;
	rc_store_session_t *sess = NULL;
	int rc;

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_session_start(store, RC_DS_FACTORY_DEFAULT, &sess) != 0) {
		rc_store_disconnect(store);
		cr_skip("factory-default session unavailable");
	}
	rc = sr_set_item_str(( sr_session_ctx_t * )
		    rc_store_session_raw(sess),
		    "/ietf-netconf-acm:nacm/enable-nacm", "false", NULL,
		    SR_EDIT_DEFAULT);
	/* Staging may be accepted, but apply must fail (read-only DS). */
	if (rc == SR_ERR_OK) {
		rc = sr_apply_changes(( sr_session_ctx_t * )
			    rc_store_session_raw(sess), 0);
		cr_assert_neq(rc, SR_ERR_OK, "factory-default apply refused");
	} else {
		cr_assert_neq(rc, SR_ERR_OK, "factory-default edit refused");
	}
	rc_store_session_stop(sess);
	rc_store_disconnect(store);
}

static rc_http_request_t
gate_req(const char *method, const char *path, const char *token)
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
	return req;
}

/* Pre-body gate: bodyless methods drop the body without any
 * validation; body-bearing methods need a valid Bearer token.
 * Dispatch re-validates either way. */
Test(Datastores, body_gate_public_and_authenticated)
{
	rc_router_t *r;
	char *token;
	rc_http_request_t req;

	ensure_keys();
	token = mint_token();
	cr_assert_not_null(token, "mint token");
	r = rc_router_new("/restconf");
	cr_assert_not_null(r, "router up");

	req = gate_req("OPTIONS", "/restconf/data", NULL);
	cr_assert_eq(rc_router_body_gate(&req, r), 0,
		"OPTIONS is bodyless → drop, no token consulted");
	req = gate_req("GET", "/.well-known/host-meta", NULL);
	cr_assert_eq(rc_router_body_gate(&req, r), 0,
		"host-meta is bodyless → drop, no token consulted");
	req = gate_req("GET", "/restconf/data", token);
	cr_assert_eq(rc_router_body_gate(&req, r), 0,
		"GET with a valid token still drops the body");
	req = gate_req("PUT", "/restconf/data", NULL);
	cr_assert_eq(rc_router_body_gate(&req, r), 0, "no token → drop");
	req = gate_req("PUT", "/restconf/data", "not-a-jwt");
	cr_assert_eq(rc_router_body_gate(&req, r), 0, "bad token → drop");
	req = gate_req("GET", "/restconf", NULL);
	cr_assert_eq(rc_router_body_gate(&req, r), 0,
		"root requires auth");
	req = gate_req("PUT", "/restconf/data", token);
	cr_assert_eq(rc_router_body_gate(&req, r), 1, "valid token → keep");

	rc_router_free(r);
	free(token);
}
