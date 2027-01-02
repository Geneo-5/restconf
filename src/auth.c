/*
 * auth — JWT bearer validation (libjwt). Profile: doc/jwt-profile.md.
 *
 * Selection is maison by design (profile rule 3): the unverified "iss" claim
 * is read to pick the key — it never authorizes anything. Verification is
 * libjwt's, with the claims re-checked and the signature verified.
 */

#define _POSIX_C_SOURCE 200809L

#include <json-c/json.h>
#include <jwt.h>
#if RESTCONF_JWT_KEYRING
#include <keyutils.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "auth.h"

#ifndef RESTCONF_JWT_ALG
#define RESTCONF_JWT_ALG "HS256"
#endif
#ifndef RESTCONF_JWT_KEYRING_ROOT
#define RESTCONF_JWT_KEYRING_ROOT "restconf"
#endif
#ifndef RESTCONF_JWT_MAX_SIZE
#define RESTCONF_JWT_MAX_SIZE 16384
#endif
#ifndef RESTCONF_JWT_KEYRING
#define RESTCONF_JWT_KEYRING 1
#endif
#ifndef RESTCONF_JWT_FILE_KEY_DIR
#define RESTCONF_JWT_FILE_KEY_DIR "test-keys"
#endif

/* Key description limit for add_key(2)/keyctl_search(2): 4096 bytes
 * including the NUL terminator. The 32-byte limit applies to the type
 * parameter, not to the description. */
#define RC_ISS_MAX      4095
#define RC_KID_MAX      64      /* profile bound on the protected "kid" */
#define RC_KEY_MAX      512     /* symmetric key payload bound */
#define RC_AUD          "restconf"

static void
rc_wipe(void *buf, size_t len)
{
	if (!buf) {
		return;
	}
	memset(buf, 0, len);
	__asm__ volatile("" : : : "memory");
}

static jwt_alg_t
rc_alg_from_name(const char *name)
{
	if (strcmp(name, "HS256") == 0) {
		return JWT_ALG_HS256;
	}
	if (strcmp(name, "HS384") == 0) {
		return JWT_ALG_HS384;
	}
	if (strcmp(name, "HS512") == 0) {
		return JWT_ALG_HS512;
	}
	return JWT_ALG_INVAL;
}

static int
rc_b64_digit(char c)
{
	if ((c >= 'A') && (c <= 'Z')) {
		return c - 'A';
	}
	if ((c >= 'a') && (c <= 'z')) {
		return c - 'a' + 26;
	}
	if ((c >= '0') && (c <= '9')) {
		return c - '0' + 52;
	}
	if (c == '-') {
		return 62;
	}
	if (c == '_') {
		return 63;
	}
	return -1;
}

static int
rc_b64url_decode(const char *in, size_t in_len, char *out, size_t cap,
	size_t *out_len)
{
	size_t j = 0;
	int val = 0, bits = 0;

	for (size_t i = 0; i < in_len; i++) {
		if (in[i] == '=') {
			break;
		}
		int d = rc_b64_digit(in[i]);

		if (d < 0) {
			return -1;
		}
		val = (val << 6) | d;
		bits += 6;
		if (bits >= 8) {
			bits -= 8;
			if (j >= cap) {
				return -1;
			}
			out[j++] = ( char )((val >> bits) & 0xff);
			val &= (1 << bits) - 1;
		}
	}
	*out_len = j;
	return 0;
}

/* Decode segment `segment` (0 = protected header, 1 = payload) of a
 * three-segment token. Unverified: selection only, never authorization. */
static int
rc_decode_segment(const char *token, int segment, char **out, size_t *out_len)
{
	const char *seg = token;
	const char *end;

	for (int i = 0; i < segment; i++) {
		seg = strchr(seg, '.');

		if (!seg) {
			return -1;
		}
		seg++;
	}
	end = strchr(seg, '.');

	/* Only the last segment must be followed by no further dot; the
	 * header segment is legitimately followed by the payload dot. */
	if (!end || ((segment == 1) && strchr(end + 1, '.'))) {
		return -1;
	}
	size_t len = ( size_t )(end - seg);
	char *buf = malloc(len + 1);

	if (!buf) {
		return -1;
	}
	size_t dlen;

	if (rc_b64url_decode(seg, len, buf, len + 1, &dlen)) {
		free(buf);
		return -1;
	}
	buf[dlen] = '\0';
	*out = buf;
	*out_len = dlen;
	return 0;
}

static int
rc_json_field(const char *json, const char *name, char *out, size_t cap)
{
	struct json_object *root = json_tokener_parse(json);

	if (!root) {
		return -1;
	}
	struct json_object *obj = json_object_object_get(root, name);
	const char *str = obj ? json_object_get_string(obj) : NULL;
	size_t len = str ? strlen(str) : 0;

	if (!str || (len == 0) || (len >= cap)) {
		json_object_put(root);
		return -1;
	}
	memcpy(out, str, len + 1);
	json_object_put(root);
	return 0;
}

static int
rc_payload_iss(const char *token, char *iss, size_t cap)
{
	char *payload = NULL;
	size_t dlen;
	int rc = rc_decode_segment(token, 1, &payload, &dlen);

	if (rc) {
		return -1;
	}
	rc = rc_json_field(payload, "iss", iss, cap);
	free(payload);
	return rc;
}

static int
rc_header_kid(const char *token, char *kid, size_t cap)
{
	char *header = NULL;
	size_t dlen;
	int rc = rc_decode_segment(token, 0, &header, &dlen);

	if (rc) {
		return -1;
	}
	rc = rc_json_field(header, "kid", kid, cap);
	free(header);
	return rc;
}

static int
rc_kid_valid(const char *kid)
{
	size_t len = strlen(kid);

	if ((len == 0) || (len > RC_KID_MAX)) {
		return 0;
	}
	static const char allowed[] =
	        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-";

	for (size_t i = 0; i < len; i++) {
		if (!strchr(allowed, kid[i])) {
			return 0;
		}
	}
	return 1;
}

#if RESTCONF_JWT_KEYRING

static int
rc_key_read(const char *iss, const char *kid, const char *alg_name,
	unsigned char *buf, size_t cap, size_t *len_out)
{
	char desc[RC_ISS_MAX + RC_KID_MAX + 2];
	int n = snprintf(desc, sizeof(desc), "%s:%s", alg_name, kid);

	if ((n < 0) || (( size_t )n >= sizeof(desc))) {
		return -1;
	}
	long root = keyctl_search(KEY_SPEC_USER_KEYRING, "keyring",
		    RESTCONF_JWT_KEYRING_ROOT, 0);

	if (root == -1) {
		return -1;
	}
	long sub = keyctl_search(( key_serial_t )root, "keyring", iss, 0);

	if (sub == -1) {
		return -1;
	}
	long key = keyctl_search(( key_serial_t )sub, "user", desc, 0);

	if (key == -1) {
		return -1;
	}
	long got = keyctl_read(( key_serial_t )key, ( char * )buf, cap);

	if ((got <= 0) || (( size_t )got > cap)) {
		rc_wipe(buf, cap);
		return -1;
	}
	*len_out = ( size_t )got;
	return 0;
}

#else /* test-only file backend (CI) — never for production */

static int
rc_hex_nibble(char c)
{
	if ((c >= '0') && (c <= '9')) {
		return c - '0';
	}
	if ((c >= 'a') && (c <= 'f')) {
		return c - 'a' + 10;
	}
	if ((c >= 'A') && (c <= 'F')) {
		return c - 'A' + 10;
	}
	return -1;
}

static size_t
rc_hex_trim(const char *hex, size_t hex_len)
{
	while ((hex_len > 0) &&
	        (hex[hex_len - 1] == '\n' || hex[hex_len - 1] == '\r' ||
	        hex[hex_len - 1] == ' ' || hex[hex_len - 1] == '\t')) {
		hex_len--;
	}
	return hex_len;
}

static int
rc_hex_byte(const char *hex, size_t i, unsigned char *out)
{
	int hi = rc_hex_nibble(hex[2 * i]);
	int lo = rc_hex_nibble(hex[2 * i + 1]);

	if ((hi < 0) || (lo < 0)) {
		return -1;
	}
	*out = ( unsigned char )((hi << 4) | lo);
	return 0;
}

static int
rc_hex_decode(const char *hex, size_t hex_len, unsigned char *out, size_t cap,
	size_t *out_len)
{
	hex_len = rc_hex_trim(hex, hex_len);

	if ((hex_len % 2) != 0) {
		return -1;
	}
	size_t n = hex_len / 2;

	if (n > cap) {
		return -1;
	}
	for (size_t i = 0; i < n; i++) {
		if (rc_hex_byte(hex, i, &out[i])) {
			return -1;
		}
	}
	*out_len = n;
	return 0;
}

static int
rc_hex_encode(const char *in, char *out, size_t cap)
{
	static const char digits[] = "0123456789abcdef";
	size_t len = strlen(in);

	if ((len * 2 + 1) > cap) {
		return -1;
	}
	for (size_t i = 0; i < len; i++) {
		out[2 * i] = digits[( unsigned char )in[i] >> 4];
		out[2 * i + 1] = digits[( unsigned char )in[i] & 0x0f];
	}
	out[2 * len] = '\0';
	return 0;
}

static int
rc_key_read(const char *iss, const char *kid, const char *alg_name,
	unsigned char *buf, size_t cap, size_t *len_out)
{
	char hex_iss[2 * RC_ISS_MAX + 1];

	if (rc_hex_encode(iss, hex_iss, sizeof(hex_iss))) {
		return -1;
	}
	char path[4096];
	int n = snprintf(path, sizeof(path), "%s/%s/%s_%s",
		    RESTCONF_JWT_FILE_KEY_DIR, hex_iss, alg_name, kid);

	if ((n < 0) || (( size_t )n >= sizeof(path))) {
		return -1;
	}
	FILE *f = fopen(path, "rbe"); /* close-on-exec */

	if (!f) {
		return -1;
	}
	/* hex of RC_KEY_MAX bytes, plus slack for a trailing newline */
	size_t hex_cap = 2 * RC_KEY_MAX + 16;
	char *hex = malloc(hex_cap + 1);

	if (!hex) {
		fclose(f);
		return -1;
	}
	size_t rd = fread(hex, 1, hex_cap, f);

	fclose(f);
	hex[rd] = '\0';
	if (rd >= hex_cap) {
		rc_wipe(hex, rd + 1);
		free(hex);
		return -1;
	}
	int rc = rc_hex_decode(hex, rd, buf, cap, len_out);

	rc_wipe(hex, rd + 1);
	free(hex);
	return rc;
}

#endif

static int
rc_ring_build(const unsigned char *buf, size_t len, jwk_set_t **ring_out,
	const jwk_item_t **item_out)
{
	jwk_set_t *ring = jwks_create_fromkey(( const char * )buf, len,
		    JWK_KEY_TRY_HMAC);

	if (!ring) {
		return -1;
	}
	if (jwks_error(ring)) {
		jwks_free(ring);
		return -1;
	}
	if (jwks_item_count(ring) != 1) {
		jwks_free(ring);
		return -1;
	}
	const jwk_item_t *item = jwks_item_get(ring, 0);

	if (!item || jwks_item_error(item)) {
		jwks_free(ring);
		return -1;
	}
	*ring_out = ring;
	*item_out = item;
	return 0;
}

static int
rc_checker_setup(jwt_checker_t *checker, const jwk_item_t *item, jwt_alg_t alg)
{
	jwt_alg_t algs[] = {alg};
	const char *required[] = {"iss", "sub", "exp", "aud"};

	if (jwt_checker_setalgs(checker, algs, 1)) {
		return -1;
	}
	if (jwt_checker_require(checker, required, 4)) {
		return -1;
	}
	if (jwt_checker_setmaxsize(checker, RESTCONF_JWT_MAX_SIZE)) {
		return -1;
	}
	if (jwt_checker_expect_typ(checker, "at+jwt")) {
		return -1;
	}
	if (jwt_checker_setkey(checker, alg, item)) {
		return -1;
	}
	return 0;
}

/* Optional owner claim "nc-id" (doc/jwt-profile.md): uint32 per edit
 * session, absent means 0. A present claim that is not an integer in
 * [0, UINT32_MAX] rejects the token — a malformed session id must not
 * silently degrade to 0. */
static int
rc_extract_nc_id(jwt_t *jwt, uint32_t *out)
{
	jwt_value_t nc_id = {0};

	jwt_set_GET_INT(&nc_id, "nc-id");
	switch (jwt_claim_get(jwt, &nc_id)) {
	case JWT_VALUE_ERR_NONE:
		if ((nc_id.int_val < 0) ||
		        (( uint64_t )nc_id.int_val > UINT32_MAX)) {
			return -1;
		}
		*out = ( uint32_t )nc_id.int_val;
		return 0;
	case JWT_VALUE_ERR_NOEXIST:
		*out = 0;
		return 0;
	default:
		return -1;
	}
}

static int
rc_aud_array_ok(const char *json)
{
	struct json_object *root = json_tokener_parse(json);

	if (!root || (json_object_get_type(root) != json_type_array)) {
		if (root) {
			json_object_put(root);
		}
		return 0;
	}
	int ok = 0;
	size_t n = json_object_array_length(root);

	for (size_t i = 0; i < n; i++) {
		struct json_object *obj = json_object_array_get_idx(root, i);
		const char *str = obj ? json_object_get_string(obj) : NULL;

		if (!obj || (json_object_get_type(obj) != json_type_string) ||
		        !str) {
			ok = -1;
			break;
		}
		if (strcmp(str, RC_AUD) == 0) {
			ok = 1;
		}
	}
	json_object_put(root);
	return ok > 0;
}

static int
rc_aud_ok(jwt_t *jwt)
{
	jwt_value_t aud = {0};

	aud.type = JWT_VALUE_STR;
	aud.name = "aud";
	switch (jwt_claim_get(jwt, &aud)) {
	case JWT_VALUE_ERR_NONE:
		return aud.str_val && strcmp(aud.str_val, RC_AUD) == 0;
	case JWT_VALUE_ERR_TYPE:
		break;
	default:
		return 0;
	}
	jwt_value_t arr = {0};

	arr.type = JWT_VALUE_JSON;
	arr.name = "aud";
	if ((jwt_claim_get(jwt, &arr) != JWT_VALUE_ERR_NONE) || !arr.json_val) {
		return 0;
	}
	int ok = rc_aud_array_ok(arr.json_val);

	free(arr.json_val);
	return ok;
}

/* Fetch a required string claim; empty values are rejected (an empty
 * sub is no identity and would only fail later in rc_nacm_set_user()
 * as a 500, so reject it here as 401). */
static int
rc_required_str_claim(jwt_t *jwt, const char *name, jwt_value_t *out)
{
	jwt_value_t claim = {
		.type = JWT_VALUE_STR, .name = ( char * )name, .replace = 0,
		.pretty = 0, .error = 0
	};

	if ((jwt_claim_get(jwt, &claim) != JWT_VALUE_ERR_NONE) ||
	        !claim.str_val || (claim.str_val[0] == '\0')) {
		return -1;
	}
	*out = claim;
	return 0;
}

static int
rc_extract(jwt_t *jwt, rc_identity_t *identity)
{
	jwt_value_t sub = {0};
	jwt_value_t iss = {0};

	if (rc_required_str_claim(jwt, "sub", &sub) != 0) {
		return -1;
	}
	if (rc_required_str_claim(jwt, "iss", &iss) != 0) {
		return -1;
	}
	if (!rc_aud_ok(jwt)) {
		return -1;
	}
	if (rc_extract_nc_id(jwt, &identity->nc_id) != 0) {
		return -1;
	}
	identity->sub = strdup(sub.str_val);
	identity->iss = strdup(iss.str_val);
	identity->alg = strdup(jwt_alg_str(jwt_get_alg(jwt)));
	if (!identity->sub || !identity->iss || !identity->alg) {
		return -1;
	}
	return 0;
}

static const char *
rc_bearer_token(const char *authorization)
{
	if (!authorization) {
		return NULL;
	}
	size_t len = strlen(authorization);

	if ((len < 7) || (strncasecmp(authorization, "bearer", 6) != 0)) {
		return NULL;
	}
	if (authorization[6] != ' ') {
		return NULL;
	}
	const char *token = authorization + 7;

	if (*token == '\0') {
		return NULL;
	}
	return token;
}

static int
rc_select_key(const char *token, unsigned char *key, size_t cap,
	size_t *len_out)
{
	char iss[RC_ISS_MAX + 1];
	char kid[RC_KID_MAX + 1];

	if (rc_payload_iss(token, iss, sizeof(iss))) {
		return -1;
	}
	if (rc_header_kid(token, kid, sizeof(kid)) || !rc_kid_valid(kid)) {
		return -1;
	}
	return rc_key_read(iss, kid, RESTCONF_JWT_ALG, key, cap, len_out);
}

static int
rc_verify(const char *token, const unsigned char *key, size_t key_len,
	rc_identity_t *identity)
{
	jwk_set_t *ring = NULL;
	const jwk_item_t *item = NULL;

	if (rc_ring_build(key, key_len, &ring, &item)) {
		return -1;
	}

	jwt_alg_t alg = rc_alg_from_name(RESTCONF_JWT_ALG);

	if (alg == JWT_ALG_INVAL) {
		jwks_free(ring);
		return -1;
	}

	jwt_checker_t *checker = jwt_checker_new();

	if (!checker) {
		jwks_free(ring);
		return -1;
	}
	int given_to_checker = 0;

	if (rc_checker_setup(checker, item, alg) == 0) {
		given_to_checker = 1;
	}
	int rc = -1;

	if (given_to_checker && (jwt_checker_verify(checker, token) == 0)) {
		jwt_t *verified = jwt_checker_verified_jwt(checker);

		if (verified && (rc_extract(verified, identity) == 0)) {
			rc = 0;
		}
	}
	jwt_checker_free(checker);
	/* The checker borrows the ring; the caller owns it. */
	jwks_free(ring);
	return rc;
}

int
rc_auth_validate(const char *authorization, rc_identity_t *identity)
{
	memset(identity, 0, sizeof(*identity));

	const char *token = rc_bearer_token(authorization);

	if (!token || (strlen(token) > RESTCONF_JWT_MAX_SIZE)) {
		return -1;
	}

	unsigned char key[RC_KEY_MAX];
	size_t key_len;

	if (rc_select_key(token, key, sizeof(key), &key_len)) {
		return -1;
	}

	int rc = rc_verify(token, key, key_len, identity);

	rc_wipe(key, sizeof(key));
	if (rc != 0) {
		rc_identity_free(identity);
	}
	return rc;
}

void
rc_identity_free(rc_identity_t *identity)
{
	if (!identity) {
		return;
	}
	free(identity->sub);
	free(identity->iss);
	free(identity->alg);
	identity->sub = NULL;
	identity->iss = NULL;
	identity->alg = NULL;
}
