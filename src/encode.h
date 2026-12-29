/*
 * encode — UN chemin d'encodage YANG ↔ JSON/XML (libyang uniquement).
 *
 * Profile: doc/abstractions.md (encode — libyang). No JSON/XML code is written
 * by hand anywhere else: sortie via lyd_print_mem, entrée via
 * lyd_parse_data_mem_len. Trees are opaque handles dereferenced only here.
 *
 * Media types: application/yang-data+json and application/yang-data+xml
 * (RFC 8040 §3.2, §5.2). Selection: input from Content-Type (415 if
 * unsupported), output from Accept (406 if nothing acceptable, server
 * preference — JSON — if absent).
 */

#ifndef RESTCONF_ENCODE_H
#define RESTCONF_ENCODE_H

#include <stddef.h>

typedef enum {
	RC_ENCODE_JSON = 0,
	RC_ENCODE_XML = 1
} rc_encode_format_t;

/* Media type string for a format — for Content-Type / Accept headers. */
const char *rc_encode_media_type(rc_encode_format_t fmt);

/* Input selection from a Content-Type value. Returns 0 on success with
 * *fmt, -1 if the media type is not application/yang-data+{json,xml}
 * (router → 415). */
int rc_encode_select_input(const char *content_type, rc_encode_format_t *fmt);

/* Output selection from an Accept value. Returns 0 on success with *fmt,
 * -1 if nothing acceptable (router → 406). A NULL/empty Accept selects the
 * server preference (JSON). */
int rc_encode_select_output(const char *accept, rc_encode_format_t *fmt);

/* Serialize an opaque libyang tree (cast to struct lyd_node * here) to a
 * malloc'd string — caller frees. wd_flags selects the with-defaults mode
 * (LYD_PRINT_WD_*, 0 = explicit). Returns 0 on success, -1 on failure. */
int rc_encode_print(const void *tree, rc_encode_format_t fmt,
	unsigned int wd_flags, char **out);

/* Map an RFC 8040 §4.8.9 with-defaults value to a LYD_PRINT_WD_* flag.
 * Returns 0 on success with *flag, -1 if the value is not one of
 * explicit|trim|report-all|report-all-tagged. */
int rc_encode_wd_flag(const char *rfc_value, unsigned int *flag);

/* Parse a bounded body into an opaque libyang tree bound to the given opaque
 * ly_ctx (cast to const struct ly_ctx * here). Caller frees with
 * rc_encode_tree_free(). Returns 0 on success, -1 on failure. */
int rc_encode_parse(const void *ctx, const char *body, size_t len,
	rc_encode_format_t fmt, void **tree_out);

/* Free a tree from rc_encode_parse. NULL-safe. */
void rc_encode_tree_free(void *tree);

/* True if the tree's root node is an RPC or action (schema-backed — the tree
 * must have been parsed with schema resolution, not OPAQ). False otherwise. */
int rc_encode_root_is_operation(const void *tree);

/* True if the tree's root node is a leaf-list (schema-backed — the tree must
 * have been parsed with schema resolution, not OPAQ). False otherwise. */
int rc_encode_root_is_leaf_list(const void *tree);

/* Navigate an opaque libyang tree down to the target named by @p xpath
 * (the converted xpath produced by rc_store_uri_to_xpath, e.g.
 * "/sysrepo-plugind:sysrepo-plugind/plugin-order/plugin[.='sonde-a']").
 * Returns the borrowed target node (do NOT free — it belongs to @p tree) or
 * NULL if @p tree does not contain the target. Module-qualified segments
 * require a matching module; unqualified segments match any module. */
const void *rc_encode_find_target(const void *tree, const char *xpath);

/* §4.6.1 — check a PATCH body against the target identified by @p xpath.
 * The body's root node must be the target itself (a list instance or a
 * leaf-list). For a leaf-list: compatible iff the body value equals the
 * predicate value in the xpath. For a list: compatible iff the body key
 * values equal the predicate key values in the xpath (same count, same
 * names, same values). For any other root: always compatible (no constraint).
 * Returns 1 (compatible), 0 (incompatible — router → 400 invalid-value) or
 * -1 (internal error — router → 500). */
int rc_encode_patch_compatible(const void *tree, const char *xpath);

/* Build the URI segment identifying the child resource created by a POST
 * body (RFC 8040 §4.4.1, §5.1, §3.5.3): [module:]name[=key1,key2] (list),
 * [module:]name=value (leaf-list) or [module:]name (otherwise), every byte
 * outside the unreserved set percent-encoded. tree is the parsed POST body
 * (haut-niveau = l'enfant). parent_module is the module name of the parent
 * node (empty = datastore) — the module prefix is prepended iff the child's
 * module differs from @p parent_module or @p parent_module is empty. out is
 * NUL-terminated. Returns 0 on success, -1 on failure. */
int rc_encode_child_segment(const void *tree, const char *parent_module,
	char *out, size_t cap);

/* Build + print an errors body (RFC 8040 §3.9, grouping "errors" of
 * ietf-restconf): one error entry with error-type (transport|rpc|protocol|
 * application), error-tag and optional error-message. ctx is an opaque
 * libyang context. fmt selects JSON/XML. Returns a malloc'd string — caller
 * frees. Returns 0 on success, -1 on failure. */
int rc_encode_error_body(const void *ctx, const char *error_type,
	const char *error_tag,
	const char *error_message, rc_encode_format_t fmt, char **out);

/* Build the capabilities tree (RFC 8040 §9.1):
 * /ietf-restconf-monitoring:restconf-state > capabilities > capability
 * (leaf-list, inet:uri). ctx is an opaque libyang context. uris is an array
 * of capability URI strings (ownership stays with the caller). The built tree
 * is owned by the caller — free with rc_encode_tree_free(). Returns 0 on
 * success with *tree_out, -1 on failure (*tree_out = NULL). */
int rc_encode_capabilities(const void *ctx, const char * const *uris,
	size_t count, void **tree_out);

/* Build + print the conceptual API resource (RFC 8040 §3.3, Appendix B.1.1):
 * {ietf-restconf:restconf: {data: {}, operations: {}, yang-library-version:
 *   rev}}.
 * ctx is an opaque libyang context (cast to const struct ly_ctx * here).
 * If revision is NULL, the implemented ietf-yang-library revision is fetched
 * from ctx. fmt selects JSON/XML. Returns a malloc'd string — caller frees.
 * Returns 0 on success, -1 on failure. */
int rc_encode_api_resource(const void *ctx, const char *revision,
	rc_encode_format_t fmt, char **out);

/* Build the conceptual API resource tree (RFC 8040 §3.3) without printing —
 * the split half of rc_encode_api_resource so callers can prune before
 * printing. ctx is an opaque libyang context. If revision is NULL, the
 * implemented ietf-yang-library revision is fetched from ctx. On success fills
 * *tree_out with a NEW tree — caller frees with rc_encode_tree_free().
 * Returns 0 on success, -1 on failure (*tree_out = NULL). */
int rc_encode_api_resource_tree(const void *ctx, const char *revision,
	void **tree_out);

/* Print a tree for the conceptual API resource: keeps empty containers
 * visible (LYD_PRINT_EMPTY_CONT). tree is NOT modified. Returns a malloc'd
 * string — caller frees. Returns 0 on success, -1 on failure (*out = NULL). */
int rc_encode_print_api(const void *tree, rc_encode_format_t fmt, char **out);

/* §4.8.3 — validate a fields expression WITHOUT pruning: grammar + ABNF +
 * XML rule. expr is the raw query value (no percent-decoding — identifiers
 * are validated as-is). Returns 0 on success, -1 on any grammar/validation
 * failure. */
int rc_encode_fields_validate(const char *expr);

/* §4.8.3 — parse + apply a fields expression to an opaque libyang tree.
 * expr is the raw query value (no percent-decoding — identifiers are
 * ABNF-validated as-is). The source tree is NOT modified. On success fills
 * *pruned_out with a NEW tree — caller frees with rc_encode_tree_free().
 * Returns 0 on success, -1 on grammar/validation failure (router → 400
 * invalid-value), -2 on tree failure (router → 500). */
int rc_encode_prune_fields(const void *tree, const char *expr,
	void **pruned_out);

#endif
