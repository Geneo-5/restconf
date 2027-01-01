///
/// encode — UN chemin d'encodage YANG ↔ JSON/XML (libyang uniquement).
///
/// Profile: doc/abstractions.md (encode — libyang). No JSON/XML code is written
/// by hand anywhere else: sortie via lyd_print_mem, entrée via
/// lyd_parse_data_mem_len. Trees are opaque handles dereferenced only here.
///
/// Media types: application/yang-data+json and application/yang-data+xml
/// (RFC 8040 §3.2, §5.2). Selection: input from Content-Type (415 if
/// unsupported), output from Accept (406 if nothing acceptable, server
/// preference — JSON — if absent).
///

#ifndef RESTCONF_ENCODE_H
#define RESTCONF_ENCODE_H

#include <stddef.h>
#include <time.h>

typedef enum {
	RC_ENCODE_JSON = 0,
	RC_ENCODE_XML = 1
} rc_encode_format_t;

/// Media type string for a format — for Content-Type / Accept headers.
const char *rc_encode_media_type(rc_encode_format_t fmt);

/// Input selection from a Content-Type value. Returns 0 on success with
/// *fmt, -1 if the media type is not application/yang-data+{json,xml}
/// (router → 415).
int rc_encode_select_input(const char *content_type, rc_encode_format_t *fmt);

/// Output selection from an Accept value. Returns 0 on success with *fmt,
/// -1 if nothing acceptable (router → 406). A NULL/empty Accept selects the
/// server preference (JSON).
int rc_encode_select_output(const char *accept, rc_encode_format_t *fmt);

/// Serialize an opaque libyang tree (cast to struct lyd_node * here) to a
/// malloc'd string — caller frees. wd_flags selects the with-defaults mode
/// (LYD_PRINT_WD_*, 0 = explicit). Returns 0 on success, -1 on failure.
int rc_encode_print(const void *tree, rc_encode_format_t fmt,
	unsigned int wd_flags, char **out);

/// Map an RFC 8040 §4.8.9 with-defaults value to a LYD_PRINT_WD_* flag.
/// Returns 0 on success with *flag, -1 if the value is not one of
/// explicit|trim|report-all|report-all-tagged.
int rc_encode_wd_flag(const char *rfc_value, unsigned int *flag);

/// RFC 8040 §3.5.4 — leaf/leaf-list with a default MUST be returned even
/// when not instantiated, ignoring basic-mode. When the target of a
////data GET is a leaf or leaf-list, force LYD_PRINT_WD_ALL so the
/// implicit default node is printed regardless of the requested
/// with-defaults mode; other targets keep @p wd_flags. Returns the
/// effective print flags.
unsigned int rc_encode_default_wd_flags(unsigned int wd_flags,
	const void *target);

/// RFC 8040 §3.5.4 — a leaf/leaf-list target absent from @p tree but
/// carrying a YANG default must be returned (basic-mode ignored). When
/// @p xpath targets such a leaf/leaf-list, materialize the implicit
/// default nodes into @p tree (the router then forces LYD_PRINT_WD_ALL
/// via rc_encode_default_wd_flags) and return 1. Returns 0 when the
/// target is not a leaf/leaf-list, is already present, has no default
/// to add, or @p tree / @p xpath is NULL or unresolvable.
int rc_encode_materialize_leaf_default(void *tree, const char *xpath);

/// RFC 8527 §3.2.1 / RFC 8040 §4.8.9 — report-all / report-all-tagged
/// must return every implicit default under the fetched subtree. The
/// libyang printer only prints default nodes already present in the
/// tree (LYD_DEFAULT), and sysrepo does not materialize them, so add
/// them via lyd_new_implicit_tree(). Call only when the effective
/// print flags include LYD_PRINT_WD_ALL or LYD_PRINT_WD_ALL_TAG
/// (other basic modes must not see implicit defaults). Returns 0 on
/// success, -1 when @p tree is NULL or materialization fails.
int rc_encode_materialize_defaults(void *tree);

/// True when @p wd_flags is LYD_PRINT_WD_ALL or LYD_PRINT_WD_ALL_TAG
/// (report-all / report-all-tagged) — the only modes that must see
/// implicit defaults materialized. Keeps the libyang constants out of
/// callers.
int rc_encode_wd_is_report_all(unsigned int wd_flags);

/// Parse a bounded body into an opaque libyang tree bound to the given opaque
/// ly_ctx (cast to const struct ly_ctx * here). Caller frees with
/// rc_encode_tree_free(). Returns 0 on success, -1 on failure.
int rc_encode_parse(const void *ctx, const char *body, size_t len,
	rc_encode_format_t fmt, void **tree_out);

/// Free a tree from rc_encode_parse. NULL-safe.
void rc_encode_tree_free(void *tree);

/// Create an empty operation node anchored at @p op_xpath (e.g.
/// "/oven:insert-food" or "/interfaces/interface[name='eth0']/reset")
/// via lyd_new_path, for an invocation with no message-body
/// (RFC 8040 §3.6.1: no body when the operation has no input section).
/// Caller frees with rc_encode_tree_free(). Returns 0 on success,
/// 1 when @p op_xpath does not resolve to a node, -1 on other errors.
int rc_encode_new_operation(const void *ctx, const char *op_xpath,
	void **tree_out);

/// Parse an operation invocation body anchored at @p op_xpath, using
/// the RESTCONF operation parser (lyd_parse_op, LYD_TYPE_RPC_RESTCONF):
/// the body is the module-namespaced "input" object (§3.6.1), not a
/// data tree — a plain data parse rejects RPC/action roots. Caller
/// frees with rc_encode_tree_free(). Returns 0 on success, 1 when
/// @p op_xpath does not resolve, -1 on parse failure.
int rc_encode_parse_operation(const void *ctx, const char *body,
	size_t len, rc_encode_format_t fmt, const char *op_xpath,
	void **tree_out);

/// True if the tree's root node is an RPC or action (schema-backed — the tree
/// must have been parsed with schema resolution, not OPAQ). False otherwise.
int rc_encode_root_is_operation(const void *tree);

/// True if the tree's root node is a leaf-list (schema-backed — the tree must
/// have been parsed with schema resolution, not OPAQ). False otherwise.
int rc_encode_root_is_leaf_list(const void *tree);

/// Navigate an opaque libyang tree down to the target named by @p xpath
/// (the converted xpath produced by rc_store_uri_to_xpath, e.g.
/// "/sysrepo-plugind:sysrepo-plugind/plugin-order/plugin[.='sonde-a']").
/// Returns the borrowed target node (do NOT free — it belongs to @p tree) or
/// NULL if @p tree does not contain the target. Module-qualified segments
/// require a matching module; unqualified segments match any module.
const void *rc_encode_find_target(const void *tree, const char *xpath);

/// RFC 8040 §4.3 — XML retrieval of a list/leaf-list identifying more
/// than one instance MUST be rejected (400 invalid-value); JSON returns
/// a table. Counts the instances of the target identified by @p xpath
/// in @p tree: 0 (target absent — caller decides 404/500), 1 (single
/// instance — allowed in XML), 2 (more than one — XML rejected). The
/// target's own predicate, if any, narrows to one instance.
int rc_encode_multi_instance_count(const void *tree, const char *xpath);

/// §4.6.1 — check a PATCH body against the target identified by @p xpath.
/// The body's root node must be the target itself (a list instance or a
/// leaf-list). For a leaf-list: compatible iff the body value equals the
/// predicate value in the xpath. For a list: compatible iff the body key
/// values equal the predicate key values in the xpath (same count, same
/// names, same values). For any other root: always compatible (no constraint).
/// Returns 1 (compatible), 0 (incompatible — router → 400 invalid-value) or
/// -1 (internal error — router → 500).
int rc_encode_patch_compatible(const void *tree, const char *xpath);

/// Build the URI segment identifying the child resource created by a POST
/// body (RFC 8040 §4.4.1, §5.1, §3.5.3): [module:]name[=key1,key2] (list),
/// [module:]name=value (leaf-list) or [module:]name (otherwise), every byte
/// outside the unreserved set percent-encoded. tree is the parsed POST body
/// (haut-niveau = l'enfant). parent_module is the module name of the parent
/// node (empty = datastore) — the module prefix is prepended iff the child's
/// module differs from @p parent_module or @p parent_module is empty. out is
/// NUL-terminated. Returns 0 on success, -1 on failure.
int rc_encode_child_segment(const void *tree, const char *parent_module,
	char *out, size_t cap);

/// Build + print an errors body (RFC 8040 §3.9, grouping "errors" of
/// ietf-restconf): one error entry with error-type (transport|rpc|protocol|
/// application), error-tag and optional error-message. ctx is an opaque
/// libyang context. fmt selects JSON/XML. Returns a malloc'd string — caller
/// frees. Returns 0 on success, -1 on failure.
int rc_encode_error_body(const void *ctx, const char *error_type,
	const char *error_tag,
	const char *error_message, rc_encode_format_t fmt, char **out);

/// RFC 8040 §7 table (with EID 7311): status -> error-tag. Returns a
/// static string, or NULL for statuses without a table entry (5xx —
/// caller decides whether to pose a body).
const char *rc_encode_error_tag(int status);

/// Build the capabilities tree (RFC 8040 §9.1):
////ietf-restconf-monitoring:restconf-state > capabilities > capability
/// (leaf-list, inet:uri). ctx is an opaque libyang context. uris is an array
/// of capability URI strings (ownership stays with the caller). The built tree
/// is owned by the caller — free with rc_encode_tree_free(). Returns 0 on
/// success with *tree_out, -1 on failure (*tree_out = NULL).
int rc_encode_capabilities(const void *ctx, const char * const *uris,
	size_t count, void **tree_out);

/// §9.1/§9.2 — monitoring tree: restconf-state with capabilities and the
/// streams container. When location is non-NULL, the NETCONF stream (§6.3.1)
/// is announced with an xml access entry pointing at it; NULL keeps the
/// streams container empty. Same ownership and return contract as
/// rc_encode_capabilities().
int rc_encode_monitoring_tree(const void *ctx, const char * const *uris,
	size_t count, const char *location, void **tree_out);

/// §6.2/§9.2 — restconf-state with only the streams container, announcing
/// the NETCONF stream (xml access at location). location is required.
/// Same ownership and return contract as rc_encode_capabilities().
int rc_encode_streams_tree(const void *ctx, const char *location,
	void **tree_out);

/// §6.4 — frame one published notification as a Server-Sent Event: the
/// libyang-printed XML content wrapped in a &lt;notification&gt; envelope
/// carrying &lt;eventTime&gt; (RFC 3339, UTC), one `data:` line per content
/// line, terminated by a blank line. XML only (the NETCONF stream's
/// encoding); no event/id fields (§6.4 SHOULD NOT). Returns a malloc'd
/// string — caller frees.
int rc_encode_sse_event(const void *tree, const struct timespec *ts,
	char **out);

/// Duplicate an opaque libyang tree (lyd_dup_single, no parent). The copy
/// is owned by the caller — free with rc_encode_tree_free(). Returns 0
/// on success with *tree_out, -1 on failure (*tree_out = NULL).
int rc_encode_tree_dup(const void *tree, void **tree_out);

/// Build + print the conceptual API resource (RFC 8040 §3.3, Appendix B.1.1):
/// {ietf-restconf:restconf: {data: {}, operations: {}, yang-library-version:
/// rev}}.
/// ctx is an opaque libyang context (cast to const struct ly_ctx * here).
/// If revision is NULL, the implemented ietf-yang-library revision is fetched
/// from ctx. fmt selects JSON/XML. Returns a malloc'd string — caller frees.
/// Returns 0 on success, -1 on failure.
int rc_encode_api_resource(const void *ctx, const char *revision,
	rc_encode_format_t fmt, char **out);

/// RFC 8040 §3.3.2 — build the `operations` container listing every RPC
/// of every implemented module in @p ctx as an empty leaf named
/// "<module>:<rpc>". Actions (nested) are NOT listed. Returns 0 on
/// success (*tree_out = ietf-restconf:restconf tree), -1 otherwise.
int rc_encode_operations_tree(const void *ctx, void **tree_out);

/// Build the conceptual API resource tree (RFC 8040 §3.3) without printing —
/// the split half of rc_encode_api_resource so callers can prune before
/// printing. ctx is an opaque libyang context. If revision is NULL, the
/// implemented ietf-yang-library revision is fetched from ctx. On success fills
/// *tree_out with a NEW tree — caller frees with rc_encode_tree_free().
/// Returns 0 on success, -1 on failure (*tree_out = NULL).
int rc_encode_api_resource_tree(const void *ctx, const char *revision,
	void **tree_out);

/// Print a tree for the conceptual API resource: keeps empty containers
/// visible (LYD_PRINT_EMPTY_CONT). tree is NOT modified. Returns a malloc'd
/// string — caller frees. Returns 0 on success, -1 on failure (*out = NULL).
int rc_encode_print_api(const void *tree, rc_encode_format_t fmt, char **out);

/// §4.8.3 — validate a fields expression WITHOUT pruning: grammar + ABNF +
/// XML rule. expr is the raw query value (no percent-decoding — identifiers
/// are validated as-is). Returns 0 on success, -1 on any grammar/validation
/// failure.
int rc_encode_fields_validate(const char *expr);

/// §4.8.3 — parse + apply a fields expression to an opaque libyang tree.
/// expr is the raw query value (no percent-decoding — identifiers are
/// ABNF-validated as-is). The source tree is NOT modified. On success fills
/// *pruned_out with a NEW tree — caller frees with rc_encode_tree_free().
/// Returns 0 on success, -1 on grammar/validation failure (router → 400
/// invalid-value), -2 on tree failure (router → 500).
int rc_encode_prune_fields(const void *tree, const char *expr,
	void **pruned_out);

/// §4.8.2 — depth pruning of a conceptual (synthetic) tree: depth 1 keeps
/// top-level nodes only. Source tree NOT modified. Fills *pruned_out with
/// a NEW tree — caller frees with rc_encode_tree_free(). Returns 0 on
/// success, -1 on invalid argument (depth < 1), -2 on tree failure.
int rc_encode_prune_depth(const void *tree, int depth, void **pruned_out);

/// §4.8.5/§4.8.6 — ordered-by-user node kind (mirrors sysrepo's node types).
/// RC_USERORD_NONE = not user-ordered; RC_USERORD_LIST = ordered-by-user list
/// (with keys); RC_USERORD_LEAFLIST = ordered-by-user leaf-list (configuration,
/// with keys); RC_USERORD_DUP_INST = duplicate-instance list/leaf-list (no
/// keys — positional).
#define RC_USERORD_NONE    0
#define RC_USERORD_LIST    1
#define RC_USERORD_LEAFLIST 2
#define RC_USERORD_DUP_INST 3

/// Return the ordered-by-user kind of the node (0 = not user-ordered).
/// node is an opaque libyang node (cast to struct lyd_node * here).
int rc_encode_userord_kind(const void *node);

/// Build the anchor predicate string for an ordered-by-user node, mirroring
/// sysrepo's predicate builder: duplicate-instance → decimal position, leaf-
/// list → raw value, list → "[key='v'][key2='v2']" for each key in schema
/// order (single quotes, switching to double quotes if the value contains a
/// single quote). out is NUL-terminated with cap. Returns 0 on success, -1 on
/// failure. node is an opaque libyang node.
int rc_encode_userord_anchor(const void *node, char *out, size_t cap);

/// Find an instance node in @p tree matching @p xpath (full descent like
/// rc_encode_find_target, plus predicate matching on EVERY segment — the
/// predicate groups are parsed with the same rules as
/// rc_encode_patch_compatible). Returns the borrowed node or NULL.
const void *rc_encode_find_instance(const void *tree, const char *xpath);

/// Stage the yang:insert meta (and, for before/after, the anchor meta of the
/// chosen kind) on @p node. @p insert must be "first", "last", "before" or
/// "after" (empty string = no meta). @p anchor is the predicate string from
/// rc_encode_userord_anchor (NULL = no anchor — only valid for first/last).
/// Returns 0 on success, -1 on failure.
int rc_encode_stage_insert(void *node, const char *insert, const char *anchor);

/// Find the direct child of @p parent_tree whose schema (name + module)
/// matches @p last_segment, with predicate matching on the segment's
/// predicate suffix (e.g. "plugin[.='sonde-a']"). Returns the borrowed node
/// or NULL. parent_tree is an opaque libyang node.
const void *rc_encode_find_child_instance(const void *parent_tree,
	const char *last_segment);

/// Find the instance in the top-level sibling chain rooted at @p tree
/// (first node of the chain) whose schema (name + module) matches @p
/// last_segment, with predicate matching on the segment's predicate suffix.
/// Returns the borrowed node or NULL. tree is an opaque libyang node.
const void *rc_encode_find_top_instance(const void *tree,
	const char *last_segment);

/// Probe the predecessor of the instance identified by @p last_segment
/// within @p parent_tree (a container or list — direct child walk — or a
/// top-level chain — sibling walk). On success fills @p anchor_out with the
/// anchor predicate string of the predecessor (empty if the target is first)
/// and *first_out with 1 if the target is the first instance, 0 otherwise.
/// Returns 0 on success, -1 if the target is absent. anchor_out is
/// NUL-terminated with cap.
int rc_encode_probe_predecessor(const void *parent_tree,
	const char *last_segment, char *anchor_out, size_t cap,
	int *first_out);

/// True if @p node has a data parent (nested under a container/list) — false
/// for a top-level node. node is an opaque libyang node.
int rc_encode_is_nested(const void *node);

/// Re-root a parsed body tree under the parent path (absolute xpath, e.g.
/// "/sysrepo-plugind:sysrepo-plugind/plugin-order/plugin[.='sonde-a']") for
/// sr_edit_batch — required when the body root is nested (its data parent is
/// not NULL). The parent chain is created fresh; the body root is inserted
/// under the parent node. ctx is the opaque libyang context. On success fills
/// *tree_out with a NEW tree (top-level node) — caller frees with
/// rc_encode_tree_free(). For a non-nested body, *tree_out is the unchanged
/// body root. Returns 0 on success, -1 on failure (*tree_out = NULL).
int rc_encode_re_root(const void *ctx, const char *parent_xpath,
	void *body_root,
	void **tree_out);

#endif
