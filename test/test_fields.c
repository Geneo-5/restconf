/*
 * Unit tests — fields parameter (RFC 8040 §4.8.3): grammar validation and
 * tree pruning. Grammatic tests need no context; pruning tests build a tree
 * from a temporary YANG module (each test gets its own — criterion runs
 * tests in parallel).
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <libyang/libyang.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "encode.h"

static const char *YANG =
        "module test-fields {\n"
        "  namespace \"urn:test:fields\";\n"
        "  prefix tf;\n"
        "  revision 2026-12-18;\n"
        "  container album {\n"
        "    leaf genre { type string; }\n"
        "    leaf year { type uint32; }\n"
        "    container admin {\n"
        "      leaf label { type string; }\n"
        "      leaf catalogue-number { type uint32; }\n"
        "      container sub {\n"
        "        leaf deep { type string; }\n"
        "      }\n"
        "    }\n"
        "  }\n"
        "  list interfaces {\n"
        "    key \"name\";\n"
        "    leaf name { type string; }\n"
        "    leaf speed { type uint32; }\n"
        "  }\n"
        "}\n";

/* Create a temp dir with the test module, compile + load it. Returns the
 * context (caller destroys + cleans up via fields_teardown) or NULL. */
static struct ly_ctx *
fields_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-fields-XXXXXX";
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
	if ((snprintf(yang_out, yang_cap, "%s/test-fields.yang", dir) < 0) ||
	        (strlen(yang_out) >= yang_cap)) {
		return NULL;
	}
	f = fopen(yang_out, "w");
	if (!f) {
		return NULL;
	}
	fputs(YANG, f);
	fclose(f);
	/* Internal libyang modules (ietf-yang-semver, ...) live in the libyang
	 * module dir — colon-separate it from the temp dir so lys_parse_load
	 * finds them. */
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
	mod = ly_ctx_load_module(ctx, "test-fields", NULL, NULL);
	if (!mod) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

static void
fields_teardown(struct ly_ctx *ctx, const char *dir, const char *yang)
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

/* Build the album tree: genre/year + admin{label,catalogue-number,sub{deep}}.
 */
static struct lyd_node *
fields_build_album(struct ly_ctx *ctx)
{
	struct lyd_node *album = NULL, *genre = NULL, *year = NULL;
	struct lyd_node *admin = NULL, *label = NULL, *cn = NULL;
	struct lyd_node *sub = NULL, *deep = NULL;

	if (lyd_new_path(NULL, ctx, "/test-fields:album", NULL, 0, &album) !=
	        LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(album, NULL, "genre", "rock", 0,
		    &genre) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(album, NULL, "year", "2026", 0, &year) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_inner(album, NULL, "admin", 0, &admin) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(admin, NULL, "label", "my-album", 0, &label) !=
	        LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(admin, NULL, "catalogue-number", "42", 0, &cn) !=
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

/* Build two interfaces instances (eth0/100, eth1/200) chained as siblings. */
static struct lyd_node *
fields_build_interfaces(struct ly_ctx *ctx)
{
	struct lyd_node *i1 = NULL, *i2 = NULL;
	struct lyd_node *sp = NULL;

	/* A list needs a predicate — the key travels in the path. */
	if (lyd_new_path(NULL, ctx, "/test-fields:interfaces[name='eth0']",
		    NULL,
		    0, &i1) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(i1, NULL, "speed", "100", 0, &sp) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_path(NULL, ctx, "/test-fields:interfaces[name='eth1']",
		    NULL,
		    0, &i2) != LY_SUCCESS) {
		return NULL;
	}
	if (lyd_new_term(i2, NULL, "speed", "200", 0, &sp) != LY_SUCCESS) {
		return NULL;
	}
	/* libyang chains top-level siblings circularly: first.prev = last. */
	i1->next = i2;
	i2->prev = i1;
	i1->prev = i2;
	return i1;
}

/* Print a tree as JSON; caller frees with free(). */
static char *
fields_print(const struct lyd_node *tree)
{
	char *out = NULL;

	if (lyd_print_mem(&out, tree, LYD_JSON,
		    LYD_PRINT_SIBLINGS) != LY_SUCCESS) {
		return NULL;
	}
	return out;
}

/* ------------------------------------------------------------------ */
/* grammar                                                             */
/* ------------------------------------------------------------------ */

Test(Fields, grammar_valid)
{
	cr_assert_eq(rc_encode_fields_validate("genre"), 0, "single selector");
	cr_assert_eq(rc_encode_fields_validate("admin/label"), 0,
		"path");
	cr_assert_eq(rc_encode_fields_validate("genre;year"), 0,
		"multiple selectors");
	cr_assert_eq(rc_encode_fields_validate(
		    "admin(label;catalogue-number)"), 0,
		"sub-selector");
	cr_assert_eq(rc_encode_fields_validate("admin/label;year"), 0,
		"path + selector");
	cr_assert_eq(rc_encode_fields_validate(
		    "admin(label;catalogue-number);year"), 0,
		"sub-selector + selector");
	cr_assert_eq(rc_encode_fields_validate("test-fields:genre"), 0,
		"module-qualified");
	cr_assert_eq(rc_encode_fields_validate("admin(sub(deep))"), 0,
		"nested sub-selector");
	cr_assert_eq(rc_encode_fields_validate("_private-1.2-x"), 0,
		"ABNF identifier");
}

Test(Fields, grammar_invalid)
{
	cr_assert_eq(rc_encode_fields_validate(NULL), -1, "NULL");
	cr_assert_eq(rc_encode_fields_validate(""), -1, "empty");
	cr_assert_eq(rc_encode_fields_validate("XMLbad"), -1,
		"XML rule");
	cr_assert_eq(rc_encode_fields_validate("genre!"), -1,
		"illegal char");
	cr_assert_eq(rc_encode_fields_validate("admin("), -1,
		"unbalanced open");
	cr_assert_eq(rc_encode_fields_validate("admin)"), -1,
		"unbalanced close");
	cr_assert_eq(rc_encode_fields_validate("admin;"), -1,
		"trailing semicolon");
	cr_assert_eq(rc_encode_fields_validate(";genre"), -1,
		"leading semicolon");
	cr_assert_eq(rc_encode_fields_validate("admin//label"), -1,
		"empty segment");
	cr_assert_eq(rc_encode_fields_validate("admin(label"), -1,
		"unclosed sub-selector");
	cr_assert_eq(rc_encode_fields_validate("admin)label"), -1,
		"junk after close paren");
	cr_assert_eq(rc_encode_fields_validate("9genre"), -1,
		"identifier must not start with digit");
}

Test(Fields, grammar_too_long)
{
	char expr[600];
	size_t i;

	memset(expr, 'a', sizeof(expr) - 1);
	expr[sizeof(expr) - 1] = '\0';
	cr_assert_eq(rc_encode_fields_validate(expr), -1,
		"over 512 rejected");
	/* 17 segments — over the 16-segment cap */
	memset(expr, 0, sizeof(expr));
	for (i = 0; i < 17; i++) {
		strcat(expr, (i == 0) ? "a" : "/a");
	}
	cr_assert_eq(rc_encode_fields_validate(expr), -1,
		"over 16 segments rejected");
}

/* ------------------------------------------------------------------ */
/* pruning                                                             */
/* ------------------------------------------------------------------ */

Test(Fields, prune_multiple_selectors)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "genre;year", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "rock"), "genre kept");
	cr_assert_not_null(strstr(out, "2026"), "year kept");
	cr_assert_null(strstr(out, "my-album"), "label dropped");
	cr_assert_null(strstr(out, "catalogue-number"),
		"catalogue-number dropped");
	cr_assert_null(strstr(out, "deep-value"), "deep dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_sub_selector)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album,
		    "admin(label;catalogue-number)", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "my-album"), "label kept");
	cr_assert_not_null(strstr(out, "42"), "catalogue-number kept");
	cr_assert_null(strstr(out, "rock"), "genre dropped");
	cr_assert_null(strstr(out, "deep-value"), "sub/deep dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_path)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "admin/label", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "my-album"), "label kept");
	cr_assert_null(strstr(out, "42"), "catalogue-number dropped");
	cr_assert_null(strstr(out, "deep-value"), "sub dropped");
	cr_assert_null(strstr(out, "rock"), "genre dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_nested_path)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "admin/sub/deep", &pruned),
		0, "prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "deep-value"), "deep kept");
	cr_assert_null(strstr(out, "my-album"), "label dropped");
	cr_assert_null(strstr(out, "42"), "catalogue-number dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_list_instances_both_kept)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *inst;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	inst = fields_build_interfaces(ctx);
	cr_assert_not_null(inst, "instances built");
	cr_assert_not_null(inst->next, "two instances chained");
	cr_assert_eq(rc_encode_prune_fields(inst, "speed", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "eth0"), "first key kept");
	cr_assert_not_null(strstr(out, "eth1"), "second key kept");
	cr_assert_not_null(strstr(out, "100"), "first speed kept");
	cr_assert_not_null(strstr(out, "200"), "second speed kept");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(inst);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_module_qualified)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "test-fields:genre",
		    &pruned),
		0, "prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "rock"), "qualified selector matches");
	free(out);
	rc_encode_tree_free(pruned);
	/* A selector naming another module must not match — kept as empty
	   shell. */
	cr_assert_eq(rc_encode_prune_fields(album, "other:genre", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_null(strstr(out, "rock"), "foreign module dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_non_matching_is_noop)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "nonexistent", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_null(strstr(out, "rock"), "nothing kept");
	cr_assert_null(strstr(out, "my-album"), "nothing kept");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_leaf_target)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = NULL;
	char *out;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "genre", &pruned), 0,
		"prune ok");
	out = fields_print(( const struct lyd_node * )pruned);
	cr_assert_not_null(out, "print ok");
	cr_assert_not_null(strstr(out, "rock"), "leaf value kept");
	cr_assert_null(strstr(out, "2026"), "year dropped");
	free(out);
	rc_encode_tree_free(pruned);
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}

Test(Fields, prune_grammar_error_returns_minus1)
{
	char dir[128] = {'\0'}, yang[192] = {'\0'};
	struct ly_ctx *ctx;
	struct lyd_node *album;
	void *pruned = ( void * )0x1;

	ctx = fields_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "ctx built");
	album = fields_build_album(ctx);
	cr_assert_not_null(album, "album built");
	cr_assert_eq(rc_encode_prune_fields(album, "XMLbad", &pruned), -1,
		"grammar failure → -1");
	cr_assert_null(pruned, "output untouched on grammar failure");
	rc_encode_tree_free(album);
	fields_teardown(ctx, dir, yang);
}
