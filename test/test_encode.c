/*
 * Unit tests — encode layer pure functions: media types, Content-Type /
 * Accept selection, with-defaults flag mapping. No sysrepo, no tree building.
 */

#include <cmocka.h>
#include <libyang/libyang.h>
#include <string.h>

#include "encode.h"

static void
test_media_type_json(void **state)
{
    (void) state;
    assert_string_equal(rc_encode_media_type(RC_ENCODE_JSON), "application/yang-data+json");
}

static void
test_media_type_xml(void **state)
{
    (void) state;
    assert_string_equal(rc_encode_media_type(RC_ENCODE_XML), "application/yang-data+xml");
}

static void
test_select_input_json(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_XML;

    (void) state;
    assert_int_equal(rc_encode_select_input("application/yang-data+json", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
}

static void
test_select_input_json_charset(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_XML;

    (void) state;
    assert_int_equal(rc_encode_select_input("application/yang-data+json; charset=utf-8", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
}

static void
test_select_input_xml(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_JSON;

    (void) state;
    assert_int_equal(rc_encode_select_input("application/yang-data+xml", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_XML);
}

static void
test_select_input_unsupported(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_JSON;

    (void) state;
    assert_int_equal(rc_encode_select_input("text/html", &fmt), -1);
    assert_int_equal(rc_encode_select_input("application/yang-data+yaml", &fmt), -1);
    assert_int_equal(rc_encode_select_input("", &fmt), -1);
    assert_int_equal(rc_encode_select_input(NULL, &fmt), -1);
}

static void
test_select_input_null_fmt(void **state)
{
    (void) state;
    assert_int_equal(rc_encode_select_input("application/yang-data+json", NULL), -1);
}

static void
test_select_output_absent_is_server_preference(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_XML;

    (void) state;
    assert_int_equal(rc_encode_select_output(NULL, &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
    assert_int_equal(rc_encode_select_output("", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
}

static void
test_select_output_single(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_JSON;

    (void) state;
    assert_int_equal(rc_encode_select_output("application/yang-data+xml", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_XML);
}

static void
test_select_output_wildcard_is_server_preference(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_XML;

    (void) state;
    assert_int_equal(rc_encode_select_output("*/*", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
    assert_int_equal(rc_encode_select_output("application/yang-data/*", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
}

static void
test_select_output_q_value_wins(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_XML;

    (void) state;
    assert_int_equal(rc_encode_select_output(
            "application/yang-data+xml;q=0.5, application/yang-data+json;q=0.9", &fmt), 0);
    assert_int_equal(fmt, RC_ENCODE_JSON);
}

static void
test_select_output_nothing_acceptable(void **state)
{
    rc_encode_format_t fmt = RC_ENCODE_JSON;

    (void) state;
    assert_int_equal(rc_encode_select_output("text/html", &fmt), -1);
    assert_int_equal(rc_encode_select_output("application/yang-data+yaml", &fmt), -1);
}

static void
test_select_output_null_fmt(void **state)
{
    (void) state;
    assert_int_equal(rc_encode_select_output("*/*", NULL), -1);
}

static void
test_wd_flag_explicit(void **state)
{
    unsigned int flag = 0xdead;

    (void) state;
    assert_int_equal(rc_encode_wd_flag("explicit", &flag), 0);
    assert_int_equal(flag, LYD_PRINT_WD_EXPLICIT);
}

static void
test_wd_flag_trim(void **state)
{
    unsigned int flag = 0xdead;

    (void) state;
    assert_int_equal(rc_encode_wd_flag("trim", &flag), 0);
    assert_int_equal(flag, LYD_PRINT_WD_TRIM);
}

static void
test_wd_flag_report_all(void **state)
{
    unsigned int flag = 0xdead;

    (void) state;
    assert_int_equal(rc_encode_wd_flag("report-all", &flag), 0);
    assert_int_equal(flag, LYD_PRINT_WD_ALL);
}

static void
test_wd_flag_report_all_tagged(void **state)
{
    unsigned int flag = 0xdead;

    (void) state;
    assert_int_equal(rc_encode_wd_flag("report-all-tagged", &flag), 0);
    assert_int_equal(flag, LYD_PRINT_WD_ALL_TAG);
}

static void
test_wd_flag_garbage(void **state)
{
    unsigned int flag = 0xdead;

    (void) state;
    assert_int_equal(rc_encode_wd_flag("report-all-tagged2", &flag), -1);
    assert_int_equal(rc_encode_wd_flag("", &flag), -1);
    assert_int_equal(rc_encode_wd_flag(NULL, &flag), -1);
    assert_int_equal(rc_encode_wd_flag("explicit", NULL), -1);
}

int
rc_run_encode_tests(void)
{
    static const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_media_type_json),
        cmocka_unit_test(test_media_type_xml),
        cmocka_unit_test(test_select_input_json),
        cmocka_unit_test(test_select_input_json_charset),
        cmocka_unit_test(test_select_input_xml),
        cmocka_unit_test(test_select_input_unsupported),
        cmocka_unit_test(test_select_input_null_fmt),
        cmocka_unit_test(test_select_output_absent_is_server_preference),
        cmocka_unit_test(test_select_output_single),
        cmocka_unit_test(test_select_output_wildcard_is_server_preference),
        cmocka_unit_test(test_select_output_q_value_wins),
        cmocka_unit_test(test_select_output_nothing_acceptable),
        cmocka_unit_test(test_select_output_null_fmt),
        cmocka_unit_test(test_wd_flag_explicit),
        cmocka_unit_test(test_wd_flag_trim),
        cmocka_unit_test(test_wd_flag_report_all),
        cmocka_unit_test(test_wd_flag_report_all_tagged),
        cmocka_unit_test(test_wd_flag_garbage),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
