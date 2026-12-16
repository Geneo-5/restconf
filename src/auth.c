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

#define RC_ISS_MAX      31      /* kernel key description limit minus NUL */
#define RC_KEY_MAX      512     /* symmetric key payload bound */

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
rc_b64url_decode(const char *in, size_t in_len, char *out, size_t cap, size_t *out_len)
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
            out[j++] = (char)((val >> bits) & 0xff);
            val &= (1 << bits) - 1;
        }
    }
    *out_len = j;
    return 0;
}

static int rc_iss_from_payload(const char *payload, char *iss, size_t cap);

static int
rc_payload_iss(const char *token, char *iss, size_t cap)
{
    const char *p1 = strchr(token, '.');

    if (!p1) {
        return -1;
    }
    const char *p2 = strchr(p1 + 1, '.');

    if (!p2 || strchr(p2 + 1, '.')) {
        return -1;
    }

    size_t plen = (size_t)(p2 - (p1 + 1));
    char *payload = malloc(plen + 1);

    if (!payload) {
        return -1;
    }
    size_t dlen;

    if (rc_b64url_decode(p1 + 1, plen, payload, plen + 1, &dlen)) {
        free(payload);
        return -1;
    }
    payload[dlen] = '\0';
    int rc = rc_iss_from_payload(payload, iss, cap);

    free(payload);
    return rc;
}

static int
rc_iss_from_payload(const char *payload, char *iss, size_t cap)
{
    struct json_object *root = json_tokener_parse(payload);

    if (!root) {
        return -1;
    }
    struct json_object *iss_obj = json_object_object_get(root, "iss");
    const char *iss_str = iss_obj ? json_object_get_string(iss_obj) : NULL;
    size_t iss_len = iss_str ? strlen(iss_str) : 0;

    if (!iss_str || (iss_len == 0) || (iss_len >= cap)) {
        json_object_put(root);
        return -1;
    }
    memcpy(iss, iss_str, iss_len + 1);
    json_object_put(root);
    return 0;
}

#if RESTCONF_JWT_KEYRING

static int
rc_key_read(const char *iss, unsigned char *buf, size_t cap, size_t *len_out)
{
    long root = keyctl_search(KEY_SPEC_USER_KEYRING, "keyring", RESTCONF_JWT_KEYRING_ROOT, 0);

    if (root == -1) {
        return -1;
    }
    long sub = keyctl_search((key_serial_t)root, "keyring", iss, 0);

    if (sub == -1) {
        return -1;
    }
    long key = keyctl_search((key_serial_t)sub, "user", RESTCONF_JWT_ALG, 0);

    if (key == -1) {
        return -1;
    }
    long n = keyctl_read((key_serial_t)key, (char *)buf, cap);

    if (n <= 0) {
        return -1;
    }
    *len_out = (size_t)n;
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
    while ((hex_len > 0) && (hex[hex_len - 1] == '\n' || hex[hex_len - 1] == '\r' ||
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
    *out = (unsigned char)((hi << 4) | lo);
    return 0;
}

static int
rc_hex_decode(const char *hex, size_t hex_len, unsigned char *out, size_t cap, size_t *out_len)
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
rc_key_read(const char *iss, unsigned char *buf, size_t cap, size_t *len_out)
{
    char path[4096];
    int n = snprintf(path, sizeof(path), "%s/%s", RESTCONF_JWT_FILE_KEY_DIR, iss);

    if ((n < 0) || ((size_t)n >= sizeof(path))) {
        return -1;
    }
    FILE *f = fopen(path, "rb");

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
        free(hex);
        return -1;
    }
    int rc = rc_hex_decode(hex, rd, buf, cap, len_out);

    free(hex);
    return rc;
}

#endif

static int
rc_ring_build(const unsigned char *buf, size_t len, jwk_set_t **ring_out, const jwk_item_t **item_out)
{
    jwk_set_t *ring = jwks_create_fromkey((const char *)buf, len, JWK_KEY_TRY_HMAC);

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
    const char *required[] = {"iss", "sub", "exp"};

    if (jwt_checker_setalgs(checker, algs, 1)) {
        return -1;
    }
    if (jwt_checker_require(checker, required, 3)) {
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

static int
rc_extract(jwt_t *jwt, rc_identity_t *identity)
{
    jwt_value_t sub = {.type = JWT_VALUE_STR, .name = "sub", .replace = 0, .pretty = 0, .error = 0};
    jwt_value_t iss = {.type = JWT_VALUE_STR, .name = "iss", .replace = 0, .pretty = 0, .error = 0};

    if ((jwt_claim_get(jwt, &sub) != JWT_VALUE_ERR_NONE) || !sub.str_val) {
        return -1;
    }
    if ((jwt_claim_get(jwt, &iss) != JWT_VALUE_ERR_NONE) || !iss.str_val) {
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
rc_select_key(const char *token, unsigned char *key, size_t cap, size_t *len_out)
{
    char iss[RC_ISS_MAX + 1];

    if (rc_payload_iss(token, iss, sizeof(iss))) {
        return -1;
    }
    return rc_key_read(iss, key, cap, len_out);
}

static int
rc_verify(const char *token, const unsigned char *key, size_t key_len, rc_identity_t *identity)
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
