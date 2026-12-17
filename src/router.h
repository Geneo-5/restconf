/*
 * router — pure dispatch layer (method × URI → response).
 *
 * Profile: doc/abstractions.md (router — aucune dépendance). Sees only the
 * http contract (request/response plain structs) today; as layers wire in it
 * will also see auth/nacm/store/encode contracts — never nghttp2_*, jwt_*,
 * sr_*, sr_nacm_* or ly_*. Logic lives here, not in main.c.
 *
 * Pure by construction: no sockets, no files, no globals — a request in, a
 * response out. Failures are expressed as uniforme error responses, not
 * return codes (the http layer turns a nonzero return into a 500).
 */

#ifndef RESTCONF_ROUTER_H
#define RESTCONF_ROUTER_H

#include "http.h"

typedef struct rc_router rc_router_t;

/* root = the RESTCONF root path, e.g. "/restconf" (no trailing slash, must
 * start with '/'). Returns NULL on a malformed root. */
rc_router_t *rc_router_new(const char *root);

void rc_router_free(rc_router_t *r);

/* Dispatch a request and fill resp (status, headers, malloc'd body — the
 * http layer owns and frees it). Always returns 0; unimplemented resources
 * answer 501 uniforme, discovery answers per RFC 8040 §3.1/§4.1. */
int rc_router_handle(rc_router_t *r, const rc_http_request_t *req, rc_http_response_t *resp);

#endif
