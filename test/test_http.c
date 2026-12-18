/*
 * Unit tests — http layer bind spec parsing (tcp:/unix:/bare → TCP).
 */

#include <criterion/criterion.h>
#include <string.h>

#include "http.h"

Test(Http, bind_tcp)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("tcp:127.0.0.1:8080", &b), 0,
		"tcp spec accepted");
	cr_assert_eq(b.kind, RC_BIND_TCP, "tcp kind");
	cr_assert_str_eq(b.host, "127.0.0.1", "host");
	cr_assert_eq(b.port, 8080, "port");
}

Test(Http, bind_bare_is_tcp)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080", &b), 0,
		"bare spec accepted");
	cr_assert_eq(b.kind, RC_BIND_TCP, "tcp kind");
	cr_assert_str_eq(b.host, "127.0.0.1", "host");
	cr_assert_eq(b.port, 8080, "port");
}

Test(Http, bind_unix)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("unix:/tmp/restconf.sock", &b), 0,
		"unix spec accepted");
	cr_assert_eq(b.kind, RC_BIND_UNIX, "unix kind");
	cr_assert_str_eq(b.sock_path, "/tmp/restconf.sock", "sock path");
}

Test(Http, bind_unix_relative_rejected)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("unix:restconf.sock", &b), -1,
		"relative unix rejected");
}

Test(Http, bind_missing_colon)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("tcp:127.0.0.1", &b), -1,
		"missing port rejected");
}

Test(Http, bind_empty_host)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind(":8080", &b), -1,
		"empty host rejected");
}

Test(Http, bind_port_range)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("127.0.0.1:0", &b), -1,
		"port 0 rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:65536", &b), -1,
		"port 65536 rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:notaport", &b), -1,
		"non-numeric port rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080:extra", &b), -1,
		"extra segment rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:65535", &b), 0,
		"port 65535 accepted");
	cr_assert_eq(b.port, 65535, "port value");
}

Test(Http, bind_bracketed_ipv6_rejected)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("[::1]:8080", &b), -1,
		"bracketed ipv6 rejected");
}

Test(Http, bind_host_too_long)
{
	rc_http_bind_t b;
	char spec[128];

	memset(spec, 'a', 64);
	spec[64] = ':';
	spec[65] = '8';
	spec[66] = '0';
	spec[67] = '8';
	spec[68] = '0';
	spec[69] = '\0';
	cr_assert_eq(rc_http_parse_bind(spec, &b), -1,
		"over-long host rejected");
}

Test(Http, bind_null)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind(NULL, &b), -1, "NULL spec rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080", NULL), -1,
		"NULL out rejected");
}
