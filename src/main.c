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
rc_router_handler(const rc_http_request_t *req, rc_http_response_t *resp,
	void *user)
{
	return rc_router_handle(( rc_router_t * )user, req, resp);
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

typedef struct {
	rc_http_bind_t bind;
	char external_url[RC_HTTP_PATH_MAX];
} rc_config_t;

/* returns 1 = bind line, 2 = external-url line, 0 = other, -1 = invalid */
static int
rc_config_key_kind(const char *p, size_t keylen)
{
	if ((keylen == 4) && (memcmp(p, "bind", 4) == 0)) {
		return 1;
	}
	if ((keylen == 13) && (memcmp(p, "external-url", 13) == 0)) {
		return 2;
	}
	return 0;
}

static int
rc_config_apply(int kind, const char *value, rc_config_t *out)
{
	if (kind == 1) {
		return rc_http_parse_bind(value, &out->bind) == 0 ? 1 : -1;
	}
	if (strlen(value) >= sizeof(out->external_url)) {
		return -1;
	}
	snprintf(out->external_url, sizeof(out->external_url), "%s", value);
	return 2;
}

static int
rc_config_line(const char *line, rc_config_t *out)
{
	const char *p = rc_config_skip_ws(line);
	const char *eq;
	size_t keylen;
	int kind;

	if ((*p == '\0') || (*p == '#')) {
		return 0;
	}
	eq = strchr(p, '=');
	if (!eq) {
		return 0;
	}
	keylen = ( size_t )(eq - p);
	while ((keylen > 0) && ((p[keylen - 1] == ' ') ||
	        (p[keylen - 1] == '\t'))) {
		keylen--;
	}
	kind = rc_config_key_kind(p, keylen);
	if (kind == 0) {
		return 0;
	}
	p = rc_config_skip_ws(eq + 1);
	if (*p == '\0') {
		return -1;
	}
	return rc_config_apply(kind, p, out);
}

static int
rc_load_config(const char *path, rc_config_t *out)
{
	FILE *f;
	char buf[RC_CONFIG_MAX_BYTES];
	size_t n;
	char *save = NULL;
	char *line;
	int have_bind = 0;

	memset(out, 0, sizeof(*out));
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
		int r;

		if ((len > 0) && (line[len - 1] == '\r')) {
			line[len - 1] = '\0';
		}
		r = rc_config_line(line, out);
		if (r < 0) {
			return -1;
		}
		if (r == 1) {
			have_bind = 1;
		}
		line = strtok_r(NULL, "\n", &save);
	}
	return have_bind ? 0 : -1;
}

/* ------------------------------------------------------------------ */
/* args                                                                */
/* ------------------------------------------------------------------ */

static void
rc_usage(FILE *f)
{
	fprintf(f,
		"Usage: restconf [--bind <spec> | --config <file> | --help | --version]\n");
	fprintf(f,
		"  --bind <spec>    tcp:host:port | unix:/path | host:port\n"
		"                   (default tcp:127.0.0.1:8080)\n");
	fprintf(f,
		"  --config <file>  file with 'bind = <spec>' and\n"
		"                   'external-url = <url>' lines (# comments)\n");
	fprintf(f,
		"  --external-url <url>  public base URL (proxy) for\n"
		"                   absolute 'location' values (RFC 8040 §6.2)\n");
}

/* One flag (with its value when it takes one). Returns 1 handled,
 * 0 unknown, -1 missing value. */
static int
rc_parse_flag(char **argv, int i, const char **bind_spec,
	const char **config_path, const char **external_url)
{
	if (strcmp(argv[i], "--bind") == 0) {
		*bind_spec = argv[i + 1];
		return 1;
	}
	if (strcmp(argv[i], "--config") == 0) {
		*config_path = argv[i + 1];
		return 1;
	}
	if (strcmp(argv[i], "--external-url") == 0) {
		*external_url = argv[i + 1];
		return 1;
	}
	return 0;
}

static int
rc_parse_args(int argc, char **argv, const char **bind_spec,
	const char **config_path, const char **external_url)
{
	int i;

	*bind_spec = NULL;
	*config_path = NULL;
	*external_url = NULL;
	for (i = 1; i < argc; i++) {
		if ((strcmp(argv[i], "--help") == 0) ||
		        (strcmp(argv[i], "-h") == 0)) {
			rc_usage(stdout);
			exit(0);
		}
		if (strcmp(argv[i], "--version") == 0) {
			printf("restconf %s\n", RESTCONF_VERSION);
			exit(0);
		}
		if ((strncmp(argv[i], "--", 2) == 0) && (i + 1 < argc)) {
			if (rc_parse_flag(argv, i, bind_spec, config_path,
				    external_url)) {
				i++;
				continue;
			}
		}
		rc_usage(stderr);
		return 2;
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
	const char *external_url = NULL;
	rc_config_t config;
	rc_http_config_t cfg;
	int rc;

	memset(&config, 0, sizeof(config));
	rc = rc_parse_args(argc, argv, &bind_spec, &config_path,
		    &external_url);
	if (rc != 0) {
		return rc;
	}

	if (bind_spec) {
		if (rc_http_parse_bind(bind_spec, &config.bind) != 0) {
			fprintf(stderr, "restconf: invalid --bind spec '%s'\n",
				bind_spec);
			return 2;
		}
	} else if (config_path) {
		if (rc_load_config(config_path, &config) != 0) {
			fprintf(stderr,
				"restconf: cannot load config from '%s'\n",
				config_path);
			return 2;
		}
	} else {
		if (rc_http_parse_bind("tcp:127.0.0.1:8080",
			    &config.bind) != 0) {
			fprintf(stderr,
				"restconf: built-in default bind spec is invalid\n");
			return 2;
		}
	}
	if (external_url) {
		snprintf(config.external_url, sizeof(config.external_url),
			"%s", external_url);
	}

	{
		rc_router_t *router = rc_router_new("/restconf");

		if (!router) {
			fprintf(stderr,
				"restconf: cannot initialize router (store connect / NACM init failed)\n");
			return 2;
		}
		rc_router_configure(router,
			config.external_url[0] ? config.external_url : NULL);
		cfg.bind = config.bind;
		cfg.max_body = 0; /* → RC_HTTP_MAX_BODY */
		cfg.pump = rc_router_pump;
		cfg.body_gate = rc_router_body_gate;
		{
			int serve_rc = rc_http_serve(&cfg, rc_router_handler,
				    router);

			rc_router_free(router);
			return serve_rc;
		}
	}
}
