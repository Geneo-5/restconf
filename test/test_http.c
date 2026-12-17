/*
 * Unit tests — http layer bind spec parsing (tcp:/unix:/bare → TCP).
 */

#include <cmocka.h>
#include <string.h>

#include "http.h"

static void
test_bind_tcp(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("tcp:127.0.0.1:8080", &b), 0);
    assert_int_equal(b.kind, RC_BIND_TCP);
    assert_string_equal(b.host, "127.0.0.1");
    assert_int_equal(b.port, 8080);
}

static void
test_bind_bare_is_tcp(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("127.0.0.1:8080", &b), 0);
    assert_int_equal(b.kind, RC_BIND_TCP);
    assert_string_equal(b.host, "127.0.0.1");
    assert_int_equal(b.port, 8080);
}

static void
test_bind_unix(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("unix:/tmp/restconf.sock", &b), 0);
    assert_int_equal(b.kind, RC_BIND_UNIX);
    assert_string_equal(b.sock_path, "/tmp/restconf.sock");
}

static void
test_bind_unix_relative_rejected(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("unix:restconf.sock", &b), -1);
}

static void
test_bind_missing_colon(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("tcp:127.0.0.1", &b), -1);
}

static void
test_bind_empty_host(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind(":8080", &b), -1);
}

static void
test_bind_port_range(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("127.0.0.1:0", &b), -1);
    assert_int_equal(rc_http_parse_bind("127.0.0.1:65536", &b), -1);
    assert_int_equal(rc_http_parse_bind("127.0.0.1:notaport", &b), -1);
    assert_int_equal(rc_http_parse_bind("127.0.0.1:8080:extra", &b), -1);
    assert_int_equal(rc_http_parse_bind("127.0.0.1:65535", &b), 0);
    assert_int_equal(b.port, 65535);
}

static void
test_bind_bracketed_ipv6_rejected(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind("[::1]:8080", &b), -1);
}

static void
test_bind_host_too_long(void **state)
{
    rc_http_bind_t b;
    char spec[128];

    (void) state;
    memset(spec, 'a', 64);
    spec[64] = ':';
    spec[65] = '8';
    spec[66] = '0';
    spec[67] = '8';
    spec[68] = '0';
    spec[69] = '\0';
    assert_int_equal(rc_http_parse_bind(spec, &b), -1);
}

static void
test_bind_null(void **state)
{
    rc_http_bind_t b;

    (void) state;
    assert_int_equal(rc_http_parse_bind(NULL, &b), -1);
    assert_int_equal(rc_http_parse_bind("127.0.0.1:8080", NULL), -1);
}

int
rc_run_http_tests(void)
{
    static const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_bind_tcp),
        cmocka_unit_test(test_bind_bare_is_tcp),
        cmocka_unit_test(test_bind_unix),
        cmocka_unit_test(test_bind_unix_relative_rejected),
        cmocka_unit_test(test_bind_missing_colon),
        cmocka_unit_test(test_bind_empty_host),
        cmocka_unit_test(test_bind_port_range),
        cmocka_unit_test(test_bind_bracketed_ipv6_rejected),
        cmocka_unit_test(test_bind_host_too_long),
        cmocka_unit_test(test_bind_null),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
