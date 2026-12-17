/*
 * router — pure dispatch layer + per-request flux. See router.h for the
 * contract.
 *
 * Wired today:
 *   GET /.well-known/host-meta → 200 application/xrd+xml (§3.1, no auth)
 *   OPTIONS <any>              → 204 Allow + Accept-Patch (§4.1, no auth)
 *   GET/HEAD <root>            → 200 conceptual API resource (§3.3, no auth)
 *   HEAD/GET <root>/data/...   → auth → operational session → NACM(sub) →
 *                                get_subtree → encode → 200 (§4.3)
 * Everything else answers 501 uniforme until methods-routing lands.
 *
 * Statuses only — bodies arrive with the structured-errors point. Read query
 * parameters (§4.8): depth + with-defaults are honoured on GET/HEAD; every
 * other parameter answers 400 invalid-value (notifications/édition différés ;
 * content/fields non offerts par sysrepo ici).
 */

#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "auth.h"
#include "encode.h"
#include "nacm.h"
#include "router.h"
#include "store.h"

struct rc_router {
    char root[RC_HTTP_PATH_MAX];
    rc_store_t *store;
    rc_store_session_t *nacm_session;   /* global RUNNING — NACM init only */
    rc_nacm_sub_t *nacm_sub;            /* opaque, never dereferenced */
};

rc_router_t *
rc_router_new(const char *root)
{
    rc_router_t *r;
    int ret;

    if (!root || (root[0] != '/') || (root[1] == '\0')) {
        return NULL;
    }
    r = calloc(1, sizeof(*r));
    if (!r) {
        return NULL;
    }
    snprintf(r->root, sizeof(r->root), "%s", root);
    {
        size_t len = strlen(r->root);

        if ((len > 1) && (r->root[len - 1] == '/')) {
            r->root[len - 1] = '\0';
        }
    }

    ret = rc_store_connect(&r->store);
    if (ret != 0) {
        free(r);
        return NULL;
    }
    ret = rc_store_session_start(r->store, RC_DS_RUNNING, &r->nacm_session);
    if (ret != 0) {
        rc_store_disconnect(r->store);
        free(r);
        return NULL;
    }
    ret = rc_nacm_init(r->nacm_session, &r->nacm_sub);
    if (ret != 0) {
        rc_store_session_stop(r->nacm_session);
        rc_store_disconnect(r->store);
        free(r);
        return NULL;
    }
    return r;
}

void
rc_router_free(rc_router_t *r)
{
    if (!r) {
        return;
    }
    rc_nacm_destroy();
    rc_store_session_stop(r->nacm_session);
    rc_store_disconnect(r->store);
    free(r);
}

/* ------------------------------------------------------------------ */
/* small helpers                                                       */
/* ------------------------------------------------------------------ */

static const char *
rc_router_find_header(const rc_http_request_t *req, const char *name)
{
    size_t i;

    for (i = 0; i < req->header_count; i++) {
        if (strcasecmp(req->headers[i].name, name) == 0) {
            return req->headers[i].value;
        }
    }
    return NULL;
}

static int
rc_router_hex(int c)
{
    if ((c >= '0') && (c <= '9')) {
        return c - '0';
    }
    if ((c >= 'A') && (c <= 'F')) {
        return c - 'A' + 10;
    }
    if ((c >= 'a') && (c <= 'f')) {
        return c - 'a' + 10;
    }
    return -1;
}

/* Bounded percent-decoding (%XX). Invalid sequences pass through. */
static void
rc_router_url_decode(char *dst, size_t cap, const char *src)
{
    size_t di = 0;

    while ((*src != '\0') && (di + 1 < cap)) {
        int hi;
        int lo;

        if ((*src == '%') && (src[1] != '\0') && (src[2] != '\0')) {
            hi = rc_router_hex((unsigned char)src[1]);
            lo = rc_router_hex((unsigned char)src[2]);
            if ((hi >= 0) && (lo >= 0)) {
                dst[di++] = (char)((hi << 4) | lo);
                src += 3;
                continue;
            }
        }
        dst[di++] = *src++;
    }
    dst[di] = '\0';
}

/* Split "/a/b?x=1" into path "/a/b" and query "x=1" (query may be empty). */
static void
rc_router_split_path(const char *raw, char *path, size_t path_cap, char *query, size_t query_cap)
{
    const char *q = strchr(raw, '?');
    size_t plen;

    if (q) {
        plen = (size_t)(q - raw);
    } else {
        plen = strlen(raw);
    }
    if (plen >= path_cap) {
        plen = path_cap - 1;
    }
    memcpy(path, raw, plen);
    path[plen] = '\0';

    if (q && (query && (query_cap > 0))) {
        snprintf(query, query_cap, "%s", q + 1);
    } else if (query && (query_cap > 0)) {
        query[0] = '\0';
    }
}

static int
rc_router_add_header(rc_http_response_t *resp, const char *name, const char *value)
{
    rc_http_header_t *h;

    if (resp->header_count >= RC_HTTP_MAX_RESP_HEADERS) {
        return -1;
    }
    h = &resp->headers[resp->header_count++];
    snprintf(h->name, sizeof(h->name), "%s", name);
    snprintf(h->value, sizeof(h->value), "%s", value);
    return 0;
}

/* §4.8 — borné : chaque param au plus une fois, clés vides/valeurs vides/segments
 * vides → -1 ; param inattendu → -1 (router → 400 invalid-value). depth borné à
 * 1..1000 (borne d'implémentation consignée — RFC ne fixe pas de max).
 * wd_value reçoit la valeur RFC telle quelle (explicit|trim|report-all|report-all-tagged) ;
 * vide si absent. */
static int
rc_router_parse_depth(const char *s, int *out)
{
    char *end;
    long v;

    if (!s || (s[0] < '0') || (s[0] > '9')) {
        return -1;
    }
    v = strtol(s, &end, 10);
    if ((end == s) || (*end != '\0') || (v < 1) || (v > 1000)) {
        return -1;
    }
    *out = (int)v;
    return 0;
}

static int
rc_router_parse_depth_param(char *rest, int *depth_seen, int *depth_out)
{
    if (*depth_seen) {
        return -1;  /* chaque param au plus une fois */
    }
    if (rc_router_parse_depth(rest, depth_out) != 0) {
        return -1;
    }
    *depth_seen = 1;
    return 0;
}

static int
rc_router_parse_wd_param(char *rest, int *wd_seen, char *wd_value, size_t wd_cap)
{
    if (*wd_seen) {
        return -1;
    }
    if (strlen(rest) >= wd_cap) {
        return -1;
    }
    snprintf(wd_value, wd_cap, "%s", rest);
    *wd_seen = 1;
    return 0;
}

static int
rc_router_parse_segment(char *seg, int *depth_seen, int *wd_seen, int *depth_out,
        char *wd_value, size_t wd_cap)
{
    char *eq = strchr(seg, '=');
    size_t klen;

    if (!eq || (eq == seg) || (eq[1] == '\0')) {
        return -1;      /* segment vide, clé nue, valeur vide */
    }
    *eq = '\0';
    klen = (size_t)(eq - seg);
    if ((klen == 5) && (strncmp(seg, "depth", 5) == 0)) {
        return rc_router_parse_depth_param(eq + 1, depth_seen, depth_out);
    }
    if ((klen == 13) && (strncmp(seg, "with-defaults", 13) == 0)) {
        return rc_router_parse_wd_param(eq + 1, wd_seen, wd_value, wd_cap);
    }
    return -1;          /* param inattendu — content/fields/filter/insert/point/start-time/stop-time différés */
}

static int
rc_router_parse_query(const char *query, int *depth_out, char *wd_value, size_t wd_cap)
{
    char buf[256];
    size_t len;
    char *save, *seg;
    int depth_seen = 0, wd_seen = 0;
    int depth = -1;

    if (!query) {
        return -1;
    }
    len = strlen(query);
    if (len == 0) {
        *depth_out = -1;
        wd_value[0] = '\0';
        return 0;
    }
    if (len >= sizeof(buf)) {
        return -1;
    }
    memcpy(buf, query, len + 1);

    save = buf;
    for ( ;; ) {
        seg = save;
        save = strchr(seg, '&');
        if (save) {
            *save++ = '\0';
        }
        if (rc_router_parse_segment(seg, &depth_seen, &wd_seen, &depth, wd_value, wd_cap) != 0) {
            return -1;
        }
        if (!save) {
            break;
        }
    }
    *depth_out = depth;
    if (!wd_seen) {
        wd_value[0] = '\0';
    }
    return 0;
}

/* Strip the root + "/data" prefix and percent-decode → YANG path.
 * Returns 0 on success (out filled), -1 if outside the root or malformed. */
static int
rc_router_yang_path(rc_router_t *r, const char *path, char *out, size_t cap)
{
    size_t root_len = strlen(r->root);
    const char *rem;

    if (strncmp(path, r->root, root_len) != 0) {
        return -1;
    }
    rem = path + root_len;
    if ((rem[0] != '/') && (rem[0] != '\0')) {
        return -1;      /* "/restconffoo" — not under the root */
    }
    if ((strcmp(rem, "/data") == 0) || (strcmp(rem, "/data/") == 0)) {
        rem = "/";
    } else if ((strncmp(rem, "/data/", 6) == 0)) {
        rem += 5;       /* "/data/x" → "/x" — keep the leading '/' */
    } else {
        return -1;      /* only /data today — consign methods-routing */
    }
    rc_router_url_decode(out, cap, rem);
    if (out[0] != '/') {
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* discovery (no auth — static metadata)                               */
/* ------------------------------------------------------------------ */

/* §3.1 — exactly one "restconf" relation, corps XRD XML fixe. */
static void
rc_router_host_meta(rc_router_t *r, rc_http_response_t *resp)
{
    char body[512];
    int len;

    len = snprintf(body, sizeof(body),
            "<XRD xmlns='http://docs.oasis-open.org/ns/xri/xrd-1.0'>\n"
            "    <Link rel='restconf' href='%s'/>\n"
            "</XRD>\n", r->root);
    if ((len < 0) || ((size_t)len >= sizeof(body))) {
        resp->status = 500;
        return;
    }

    resp->status = 200;
    resp->body = malloc((size_t)len);
    if (!resp->body) {
        resp->status = 500;
        resp->body_len = 0;
        return;
    }
    memcpy(resp->body, body, (size_t)len);
    resp->body_len = (size_t)len;
    (void)rc_router_add_header(resp, "content-type", "application/xrd+xml");
}

/* §4.1 — MUST implement OPTIONS; Accept-Patch MUST be returned (RFC 5789). */
static void
rc_router_options(rc_http_response_t *resp)
{
    resp->status = 204;
    /* honest Allow: only what answers today — grows as methods land */
    (void)rc_router_add_header(resp, "allow", "GET, HEAD, OPTIONS");
    (void)rc_router_add_header(resp, "accept-patch", "application/json-patch+json");
}

/* Response-side header lookup (case-insensitive). */
static const char *
rc_router_resp_find_header(const rc_http_response_t *resp, const char *name)
{
    size_t i;

    for (i = 0; i < resp->header_count; i++) {
        if (strcasecmp(resp->headers[i].name, name) == 0) {
            return resp->headers[i].value;
        }
    }
    return NULL;
}

/* Remove a response header by name (compaction). No-op if absent. */
static void
rc_router_resp_remove_header(rc_http_response_t *resp, const char *name)
{
    size_t i = 0;

    while (i < resp->header_count) {
        if (strcasecmp(resp->headers[i].name, name) == 0) {
            memmove(&resp->headers[i], &resp->headers[i + 1],
                    (resp->header_count - i - 1) * sizeof(resp->headers[0]));
            resp->header_count--;
        } else {
            i++;
        }
    }
}

/* FNV-1a — cache validator only, not a security primitive (§5.5). */
static uint64_t
rc_router_fnv1a(const unsigned char *data, size_t len)
{
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

/* Pose an ETag derived from the body (quoted-string, RFC 7232). */
static void
rc_router_pose_etag(rc_http_response_t *resp, const unsigned char *body, size_t len)
{
    char etag[32];

    snprintf(etag, sizeof(etag), "\"%016llx\"", (unsigned long long)rc_router_fnv1a(body, len));
    (void)rc_router_add_header(resp, "etag", etag);
}

/* Skip leading spaces and tabs. */
static const char *
rc_router_skip_ws(const char *p)
{
    while ((*p == ' ') || (*p == '\t')) {
        p++;
    }
    return p;
}

/* Strip trailing spaces, tabs and commas, then surrounding quotes. */
static void
rc_router_etag_trim(char *dst)
{
    size_t n = strlen(dst);

    while ((n > 0) && ((dst[n - 1] == ' ') || (dst[n - 1] == '\t') || (dst[n - 1] == ','))) {
        dst[--n] = '\0';
    }
    if ((n >= 2) && (dst[0] == '\"') && (dst[n - 1] == '\"')) {
        dst[n - 1] = '\0';
        memmove(dst, dst + 1, n - 2);
    }
}

/* Normalize an ETag item: strip weak prefix and surrounding quotes. */
static void
rc_router_etag_item(char *dst, size_t cap, const char *item)
{
    const char *p = rc_router_skip_ws(item);

    if (((p[0] == 'W') || (p[0] == 'w')) && (p[1] == '/')) {
        p = rc_router_skip_ws(p + 2);
    }
    snprintf(dst, cap, "%s", p);
    rc_router_etag_trim(dst);
}

/* If-None-Match may hold a comma list with weak prefixes and '*'. */
static int
rc_router_etag_matches(const char *inm, const char *etag)
{
    char buf[512];
    char want_buf[64];
    char *save = NULL;
    char *item;

    if (!inm || !etag || (strlen(inm) >= sizeof(buf))) {
        return 0;
    }
    rc_router_etag_item(want_buf, sizeof(want_buf), etag);
    strcpy(buf, inm);
    item = strtok_r(buf, ",", &save);
    while (item) {
        char norm[64];

        rc_router_etag_item(norm, sizeof(norm), item);
        if ((strcmp(norm, "*") == 0) || (strcmp(norm, want_buf) == 0)) {
            return 1;
        }
        item = strtok_r(NULL, ",", &save);
    }
    return 0;
}

/* §5.5 — Cache-Control obligatoire sur chaque réponse ; If-None-Match → 304. */
static void
rc_router_finish(const rc_http_request_t *req, rc_http_response_t *resp)
{
    const char *inm;
    const char *etag;

    if (!rc_router_resp_find_header(resp, "cache-control")) {
        (void)rc_router_add_header(resp, "cache-control", "no-cache");
    }
    inm = rc_router_find_header(req, "if-none-match");
    etag = rc_router_resp_find_header(resp, "etag");
    if ((resp->status == 200) && inm && etag && rc_router_etag_matches(inm, etag)) {
        free(resp->body);
        resp->body = NULL;
        resp->body_len = 0;
        rc_router_resp_remove_header(resp, "content-length");
        resp->status = 304;
    }
}

/* §3.9/§7.1 — corps d'erreur générique. Politique consignée (groupe 01) :
 * - 4xx (sauf 401) → corps errors (error-type=protocol + error-tag générique,
 *   pas de message ni de chemin — info générique, pas de fuite d'interne) ;
 * - 401 → pas de corps (uniforme — ni la cause ni le statut ne fuient) ;
 * - 5xx → pas de corps (corps MAY ; uniforme ; pas de fuite d'interne) ;
 * - encodage selon Accept si sélectionnable, sinon JSON (défaut serveur) ;
 * - HEAD → en-têtes conservés (content-length explicite), corps jeté. */
static void
rc_router_error_pose(rc_router_t *r, const rc_http_request_t *req,
        rc_http_response_t *resp, const char *error_tag, int is_head)
{
    const void *ctx;
    rc_encode_format_t fmt = RC_ENCODE_JSON;
    char *out = NULL;
    size_t out_len;

    (void)rc_encode_select_output(rc_router_find_header(req, "accept"), &fmt);
    ctx = rc_store_acquire_context(r->store);
    if (!ctx) {
        return;      /* statut seul — pas de corps */
    }
    if (rc_encode_error_body(ctx, "protocol", error_tag, NULL, fmt, &out) != 0) {
        rc_store_release_context(r->store);
        return;      /* statut seul — pas de corps */
    }
    rc_store_release_context(r->store);
    out_len = strlen(out);
    (void)rc_router_add_header(resp, "content-type", rc_encode_media_type(fmt));
    if (is_head) {
        char cl[24];

        snprintf(cl, sizeof(cl), "%zu", out_len);
        (void)rc_router_add_header(resp, "content-length", cl);
        free(out);
    } else {
        resp->body = (unsigned char *)out;
        resp->body_len = out_len;
    }
}

static void
rc_router_error(rc_router_t *r, const rc_http_request_t *req, rc_http_response_t *resp,
        int status, const char *error_tag, int is_head)
{
    resp->status = status;
    if ((status == 401) || (status >= 500)) {
        return;      /* pas de corps — uniforme / MAY */
    }
    rc_router_error_pose(r, req, resp, error_tag, is_head);
}

/* ------------------------------------------------------------------ */
/* flux                                                                */
/* ------------------------------------------------------------------ */

/* Auth + operational session + NACM user. Fills resp (401/500) and returns
 * -1 on failure; fills id/session and returns 0 on success. */
static int
rc_router_flux_begin(rc_router_t *r, const rc_http_request_t *req,
        rc_identity_t *id, rc_store_session_t **sess_out, rc_http_response_t *resp)
{
    const char *auth = rc_router_find_header(req, "authorization");
    int ret;

    memset(id, 0, sizeof(*id));
    *sess_out = NULL;

    if (!auth || (rc_auth_validate(auth, id) != 0)) {
        rc_router_error(r, req, resp, 401, NULL, 0);      /* uniforme — no detail leaked */
        rc_identity_free(id);
        return -1;
    }
    ret = rc_store_session_start(r->store, RC_DS_OPERATIONAL, sess_out);
    if (ret != 0) {
        rc_router_error(r, req, resp, 500, NULL, 0);
        rc_identity_free(id);
        return -1;
    }
    ret = rc_nacm_set_user(*sess_out, id->sub);
    if (ret != 0) {
        rc_router_error(r, req, resp, 500, NULL, 0);
        rc_store_session_stop(*sess_out);
        *sess_out = NULL;
        rc_identity_free(id);
        return -1;
    }
    return 0;
}

static void
rc_router_flux_end(rc_identity_t *id, rc_store_session_t *session)
{
    if (session) {
        rc_store_session_stop(session);
    }
    rc_identity_free(id);
}

/* get_data → print → fill 200 (or 404/500). HEAD keeps headers, drops body. */
static void
rc_router_flux_read(rc_router_t *r, const rc_http_request_t *req, rc_store_session_t *session,
        const char *yang_path, rc_encode_format_t fmt, int is_head, int depth, unsigned int wd_flags,
        rc_http_response_t *resp)
{
    const void *ctx;
    rc_store_data_t *data = NULL;
    const void *tree;
    char *out = NULL;
    int ret;
    size_t out_len;

    ctx = rc_store_acquire_context(r->store);
    if (!ctx) {
        rc_router_error(r, req, resp, 500, NULL, is_head);
        return;
    }
    ret = rc_store_get_data(session, yang_path, (depth < 0) ? 0u : (uint32_t)depth, &data);
    if ((ret != 0) && (ret != 5)) {      /* 5 = SR_ERR_NOT_FOUND */
        rc_store_release_context(r->store);
        rc_router_error(r, req, resp, 500, NULL, is_head);
        return;
    }
    if ((ret == 5) || (!data)) {
        rc_store_release_context(r->store);
        rc_router_error(r, req, resp, 404, "unknown-element", is_head);
        return;
    }
    tree = rc_store_data_tree(data);
    if (!tree || (rc_encode_print(tree, fmt, wd_flags, &out) != 0)) {
        rc_store_data_free(data);
        rc_store_release_context(r->store);
        rc_router_error(r, req, resp, 500, NULL, is_head);
        return;
    }
    out_len = strlen(out);

    resp->status = 200;
    (void)rc_router_add_header(resp, "content-type", rc_encode_media_type(fmt));
    rc_router_pose_etag(resp, (const unsigned char *)out, out_len);
    if (is_head) {
        char cl[24];

        snprintf(cl, sizeof(cl), "%zu", out_len);
        (void)rc_router_add_header(resp, "content-length", cl);
        free(out);
    } else {
        resp->body = (unsigned char *)out;
        resp->body_len = out_len;
    }

    rc_store_data_free(data);
    rc_store_release_context(r->store);
}

static void
rc_router_flux_get(rc_router_t *r, const rc_http_request_t *req, rc_http_response_t *resp, int is_head)
{
    char path[RC_HTTP_PATH_MAX];
    char query[256];
    char yang_path[RC_HTTP_PATH_MAX];
    char wd_value[32];
    rc_identity_t id;
    rc_store_session_t *session = NULL;
    rc_encode_format_t fmt;
    unsigned int wd_flags = 0;
    int accept_rc, depth = -1;

    memset(&id, 0, sizeof(id));
    rc_router_split_path(req->path, path, sizeof(path), query, sizeof(query));

    if (rc_router_parse_query(query, &depth, wd_value, sizeof(wd_value)) != 0) {
        rc_router_error(r, req, resp, 400, "invalid-value", is_head);
        return;
    }
    if (wd_value[0] != '\0') {
        if (rc_encode_wd_flag(wd_value, &wd_flags) != 0) {
            rc_router_error(r, req, resp, 400, "invalid-value", is_head);
            return;
        }
    }
    if (rc_router_flux_begin(r, req, &id, &session, resp) != 0) {
        return;
    }
    if (rc_router_yang_path(r, path, yang_path, sizeof(yang_path)) != 0) {
        rc_router_error(r, req, resp, 404, "unknown-element", is_head);      /* outside the root — consign methods-routing */
        rc_router_flux_end(&id, session);
        return;
    }
    accept_rc = rc_encode_select_output(rc_router_find_header(req, "accept"), &fmt);
    if (accept_rc != 0) {
        rc_router_error(r, req, resp, 406, "invalid-value", is_head);
        rc_router_flux_end(&id, session);
        return;
    }
    rc_router_flux_read(r, req, session, yang_path, fmt, is_head, depth, wd_flags, resp);
    rc_router_flux_end(&id, session);
}

/* §3.3 — conceptual API resource: data + operations + yang-library-version.
 * Static metadata — answered before auth, like discovery. */
static void
rc_router_api_resource(rc_router_t *r, const rc_http_request_t *req, rc_http_response_t *resp, int is_head)
{
    char path[RC_HTTP_PATH_MAX];
    char query[256];
    rc_encode_format_t fmt;
    const void *ctx;
    char *out = NULL;
    size_t out_len;

    rc_router_split_path(req->path, path, sizeof(path), query, sizeof(query));
    if (query[0] != '\0') {
        rc_router_error(r, req, resp, 400, "invalid-value", is_head);      /* API resource statique — paramètres non applicables (consigné) */
        return;
    }
    if (rc_encode_select_output(rc_router_find_header(req, "accept"), &fmt) != 0) {
        rc_router_error(r, req, resp, 406, "invalid-value", is_head);
        return;
    }
    ctx = rc_store_acquire_context(r->store);
    if (!ctx) {
        rc_router_error(r, req, resp, 500, NULL, is_head);
        return;
    }
    if (rc_encode_api_resource(ctx, NULL, fmt, &out) != 0) {
        rc_store_release_context(r->store);
        rc_router_error(r, req, resp, 500, NULL, is_head);
        return;
    }
    rc_store_release_context(r->store);
    out_len = strlen(out);

    resp->status = 200;
    (void)rc_router_add_header(resp, "content-type", rc_encode_media_type(fmt));
    rc_router_pose_etag(resp, (const unsigned char *)out, out_len);
    if (is_head) {
        char cl[24];

        snprintf(cl, sizeof(cl), "%zu", out_len);
        (void)rc_router_add_header(resp, "content-length", cl);
        free(out);
    } else {
        resp->body = (unsigned char *)out;
        resp->body_len = out_len;
    }
}

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

int
rc_router_handle(rc_router_t *r, const rc_http_request_t *req, rc_http_response_t *resp)
{
    char path[RC_HTTP_PATH_MAX];

    if (!r || !req || !resp) {
        return -1;
    }

    memset(resp, 0, sizeof(*resp));
    rc_router_split_path(req->path, path, sizeof(path), NULL, 0);

    if ((strcmp(req->method, "GET") == 0) && (strcmp(path, "/.well-known/host-meta") == 0)) {
        rc_router_host_meta(r, resp);
    } else if (strcmp(req->method, "OPTIONS") == 0) {
        rc_router_options(resp);
    } else if ((strcmp(req->method, "GET") == 0) || (strcmp(req->method, "HEAD") == 0)) {
        if (strcmp(path, r->root) == 0) {
            rc_router_api_resource(r, req, resp, strcmp(req->method, "HEAD") == 0);
        } else {
            rc_router_flux_get(r, req, resp, strcmp(req->method, "HEAD") == 0);
        }
    } else {
        rc_router_error(r, req, resp, 501, NULL, 0);      /* uniforme — methods-routing pending */
    }

    rc_router_finish(req, resp);
    return 0;
}
