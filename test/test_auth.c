/*
 * Unit tests — auth layer (JWT bearer validation, file backend).
 * Tokens are minted in-test with libjwt; keys live in "test-keys" (the
 * RESTCONF_JWT_FILE_KEY_DIR forced by the test build — never production).
 * ctest runs with the build dir as cwd, so the directory is created there.
 */

#include <criterion/criterion.h>
#include <errno.h>
#include <jwt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "auth.h"

static const unsigned char TEST_KEY[32] = {
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
};

static const unsigned char OTHER_KEY[32] = {
	0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88,
	0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00,
	0xff, 0xee, 0xdd, 0xcc, 0xbb, 0xaa, 0x99, 0x88,
	0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0x00
};

static void
ensure_keys(void)
{
	if ((mkdir("test-keys", 0755) != 0) && (errno != EEXIST)) {
		perror("mkdir test-keys");
	}
	if ((mkdir("test-keys/6973737565722d61", 0755) != 0) &&
	        (errno != EEXIST)) {
		perror("mkdir test-keys/hex(issuer-a)");
	}
	/* Tests run in parallel — write to a private temp and rename so a
	 * concurrent rc_auth_validate never sees a truncated key file. */
	char tmp[256];

	snprintf(tmp, sizeof(tmp),
		"test-keys/6973737565722d61/.HS256_key-1.%d.tmp", getpid());
	FILE *f = fopen(tmp, "w");

	cr_assert_not_null(f, "open issuer-a key temp file");
	for (size_t i = 0; i < sizeof(TEST_KEY); i++) {
		fprintf(f, "%02x", TEST_KEY[i]);
	}
	fprintf(f, "\n");
	fclose(f);
	cr_assert_eq(rename(tmp, "test-keys/6973737565722d61/HS256_key-1"), 0,
		"rename issuer-a key file");
}

/* Mint a token. set_sub/set_exp control claim presence; typ defaults to
 * "at+jwt". Returns a malloc'd token (caller frees) or NULL. */
static char *
mint_full(const char *iss, const char *sub, int set_sub, int set_exp,
	int exp_offset, const char *typ, const unsigned char *key,
	size_t keylen, int nc_kind, long nc_id, const char *kid,
	const char *aud)
{
	jwk_set_t *ring = jwks_create_fromkey(( const char * )key, keylen,
		    JWK_KEY_TRY_HMAC);

	if (!ring) {
		return NULL;
	}
	const jwk_item_t *item = jwks_item_get(ring, 0);
	jwt_builder_t *b = jwt_builder_new();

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
	jwt_builder_settyp(b, typ ? typ : "at+jwt");

	if (kid) {
		jwt_value_t kidv;

		jwt_set_SET_STR(&kidv, "kid", kid);
		kidv.replace = 1;
		jwt_builder_header_set(b, &kidv);
	}
	if (aud && (aud[0] == '[')) {
		jwt_value_t audv;

		jwt_set_SET_JSON(&audv, "aud", ( char * )aud);
		audv.replace = 1;
		jwt_builder_claim_set(b, &audv);
	} else if (aud) {
		jwt_value_t audv;

		jwt_set_SET_STR(&audv, "aud", aud);
		audv.replace = 1;
		jwt_builder_claim_set(b, &audv);
	}

	jwt_value_t issv;

	jwt_set_SET_STR(&issv, "iss", iss);
	issv.replace = 1;
	jwt_builder_claim_set(b, &issv);

	if (set_sub && sub) {
		jwt_value_t subv;

		jwt_set_SET_STR(&subv, "sub", sub);
		subv.replace = 1;
		jwt_builder_claim_set(b, &subv);
	}
	if (set_exp) {
		jwt_builder_time_offset(b, JWT_CLAIM_EXP, exp_offset);
	}
	if (nc_kind == 1) {
		jwt_value_t nc;

		jwt_set_SET_INT(&nc, "nc-id", nc_id);
		nc.replace = 1;
		jwt_builder_claim_set(b, &nc);
	} else if (nc_kind == 2) {
		jwt_value_t nc;

		jwt_set_SET_STR(&nc, "nc-id", "42");
		nc.replace = 1;
		jwt_builder_claim_set(b, &nc);
	}
	char *tok = jwt_builder_generate(b);

	jwt_builder_free(b);
	jwks_free(ring);
	return tok;
}

/* Default mint: kid "key-1", aud "restconf" (the profile target). */
static char *
mint(const char *iss, const char *sub, int set_sub, int set_exp,
	int exp_offset, const char *typ, const unsigned char *key,
	size_t keylen, int nc_kind, long nc_id)
{
	return mint_full(iss, sub, set_sub, set_exp, exp_offset, typ, key,
		    keylen, nc_kind, nc_id, "key-1", "restconf");
}

/* Build "Authorization: Bearer <token>" into a malloc'd buffer. */
static char *
bearer(const char *token)
{
	size_t cap = strlen(token) + 8;
	char *h = malloc(cap);

	cr_assert_not_null(h, "bearer buffer");
	snprintf(h, cap, "Bearer %s", token);
	return h;
}

/* Hand-craft a token from arbitrary payload/signature strings. */
static char *
craft(const char *payload_b64, const char *extra)
{
	size_t cap = strlen(payload_b64) + strlen(extra) + 16;
	char *t = malloc(cap);

	cr_assert_not_null(t, "craft buffer");
	snprintf(t, cap, "eyJhbGciOiJIUzI1NiJ9.%s.%s", payload_b64, extra);
	return t;
}

/* base64url-encode a short string (no padding). */
static char *
b64url(const char *in)
{
	size_t len = strlen(in);
	size_t out_cap = 4 * ((len + 2) / 3) + 1;
	char *out = malloc(out_cap);
	const char *alpha =
	        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	size_t i = 0, j = 0;

	cr_assert_not_null(out, "b64url buffer");
	while (i < len) {
		uint8_t b0 = ( uint8_t )in[i++];
		uint8_t b1 = 0, b2 = 0;
		int have = 1;

		if (i < len) {
			b1 = ( uint8_t )in[i++];
			have = 2;
		}
		if (i < len) {
			b2 = ( uint8_t )in[i++];
			have = 3;
		}
		out[j++] = alpha[b0 >> 2];
		out[j++] = alpha[((b0 & 0x03) << 4) | (b1 >> 4)];
		if (have >= 2) {
			out[j++] = alpha[((b1 & 0x0f) << 2) | (b2 >> 6)];
		}
		if (have >= 3) {
			out[j++] = alpha[b2 & 0x3f];
		}
	}
	out[j] = '\0';
	return out;
}

Test(Auth, valid_token_yields_identity)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint valid token");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), 0, "valid token accepted");
	cr_assert_str_eq(id.sub, "user-1", "sub claim");
	cr_assert_str_eq(id.iss, "issuer-a", "iss claim");
	cr_assert_str_eq(id.alg, "HS256", "alg");
	rc_identity_free(&id);
	cr_assert_null(id.sub, "sub freed");
	cr_assert_null(id.iss, "iss freed");
	cr_assert_null(id.alg, "alg freed");
	free(h);
	free(tok);
}

Test(Auth, null_header_rejected)
{
	ensure_keys();
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(NULL, &id), -1, "NULL rejected");
}

Test(Auth, scheme_only_rejected)
{
	ensure_keys();
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate("Bearer", &id), -1,
		"scheme without token rejected");
}

Test(Auth, wrong_scheme_rejected)
{
	ensure_keys();
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate("Basic dGVzdA==", &id), -1,
		"Basic rejected");
}

Test(Auth, empty_token_rejected)
{
	ensure_keys();
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate("Bearer ", &id), -1,
		"empty token rejected");
}

Test(Auth, wrong_key_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, OTHER_KEY,
		    sizeof(OTHER_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token with wrong key");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "wrong key rejected");
	free(h);
	free(tok);
}

Test(Auth, missing_sub_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", NULL, 0, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token without sub");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "missing sub rejected");
	free(h);
	free(tok);
}

Test(Auth, empty_sub_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token with empty sub");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "empty sub rejected");
	free(h);
	free(tok);
}

Test(Auth, missing_exp_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 0, 0, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token without exp");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "missing exp rejected");
	free(h);
	free(tok);
}

Test(Auth, expired_token_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, -60, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint expired token");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "expired token rejected");
	free(h);
	free(tok);
}

Test(Auth, wrong_typ_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, "JWT", TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token with wrong typ");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "wrong typ rejected");
	free(h);
	free(tok);
}

Test(Auth, unknown_issuer_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-unknown", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint token for unknown issuer");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "unknown issuer rejected");
	free(h);
	free(tok);
}

Test(Auth, oversized_token_rejected)
{
	ensure_keys();
	static char big_sub[20000];

	memset(big_sub, 'u', sizeof(big_sub) - 1);
	big_sub[sizeof(big_sub) - 1] = '\0';
	char *tok = mint("issuer-a", big_sub, 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);

	cr_assert_not_null(tok, "mint oversized token");
	cr_assert_gt(strlen(tok), 16384, "token exceeds max size");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "oversized token rejected");
	free(h);
	free(tok);
}

Test(Auth, four_segment_token_rejected)
{
	char *payload =
	        b64url(
		    "{\"iss\":\"issuer-a\",\"sub\":\"user-1\",\"exp\":9999999999}");
	char *tok = craft(payload, "sig.extra");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1,
		"four-segment token rejected");
	free(h);
	free(tok);
	free(payload);
}

Test(Auth, non_string_iss_rejected)
{
	char *payload =
	        b64url("{\"iss\":123,\"sub\":\"user-1\",\"exp\":9999999999}");
	char *tok = craft(payload, "sig");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1,
		"non-string iss rejected");
	free(h);
	free(tok);
	free(payload);
}

Test(Auth, invalid_base64url_rejected)
{
	char *tok = craft("!!!not-base64!!!", "sig");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1,
		"invalid base64url rejected");
	free(h);
	free(tok);
}

Test(Auth, nc_id_extracted_when_present)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 1, 424242);
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint nc-id token");
	cr_assert_eq(rc_auth_validate(h, &id), 0, "nc-id token accepted");
	cr_assert_eq(id.nc_id, 424242u, "nc-id propagated");
	rc_identity_free(&id);
	free(h);
	free(tok);
}

Test(Auth, nc_id_absent_defaults_zero)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0);
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token without nc-id");
	cr_assert_eq(rc_auth_validate(h, &id), 0, "absent nc-id tolerated");
	cr_assert_eq(id.nc_id, 0u, "absent nc-id reads 0");
	rc_identity_free(&id);
	free(h);
	free(tok);
}

Test(Auth, nc_id_negative_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 1, -1);
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint negative nc-id");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "negative nc-id rejected");
	free(h);
	free(tok);
}

Test(Auth, nc_id_string_type_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 2, 0);
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint string nc-id");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "string nc-id rejected");
	free(h);
	free(tok);
}

Test(Auth, missing_aud_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "key-1", NULL);
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token without aud");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "missing aud rejected");
	free(h);
	free(tok);
}

Test(Auth, wrong_aud_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "key-1", "static-site");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with foreign aud");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "foreign aud rejected");
	free(h);
	free(tok);
}

Test(Auth, aud_array_containing_restconf_accepted)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "key-1",
		    "[\"static-site\", \"restconf\"]");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with aud array");
	cr_assert_eq(rc_auth_validate(h, &id), 0,
		"aud array containing restconf accepted");
	cr_assert_str_eq(id.sub, "user-1", "sub claim");
	rc_identity_free(&id);
	free(h);
	free(tok);
}

Test(Auth, aud_array_without_restconf_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "key-1", "[\"static-site\"]");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with foreign aud array");
	cr_assert_eq(rc_auth_validate(h, &id), -1,
		"aud array without restconf rejected");
	free(h);
	free(tok);
}

Test(Auth, missing_kid_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, NULL, "restconf");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token without kid");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "missing kid rejected");
	free(h);
	free(tok);
}

Test(Auth, unknown_kid_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "key-unknown", "restconf");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with unknown kid");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "unknown kid rejected");
	free(h);
	free(tok);
}

Test(Auth, malformed_kid_rejected)
{
	ensure_keys();
	char *tok = mint_full("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY), 0, 0, "../key-1", "restconf");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with traversal kid");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "malformed kid rejected");
	free(h);
	free(tok);
}

Test(Auth, traversal_iss_rejected)
{
	ensure_keys();
	char *tok = mint_full("../6973737565722d61", "user-1", 1, 1, 3600, NULL,
		    TEST_KEY, sizeof(TEST_KEY), 0, 0, "key-1",
		    "restconf");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_not_null(tok, "mint token with traversal iss");
	cr_assert_eq(rc_auth_validate(h, &id), -1, "traversal iss rejected");
	free(h);
	free(tok);
}
