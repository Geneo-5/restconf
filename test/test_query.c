/*
 * Unit tests — mutation query parsing (§4.8.5/§4.8.6): insert & point.
 * Pure parsing — no sysrepo, no session.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "router.h"
#include "store.h"

Test(Query, empty_query)
{
	char insert[64] = "x", point[512] = "x";

	cr_assert_eq(rc_router_parse_mutation_query("", insert, sizeof(insert),
		    point, sizeof(point)), 0, "empty query is valid");
	cr_assert_str_eq(insert, "", "insert empty");
	cr_assert_str_eq(point, "", "point empty");
}

Test(Query, insert_only)
{
	char insert[64] = "", point[512] = "x";

	cr_assert_eq(rc_router_parse_mutation_query("insert=first", insert,
		    sizeof(insert), point, sizeof(point)), 0, "first valid");
	cr_assert_str_eq(insert, "first", "insert value");
	cr_assert_str_eq(point, "", "point empty");
}

Test(Query, insert_before_with_point)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query(
		    "insert=before&point=%2Fsysrepo-plugind%3Aplugin-order%2Fplugin%5B%2E%3D%27sonde-a%27%5D",
		    insert, sizeof(insert), point, sizeof(point)), 0,
		"before + point valid");
	cr_assert_str_eq(insert, "before", "insert value");
	cr_assert_str_eq(point,
		"/sysrepo-plugind:plugin-order/plugin[.='sonde-a']",
		"point decoded");
}

Test(Query, insert_after_with_point)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query(
		    "insert=after&point=%2Fexample-jukebox%3Ajukebox%2Fplaylist%3DFoo-One%2Fsong%3D1",
		    insert, sizeof(insert), point, sizeof(point)), 0,
		"after + point valid");
	cr_assert_str_eq(insert, "after", "insert value");
	cr_assert_str_eq(point,
		"/example-jukebox:jukebox/playlist=Foo-One/song=1",
		"point decoded");
}

Test(Query, invalid_insert_value)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query("insert=bogus", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"bogus insert rejected");
}

Test(Query, empty_insert_value)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query("insert=", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"empty insert rejected");
}

Test(Query, duplicate_insert)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query(
		    "insert=first&insert=last", insert, sizeof(insert),
		    point, sizeof(point)), -1,
		"duplicate insert rejected");
}

Test(Query, unknown_key)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query("foo=bar", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"unknown key rejected");
}

Test(Query, point_without_leading_slash)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query("insert=before&point=foo",
		    insert, sizeof(insert), point, sizeof(point)), -1,
		"point without leading slash rejected");
}

Test(Query, empty_point_value)
{
	char insert[64] = "", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query("insert=before&point=",
		    insert, sizeof(insert), point, sizeof(point)), -1,
		"empty point rejected");
}

Test(Query, point_alone_parses)
{
	/* point sans insert=before|after est valide au niveau parser — la
	 * règle est appliquée par le routeur (400 §4.8.6). */
	char insert[64] = "x", point[512] = "";

	cr_assert_eq(rc_router_parse_mutation_query(
		    "point=%2Fsysrepo-plugind%3Aplugin-order", insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"point alone parses");
	cr_assert_str_eq(insert, "", "insert empty");
	cr_assert_str_eq(point, "/sysrepo-plugind:plugin-order",
		"point decoded");
}

Test(Query, before_without_point_parses)
{
	/* before/after sans point est valide au niveau parser — la règle est
	 * appliquée par le routeur (400 §4.8.6). */
	char insert[64] = "", point[512] = "x";

	cr_assert_eq(rc_router_parse_mutation_query("insert=before", insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"before without point parses");
	cr_assert_str_eq(insert, "before", "insert value");
	cr_assert_str_eq(point, "", "point empty");
}

Test(Query, uri_point_decodes_escapes)
{
	char out[512];

	cr_assert_eq(rc_store_uri_point(
		    "%2Fexample-jukebox%3Ajukebox%2Fplaylist%3DFoo-One",
		    out, sizeof(out)), 0, "valid");
	cr_assert_str_eq(out, "/example-jukebox:jukebox/playlist=Foo-One",
		"decoded");
}

Test(Query, uri_point_rejects_no_slash)
{
	char out[512];

	cr_assert_eq(rc_store_uri_point("foo", out, sizeof(out)), -1,
		"no leading slash rejected");
	cr_assert_eq(rc_store_uri_point("", out, sizeof(out)), -1,
		"empty rejected");
	cr_assert_eq(rc_store_uri_point("%2F", out, sizeof(out)), -1,
		"bare slash rejected");
}

/* §4.8.5/§4.8.6 — method × query matrix (methods-routing Q&A): insert
 * and point are POST/PUT only; PATCH/DELETE reject any query and every
 * method rejects any other parameter (400 invalid-value upstream). */

Test(Query, edit_query_post_put_accept_insert_point)
{
	char insert[16], point[512];

	cr_assert_eq(rc_router_edit_query_allowed("POST", "insert=first",
		    insert, sizeof(insert), point, sizeof(point)), 0,
		"POST insert=first accepted");
	cr_assert_str_eq(insert, "first", "insert filled");
	cr_assert_eq(rc_router_edit_query_allowed(
		    "PUT",
		    "insert=after&point=%2Ftest-userord%3Aparent%2Fnested-ll%5B.=%27v2%27%5D",
		    insert, sizeof(insert), point, sizeof(point)), 0,
		"PUT insert=after+point accepted");
	cr_assert_str_eq(point, "/test-userord:parent/nested-ll[.='v2']",
		"point decoded");
	cr_assert_eq(rc_router_edit_query_allowed("POST", "", insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"POST without query accepted");
	cr_assert_eq(rc_router_edit_query_allowed("PUT", NULL, insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"PUT NULL query accepted");
}

Test(Query, edit_query_patch_delete_reject_any_query)
{
	char insert[16], point[512];

	cr_assert_eq(rc_router_edit_query_allowed("PATCH", "insert=first",
		    insert, sizeof(insert), point, sizeof(point)), -1,
		"PATCH insert rejected");
	cr_assert_eq(rc_router_edit_query_allowed("PATCH", "depth=1", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"PATCH depth rejected");
	cr_assert_eq(rc_router_edit_query_allowed("DELETE", "insert=last",
		    insert, sizeof(insert), point, sizeof(point)), -1,
		"DELETE insert rejected");
	cr_assert_eq(rc_router_edit_query_allowed("DELETE", "x=1", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"DELETE unknown param rejected");
	cr_assert_eq(rc_router_edit_query_allowed("PATCH", "", insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"PATCH without query accepted");
	cr_assert_eq(rc_router_edit_query_allowed("DELETE", "", insert,
		    sizeof(insert), point, sizeof(point)), 0,
		"DELETE without query accepted");
}

Test(Query, edit_query_rejects_unknown_and_cross_field)
{
	char insert[16], point[512];

	cr_assert_eq(rc_router_edit_query_allowed("POST", "depth=1", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"POST depth rejected (read-only param)");
	cr_assert_eq(rc_router_edit_query_allowed("PUT", "foo=bar", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"PUT unknown param rejected");
	cr_assert_eq(rc_router_edit_query_allowed(
		    "POST", "point=%2Ftest-userord%3Aparent", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"point without before/after rejected");
	cr_assert_eq(rc_router_edit_query_allowed("PUT", "insert=before",
		    insert, sizeof(insert), point, sizeof(point)), -1,
		"before without point rejected");
	cr_assert_eq(rc_router_edit_query_allowed(NULL, "", insert,
		    sizeof(insert), point, sizeof(point)), -1,
		"NULL method rejected");
}

/* §4.8.2/§4.8.3 — API / operations query: depth + fields only. */

Test(Query, api_empty_query)
{
	char fields[512] = "x";
	int depth = 99;

	cr_assert_eq(rc_router_api_parse_query("", fields, sizeof(fields),
		    &depth), 0, "empty query is valid");
	cr_assert_str_eq(fields, "", "fields empty");
	cr_assert_eq(depth, -1, "depth unlimited");
}

Test(Query, api_fields_only)
{
	char fields[512] = "";
	int depth = 99;

	cr_assert_eq(rc_router_api_parse_query("fields=data", fields,
		    sizeof(fields), &depth), 0, "fields only");
	cr_assert_str_eq(fields, "data", "fields value");
	cr_assert_eq(depth, -1, "depth unlimited");
}

Test(Query, api_depth_and_fields_any_order)
{
	char fields[512] = "";
	int depth = 0;

	cr_assert_eq(rc_router_api_parse_query("depth=2&fields=data",
		    fields, sizeof(fields), &depth), 0, "depth first");
	cr_assert_eq(depth, 2, "depth parsed");
	cr_assert_str_eq(fields, "data", "fields parsed");
	cr_assert_eq(rc_router_api_parse_query("fields=operations&depth=1",
		    fields, sizeof(fields), &depth), 0, "fields first");
	cr_assert_eq(depth, 1, "depth parsed (reversed)");
	cr_assert_str_eq(fields, "operations", "fields parsed (reversed)");
}

Test(Query, api_depth_unbounded)
{
	char fields[512] = "x";
	int depth = 99;

	cr_assert_eq(rc_router_api_parse_query("depth=unbounded", fields,
		    sizeof(fields), &depth), 0, "unbounded accepted");
	cr_assert_eq(depth, -1, "unbounded = -1");
	cr_assert_str_eq(fields, "", "fields empty");
}

Test(Query, api_rejects_unknown_and_duplicate)
{
	char fields[512];
	int depth;

	cr_assert_eq(rc_router_api_parse_query("with-defaults=explicit",
		    fields, sizeof(fields), &depth), -1,
		"with-defaults not API");
	cr_assert_eq(rc_router_api_parse_query("depth=1&depth=2", fields,
		    sizeof(fields), &depth), -1, "duplicate depth");
	cr_assert_eq(rc_router_api_parse_query("fields=a&fields=b", fields,
		    sizeof(fields), &depth), -1, "duplicate fields");
	cr_assert_eq(rc_router_api_parse_query("depth=0", fields,
		    sizeof(fields), &depth), -1, "depth 0 rejected");
	cr_assert_eq(rc_router_api_parse_query("depth=65536", fields,
		    sizeof(fields), &depth), -1, "depth > 65535 rejected");
	cr_assert_eq(rc_router_api_parse_query("depth=1.5", fields,
		    sizeof(fields), &depth), -1, "fractional depth rejected");
	cr_assert_eq(rc_router_api_parse_query("depth=", fields,
		    sizeof(fields), &depth), -1, "empty depth rejected");
	cr_assert_eq(rc_router_api_parse_query("fields=", fields,
		    sizeof(fields), &depth), -1, "empty fields rejected");
	cr_assert_eq(rc_router_api_parse_query("depth", fields,
		    sizeof(fields), &depth), -1, "bare depth rejected");
	cr_assert_eq(rc_router_api_parse_query("depth=1&", fields,
		    sizeof(fields), &depth), -1, "trailing & rejected");
	cr_assert_eq(rc_router_api_parse_query(NULL, fields, sizeof(fields),
		    &depth), 0, "NULL query = empty");
}

/* RFC 8040 §9.1 — announced capability inventory. */

Test(Query, capability_uris_must_and_implemented)
{
	const char * const *uris = rc_router_capability_uris(NULL);
	size_t count = 0, i;
	int seen_defaults = 0, seen_depth = 0, seen_fields = 0,
	        seen_wd = 0, seen_wo = 0, seen_wod = 0;

	rc_router_capability_uris(&count);
	cr_assert(count == 6, "exactly the implemented set is announced");
	for (i = 0; i < count; i++) {
		if (strstr(uris[i], ":defaults:1.0?basic-mode=explicit")) {
			seen_defaults = 1;
		}
		if (strstr(uris[i], ":depth:1.0")) {
			seen_depth = 1;
		}
		if (strstr(uris[i], ":fields:1.0")) {
			seen_fields = 1;
		}
		if (strstr(uris[i], ":with-defaults:1.0")) {
			seen_wd = 1;
		}
		if (strstr(uris[i], ":with-origin:1.0")) {
			seen_wo = 1;
		}
		if (strstr(uris[i], ":with-operational-defaults:1.0")) {
			seen_wod = 1;
		}
		/* Not implemented — must never be announced. */
		cr_assert_null(strstr(uris[i], ":filter:"),
			"no filter capability without streams");
		cr_assert_null(strstr(uris[i], ":replay:"),
			"no replay capability without streams");
		cr_assert_null(strstr(uris[i], "immutab"),
			"no with-immutability (RFC 10099 backend residue)");
		cr_assert_null(strstr(uris[i], "start-time"),
			"no standalone start-time capability");
		cr_assert_null(strstr(uris[i], "stop-time"),
			"no standalone stop-time capability");
	}
	cr_assert(seen_defaults, "defaults MUST present (§9.1.2)");
	cr_assert(seen_depth, "depth present");
	cr_assert(seen_fields, "fields present");
	cr_assert(seen_wd, "with-defaults present");
	cr_assert(seen_wo, "with-origin present");
	cr_assert(seen_wod, "with-operational-defaults present");
}

/* RFC 8040 §7 — sysrepo error -> status + error-tag mapping. */

Test(Query, edit_status_table)
{
	const char *tag = NULL;

	cr_assert_eq(rc_router_edit_status(1, &tag), 400, "INVAL_ARG");
	cr_assert_str_eq(tag, "invalid-value", "INVAL_ARG tag");
	cr_assert_eq(rc_router_edit_status(9, &tag), 400, "VALIDATION_FAILED");
	cr_assert_str_eq(tag, "invalid-value", "VALIDATION_FAILED tag");
	cr_assert_eq(rc_router_edit_status(5, &tag), 404, "NOT_FOUND");
	cr_assert_str_eq(tag, "unknown-element", "NOT_FOUND tag");
	cr_assert_eq(rc_router_edit_status(6, &tag), 409, "EXISTS");
	cr_assert_str_eq(tag, "resource-denied", "EXISTS tag");
	cr_assert_eq(rc_router_edit_status(11, &tag), 403, "UNAUTHORIZED");
	cr_assert_str_eq(tag, "access-denied", "UNAUTHORIZED tag");
	cr_assert_eq(rc_router_edit_status(12, &tag), 409, "LOCKED");
	cr_assert_str_eq(tag, "lock-denied", "LOCKED tag");
	cr_assert_eq(rc_router_edit_status(8, &tag), 501, "UNSUPPORTED");
	cr_assert_str_eq(tag, "operation-not-supported", "UNSUPPORTED tag");
	cr_assert_eq(rc_router_edit_status(10, &tag), 500, "OPERATION_FAILED");
	cr_assert_null(tag, "OPERATION_FAILED has no tag (500)");
	cr_assert_eq(rc_router_edit_status(2, &tag), 500, "LY");
	cr_assert_null(tag, "LY has no tag");
	cr_assert_eq(rc_router_edit_status(7, &tag), 500, "INTERNAL");
	cr_assert_null(tag, "INTERNAL has no tag");
	cr_assert_eq(rc_router_edit_status(0, &tag), 500, "OK maps to 500");
	cr_assert_null(tag, "OK has no tag");
}

/* RFC 8527 §3.2.2 — with-origin only on the operational /ds flux. */
Test(Query, with_origin_only_operational_ds)
{
	cr_assert_eq(rc_router_with_origin_allowed(RC_FLUX_DS_OPERATIONAL), 1,
		"operational /ds flux allowed");
	cr_assert_eq(rc_router_with_origin_allowed(RC_FLUX_DATA), 0,
		"/data legacy resource rejected (400 invalid-value)");
	cr_assert_eq(rc_router_with_origin_allowed(RC_FLUX_DS_RUNNING), 0,
		"running rejected");
	cr_assert_eq(rc_router_with_origin_allowed(RC_FLUX_DS_INTENDED), 0,
		"intended rejected");
	cr_assert_eq(rc_router_with_origin_allowed(RC_FLUX_OTHER), 0,
		"outside root rejected");
}
