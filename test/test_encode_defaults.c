/*
 * Unit tests — RFC 8040 §3.5.4 default leaf/leaf-list materialization:
 * an absent leaf/leaf-list carrying a YANG default must be added to the
 * fetched tree so the print (forced to report-all) returns the default
 * regardless of the requested basic-mode. Container targets and
 * default-less leaves must be left untouched.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <libyang/libyang.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "encode.h"

static const char *YANG =
        "module test-encode-defaults {\n"
        "  yang-version 1.1;\n"
        "  namespace \"urn:test:encode-defaults\";\n"
        "  prefix ted;\n"
        "  revision 2026-12-31;\n"
        "  container album {\n"
        "    leaf genre { type string; default \"jazz\"; }\n"
        "    leaf year { type uint32; }\n"
        "    leaf-list tags { type string; default \"a\"; }\n"
        "    container admin {\n"
        "      leaf label { type string; default \"root\"; }\n"
        "    }\n"
        "  }\n"
        "}\n";

/* Create a temp dir with the test module, compile + load it. */
static struct ly_ctx *
ed_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-encode-defaults-XXXXXX";
	char *dir;
	FILE *f;
	struct ly_ctx *ctx = NULL;

	dir = mkdtemp(tmpl);
	if (!dir) {
		return NULL;
	}
	if (strlen(dir) >= dir_cap) {
		return NULL;
	}
	strcpy(dir_out, dir);
	if ((snprintf(yang_out, yang_cap, "%s/test-encode-defaults.yang",
		    dir) < 0) ||
	        (strlen(yang_out) >= yang_cap)) {
		return NULL;
	}
	f = fopen(yang_out, "w");
	if (!f) {
		return NULL;
	}
	fputs(YANG, f);
	fclose(f);
	{
		char search[512];

		if ((snprintf(search, sizeof(search), "%s:%s:%s:%s", dir,
			    RESTCONF_TEST_YANG_DIR,
			    RESTCONF_TEST_SR_YANG_DIR,
			    RESTCONF_TEST_RC_YANG_DIR) < 0) ||
		        (strlen(search) >= sizeof(search))) {
			return NULL;
		}
		if (ly_ctx_new(search, 0, &ctx) != LY_SUCCESS) {
			return NULL;
		}
	}
	if (ly_ctx_compile(ctx) != LY_SUCCESS) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	if (!ly_ctx_load_module(ctx, "test-encode-defaults", NULL, NULL)) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

static void
ed_teardown(struct ly_ctx *ctx, const char *dir, const char *yang)
{
	if (ctx) {
		ly_ctx_destroy(ctx);
	}
	if (yang && (yang[0] != '\0')) {
		remove(yang);
	}
	if (dir && (dir[0] != '\0')) {
		rmdir(dir);
	}
}

/* Empty album container only — no leaf instantiated. */
static struct lyd_node *
ed_build_empty_album(struct ly_ctx *ctx)
{
	struct lyd_node *album = NULL;

	if (lyd_new_path(NULL, ctx, "/test-encode-defaults:album", NULL, 0,
		    &album) != LY_SUCCESS) {
		return NULL;
	}
	return album;
}

/* Print @p tree as JSON and return the malloc'd string (caller frees). */
static char *
ed_print_json(void *tree, unsigned int wd_flags)
{
	char *out = NULL;

	if (rc_encode_print(tree, RC_ENCODE_JSON, wd_flags, &out) != 0) {
		return NULL;
	}
	return out;
}

Test(EncodeDefaults, materialize_absent_leaf_prints_default)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	const void *genre;
	char *out;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	/* Leaf absent from the tree → materialize, then report-all. */
	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/genre"), 1,
		"absent default leaf materialized");
	genre = rc_encode_find_target(album,
		    "/test-encode-defaults:album/genre");
	cr_assert_not_null(genre, "genre present after materialization");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )genre), "jazz",
		"default value");
	cr_assert_eq(rc_encode_default_wd_flags(LYD_PRINT_WD_EXPLICIT,
		    genre), LYD_PRINT_WD_ALL,
		"basic-mode ignored for leaf target");
	out = ed_print_json(album, LYD_PRINT_WD_ALL);
	cr_assert_not_null(out, "print");
	cr_assert((strstr(out, "\"genre\"") != NULL) &&
		(strstr(out, "jazz") != NULL),
		"printed JSON carries the default");
	free(out);
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}

Test(EncodeDefaults, materialize_absent_leaf_list_prints_default)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	char *out;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/tags"), 1,
		"absent default leaf-list materialized");
	out = ed_print_json(album, LYD_PRINT_WD_ALL);
	cr_assert_not_null(out, "print");
	cr_assert((strstr(out, "\"tags\"") != NULL) &&
		(strstr(out, "\"a\"") != NULL),
		"printed JSON carries the leaf-list default");
	free(out);
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}

Test(EncodeDefaults, materialize_nested_absent_parent)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	const void *label;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	/* admin container itself is absent: implicit chain must be built. */
	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/admin/label"), 1,
		"nested default leaf materialized");
	label = rc_encode_find_target(album,
		    "/test-encode-defaults:album/admin/label");
	cr_assert_not_null(label, "label present after materialization");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )label), "root",
		"default value");
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}

Test(EncodeDefaults, materialize_present_leaf_noop)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	struct lyd_node *genre = NULL;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");
	cr_assert_eq(lyd_new_term(album, NULL, "genre", "rock", 0, &genre),
		LY_SUCCESS, "explicit genre");

	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/genre"), 0,
		"present leaf left alone");
	cr_assert_str_eq(lyd_get_value(genre), "rock", "explicit value kept");
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}

Test(EncodeDefaults, materialize_container_and_no_default_noop)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	char *out;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album"), 0,
		"container target untouched");
	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/year"), 0,
		"leaf without default untouched");
	out = ed_print_json(album, LYD_PRINT_WD_EXPLICIT);
	cr_assert_not_null(out, "print");
	cr_assert(strstr(out, "genre") == NULL,
		"basic-mode preserved for container: no default materialized");
	free(out);
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}

Test(EncodeDefaults, materialize_null_and_unknown_noop)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;

	ctx = ed_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ed_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	cr_assert_eq(rc_encode_materialize_leaf_default(NULL,
		    "/test-encode-defaults:album/genre"), 0, "NULL tree");
	cr_assert_eq(rc_encode_materialize_leaf_default(album, NULL), 0,
		"NULL xpath");
	cr_assert_eq(rc_encode_materialize_leaf_default(album,
		    "/test-encode-defaults:album/unknown"), 0,
		"unknown target");
	lyd_free_tree(album);
	ed_teardown(ctx, dir, yang);
}
