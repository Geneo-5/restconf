/*
 * Unit tests — §4.8.5/§4.8.6 ordered-by-user helpers: kind detection,
 * anchor building, insert staging, nested detection, re-rooting.
 * Each test builds its own module + trees (criterion runs in parallel).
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
        "module test-userord {\n"
        "  namespace \"urn:test:userord\";\n"
        "  prefix tu;\n"
        "  revision 2026-12-29;\n"
        "  container parent {\n"
        "    leaf label { type string; }\n"
        "    leaf-list nested-ll {\n"
        "      type string;\n"
        "      ordered-by user;\n"
        "      config true;\n"
        "    }\n"
        "    list nested-list {\n"
        "      key \"name\";\n"
        "      ordered-by user;\n"
        "      config true;\n"
        "      leaf name { type string; }\n"
        "      leaf val { type uint32; }\n"
        "    }\n"
        "  }\n"
        "  list top-list {\n"
        "    key \"name code\";\n"
        "    ordered-by user;\n"
        "    config true;\n"
        "    leaf name { type string; }\n"
        "    leaf code { type uint32; }\n"
        "    leaf val { type uint32; }\n"
        "  }\n"
        "  leaf-list top-ll {\n"
        "    type string;\n"
        "    ordered-by user;\n"
        "    config true;\n"
        "  }\n"
        "  leaf-list normal-ll {\n"
        "    type string;\n"
        "    config true;\n"
        "  }\n"
        "  list normal-list {\n"
        "    key \"name\";\n"
        "    config true;\n"
        "    leaf name { type string; }\n"
        "    leaf val { type uint32; }\n"
        "  }\n"
        "  list dup-list {\n"
        "    ordered-by user;\n"
        "    config false;\n"
        "    leaf v { type uint32; }\n"
        "  }\n"
        "}\n";

/* Create a temp dir with the test module, compile + load it. */
static struct ly_ctx *
uo_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-userord-XXXXXX";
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
	if ((snprintf(yang_out, yang_cap, "%s/test-userord.yang",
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

		if ((snprintf(search, sizeof(search), "%s:%s", dir,
			    RESTCONF_TEST_YANG_DIR) < 0) ||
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
	mod = ly_ctx_load_module(ctx, "test-userord", NULL, NULL);
	if (!mod) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

static void
uo_teardown(struct ly_ctx *ctx, const char *dir, const char *yang)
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

/* Parse a JSON body with the test module — mirrors rc_encode_parse. */
static struct lyd_node *
uo_parse(struct ly_ctx *ctx, const char *json)
{
	struct lyd_node *tree = NULL;
	size_t len = strlen(json);
	LY_ERR ret;

	ret = lyd_parse_data_mem_len(ctx, json, ( uint32_t )len, LYD_JSON,
		    LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, &tree);
	if (ret != LY_SUCCESS) {
		return NULL;
	}
	return tree;
}

/* Find a direct child by schema name. */
static struct lyd_node *
uo_child(const struct lyd_node *parent, const char *name)
{
	const struct lyd_node *child;

	for (child = lyd_child(( struct lyd_node * )parent); child;
	        child = child->next) {
		if (child->schema && (strcmp(child->schema->name, name) == 0)) {
			return ( struct lyd_node * )child;
		}
	}
	return NULL;
}

/* Find the Nth sibling (0-based) of a top-level chain. */
static struct lyd_node *
uo_nth_sibling(struct lyd_node *first, unsigned int n)
{
	struct lyd_node *node = first;
	unsigned int i;

	for (i = 0; i < n; i++) {
		if (!node || !node->next) {
			return NULL;
		}
		node = node->next;
	}
	return node;
}

/* Return the canonical value of a meta, or NULL if absent. */
static const char *
uo_meta_value(const struct lyd_node *node, const char *name)
{
	struct lyd_meta *meta = lyd_find_meta(node->meta, NULL, name);

	return meta ? lyd_get_meta_value(meta) : NULL;
}

/* ------------------------------------------------------------------ */
/* rc_encode_userord_kind                                              */
/* ------------------------------------------------------------------ */

Test(Userord, kind_detection)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *parent = NULL;
	struct lyd_node *top_list = NULL;
	struct lyd_node *top_ll = NULL;
	struct lyd_node *normal_ll = NULL;
	struct lyd_node *normal_list = NULL;
	struct lyd_node *dup_list = NULL;

	cr_assert_not_null(ctx, "setup");

	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\"]}}");
	cr_assert_not_null(tree, "nested parse");
	parent = tree;
	cr_assert_eq(rc_encode_userord_kind(parent), RC_USERORD_NONE,
		"container is not user-ordered");
	cr_assert_eq(rc_encode_userord_kind(uo_child(parent,
		    "nested-ll")), RC_USERORD_LEAFLIST,
		"nested ordered-by-user leaf-list");
	cr_assert_eq(rc_encode_userord_kind(NULL), RC_USERORD_NONE,
		"NULL is not user-ordered");

	tree = uo_parse(ctx,
		    "{\"test-userord:top-list\": [{\"name\": \"eth0\", \"code\": 1}]}");
	cr_assert_not_null(tree, "top-list parse");
	top_list = tree;
	cr_assert_eq(rc_encode_userord_kind(top_list), RC_USERORD_LIST,
		"ordered-by-user list");

	tree = uo_parse(ctx, "{\"test-userord:top-ll\": [\"a\"]}");
	cr_assert_not_null(tree, "top-ll parse");
	top_ll = tree;
	cr_assert_eq(rc_encode_userord_kind(top_ll), RC_USERORD_LEAFLIST,
		"ordered-by-user leaf-list");

	tree = uo_parse(ctx, "{\"test-userord:normal-ll\": [\"a\"]}");
	cr_assert_not_null(tree, "normal-ll parse");
	normal_ll = tree;
	cr_assert_eq(rc_encode_userord_kind(normal_ll), RC_USERORD_NONE,
		"non-ordered leaf-list");

	tree = uo_parse(ctx,
		    "{\"test-userord:normal-list\": [{\"name\": \"eth0\"}]}");
	cr_assert_not_null(tree, "normal-list parse");
	normal_list = tree;
	cr_assert_eq(rc_encode_userord_kind(normal_list), RC_USERORD_NONE,
		"non-ordered list");

	tree = uo_parse(ctx, "{\"test-userord:dup-list\": [{\"v\": 1}]}");
	cr_assert_not_null(tree, "dup-list parse");
	dup_list = tree;
	cr_assert_eq(rc_encode_userord_kind(dup_list), RC_USERORD_DUP_INST,
		"keyless ordered-by-user list");

	lyd_free_siblings(parent);
	lyd_free_siblings(top_list);
	lyd_free_siblings(top_ll);
	lyd_free_siblings(normal_ll);
	lyd_free_siblings(normal_list);
	lyd_free_siblings(dup_list);
	uo_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* rc_encode_userord_anchor                                            */
/* ------------------------------------------------------------------ */

Test(Userord, anchor_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx, "{\"test-userord:top-ll\": [\"v1\"]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_userord_anchor(tree, anchor, sizeof(anchor)), 0,
		"anchor built");
	cr_assert_str_eq(anchor, "v1", "leaf-list anchor is the raw value");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, anchor_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:top-list\": [{\"name\": \"eth0\", \"code\": 1}]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_userord_anchor(tree, anchor, sizeof(anchor)), 0,
		"anchor built");
	cr_assert_str_eq(anchor, "[name='eth0'][code='1']",
		"list anchor is key predicates in schema order");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, anchor_list_single_quote_value)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:top-list\": [{\"name\": \"it's\", \"code\": 1}]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_userord_anchor(tree, anchor, sizeof(anchor)), 0,
		"anchor built");
	cr_assert_str_eq(anchor, "[name=\"it's\"][code='1']",
		"single quote in value switches to double quotes");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, anchor_dup_inst)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *second = NULL;
	char anchor[256];

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:dup-list\": [{\"v\": 1}, {\"v\": 2}]}");
	cr_assert_not_null(tree, "parse");
	second = uo_nth_sibling(tree, 1);
	cr_assert_not_null(second, "second instance");
	cr_assert_eq(rc_encode_userord_anchor(second, anchor, sizeof(anchor)),
		0,
		"anchor built");
	cr_assert_str_eq(anchor, "2",
		"duplicate-instance anchor is the position");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, anchor_none_rejected)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx, "{\"test-userord:normal-ll\": [\"a\"]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_userord_anchor(tree, anchor, sizeof(anchor)), -1,
		"non-user-ordered node has no anchor");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* rc_encode_stage_insert                                              */
/* ------------------------------------------------------------------ */

Test(Userord, stage_insert_first_last)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx, "{\"test-userord:top-ll\": [\"a\"]}");
	cr_assert_not_null(tree, "parse");

	cr_assert_eq(rc_encode_stage_insert(tree, "first", NULL), 0,
		"first accepted");
	cr_assert_str_eq(uo_meta_value(tree, "yang:insert"), "first",
		"yang:insert staged");
	cr_assert_null(uo_meta_value(tree, "yang:value"),
		"no anchor meta for first");
	cr_assert_null(uo_meta_value(tree, "yang:key"),
		"no anchor meta for first");

	cr_assert_eq(rc_encode_stage_insert(tree, "last", NULL), 0,
		"last accepted");
	cr_assert_str_eq(uo_meta_value(tree, "yang:insert"), "last",
		"yang:insert updated");

	cr_assert_eq(rc_encode_stage_insert(tree, "", NULL), 0,
		"empty insert is a no-op");

	cr_assert_eq(rc_encode_stage_insert(tree, "middle", NULL), -1,
		"unknown insert rejected");

	cr_assert_eq(rc_encode_stage_insert(tree, "before", NULL), -1,
		"before without anchor rejected");
	cr_assert_eq(rc_encode_stage_insert(tree, "before", ""), -1,
		"before with empty anchor rejected");

	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, stage_insert_before_after)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *ll = NULL;
	struct lyd_node *dup = NULL;
	struct lyd_node *list = NULL;

	cr_assert_not_null(ctx, "setup");

	ll = uo_parse(ctx, "{\"test-userord:top-ll\": [\"a\"]}");
	cr_assert_not_null(ll, "leaf-list parse");
	cr_assert_eq(rc_encode_stage_insert(ll, "before", "v1"), 0,
		"leaf-list before accepted");
	cr_assert_str_eq(uo_meta_value(ll, "yang:insert"), "before",
		"insert staged");
	cr_assert_str_eq(uo_meta_value(ll, "yang:value"), "v1",
		"yang:value anchor staged");

	dup = uo_parse(ctx, "{\"test-userord:dup-list\": [{\"v\": 1}]}");
	cr_assert_not_null(dup, "dup-list parse");
	cr_assert_eq(rc_encode_stage_insert(dup, "after", "1"), 0,
		"dup-inst after accepted");
	cr_assert_str_eq(uo_meta_value(dup, "yang:insert"), "after",
		"insert staged");
	cr_assert_str_eq(uo_meta_value(dup, "yang:position"), "1",
		"yang:position anchor staged");

	list = uo_parse(ctx,
		    "{\"test-userord:top-list\": [{\"name\": \"eth0\", \"code\": 1}]}");
	cr_assert_not_null(list, "list parse");
	cr_assert_eq(rc_encode_stage_insert(list, "after",
		    "[name='eth0']"), 0,
		"list after accepted");
	cr_assert_str_eq(uo_meta_value(list, "yang:insert"), "after",
		"insert staged");
	cr_assert_str_eq(uo_meta_value(list, "yang:key"),
		"[name='eth0']",
		"yang:key anchor staged");

	lyd_free_siblings(ll);
	lyd_free_siblings(dup);
	lyd_free_siblings(list);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, stage_insert_non_userord_rejected)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:normal-list\": [{\"name\": \"eth0\"}]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_stage_insert(tree, "first", NULL), -1,
		"non-user-ordered node rejected");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* rc_encode_is_nested                                                 */
/* ------------------------------------------------------------------ */

Test(Userord, is_nested)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;

	cr_assert_not_null(ctx, "setup");

	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\"]}}");
	cr_assert_not_null(tree, "nested parse");
	cr_assert_eq(rc_encode_is_nested(tree), 0,
		"top-level container is not nested");
	cr_assert_eq(rc_encode_is_nested(uo_child(tree, "nested-ll")), 1,
		"nested leaf-list is nested");
	cr_assert_eq(rc_encode_is_nested(uo_child(tree, "label")), 1,
		"nested leaf is nested");
	cr_assert_eq(rc_encode_is_nested(NULL), 0, "NULL is not nested");

	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* rc_encode_find_instance                                             */
/* ------------------------------------------------------------------ */

Test(Userord, find_instance_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\", \"v2\"]}}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_instance(tree,
		    "/test-userord:parent/nested-ll[.='v2']");
	cr_assert_not_null(found, "v2 found");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )found), "v2",
		"found the v2 instance");

	found = rc_encode_find_instance(tree,
		    "/test-userord:parent/nested-ll[.='v3']");
	cr_assert_null(found, "v3 not found");

	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, find_instance_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:top-list\": [{\"name\": \"eth0\", \"code\": 1}]}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_instance(tree,
		    "/test-userord:top-list[name='eth0']");
	cr_assert_not_null(found, "eth0 found");

	found = rc_encode_find_instance(tree,
		    "/test-userord:top-list[name='eth0'][code='2']");
	cr_assert_null(found, "code mismatch rejected");

	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}

/* ------------------------------------------------------------------ */
/* rc_encode_re_root                                                   */
/* ------------------------------------------------------------------ */

Test(Userord, re_root_non_nested)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *out = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx, "{\"test-userord:top-ll\": [\"a\"]}");
	cr_assert_not_null(tree, "parse");
	cr_assert_eq(rc_encode_re_root(ctx, "/unused", tree,
		    ( void ** )&out), 0,
		"re-root accepted");
	cr_assert_eq(out, tree, "non-nested body unchanged");
	lyd_free_siblings(out);
	uo_teardown(ctx, dir, yang);
}

Test(Userord, re_root_nested)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *body = NULL;
	struct lyd_node *out = NULL;
	struct lyd_node *child = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\"]}}");
	cr_assert_not_null(tree, "parse");
	body = uo_child(tree, "nested-ll");
	cr_assert_not_null(body, "nested-ll child");

	cr_assert_eq(rc_encode_re_root(ctx, "/test-userord:parent", body,
		    ( void ** )&out), 0,
		"re-root accepted");
	cr_assert_not_null(out, "out set");
	cr_assert_str_eq(out->schema->name, "parent",
		"top-level is the parent container");
	child = uo_child(out, "nested-ll");
	cr_assert_not_null(child, "body inserted under parent");
	cr_assert_str_eq(lyd_get_value(child), "v1",
		"body value preserved");

	lyd_free_siblings(tree);
	lyd_free_siblings(out);
	uo_teardown(ctx, dir, yang);
}

/* Staging on a nested body then re-rooting: the yang:insert meta must
 * survive the move into the fresh parent chain (edit_flux order). */
Test(Userord, stage_then_reroot_preserves_meta)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *body = NULL;
	struct lyd_node *out = NULL;
	struct lyd_node *child = NULL;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"nested-ll\": [\"v2\"]}}");
	cr_assert_not_null(tree, "parse");
	body = uo_child(tree, "nested-ll");
	cr_assert_not_null(body, "nested-ll child");
	cr_assert_eq(rc_encode_stage_insert(body, "before", "v1"), 0,
		"stage accepted");
	cr_assert_eq(rc_encode_re_root(ctx, "/test-userord:parent", body,
		    ( void ** )&out), 0, "re-root accepted");
	child = uo_child(out, "nested-ll");
	cr_assert_not_null(child, "body grafted");
	cr_assert_str_eq(uo_meta_value(child, "yang:insert"), "before",
		"insert meta preserved");
	cr_assert_str_eq(uo_meta_value(child, "yang:value"), "v1",
		"anchor meta preserved");
	/* rc_encode_re_root grafts body out of tree: both chains are
	 * ours to free (leak found by LSan). */
	lyd_free_siblings(tree);
	lyd_free_siblings(out);
	uo_teardown(ctx, dir, yang);
}

/* Probe the predecessor of a nested-list instance: first → first flag,
 * later → predecessor anchor with all keys in schema order. */
Test(Userord, probe_predecessor_nested_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = uo_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	struct lyd_node *parent = NULL;
	char anchor[512];
	int first = -1;

	cr_assert_not_null(ctx, "setup");
	tree = uo_parse(ctx,
		    "{\"test-userord:parent\": {\"nested-list\": ["
		    "{\"name\": \"a\", \"val\": 1}, "
		    "{\"name\": \"b\", \"val\": 2}]}}");
	cr_assert_not_null(tree, "parse");
	parent = tree;
	cr_assert_eq(rc_encode_probe_predecessor(parent,
		    "nested-list[name='a']", anchor, sizeof(anchor),
		    &first), 0, "probe first accepted");
	cr_assert_eq(first, 1, "first instance");
	cr_assert_str_eq(anchor, "", "no anchor for first");
	cr_assert_eq(rc_encode_probe_predecessor(parent,
		    "nested-list[name='b']", anchor, sizeof(anchor),
		    &first), 0, "probe second accepted");
	cr_assert_eq(first, 0, "not first");
	cr_assert_str_eq(anchor, "[name='a']", "predecessor anchor");
	cr_assert_eq(rc_encode_probe_predecessor(parent,
		    "nested-list[name='z']", anchor, sizeof(anchor),
		    &first), -1, "absent target rejected");
	lyd_free_siblings(tree);
	uo_teardown(ctx, dir, yang);
}
