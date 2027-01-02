/*
 * config — server configuration file via libconfig.
 *
 * Replaces the former home-made line parser in main.c: libconfig
 * handles comments, quoting and syntax errors; this layer only maps
 * the two known string settings onto rc_config_t.
 */

#include <libconfig.h>
#include <string.h>

#include "config.h"

/* Look up a string setting. Returns 1 when present and a string. */
static int
rc_config_string(config_t *cfg, const char *key, const char **value)
{
	return config_setting_lookup_string(config_root_setting(cfg), key,
		    value);
}

int
rc_load_config(const char *path, rc_config_t *out)
{
	config_t cfg;
	const char *value;
	int rc = -1;

	memset(out, 0, sizeof(*out));
	config_init(&cfg);
	if (!config_read_file(&cfg, path)) {
		goto out;
	}
	if (!rc_config_string(&cfg, "bind", &value)) {
		goto out;
	}
	if (rc_http_parse_bind(value, &out->bind) != 0) {
		goto out;
	}
	if (rc_config_string(&cfg, "external-url", &value)) {
		if (strlen(value) >= sizeof(out->external_url)) {
			goto out;
		}
		snprintf(out->external_url, sizeof(out->external_url),
			"%s", value);
	}
	if (config_setting_lookup_bool(config_root_setting(&cfg),
		    "allow-non-loopback", &out->allow_non_loopback) !=
	        CONFIG_TRUE) {
		out->allow_non_loopback = 0; /* absent or wrong type: deny */
	}
	rc = 0;
out:
	config_destroy(&cfg);
	return rc;
}
