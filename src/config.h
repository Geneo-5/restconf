#ifndef RC_CONFIG_H
#define RC_CONFIG_H

#include "http.h"

/// Server configuration: bind spec + optional public external-url
/// (proxy base URL for absolute 'location' values, RFC 8040 §6.2).
typedef struct {
	rc_http_bind_t bind;
	char external_url[RC_HTTP_PATH_MAX];
	int allow_non_loopback; /* 0 (default): TCP binds must resolve to
				 * loopback only — h2c behind the proxy */
} rc_config_t;

///
/// Load a libconfig file (keys "bind"/"external-url" strings and
/// "allow-non-loopback" bool):
///   bind = "tcp:127.0.0.1:8080";
///   external-url = "https://proxy.example.com/restconf";
///   allow-non-loopback = false; /* default: TCP binds must be loopback */
///
/// Returns 0 on success (a "bind" key is required), -1 on any error
/// (missing/unreadable file, syntax error, wrong type, invalid bind
/// spec, missing "bind"). On failure *out is left zeroed.
/// Unknown keys are ignored. No size limit: libconfig reads the file.
///
int rc_load_config(const char *path, rc_config_t *out);

#endif /* RC_CONFIG_H */
