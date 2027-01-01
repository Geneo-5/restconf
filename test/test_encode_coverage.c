/*
 * Unit tests — coverage gap closure: rc_encode_wd_is_report_all,
 * rc_encode_materialize_defaults, rc_encode_error_body,
 * rc_encode_api_resource / rc_encode_api_resource_tree (previously
 * untested) and rc_store_uri_to_xpath (URI → XPath conversion).
 * Pure libyang trees for the encode side; real sysrepo dev repo for
 * the store side (skipped visibly when unavailable).
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <libyang/libyang.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "encode.h"
#include "store.h"

static const char *YANG =
        "module test-encode-coverage {\n"
        "  yang-version 1.1;\n"
        "  namespace \"urn:test:encode-coverage\";\n"
        "  prefix tec;\n"
        "  revision 2026-12-31;\n"
        "  container album {\n"
        "    leaf genre { type string; default \"jazz\"; }\n"
        "    leaf year { type uint32; }\n"
        "    leaf-list tags { type string; default \"a\"; }\n"
        "  }\n"
        "}\n";

/* Temp dir + module + ietf-yang-library + ietf-restconf (needed for the
 * errors / api-resource trees). Returns the context or NULL. */
static struct ly_ctx *
ec_setup(char *dir_out, size_t dir_cap, char *yang_out, size_t yang_cap)
{
	char tmpl[] = "/tmp/rc-encode-coverage-XXXXXX";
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
	if ((snprintf(yang_out, yang_cap, "%s/test-encode-coverage.yang",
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
	if (!ly_ctx_load_module(ctx, "test-encode-coverage", NULL, NULL) ||
	        !ly_ctx_load_module(ctx, "ietf-yang-library", NULL, NULL) ||
	        !ly_ctx_load_module(ctx, "ietf-restconf", NULL, NULL)) {
		ly_ctx_destroy(ctx);
		return NULL;
	}
	return ctx;
}

static void
ec_teardown(struct ly_ctx *ctx, const char *dir, const char *yang)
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

static struct lyd_node *
ec_build_empty_album(struct ly_ctx *ctx)
{
	struct lyd_node *album = NULL;

	if (lyd_new_path(NULL, ctx, "/test-encode-coverage:album", NULL, 0,
		    &album) != LY_SUCCESS) {
		return NULL;
	}
	return album;
}

static char *
ec_print_json(void *tree, unsigned int wd_flags)
{
	char *out = NULL;

	if (rc_encode_print(tree, RC_ENCODE_JSON, wd_flags, &out) != 0) {
		return NULL;
	}
	return out;
}

/* ---- rc_encode_wd_is_report_all ----------------------------------- */

Test(EncodeCoverage, wd_is_report_all_only_for_all_modes)
{
	cr_assert_eq(rc_encode_wd_is_report_all(0), 0, "0 is not report-all");
	cr_assert_eq(rc_encode_wd_is_report_all(LYD_PRINT_WD_EXPLICIT), 0,
		"explicit is not report-all");
	cr_assert_eq(rc_encode_wd_is_report_all(LYD_PRINT_WD_TRIM), 0,
		"trim is not report-all");
	cr_assert_eq(rc_encode_wd_is_report_all(LYD_PRINT_WD_ALL), 1,
		"report-all");
	cr_assert_eq(rc_encode_wd_is_report_all(LYD_PRINT_WD_ALL_TAG), 1,
		"report-all-tagged");
	cr_assert_eq(rc_encode_wd_is_report_all(
		    LYD_PRINT_WD_ALL | LYD_PRINT_WD_EXPLICIT), 1,
		"combined flags still report-all");
}

/* ---- rc_encode_materialize_defaults ------------------------------- */

Test(EncodeCoverage, materialize_defaults_adds_implicit_defaults)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	char *out;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ec_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");

	cr_assert_eq(rc_encode_materialize_defaults(album), 0,
		"materialization accepted");
	/* Idempotent: a second pass must not fail or duplicate. */
	cr_assert_eq(rc_encode_materialize_defaults(album), 0,
		"second materialization accepted");
	out = ec_print_json(album, LYD_PRINT_WD_ALL);
	cr_assert_not_null(out, "print");
	cr_assert((strstr(out, "\"genre\"") != NULL) &&
		(strstr(out, "jazz") != NULL),
		"report-all print carries implicit genre default");
	cr_assert((strstr(out, "\"tags\"") != NULL) &&
		(strstr(out, "\"a\"") != NULL),
		"report-all print carries implicit tags default");
	cr_assert(strstr(out, "\"year\"") == NULL,
		"leaf without default stays absent");
	free(out);
	lyd_free_tree(album);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, materialize_defaults_preserves_explicit_values)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	struct lyd_node *album;
	struct lyd_node *genre = NULL;
	char *out;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");
	album = ec_build_empty_album(ctx);
	cr_assert_not_null(album, "empty album");
	cr_assert_eq(lyd_new_term(album, NULL, "genre", "rock", 0, &genre),
		LY_SUCCESS, "explicit genre");

	cr_assert_eq(rc_encode_materialize_defaults(album), 0,
		"materialization accepted");
	cr_assert_str_eq(lyd_get_value(genre), "rock",
		"explicit value not overwritten by default");
	out = ec_print_json(album, LYD_PRINT_WD_ALL);
	cr_assert_not_null(out, "print");
	cr_assert(strstr(out, "rock") != NULL,
		"printed value is the explicit one");
	cr_assert(strstr(out, "jazz") == NULL,
		"default not printed over explicit");
	free(out);
	lyd_free_tree(album);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, materialize_defaults_null_rejected)
{
	cr_assert_eq(rc_encode_materialize_defaults(NULL), -1, "NULL tree");
}

/* ---- rc_encode_error_body ----------------------------------------- */

Test(EncodeCoverage, error_body_json_with_message)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_error_body(ctx, "protocol", "unknown-element",
		    "no such data", RC_ENCODE_JSON, &out), 0, "build JSON");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "\"ietf-restconf:errors\"") != NULL,
		"errors root qualified");
	cr_assert(strstr(out, "\"error-type\"") != NULL, "error-type leaf");
	cr_assert(strstr(out, "protocol") != NULL, "error-type value");
	cr_assert(strstr(out, "\"error-tag\"") != NULL, "error-tag leaf");
	cr_assert(strstr(out, "unknown-element") != NULL, "error-tag value");
	cr_assert(strstr(out, "\"error-message\"") != NULL,
		"error-message leaf");
	cr_assert(strstr(out, "no such data") != NULL, "error-message value");
	free(out);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, error_body_json_without_message)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_error_body(ctx, "application",
		    "resource-denied", NULL, RC_ENCODE_JSON, &out), 0,
		"build without message");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "\"error-message\"") == NULL,
		"no error-message leaf when message is NULL");
	free(out);

	out = NULL;
	cr_assert_eq(rc_encode_error_body(ctx, "application",
		    "resource-denied", "", RC_ENCODE_JSON, &out), 0,
		"build with empty message");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "\"error-message\"") == NULL,
		"no error-message leaf when message is empty");
	free(out);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, error_body_xml)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_error_body(ctx, "transport",
		    "operation-not-supported", "bad method",
		    RC_ENCODE_XML, &out), 0, "build XML");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "<errors") != NULL, "XML errors root");
	cr_assert(strstr(out, "<error-type>transport</error-type>") != NULL,
		"XML error-type");
	cr_assert(strstr(out,
		    "<error-tag>operation-not-supported</error-tag>") !=
		NULL, "XML error-tag");
	cr_assert(strstr(out, "<error-message>bad method</error-message>") !=
		NULL, "XML error-message");
	free(out);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, error_body_bad_args_rejected)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_error_body(NULL, "protocol", "invalid-value",
		    NULL, RC_ENCODE_JSON, &out), -1, "NULL ctx");
	cr_assert_null(out, "out untouched on NULL ctx");
	cr_assert_eq(rc_encode_error_body(ctx, NULL, "invalid-value", NULL,
		    RC_ENCODE_JSON, &out), -1, "NULL error-type");
	cr_assert_eq(rc_encode_error_body(ctx, "protocol", NULL, NULL,
		    RC_ENCODE_JSON, &out), -1, "NULL error-tag");
	cr_assert_eq(rc_encode_error_body(ctx, "protocol", "invalid-value",
		    NULL, RC_ENCODE_JSON, NULL), -1, "NULL out");
	ec_teardown(ctx, dir, yang);
}

/* ---- rc_encode_api_resource / _tree ------------------------------- */

Test(EncodeCoverage, api_resource_json_explicit_revision)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_api_resource(ctx, "2017-01-26",
		    RC_ENCODE_JSON, &out), 0, "build JSON API resource");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "\"ietf-restconf:restconf\"") != NULL,
		"restconf root qualified");
	cr_assert(strstr(out, "\"data\"") != NULL, "data container");
	cr_assert(strstr(out, "\"operations\"") != NULL,
		"operations container");
	cr_assert(strstr(out, "\"yang-library-version\"") != NULL,
		"yang-library-version leaf");
	cr_assert(strstr(out, "2017-01-26") != NULL, "explicit revision");
	free(out);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, api_resource_xml_explicit_revision)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_api_resource(ctx, "2017-01-26",
		    RC_ENCODE_XML, &out), 0, "build XML API resource");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "<restconf") != NULL, "XML restconf root");
	cr_assert(strstr(out, "<data") != NULL, "XML data container");
	cr_assert(strstr(out, "<operations") != NULL,
		"XML operations container");
	cr_assert(strstr(out,
		    "<yang-library-version>2017-01-26</yang-library-version>")
		!=
		NULL, "XML revision");
	free(out);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, api_resource_tree_then_print_api)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	void *tree = NULL;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	/* NULL revision: fetched from the implemented ietf-yang-library. */
	cr_assert_eq(rc_encode_api_resource_tree(ctx, NULL, &tree), 0,
		"build tree with fetched revision");
	cr_assert_not_null(tree, "tree built");
	cr_assert_eq(rc_encode_print_api(tree, RC_ENCODE_JSON, &out), 0,
		"print_api");
	cr_assert_not_null(out, "output");
	cr_assert(strstr(out, "\"yang-library-version\"") != NULL,
		"fetched revision present");
	cr_assert(strstr(out, "\"data\"") != NULL, "data container");
	cr_assert(strstr(out, "\"operations\"") != NULL,
		"operations container");
	free(out);
	rc_encode_tree_free(tree);
	ec_teardown(ctx, dir, yang);
}

Test(EncodeCoverage, api_resource_bad_args_rejected)
{
	char dir[256] = "", yang[512] = "";
	struct ly_ctx *ctx;
	void *tree = NULL;
	char *out = NULL;

	ctx = ec_setup(dir, sizeof(dir), yang, sizeof(yang));
	cr_assert_not_null(ctx, "setup");

	cr_assert_eq(rc_encode_api_resource(NULL, "2017-01-26",
		    RC_ENCODE_JSON, &out), -1, "NULL ctx");
	cr_assert_null(out, "out NULL on failure");
	cr_assert_eq(rc_encode_api_resource(ctx, "2017-01-26",
		    RC_ENCODE_JSON, NULL), -1, "NULL out");
	cr_assert_eq(rc_encode_api_resource_tree(NULL, "2017-01-26", &tree),
		-1, "NULL ctx (tree)");
	cr_assert_eq(rc_encode_api_resource_tree(ctx, "2017-01-26", NULL), -1,
		"NULL tree_out");
	cr_assert_eq(rc_encode_print_api(NULL, RC_ENCODE_JSON, &out), -1,
		"NULL tree (print_api)");
	ec_teardown(ctx, dir, yang);
}

/* ---- rc_store_uri_to_xpath ---------------------------------------- */

Test(EncodeCoverage, uri_to_xpath_leaf)
{
	rc_store_t *store = NULL;
	char xpath[256] = "";

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	cr_assert_eq(rc_store_uri_to_xpath(NULL,
		    "/ietf-netconf-acm:nacm/enable-nacm", xpath,
		    sizeof(xpath)), -1, "NULL store");
	cr_assert_eq(rc_store_uri_to_xpath(store, NULL, xpath, sizeof(xpath)),
		-1, "NULL uri_path");
	cr_assert_eq(rc_store_uri_to_xpath(store,
		    "/ietf-netconf-acm:nacm/enable-nacm", xpath, 0), -1,
		"zero capacity");

	cr_assert_eq(rc_store_uri_to_xpath(store,
		    "/ietf-netconf-acm:nacm/enable-nacm", xpath,
		    sizeof(xpath)), 0, "leaf converts");
	cr_assert_str_eq(xpath, "/ietf-netconf-acm:nacm/enable-nacm",
		"leaf xpath");
	rc_store_disconnect(store);
}

Test(EncodeCoverage, uri_to_xpath_list_instance)
{
	rc_store_t *store = NULL;
	char xpath[256] = "";

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	if (rc_store_uri_to_xpath(store,
		    "/ietf-interfaces:interfaces/interface=eth0/enabled",
		    xpath, sizeof(xpath)) != 0) {
		rc_store_disconnect(store);
		cr_skip("ietf-interfaces unavailable");
	}
	cr_assert_str_eq(xpath,
		"/ietf-interfaces:interfaces/interface[name='eth0']/enabled",
		"key predicate");

	/* Percent-decoded key value: %30 is '0'. */
	cr_assert_eq(rc_store_uri_to_xpath(store,
		    "/ietf-interfaces:interfaces/interface=eth%30/enabled",
		    xpath, sizeof(xpath)), 0, "percent-decoded key converts");
	cr_assert_str_eq(xpath,
		"/ietf-interfaces:interfaces/interface[name='eth0']/enabled",
		"decoded key predicate");
	rc_store_disconnect(store);
}

Test(EncodeCoverage, uri_to_xpath_rejects_unknown_and_bad_instance)
{
	rc_store_t *store = NULL;
	char xpath[256] = "";

	if (rc_store_connect(&store) != 0) {
		cr_skip("sysrepo unavailable");
	}
	cr_assert_eq(rc_store_uri_to_xpath(store, "/no-such-module:thing",
		    xpath, sizeof(xpath)), -1, "unknown module rejected");
	cr_assert_eq(rc_store_uri_to_xpath(store,
		    "/ietf-netconf-acm:nacm/enable-nacm=x", xpath,
		    sizeof(xpath)), -1, "instance on a leaf rejected");
	/* Empty path: no segments emitted — the root "/" is filled. */
	cr_assert_eq(rc_store_uri_to_xpath(store, "", xpath, sizeof(xpath)),
		0, "empty path converts to root");
	cr_assert_str_eq(xpath, "/", "root xpath");
	rc_store_disconnect(store);
}
