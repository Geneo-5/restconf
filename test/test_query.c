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
