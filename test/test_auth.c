/*
 * Unit tests — auth layer (JWT bearer validation, file backend).
 * Tokens are minted in-test with libjwt; keys live in "test-keys" (the
 * RESTCONF_JWT_FILE_KEY_DIR forced by the test build — never production).
 * ctest runs with the build dir as cwd, so the directory is created there.
 */

#include <criterion/criterion.h>
#include <errno.h>
#include <jwt.h>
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
	/* Tests run in parallel — write to a private temp and rename so a
	 * concurrent rc_auth_validate never sees a truncated key file. */
	char tmp[256];

	snprintf(tmp, sizeof(tmp), "test-keys/.issuer-a.%d.tmp", getpid());
	FILE *f = fopen(tmp, "w");

	cr_assert_not_null(f, "open issuer-a key temp file");
	for (size_t i = 0; i < sizeof(TEST_KEY); i++) {
		fprintf(f, "%02x", TEST_KEY[i]);
	}
	fprintf(f, "\n");
	fclose(f);
	cr_assert_eq(rename(tmp, "test-keys/issuer-a"), 0,
		"rename issuer-a key file");
}

/* Mint a token. set_sub/set_exp control claim presence; typ defaults to
 * "at+jwt". Returns a malloc'd token (caller frees) or NULL. */
static char *
mint(const char *iss, const char *sub, int set_sub, int set_exp,
	int exp_offset, const char *typ, const unsigned char *key,
	size_t keylen)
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
	char *tok = jwt_builder_generate(b);

	jwt_builder_free(b);
	jwks_free(ring);
	return tok;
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

Test(Auth, valid_token_yields_identity)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 1, 3600, NULL, TEST_KEY,
		    sizeof(TEST_KEY));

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
		    sizeof(OTHER_KEY));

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
		    sizeof(TEST_KEY));

	cr_assert_not_null(tok, "mint token without sub");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "missing sub rejected");
	free(h);
	free(tok);
}

Test(Auth, missing_exp_rejected)
{
	ensure_keys();
	char *tok = mint("issuer-a", "user-1", 1, 0, 0, NULL, TEST_KEY,
		    sizeof(TEST_KEY));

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
		    sizeof(TEST_KEY));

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
		    sizeof(TEST_KEY));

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
		    sizeof(TEST_KEY));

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
		    sizeof(TEST_KEY));

	cr_assert_not_null(tok, "mint oversized token");
	cr_assert_gt(strlen(tok), 16384, "token exceeds max size");
	char *h = bearer(tok);
	rc_identity_t id;

	cr_assert_eq(rc_auth_validate(h, &id), -1, "oversized token rejected");
	free(h);
	free(tok);
}
