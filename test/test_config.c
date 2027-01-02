/*
 * Unit tests — config file via libconfig (src/config.c).
 * Format: bind = "<spec>";  external-url = "<url>";  '#' comments.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <criterion/criterion.h>

#include "config.h"

static char *
config_write_temp(const char *contents)
{
	char tmpl[] = "/tmp/restconf-config-XXXXXX";
	int fd = mkstemp(tmpl);

	if (fd < 0) {
		return NULL;
	}
	if (write(fd, contents,
		    strlen(contents)) != ( ssize_t )strlen(contents)) {
		close(fd);
		unlink(tmpl);
		return NULL;
	}
	close(fd);
	return strdup(tmpl);
}

static void
config_load_contents(const char *contents, rc_config_t *out, int *rc)
{
	char *path = config_write_temp(contents);

	cr_assert_not_null(path, "temp config file");
	*rc = rc_load_config(path, out);
	unlink(path);
	free(path);
}

Test(Config, bind_only)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"tcp:127.0.0.1:9999\";\n", &cfg, &rc);
	cr_assert_eq(rc, 0, "bind-only file loads");
	cr_assert_eq(cfg.bind.kind, RC_BIND_TCP, "tcp kind");
	cr_assert_str_eq(cfg.bind.host, "127.0.0.1", "host");
	cr_assert_eq(cfg.bind.port, 9999, "port");
	cr_assert_str_eq(cfg.external_url, "", "no external-url");
}

Test(Config, bind_and_external_url)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"unix:/tmp/rc.sock\";\n"
		"external-url = \"https://proxy.example.com/restconf\";\n",
		&cfg, &rc);
	cr_assert_eq(rc, 0, "bind + external-url loads");
	cr_assert_eq(cfg.bind.kind, RC_BIND_UNIX, "unix kind");
	cr_assert_str_eq(cfg.bind.sock_path, "/tmp/rc.sock", "socket path");
	cr_assert_str_eq(cfg.external_url,
		"https://proxy.example.com/restconf", "external-url");
}

Test(Config, comments_and_unknown_keys_ignored)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("# leading comment\n"
		"bind = \"tcp:127.0.0.1:8081\"; # trailing\n"
		"unknown-key = 42;\n", &cfg, &rc);
	cr_assert_eq(rc, 0, "comments and unknown keys tolerated");
	cr_assert_eq(cfg.bind.port, 8081, "bind parsed");
}

Test(Config, missing_file_fails)
{
	rc_config_t cfg;

	cr_assert_eq(rc_load_config("/tmp/restconf-no-such-config.conf", &cfg),
		-1, "missing file rejected");
}

Test(Config, syntax_error_fails)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = tcp:127.0.0.1:8080;\n", &cfg, &rc);
	cr_assert_eq(rc, -1, "unquoted bind is a syntax error");
}

Test(Config, non_string_bind_fails)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = 8080;\n", &cfg, &rc);
	cr_assert_eq(rc, -1, "numeric bind rejected");
}

Test(Config, missing_bind_fails)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("external-url = \"https://example.com\";\n",
		&cfg, &rc);
	cr_assert_eq(rc, -1, "file without bind rejected");
}

Test(Config, invalid_bind_spec_fails)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"tcp:127.0.0.1:not-a-port\";\n",
		&cfg, &rc);
	cr_assert_eq(rc, -1, "invalid bind spec rejected");
}

Test(Config, output_zeroed_on_failure)
{
	rc_config_t cfg;
	int rc;

	memset(&cfg, 0xAA, sizeof(cfg));
	config_load_contents("bind = 8080;\n", &cfg, &rc);
	cr_assert_eq(rc, -1, "bad file rejected");
	cr_assert_eq(cfg.external_url[0], '\0', "out zeroed before parse");
}

Test(Config, allow_non_loopback_defaults_off)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"tcp:127.0.0.1:9999\";\n", &cfg, &rc);
	cr_assert_eq(rc, 0, "loads");
	cr_assert_eq(cfg.allow_non_loopback, 0, "absent → deny (default)");
}

Test(Config, allow_non_loopback_true)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"tcp:0.0.0.0:9999\";\n"
		"allow-non-loopback = true;\n", &cfg, &rc);
	cr_assert_eq(rc, 0, "loads");
	cr_assert_eq(cfg.allow_non_loopback, 1, "true → allowed");
}

Test(Config, allow_non_loopback_false)
{
	rc_config_t cfg;
	int rc;

	config_load_contents("bind = \"tcp:0.0.0.0:9999\";\n"
		"allow-non-loopback = false;\n", &cfg, &rc);
	cr_assert_eq(rc, 0, "loads");
	cr_assert_eq(cfg.allow_non_loopback, 0, "false → deny");
}
