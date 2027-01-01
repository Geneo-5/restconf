/*
 * Unit tests — encode layer on real trees (no sysrepo): leaf-list/rpc
 * detection, find_target navigation, child_segment, patch_compatible.
 * Each test builds its own trees from a private temp YANG module (criterion
 * runs tests in parallel).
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
        "module test-encode-tree {\n"
        "  yang-version 1.1;\n"
        "  namespace \"urn:test:encode-tree\";\n"
        "  prefix te;\n"
        "  revision 2026-12-29;\n"
        "  container album {\n"
        "    leaf genre { type string; }\n"
        "    leaf year { type uint32; }\n"
        "    container admin {\n"
        "      leaf label { type string; }\n"
        "      container sub {\n"
        "        leaf deep { type string; }\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "  list interfaces {\n"
        "    key \"name\";\n"
        "    leaf name { type string; }\n"
        "    leaf speed { type uint32; }\n"
        "    action reset {\n"
        "      input {\n"
        "        leaf delay { type uint32; }\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "  leaf-list tags {\n"
        "    type string;\n"
        "  }\n"
        "  rpc netconf-check {\n"
        "    input {\n"
        "      leaf target-name { type string; }\n"
        "    }\n"
        "  }\n"
        "}\n";

/* Create a temp dir with the test module, compile + load it. Returns the
 * context (caller destroys + cleans up via teardown) or NULL. */
static struct ly_ctx *
et_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-encode-tree-XXXXXX";
	char *dir;
	FILE *f;
	struct ly_ctx *ctx = NULL;
	struct lys_module *mod;

	dir = mkdtemp(tmpl);
	if (!dir) {
		return NULL;
	}
	if (strlen(dir) >= dir_cap) {
		return NULL;
	}
	strcpy(dir_out, dir);
	if ((snprintf(yang_out, yang_cap, "%s/test-encode-tree.yang",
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
	/* Internal libyang modules live in the libyang module dir —
	    colon-separate
	 * it from the temp dir so lys_parse_load finds them. */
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
	mod = ly_ctx_load_module(ctx, "test-encode-tree", NULL, NULL);
	if (!mod) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	/* ietf-restconf imports ietf-yang-library (present in the
	   sysrepo dir), so load both for the operations tree. */
	if (!ly_ctx_load_module(ctx, "ietf-yang-library", NULL, NULL) ||
	        !ly_ctx_load_module(ctx, "ietf-restconf", NULL, NULL)) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

static void
et_teardown(struct ly_ctx *ctx, const char *dir, const char *yang)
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

/* Build the album tree: genre/year + admin{label,sub{deep}}. */
static struct lyd_node *
et_build_album(struct ly_ctx *ctx)
{
	struct lyd_node *album = NULL, *genre = NULL, *year = NULL;
	struct lyd_node *admin = NULL, *label = NULL;
	struct lyd_node *sub = NULL, *deep = NULL;

	if (lyd_new_path(NULL, ctx, "/test-encode-tree:album", NULL, 0,
		    &album) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(album, NULL, "genre", "rock", 0, &genre) !=
	        LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(album, NULL, "year", "2026", 0, &year) !=
	        LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_inner(album, NULL, "admin", 0, &admin) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(admin, NULL, "label", "my-album", 0, &label) !=
	        LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_inner(admin, NULL, "sub", 0, &sub) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(sub, NULL, "deep", "deep-value", 0, &deep) !=
	        LY_SUCCESS) {
		return NULL;
	}
	return album;
}

/* Build one interfaces instance (name=eth0, speed=100). */
static struct lyd_node *
et_build_interfaces(struct ly_ctx *ctx)
{
	struct lyd_node *i = NULL, *sp = NULL;

	if (lyd_new_path(NULL, ctx,
		    "/test-encode-tree:interfaces[name='eth0']", NULL, 0,
		    &i) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(i, NULL, "speed", "100", 0, &sp) != LY_SUCCESS) {
		return NULL;
	}
	return i;
}

/* Build a single tags leaf-list instance. */
static struct lyd_node *
et_build_tags(struct ly_ctx *ctx, const char *value)
{
	struct lyd_node *tags = NULL;
	char path[256];

	if ((snprintf(path, sizeof(path),
		    "/test-encode-tree:tags[.='%s']", value) < 0) ||
	        (strlen(path) >= sizeof(path))) {
		return NULL;
	}
	if (lyd_new_path(NULL, ctx, path, NULL, 0, &tags) != LY_SUCCESS) {
		return NULL;
	}
	return tags;
}

/* Build the netconf-check rpc node. */
static struct lyd_node *
et_build_rpc(struct ly_ctx *ctx)
{
	struct lyd_node *rpc = NULL;

	if (lyd_new_path(NULL, ctx, "/test-encode-tree:netconf-check",
		    NULL, 0, &rpc) != LY_SUCCESS) {
		return NULL;
	}
	return rpc;
}

/* ------------------------------------------------------------------ */
/* root_is_leaf_list / root_is_operation                               */
/* ------------------------------------------------------------------ */

Test(EncodeTree, root_is_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL, *tags = NULL, *list = NULL;

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	tags = et_build_tags(ctx, "rock");
	list = et_build_interfaces(ctx);
	cr_assert_not_null(album, "album");
	cr_assert_not_null(tags, "tags");
	cr_assert_not_null(list, "interfaces");

	cr_assert_eq(rc_encode_root_is_leaf_list(tags), 1,
		"leaf-list detected");
	cr_assert_eq(rc_encode_root_is_leaf_list(album), 0,
		"container rejected");
	cr_assert_eq(rc_encode_root_is_leaf_list(list), 0,
		"list rejected");
	cr_assert_eq(rc_encode_root_is_leaf_list(NULL), 0,
		"NULL rejected");
	lyd_free_tree(album);
	lyd_free_tree(tags);
	lyd_free_tree(list);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, root_is_operation)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *rpc = NULL, *album = NULL;

	cr_assert_not_null(ctx, "setup");
	rpc = et_build_rpc(ctx);
	album = et_build_album(ctx);
	cr_assert_not_null(rpc, "rpc");
	cr_assert_not_null(album, "album");

	cr_assert_eq(rc_encode_root_is_operation(rpc), 1,
		"rpc detected");
	cr_assert_eq(rc_encode_root_is_operation(album), 0,
		"container rejected");
	cr_assert_eq(rc_encode_root_is_operation(NULL), 0,
		"NULL rejected");
	lyd_free_tree(rpc);
	lyd_free_tree(album);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, parse_operation_json_input)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	void *tree = NULL;
	const char *body = "{\"test-encode-tree:input\": "
	        "{\"target-name\": \"eth0\"}}";

	cr_assert_not_null(ctx, "setup");
	cr_assert_eq(rc_encode_parse_operation(ctx, body, strlen(body),
		    RC_ENCODE_JSON, "/test-encode-tree:netconf-check",
		    &tree), 0, "module-namespaced input parses");
	cr_assert_not_null(tree, "operation tree built");
	cr_assert_eq(rc_encode_root_is_operation(tree), 1,
		"parsed root is an operation");
	rc_encode_tree_free(tree);
	tree = NULL;
	/* A data-shaped body (operation name wrapping the input) is
	 * not the §3.6.1 form and must be rejected. */
	{
		const char *wrapped = "{\"test-encode-tree:netconf-check\": "
		        "{\"input\": {\"target-name\": \"eth0\"}}}";

		cr_assert_eq(rc_encode_parse_operation(ctx, wrapped,
			    strlen(wrapped), RC_ENCODE_JSON,
			    "/test-encode-tree:netconf-check", &tree), -1,
			"wrapped input rejected");
	}
	cr_assert_null(tree, "no tree on failure");
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, parse_operation_action_path)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	void *tree = NULL;
	const char *body = "{\"test-encode-tree:input\": "
	        "{\"delay\": 5}}";

	cr_assert_not_null(ctx, "setup");
	cr_assert_eq(rc_encode_parse_operation(ctx, body, strlen(body),
		    RC_ENCODE_JSON,
		    "/test-encode-tree:interfaces[name='eth0']"
		    "/reset", &tree), 0, "action under list instance parses");
	cr_assert_not_null(tree, "action tree built");
	rc_encode_tree_free(tree);
	tree = NULL;
	cr_assert_eq(rc_encode_new_operation(ctx,
		    "/test-encode-tree:interfaces[name='eth0']"
		    "/reset", &tree), 0, "empty action node created");
	rc_encode_tree_free(tree);
	tree = NULL;
	cr_assert_eq(rc_encode_new_operation(ctx, "/test-encode-tree:nope",
		    &tree), 1, "unknown operation distinguished");
	cr_assert_null(tree, "no tree for unknown operation");
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* find_target                                                         */
/* ------------------------------------------------------------------ */

Test(EncodeTree, find_target_nested)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL;
	const void *label = NULL, *deep = NULL, *root = NULL;

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	cr_assert_not_null(album, "album");

	label = rc_encode_find_target(album, "album/admin/label");
	cr_assert_not_null(label, "admin/label found");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )label),
		"my-album", "label value");

	deep = rc_encode_find_target(album, "/album/admin/sub/deep");
	cr_assert_not_null(deep, "deep found");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )deep),
		"deep-value", "deep value");

	/* Single-segment xpath — the body IS the target (regression: used to
	 * crash on a NULL advance). */
	root = rc_encode_find_target(album, "album");
	cr_assert_not_null(root, "single segment");
	cr_assert_eq(root, album, "single segment returns root");

	cr_assert_null(rc_encode_find_target(album, "album/admin/admin"),
		"missing child rejected");
	cr_assert_null(rc_encode_find_target(album, "album/year/string"),
		"missing child rejected");
	cr_assert_null(rc_encode_find_target(album, "admin/label"),
		"top-level mismatch rejected");
	cr_assert_null(rc_encode_find_target(album, NULL),
		"NULL xpath rejected");
	cr_assert_null(rc_encode_find_target(NULL, "album"),
		"NULL tree rejected");
	lyd_free_tree(album);
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* child_segment                                                       */
/* ------------------------------------------------------------------ */

Test(EncodeTree, child_segment_leaf)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL, *genre = NULL;
	char out[256];

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	cr_assert_not_null(album, "album");
	genre = lyd_child(album);
	cr_assert_not_null(genre, "genre");

	/* Parent module empty → module prefix always prepended. */
	cr_assert_eq(rc_encode_child_segment(genre, NULL, out, sizeof(out)),
		0, "leaf segment");
	cr_assert_str_eq(out, "test-encode-tree:genre", "prefixed");

	/* Same module → bare name. */
	cr_assert_eq(rc_encode_child_segment(genre, "test-encode-tree",
		    out, sizeof(out)), 0, "same-module segment");
	cr_assert_str_eq(out, "genre", "bare");

	/* Different module → prefixed. */
	cr_assert_eq(rc_encode_child_segment(genre, "other", out,
		    sizeof(out)), 0, "different-module segment");
	cr_assert_str_eq(out, "test-encode-tree:genre", "prefixed");

	/* NULL tree / NULL out / zero cap → -1. */
	cr_assert_eq(rc_encode_child_segment(NULL, NULL, out, sizeof(out)),
		-1, "NULL tree");
	cr_assert_eq(rc_encode_child_segment(genre, NULL, NULL,
		    sizeof(out)), -1, "NULL out");
	cr_assert_eq(rc_encode_child_segment(genre, NULL, out, 0), -1,
		"zero cap");
	lyd_free_tree(album);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, child_segment_list_and_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *list = NULL, *tags = NULL;
	char out[256];

	cr_assert_not_null(ctx, "setup");
	list = et_build_interfaces(ctx);
	tags = et_build_tags(ctx, "rock");
	cr_assert_not_null(list, "list");
	cr_assert_not_null(tags, "tags");

	cr_assert_eq(rc_encode_child_segment(list, "test-encode-tree",
		    out, sizeof(out)), 0, "list segment");
	cr_assert_str_eq(out, "interfaces=eth0", "list with key");

	cr_assert_eq(rc_encode_child_segment(tags, "test-encode-tree",
		    out, sizeof(out)), 0, "leaf-list segment");
	cr_assert_str_eq(out, "tags=rock", "leaf-list with value");

	/* Short cap → -1. */
	cr_assert_eq(rc_encode_child_segment(list, "test-encode-tree",
		    out, 4), -1, "short cap");
	lyd_free_tree(list);
	lyd_free_tree(tags);
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* patch_compatible                                                    */
/* ------------------------------------------------------------------ */

Test(EncodeTree, patch_compatible_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tags = NULL;

	cr_assert_not_null(ctx, "setup");
	tags = et_build_tags(ctx, "rock");
	cr_assert_not_null(tags, "tags");

	cr_assert_eq(rc_encode_patch_compatible(tags,
		    "/test-encode-tree:tags[.='rock']"), 1,
		"same value");
	cr_assert_eq(rc_encode_patch_compatible(tags,
		    "/test-encode-tree:tags[.='jazz']"), 0,
		"different value");
	cr_assert_eq(rc_encode_patch_compatible(tags,
		    "/test-encode-tree:tags[.='rock'][.='jazz']"), -1,
		"two groups rejected");
	cr_assert_eq(rc_encode_patch_compatible(NULL,
		    "/test-encode-tree:tags[.='rock']"), -1,
		"NULL tree");
	cr_assert_eq(rc_encode_patch_compatible(tags, NULL), -1,
		"NULL xpath");
	lyd_free_tree(tags);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, patch_compatible_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *list = NULL;

	cr_assert_not_null(ctx, "setup");
	list = et_build_interfaces(ctx);
	cr_assert_not_null(list, "interfaces");

	cr_assert_eq(rc_encode_patch_compatible(list,
		    "/test-encode-tree:interfaces[name='eth0']"), 1,
		"same key");
	cr_assert_eq(rc_encode_patch_compatible(list,
		    "/test-encode-tree:interfaces[name='eth1']"), 0,
		"different key");
	cr_assert_eq(rc_encode_patch_compatible(list,
		    "/test-encode-tree:interfaces[name='eth0'][speed='100']"),
		0,
		"extra predicate rejected");
	lyd_free_tree(list);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, patch_compatible_container_is_unconstrained)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL;

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	cr_assert_not_null(album, "album");

	cr_assert_eq(rc_encode_patch_compatible(album,
		    "/test-encode-tree:album"), 1,
		"container unconstrained");
	cr_assert_eq(rc_encode_patch_compatible(album,
		    "/test-encode-tree:album/admin"), 1,
		"nested container unconstrained");
	lyd_free_tree(album);
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* multi_instance_count (RFC 8040 §4.3)                                */
/* ------------------------------------------------------------------ */

Test(EncodeTree, multi_instance_count_single_and_absent)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *first = NULL;

	cr_assert_not_null(ctx, "setup");
	first = et_build_interfaces(ctx);
	cr_assert_not_null(first, "instance");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:interfaces"), 1,
		"single instance");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:interfaces[name='eth0']"), 1,
		"predicate pins to one");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:interfaces[name='eth9']"), 1,
		"predicate ignored by find_target");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:tags"), 0, "no tags");
	cr_assert_eq(rc_encode_multi_instance_count(NULL, "x"), -1,
		"NULL tree");
	cr_assert_eq(rc_encode_multi_instance_count(first, ""), -1,
		"empty xpath");
	lyd_free_siblings(first);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, multi_instance_count_two_instances)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *first = NULL, *second = NULL;

	cr_assert_not_null(ctx, "setup");
	first = et_build_interfaces(ctx);
	cr_assert_not_null(first, "first instance");
	if (lyd_new_path(first, ctx,
		    "/test-encode-tree:interfaces[name='eth1']", NULL, 0,
		    &second) != LY_SUCCESS) {
		cr_assert_not_null(second, "second instance");
	}
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:interfaces"), 2,
		"two instances -> multi");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:interfaces[name='eth1']"), 1,
		"predicate pins to one");
	lyd_free_siblings(first);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, multi_instance_count_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *first = NULL, *second = NULL;

	cr_assert_not_null(ctx, "setup");
	first = et_build_tags(ctx, "rock");
	cr_assert_not_null(first, "first tag");
	if (lyd_new_path(first, ctx, "/test-encode-tree:tags[.='pop']",
		    NULL, 0, &second) != LY_SUCCESS) {
		cr_assert_not_null(second, "second tag");
	}
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:tags"), 2, "two leaf-list values");
	cr_assert_eq(rc_encode_multi_instance_count(first,
		    "/test-encode-tree:tags[.='pop']"), 1,
		"predicate pins to one");
	lyd_free_siblings(first);
	et_teardown(ctx, dir, yang);
}

Test(EncodeTree, multi_instance_count_nested_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL;

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	cr_assert_not_null(album, "album");
	cr_assert_eq(rc_encode_multi_instance_count(album,
		    "/test-encode-tree:album/admin"), 1,
		"nested container single");
	cr_assert_eq(rc_encode_multi_instance_count(album,
		    "/test-encode-tree:album/admin/sub/deep"), 1,
		"nested leaf single");
	cr_assert_eq(rc_encode_multi_instance_count(album,
		    "/test-encode-tree:album"), 1, "root single");
	lyd_free_tree(album);
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* default_wd_flags (RFC 8040 §3.5.4)                                  */
/* ------------------------------------------------------------------ */

Test(EncodeTree, default_wd_flags_leaf_and_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = NULL, *tags = NULL;
	const void *genre, *admin;

	cr_assert_not_null(ctx, "setup");
	album = et_build_album(ctx);
	cr_assert_not_null(album, "album");
	genre = rc_encode_find_target(album, "/test-encode-tree:album/genre");
	cr_assert_not_null(genre, "genre leaf");
	cr_assert_eq(rc_encode_default_wd_flags(LYD_PRINT_WD_EXPLICIT,
		    genre), LYD_PRINT_WD_ALL,
		"leaf target forces report-all");
	cr_assert_eq(rc_encode_default_wd_flags(LYD_PRINT_WD_TRIM, genre),
		LYD_PRINT_WD_ALL, "trim overridden for leaf");
	admin = rc_encode_find_target(album, "/test-encode-tree:album/admin");
	cr_assert_not_null(admin, "admin container");
	cr_assert_eq(rc_encode_default_wd_flags(LYD_PRINT_WD_EXPLICIT,
		    admin), LYD_PRINT_WD_EXPLICIT,
		"container keeps requested mode");
	tags = et_build_tags(ctx, "rock");
	cr_assert_not_null(tags, "tags");
	cr_assert_eq(rc_encode_default_wd_flags(0, tags), LYD_PRINT_WD_ALL,
		"leaf-list target forces report-all");
	cr_assert_eq(rc_encode_default_wd_flags(LYD_PRINT_WD_EXPLICIT,
		    NULL), LYD_PRINT_WD_EXPLICIT,
		"absent target keeps requested mode");
	lyd_free_tree(album);
	lyd_free_siblings(tags);
	et_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* operations_tree (RFC 8040 §3.3.2)                                   */
/* ------------------------------------------------------------------ */

Test(EncodeTree, operations_tree_lists_rpcs_only)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	void *tree = NULL;
	char *out = NULL;

	cr_assert_not_null(ctx, "setup");
	cr_assert_eq(rc_encode_operations_tree(ctx, &tree), 0,
		"operations tree built");
	cr_assert_not_null(tree, "tree set");
	cr_assert_eq(rc_encode_print_api(tree, RC_ENCODE_JSON, &out), 0,
		"printed");
	cr_assert_not_null(out, "output");
	cr_assert_not_null(strstr(out, "\"operations\""),
		"operations container");
	cr_assert_not_null(strstr(out, "\"test-encode-tree:netconf-check\""),
		"rpc listed");
	/* No other module rpc in the test context. */
	cr_assert_eq(rc_encode_operations_tree(NULL, &tree), -1,
		"NULL ctx rejected");
	cr_assert_eq(rc_encode_operations_tree(ctx, NULL), -1,
		"NULL out rejected");
	free(out);
	rc_encode_tree_free(tree);
	et_teardown(ctx, dir, yang);
}

/* §4.8.2 — prune_depth on the album tree. */

Test(EncodeTree, prune_depth_levels)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *album = et_build_album(ctx);
	void *pruned = NULL;
	char *out = NULL;

	cr_assert_not_null(ctx, "setup");
	cr_assert_not_null(album, "album built");

	cr_assert_eq(rc_encode_prune_depth(album, 1, &pruned), 0, "depth 1");
	cr_assert_eq(rc_encode_print_api(pruned, RC_ENCODE_JSON, &out), 0,
		"depth 1 printed");
	cr_assert_not_null(strstr(out, "\"test-encode-tree:album\""),
		"depth 1 keeps album");
	cr_assert_null(strstr(out, "genre"), "depth 1 drops children");
	cr_assert_null(strstr(out, "admin"), "depth 1 drops containers");
	free(out);
	out = NULL;
	rc_encode_tree_free(pruned);
	pruned = NULL;

	cr_assert_eq(rc_encode_prune_depth(album, 2, &pruned), 0, "depth 2");
	cr_assert_eq(rc_encode_print_api(pruned, RC_ENCODE_JSON, &out), 0,
		"depth 2 printed");
	cr_assert_not_null(strstr(out, "\"genre\""), "depth 2 keeps leaf");
	cr_assert_not_null(strstr(out, "\"admin\""), "depth 2 keeps container");
	cr_assert_null(strstr(out, "label"), "depth 2 drops grandchildren");
	free(out);
	out = NULL;
	rc_encode_tree_free(pruned);
	pruned = NULL;

	cr_assert_eq(rc_encode_prune_depth(album, 3, &pruned), 0, "depth 3");
	cr_assert_eq(rc_encode_print_api(pruned, RC_ENCODE_JSON, &out), 0,
		"depth 3 printed");
	cr_assert_not_null(strstr(out, "\"label\""), "depth 3 keeps label");
	cr_assert_not_null(strstr(out, "\"sub\""), "depth 3 keeps sub");
	cr_assert_null(strstr(out, "deep"), "depth 3 drops deep leaf");
	free(out);
	rc_encode_tree_free(pruned);

	cr_assert_eq(rc_encode_prune_depth(album, 0, &pruned), -1,
		"depth 0 rejected");
	cr_assert_eq(rc_encode_prune_depth(album, -1, &pruned), -1,
		"depth -1 rejected");
	cr_assert_eq(rc_encode_prune_depth(NULL, 1, &pruned), -1,
		"NULL tree rejected");
	rc_encode_tree_free(album);
	et_teardown(ctx, dir, yang);
}

/* RFC 8040 §9.1 — rc_encode_capabilities tree. */

Test(EncodeTree, capabilities_tree_lists_uris)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	static const char * const uris[] = {
		"urn:ietf:params:restconf:capability:defaults:1.0?basic-mode=explicit",
		"urn:ietf:params:restconf:capability:depth:1.0",
	};
	void *tree = NULL;
	char *out = NULL;

	cr_assert_not_null(ctx, "setup");
	cr_assert_not_null(ly_ctx_load_module(ctx, "ietf-restconf-monitoring",
		    NULL, NULL), "monitoring module loaded");
	cr_assert_eq(rc_encode_capabilities(ctx, uris,
		    sizeof(uris) / sizeof(uris[0]), &tree), 0, "built");
	cr_assert_not_null(tree, "tree set");
	cr_assert_eq(rc_encode_print(tree, RC_ENCODE_JSON, 0, &out), 0,
		"printed");
	cr_assert_not_null(strstr(out,
		    "\"ietf-restconf-monitoring:restconf-state\""),
		"restconf-state root");
	cr_assert_not_null(strstr(out, "\"capabilities\""),
		"capabilities container");
	cr_assert_not_null(strstr(out, "basic-mode=explicit"),
		"defaults URI present");
	cr_assert_not_null(strstr(out, ":depth:1.0"), "depth URI present");
	free(out);
	out = NULL;
	rc_encode_tree_free(tree);
	tree = NULL;

	cr_assert_eq(rc_encode_capabilities(ctx, NULL, 1, &tree), -1,
		"NULL uris with count rejected");
	cr_assert_eq(rc_encode_capabilities(NULL, uris, 2, &tree), -1,
		"NULL ctx rejected");
	cr_assert_eq(rc_encode_capabilities(ctx, uris, 2, NULL), -1,
		"NULL out rejected");
	et_teardown(ctx, dir, yang);
}

/* §9.2 — monitoring tree: capabilities + empty streams container. */

Test(EncodeTree, monitoring_tree_has_empty_streams)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = et_setup(dir, sizeof(dir), yang, sizeof(yang));
	static const char * const uris[] = {
		"urn:ietf:params:restconf:capability:depth:1.0",
	};
	void *tree = NULL;
	char *out = NULL;

	cr_assert_not_null(ctx, "setup");
	cr_assert_not_null(ly_ctx_load_module(ctx, "ietf-restconf-monitoring",
		    NULL, NULL), "monitoring module loaded");
	cr_assert_eq(rc_encode_monitoring_tree(ctx, uris,
		    sizeof(uris) / sizeof(uris[0]), NULL, &tree), 0, "built");
	cr_assert_not_null(tree, "tree set");
	cr_assert_eq(rc_encode_print_api(tree, RC_ENCODE_JSON, &out), 0,
		"printed");
	cr_assert_not_null(strstr(out, "\"capabilities\""),
		"capabilities present");
	cr_assert_not_null(strstr(out, ":depth:1.0"), "capability URI present");
	cr_assert_not_null(strstr(out, "\"streams\""),
		"streams container present (§9.2)");
	cr_assert_null(strstr(out, "\"stream\""),
		"no stream entry without a location");
	free(out);
	rc_encode_tree_free(tree);
	tree = NULL;

	cr_assert_eq(rc_encode_monitoring_tree(ctx, uris, 1,
		    "https://h/restconf/data/restconf-state/streams/NETCONF",
		    &tree), 0, "built with location");
	cr_assert_not_null(tree, "tree set");
	cr_assert_eq(rc_encode_print_api(tree, RC_ENCODE_JSON, &out), 0,
		"printed");
	cr_assert_not_null(strstr(out, "\"NETCONF\""),
		"NETCONF stream announced (§6.3.1)");
	cr_assert_not_null(strstr(out, "\"location\""),
		"stream access location present (§6.2)");
	free(out);
	rc_encode_tree_free(tree);
	tree = NULL;

	cr_assert_eq(rc_encode_monitoring_tree(NULL, uris, 1, NULL, &tree),
		-1, "NULL ctx rejected");
	cr_assert_eq(rc_encode_monitoring_tree(ctx, NULL, 1, NULL, &tree), -1,
		"NULL uris with count rejected");
	cr_assert_eq(rc_encode_monitoring_tree(ctx, uris, 1, NULL, NULL), -1,
		"NULL out rejected");
	et_teardown(ctx, dir, yang);
}
