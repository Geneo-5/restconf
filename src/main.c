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

#include "config.h"
#include "http.h"
#include "router.h"

#ifndef RESTCONF_VERSION
#define RESTCONF_VERSION "dev"
#endif

/* ------------------------------------------------------------------ */
/* handler — the router is the request pipeline                          */
/* ------------------------------------------------------------------ */

static int
rc_router_handler(const rc_http_request_t *req, rc_http_response_t *resp,
	void *user)
{
	return rc_router_handle(( rc_router_t * )user, req, resp);
}

/* Signal hook, called from the serve loop (signalfd drain, never
 * from signal-handler context). Every handled signal requests a
 * clean shutdown — the loop exits, rc_router_free() deregisters
 * from sysrepo, and main returns. SIGHUP is reserved for a future
 * config reload; no state is reloadable yet (bind and external-url
 * are fixed at startup), so for now it terminates like the others. */
static int
rc_on_signal(int signo, void *user)
{
	( void )signo;
	( void )user;
	return 0;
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
		"  --config <file>  libconfig file:\n"
		"                   bind = \"<spec>\";\n"
		"                   external-url = \"<url>\";\n"
		"                   allow-non-loopback = true|false;\n");
	fprintf(f,
		"  --allow-non-loopback  allow a TCP bind outside the loopback\n"
		"                   range (h2c is cleartext: only behind the\n"
		"                   TLS-terminating proxy)\n");
	fprintf(f,
		"  --external-url <url>  public base URL (proxy) for\n"
		"                   absolute 'location' values (RFC 8040 §6.2)\n");
}

/* One flag (with its value when it takes one). Returns 1 handled,
 * 0 unknown, -1 missing value. */
static int
rc_parse_flag(char **argv, int i, const char **bind_spec,
	const char **config_path, const char **external_url,
	int *allow_non_loopback)
{
	if (strcmp(argv[i], "--allow-non-loopback") == 0) {
		*allow_non_loopback = 1;
		return 1;
	}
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
	const char **config_path, const char **external_url,
	int *allow_non_loopback)
{
	int i;

	*bind_spec = NULL;
	*config_path = NULL;
	*external_url = NULL;
	*allow_non_loopback = 0;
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
		if (strcmp(argv[i], "--allow-non-loopback") == 0) {
			*allow_non_loopback = 1;
			continue;
		}
		if ((strncmp(argv[i], "--", 2) == 0) && (i + 1 < argc)) {
			if (rc_parse_flag(argv, i, bind_spec, config_path,
				    external_url, allow_non_loopback)) {
				i++;
				continue;
			}
		}
		rc_usage(stderr);
		return 2;
	}
	return 0;
}

/* Wire the http layer from the loaded config (cfg already zeroed by
 * main, so unset knobs fall back to http defaults). */
static void
rc_wire_http_config(rc_http_config_t *cfg, const rc_config_t *config,
	int allow_non_loopback)
{
	cfg->bind = config->bind;
	cfg->allow_non_loopback = allow_non_loopback ||
	        config->allow_non_loopback;
	cfg->max_body = 0; /* → RC_HTTP_MAX_BODY */
	cfg->pump = rc_router_pump;
	cfg->body_gate = rc_router_body_gate;
	cfg->signal_hook = rc_on_signal;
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
	int allow_non_loopback = 0;
	rc_config_t config;
	rc_http_config_t cfg;
	int rc;

	memset(&cfg, 0, sizeof(cfg)); /* zeroed: unset knobs fall back to
	                                 http defaults, never stack garbage */

	/* First thing: block shutdown signals (and ignore the rest)
	 * before rc_router_new() spawns the sysrepo worker — signal
	 * masks are per-thread, so the worker must inherit the blocked
	 * mask or it would take SIGTERM with the default disposition. */
	rc_http_block_signals();
	memset(&config, 0, sizeof(config));
	rc = rc_parse_args(argc, argv, &bind_spec, &config_path,
		    &external_url, &allow_non_loopback);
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
		rc_wire_http_config(&cfg, &config, allow_non_loopback);
		{
			int serve_rc = rc_http_serve(&cfg, rc_router_handler,
				    router);

			rc_router_free(router);
			return serve_rc;
		}
	}
}
