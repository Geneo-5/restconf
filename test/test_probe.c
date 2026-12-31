/*
 * Unit tests — probe helpers for the insert & point staging (§4.8.5/§4.8.6):
 * find_child_instance, find_top_instance, probe_predecessor.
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
        "module test-probe {\n"
        "  namespace \"urn:test:probe\";\n"
        "  prefix tp;\n"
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
        "    key \"name\";\n"
        "    ordered-by user;\n"
        "    config true;\n"
        "    leaf name { type string; }\n"
        "    leaf val { type uint32; }\n"
        "  }\n"
        "  leaf-list top-ll {\n"
        "    type string;\n"
        "    ordered-by user;\n"
        "    config true;\n"
        "  }\n"
        "}\n";

/* Create a temp dir with the test module, compile + load it. */
static struct ly_ctx *
tp_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-probe-XXXXXX";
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
	if ((snprintf(yang_out, yang_cap, "%s/test-probe.yang",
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
	mod = ly_ctx_load_module(ctx, "test-probe", NULL, NULL);
	if (!mod) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

/* Parse a JSON body with the test module — mirrors rc_encode_parse. */
static struct lyd_node *
tp_parse(struct ly_ctx *ctx, const char *json)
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

/* Find a leaf by name in a list instance. */
static struct lyd_node *
tp_leaf(const struct lyd_node *node, const char *name)
{
	const struct lyd_node *child;

	for (child = lyd_child(( struct lyd_node * )node); child;
	        child = child->next) {
		if (child->schema && (strcmp(child->schema->name, name) == 0)) {
			return ( struct lyd_node * )child;
		}
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* rc_encode_find_child_instance                                       */
/* ------------------------------------------------------------------ */

Test(Probe, find_child_instance_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\", \"v2\", \"v3\"]}}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_child_instance(tree,
		    "test-probe:nested-ll[.='v2']");
	cr_assert_not_null(found, "v2 found");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )found), "v2",
		"value matches");

	found = rc_encode_find_child_instance(tree,
		    "test-probe:nested-ll[.='v9']");
	cr_assert_null(found, "v9 absent");

	found = rc_encode_find_child_instance(tree,
		    "test-probe:nested-ll[.='v1']");
	cr_assert_not_null(found, "v1 found");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

Test(Probe, find_child_instance_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found;
	struct lyd_node *val;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:parent\": {\"label\": \"x\", \"nested-list\": [{\"name\": \"a\", \"val\": 1}, {\"name\": \"b\", \"val\": 2}]}}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_child_instance(tree,
		    "test-probe:nested-list[name='b']");
	cr_assert_not_null(found, "b found");
	val = tp_leaf(( struct lyd_node * )found, "val");
	cr_assert_not_null(val, "val present");
	cr_assert_str_eq(lyd_get_value(val), "2", "val matches");

	found = rc_encode_find_child_instance(tree,
		    "test-probe:nested-list[name='z']");
	cr_assert_null(found, "z absent");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* rc_encode_find_top_instance                                         */
/* ------------------------------------------------------------------ */

Test(Probe, find_top_instance_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found;
	struct lyd_node *val;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:top-list\": [{\"name\": \"a\", \"val\": 1}, {\"name\": \"b\", \"val\": 2}, {\"name\": \"c\", \"val\": 3}]}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_top_instance(tree,
		    "test-probe:top-list[name='b']");
	cr_assert_not_null(found, "b found");
	val = tp_leaf(( struct lyd_node * )found, "val");
	cr_assert_not_null(val, "val present");
	cr_assert_str_eq(lyd_get_value(val), "2", "val matches");

	found = rc_encode_find_top_instance(tree,
		    "test-probe:top-list[name='z']");
	cr_assert_null(found, "z absent");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

Test(Probe, find_top_instance_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	const void *found;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:top-ll\": [\"a\", \"b\", \"c\"]}");
	cr_assert_not_null(tree, "parse");

	found = rc_encode_find_top_instance(tree,
		    "test-probe:top-ll[.='b']");
	cr_assert_not_null(found, "b found");
	cr_assert_str_eq(lyd_get_value(( struct lyd_node * )found), "b",
		"value matches");

	found = rc_encode_find_top_instance(tree,
		    "test-probe:top-ll[.='z']");
	cr_assert_null(found, "z absent");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

/* ------------------------------------------------------------------ */
/* rc_encode_probe_predecessor                                         */
/* ------------------------------------------------------------------ */

Test(Probe, probe_predecessor_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];
	int first = -1;
	int ret;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:parent\": {\"label\": \"x\", \"nested-ll\": [\"v1\", \"v2\", \"v3\"]}}");
	cr_assert_not_null(tree, "parse");

	/* middle instance — predecessor "v1" */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:nested-ll[.='v2']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "v2 found");
	cr_assert_eq(first, 0, "not first");
	cr_assert_str_eq(anchor, "v1", "anchor is predecessor");

	/* first instance — first=1, empty anchor */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:nested-ll[.='v1']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "v1 found");
	cr_assert_eq(first, 1, "is first");
	cr_assert_str_eq(anchor, "", "anchor empty");

	/* absent — -1 */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:nested-ll[.='v9']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, -1, "absent");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

Test(Probe, probe_predecessor_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];
	int first = -1;
	int ret;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:parent\": {\"label\": \"x\", \"nested-list\": [{\"name\": \"a\", \"val\": 1}, {\"name\": \"b\", \"val\": 2}]}}");
	cr_assert_not_null(tree, "parse");

	/* middle instance — anchor is the predecessor's yang:key */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:nested-list[name='b']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "b found");
	cr_assert_eq(first, 0, "not first");
	cr_assert_str_eq(anchor, "[name='a']", "anchor is predecessor");

	/* first instance — first=1, empty anchor */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:nested-list[name='a']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "a found");
	cr_assert_eq(first, 1, "is first");
	cr_assert_str_eq(anchor, "", "anchor empty");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

Test(Probe, probe_predecessor_top_level_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];
	int first = -1;
	int ret;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:top-list\": [{\"name\": \"a\", \"val\": 1}, {\"name\": \"b\", \"val\": 2}, {\"name\": \"c\", \"val\": 3}]}");
	cr_assert_not_null(tree, "parse");

	/* middle instance — anchor is the predecessor's yang:key */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:top-list[name='b']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "b found");
	cr_assert_eq(first, 0, "not first");
	cr_assert_str_eq(anchor, "[name='a']", "anchor is predecessor");

	/* first instance — first=1, empty anchor */
	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:top-list[name='a']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "a found");
	cr_assert_eq(first, 1, "is first");
	cr_assert_str_eq(anchor, "", "anchor empty");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}

Test(Probe, probe_predecessor_top_level_leaf_list)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx = tp_setup(dir, sizeof(dir), yang, sizeof(yang));
	struct lyd_node *tree = NULL;
	char anchor[256];
	int first = -1;
	int ret;

	cr_assert_not_null(ctx, "setup");
	tree = tp_parse(ctx,
		    "{\"test-probe:top-ll\": [\"a\", \"b\"]}");
	cr_assert_not_null(tree, "parse");

	ret = rc_encode_probe_predecessor(tree,
		    "test-probe:top-ll[.='b']", anchor, sizeof(anchor),
		    &first);
	cr_assert_eq(ret, 0, "b found");
	cr_assert_eq(first, 0, "not first");
	cr_assert_str_eq(anchor, "a", "anchor is predecessor");

	ly_ctx_destroy(ctx);
	remove(yang);
	rmdir(dir);
}
