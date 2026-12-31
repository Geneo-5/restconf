/*
 * Unit tests — encode layer pure functions: media types, Content-Type /
 * Accept selection, with-defaults flag mapping. No sysrepo, no tree building.
 */

#include <criterion/criterion.h>
#include <libyang/libyang.h>
#include <string.h>

#include "encode.h"

Test(Encode, media_type_json)
{
	cr_assert_str_eq(rc_encode_media_type(RC_ENCODE_JSON),
		"application/yang-data+json", "json media type");
}

Test(Encode, media_type_xml)
{
	cr_assert_str_eq(rc_encode_media_type(RC_ENCODE_XML),
		"application/yang-data+xml", "xml media type");
}

Test(Encode, select_input_json)
{
	rc_encode_format_t fmt = RC_ENCODE_XML;

	cr_assert_eq(rc_encode_select_input("application/yang-data+json", &fmt),
		0, "json accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "json selected");
}

Test(Encode, select_input_json_charset)
{
	rc_encode_format_t fmt = RC_ENCODE_XML;

	cr_assert_eq(rc_encode_select_input(
		    "application/yang-data+json; charset=utf-8", &fmt), 0,
		"charset accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "json selected");
}

Test(Encode, select_input_xml)
{
	rc_encode_format_t fmt = RC_ENCODE_JSON;

	cr_assert_eq(rc_encode_select_input("application/yang-data+xml", &fmt),
		0, "xml accepted");
	cr_assert_eq(fmt, RC_ENCODE_XML, "xml selected");
}

Test(Encode, select_input_unsupported)
{
	rc_encode_format_t fmt = RC_ENCODE_JSON;

	cr_assert_eq(rc_encode_select_input("text/html", &fmt), -1,
		"html rejected");
	cr_assert_eq(rc_encode_select_input("application/yang-data+yaml", &fmt),
		-1, "yaml rejected");
	cr_assert_eq(rc_encode_select_input("", &fmt), -1, "empty rejected");
	cr_assert_eq(rc_encode_select_input(NULL, &fmt), -1, "NULL rejected");
}

Test(Encode, select_input_null_fmt)
{
	cr_assert_eq(rc_encode_select_input("application/yang-data+json", NULL),
		-1, "NULL fmt rejected");
}

Test(Encode, select_output_absent_is_server_preference)
{
	rc_encode_format_t fmt = RC_ENCODE_XML;

	cr_assert_eq(rc_encode_select_output(NULL, &fmt), 0,
		"NULL accept accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "server preference json");
	cr_assert_eq(rc_encode_select_output("", &fmt), 0,
		"empty accept accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "server preference json");
}

Test(Encode, select_output_single)
{
	rc_encode_format_t fmt = RC_ENCODE_JSON;

	cr_assert_eq(rc_encode_select_output("application/yang-data+xml", &fmt),
		0, "xml accepted");
	cr_assert_eq(fmt, RC_ENCODE_XML, "xml selected");
}

Test(Encode, select_output_wildcard_is_server_preference)
{
	rc_encode_format_t fmt = RC_ENCODE_XML;

	cr_assert_eq(rc_encode_select_output("*/*", &fmt), 0, "star accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "server preference json");
	cr_assert_eq(rc_encode_select_output("application/yang-data/*", &fmt),
		0, "yang-data star accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "server preference json");
}

Test(Encode, select_output_q_value_wins)
{
	rc_encode_format_t fmt = RC_ENCODE_XML;

	cr_assert_eq(rc_encode_select_output(
		    "application/yang-data+xml;q=0.5, application/yang-data+json;q=0.9",
		    &fmt), 0, "q-values accepted");
	cr_assert_eq(fmt, RC_ENCODE_JSON, "higher q wins");
}

Test(Encode, select_output_nothing_acceptable)
{
	rc_encode_format_t fmt = RC_ENCODE_JSON;

	cr_assert_eq(rc_encode_select_output("text/html", &fmt), -1,
		"html rejected");
	cr_assert_eq(rc_encode_select_output("application/yang-data+yaml",
		    &fmt), -1, "yaml rejected");
}

Test(Encode, select_output_null_fmt)
{
	cr_assert_eq(rc_encode_select_output("*/*", NULL), -1,
		"NULL fmt rejected");
}

Test(Encode, wd_flag_explicit)
{
	unsigned int flag = 0xdead;

	cr_assert_eq(rc_encode_wd_flag("explicit", &flag), 0,
		"explicit accepted");
	cr_assert_eq(flag, LYD_PRINT_WD_EXPLICIT, "explicit flag");
}

Test(Encode, wd_flag_trim)
{
	unsigned int flag = 0xdead;

	cr_assert_eq(rc_encode_wd_flag("trim", &flag), 0, "trim accepted");
	cr_assert_eq(flag, LYD_PRINT_WD_TRIM, "trim flag");
}

Test(Encode, wd_flag_report_all)
{
	unsigned int flag = 0xdead;

	cr_assert_eq(rc_encode_wd_flag("report-all", &flag), 0,
		"report-all accepted");
	cr_assert_eq(flag, LYD_PRINT_WD_ALL, "report-all flag");
}

Test(Encode, wd_flag_report_all_tagged)
{
	unsigned int flag = 0xdead;

	cr_assert_eq(rc_encode_wd_flag("report-all-tagged", &flag), 0,
		"report-all-tagged accepted");
	cr_assert_eq(flag, LYD_PRINT_WD_ALL_TAG, "report-all-tagged flag");
}

Test(Encode, wd_flag_garbage)
{
	unsigned int flag = 0xdead;

	cr_assert_eq(rc_encode_wd_flag("report-all-tagged2", &flag), -1,
		"suffix rejected");
	cr_assert_eq(rc_encode_wd_flag("", &flag), -1, "empty rejected");
	cr_assert_eq(rc_encode_wd_flag(NULL, &flag), -1, "NULL rejected");
	cr_assert_eq(rc_encode_wd_flag("explicit", NULL), -1,
		"NULL flag rejected");
}

Test(Encode, root_is_leaf_list_null)
{
	cr_assert_eq(rc_encode_root_is_leaf_list(NULL), 0,
		"NULL tree rejected");
}

/* RFC 8040 §7 table (with EID 7311): status -> error-tag. */
Test(Encode, error_tag_table)
{
	cr_assert_str_eq(rc_encode_error_tag(400), "invalid-value", "400");
	cr_assert_str_eq(rc_encode_error_tag(401), "unauthorized", "401");
	cr_assert_str_eq(rc_encode_error_tag(404), "unknown-element", "404");
	cr_assert_str_eq(rc_encode_error_tag(405),
		"operation-not-supported", "405");
	cr_assert_str_eq(rc_encode_error_tag(406), "invalid-value", "406");
	cr_assert_str_eq(rc_encode_error_tag(409), "resource-denied", "409");
	cr_assert_str_eq(rc_encode_error_tag(412), "operation-failed", "412");
	cr_assert_str_eq(rc_encode_error_tag(413), "too-big", "413");
	cr_assert_str_eq(rc_encode_error_tag(415), "invalid-value", "415");
	cr_assert_null(rc_encode_error_tag(500), "500 has no table entry");
	cr_assert_null(rc_encode_error_tag(403), "403 has no table entry");
	cr_assert_null(rc_encode_error_tag(200), "200 has no table entry");
}
