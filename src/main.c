/*
 * restconf - RESTCONF server (RFC 8040, RFC 8527) over h2c, backed by sysrepo.
 *
 * TLS is terminated by the reverse proxy in front of this process; this
 * server speaks HTTP/2 Cleartext only and never holds certificates.
 *
 * Composition root: argument/config parsing, then the blocking h2c loop.
 * Wired today: nghttp2 h2c listener (src/http.c) + request pipeline
 * (src/router.c): discovery, OPTIONS, JWT auth, NACM, sysrepo reads.
 * Layers not wired yet (arrive with their roadmap points):
 *   1. Edit/RPC flux               — POST/PUT/PATCH/DELETE, RPC (src/router.c)
 *   2. Structured error bodies     — src/router.c (status-only today)
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "router.h"

#ifndef RESTCONF_VERSION
#define RESTCONF_VERSION "dev"
#endif

#define RC_CONFIG_MAX_BYTES 4096

/* ------------------------------------------------------------------ */
/* handler — the router is the request pipeline                          */
/* ------------------------------------------------------------------ */

static int
rc_router_handler(const rc_http_request_t *req, rc_http_response_t *resp, void *user)
{
    return rc_router_handle((rc_router_t *)user, req, resp);
}

/* ------------------------------------------------------------------ */
/* config file — lines "bind = <spec>", '#' comments, bounded           */
/* ------------------------------------------------------------------ */

static const char *
rc_config_skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    return p;
}

static const char *
rc_config_key(const char *p, size_t *keylen_out)
{
    const char *eq = strchr(p, '=');
    size_t keylen;

    if (!eq) {
        return NULL;
    }
    keylen = (size_t)(eq - p);
    while (keylen > 0 && (p[keylen - 1] == ' ' || p[keylen - 1] == '\t')) {
        keylen--;
    }
    if ((keylen != 4) || (memcmp(p, "bind", 4) != 0)) {
        return NULL;
    }
    *keylen_out = keylen;
    return eq;
}

static const char *
rc_config_spec(const char *line)
{
    const char *p = rc_config_skip_ws(line);
    const char *eq;
    size_t keylen;

    if ((*p == '\0') || (*p == '#')) {
        return NULL;
    }
    eq = rc_config_key(p, &keylen);
    if (!eq) {
        return NULL;
    }
    return rc_config_skip_ws(eq + 1);
}

/* returns: 1 = not a bind line (skip), 0 = bind line parsed, -1 = invalid */
static int
rc_config_line(const char *line, rc_http_bind_t *out)
{
    const char *spec = rc_config_spec(line);

    if (!spec) {
        return 1;
    }
    return rc_http_parse_bind(spec, out);
}

static int
rc_load_config(const char *path, rc_http_bind_t *out)
{
    FILE *f;
    char buf[RC_CONFIG_MAX_BYTES];
    size_t n;
    char *save = NULL;
    char *line;

    f = fopen(path, "r");
    if (!f) {
        return -1;
    }
    n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';

    line = strtok_r(buf, "\n", &save);
    while (line) {
        size_t len = strlen(line);

        if ((len > 0) && (line[len - 1] == '\r')) {
            line[len - 1] = '\0';
        }
        {
            int r = rc_config_line(line, out);

            if (r == 0) {
                return 0;
            }
            if (r < 0) {
                return -1;
            }
        }
        line = strtok_r(NULL, "\n", &save);
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* args                                                                */
/* ------------------------------------------------------------------ */

static void
rc_usage(FILE *f)
{
    fprintf(f, "Usage: restconf [--bind <spec> | --config <file> | --help | --version]\n");
    fprintf(f, "  --bind <spec>    tcp:host:port | unix:/path | host:port (default tcp:127.0.0.1:8080)\n");
    fprintf(f, "  --config <file>  file with 'bind = <spec>' lines (# comments)\n");
}

static int
rc_parse_args(int argc, char **argv, const char **bind_spec, const char **config_path)
{
    int i;

    *bind_spec = NULL;
    *config_path = NULL;
    for (i = 1; i < argc; i++) {
        if ((strcmp(argv[i], "--help") == 0) || (strcmp(argv[i], "-h") == 0)) {
            rc_usage(stdout);
            exit(0);
        } else if (strcmp(argv[i], "--version") == 0) {
            printf("restconf %s\n", RESTCONF_VERSION);
            exit(0);
        } else if ((strcmp(argv[i], "--bind") == 0) && (i + 1 < argc)) {
            *bind_spec = argv[++i];
        } else if ((strcmp(argv[i], "--config") == 0) && (i + 1 < argc)) {
            *config_path = argv[++i];
        } else {
            rc_usage(stderr);
            return 2;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int
main(int argc, char **argv)
{
    const char *bind_spec = NULL;
    const char *config_path = NULL;
    rc_http_bind_t bind;
    rc_http_config_t cfg;
    int rc;

    rc = rc_parse_args(argc, argv, &bind_spec, &config_path);
    if (rc != 0) {
        return rc;
    }

    if (bind_spec) {
        if (rc_http_parse_bind(bind_spec, &bind) != 0) {
            fprintf(stderr, "restconf: invalid --bind spec '%s'\n", bind_spec);
            return 2;
        }
    } else if (config_path) {
        if (rc_load_config(config_path, &bind) != 0) {
            fprintf(stderr, "restconf: cannot load bind from '%s'\n", config_path);
            return 2;
        }
    } else {
        if (rc_http_parse_bind("tcp:127.0.0.1:8080", &bind) != 0) {
            fprintf(stderr, "restconf: built-in default bind spec is invalid\n");
            return 2;
        }
    }

    {
        rc_router_t *router = rc_router_new("/restconf");

        if (!router) {
            fprintf(stderr, "restconf: cannot initialize router (store connect / NACM init failed)\n");
            return 2;
        }
        cfg.bind = bind;
        cfg.max_body = 0;   /* → RC_HTTP_MAX_BODY */
        {
            int serve_rc = rc_http_serve(&cfg, rc_router_handler, router);

            rc_router_free(router);
            return serve_rc;
        }
    }
}
