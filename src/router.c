/*
 * router — pure dispatch layer. See router.h for the contract.
 *
 * Implemented today (root-discovery + OPTIONS, RFC 8040 §3.1/§4.1):
 *   GET /.well-known/host-meta → 200, application/xrd+xml, exactly one
 *                                 "restconf" Link (href = root)
 *   OPTIONS <any>              → 204, Allow + Accept-Patch (§4.1 MUST)
 * Everything else answers 501 uniforme until methods-routing lands.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "router.h"

struct rc_router {
    char root[RC_HTTP_PATH_MAX];
};

rc_router_t *
rc_router_new(const char *root)
{
    rc_router_t *r;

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
    return r;
}

void
rc_router_free(rc_router_t *r)
{
    free(r);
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
    if (len < 0) {
        resp->status = 500;
        return;
    }
    if ((size_t)len >= sizeof(body)) {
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
    (void)rc_router_add_header(resp, "allow", "GET, OPTIONS");
    (void)rc_router_add_header(resp, "accept-patch", "application/json-patch+json");
}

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
        return 0;
    }
    if (strcmp(req->method, "OPTIONS") == 0) {
        rc_router_options(resp);
        return 0;
    }

    resp->status = 501;      /* uniforme — methods-routing pending */
    return 0;
}
