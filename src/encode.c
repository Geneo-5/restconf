/*
 * encode — UN chemin d'encodage YANG ↔ JSON/XML (libyang uniquement).
 * See encode.h for the contract.
 */

#define _POSIX_C_SOURCE 200809L

#include <libyang/libyang.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "encode.h"

#define RC_ACCEPT_MAX 2048      /* bound on the Accept header we parse */

const char *
rc_encode_media_type(rc_encode_format_t fmt)
{
	return (fmt ==
	       RC_ENCODE_XML) ? "application/yang-data+xml" :
	       "application/yang-data+json";
}

static int
rc_media_type_matches(const char *value, const char *subtype)
{
	size_t prefix = strlen("application/yang-data+");
	size_t need = prefix + strlen(subtype);

	if (!value || (strncmp(value, "application/yang-data+", prefix) != 0)) {
		return 0;
	}
	/* allow an optional "; charset=..." suffix after the subtype */
	if (strncmp(value + prefix, subtype, strlen(subtype)) != 0) {
		return 0;
	}
	if ((value[need] == '\0') || (value[need] == ';') ||
	        (value[need] == ' ') || (value[need] == '\t')) {
		return 1;
	}
	return 0;
}

int
rc_encode_select_input(const char *content_type, rc_encode_format_t *fmt)
{
	if (!content_type || !fmt) {
		return -1;
	}
	if (rc_media_type_matches(content_type, "json")) {
		*fmt = RC_ENCODE_JSON;
		return 0;
	}
	if (rc_media_type_matches(content_type, "xml")) {
		*fmt = RC_ENCODE_XML;
		return 0;
	}
	return -1;
}

static double
rc_accept_q(const char *item)
{
	const char *q = strstr(item, "q=");
	double qv = 1.0;

	if (!q) {
		return qv;
	}
	qv = strtod(q + 2, NULL);
	if (qv < 0.0) {
		qv = 0.0;
	}
	if (qv > 1.0) {
		qv = 1.0;
	}
	return qv;
}

static void
rc_trim(char *s, size_t *len)
{
	size_t n = *len;

	while (n > 0 && (s[0] == ' ' || s[0] == '\t')) {
		memmove(s, s + 1, n - 1);
		n--;
	}
	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
		n--;
	}
	s[n] = '\0';
	*len = n;
}

static int
rc_accept_item_format(const char *item, rc_encode_format_t *fmt)
{
	char media[RC_ACCEPT_MAX];
	const char *semi;
	size_t len;

	semi = strchr(item, ';');
	len = semi ? ( size_t )(semi - item) : strlen(item);
	if ((len == 0) || (len >= sizeof(media))) {
		return -1;
	}
	memcpy(media, item, len);
	media[len] = '\0';
	rc_trim(media, &len);
	if (len == 0) {
		return -1;
	}
	if ((strcmp(media, "*/*") == 0) || (strcmp(media,
		    "application/yang-data/*") == 0)) {
		*fmt = RC_ENCODE_JSON; /* server preference within the wildcard
		                        */
		return 0;
	}
	if (rc_media_type_matches(media, "json")) {
		*fmt = RC_ENCODE_JSON;
		return 0;
	}
	if (rc_media_type_matches(media, "xml")) {
		*fmt = RC_ENCODE_XML;
		return 0;
	}
	return -1;
}

int
rc_encode_select_output(const char *accept, rc_encode_format_t *fmt)
{
	char buf[RC_ACCEPT_MAX];
	char *save = NULL;
	char *item;
	rc_encode_format_t best = RC_ENCODE_JSON;
	double best_q = -1.0;
	int found = 0;

	if (!fmt) {
		return -1;
	}
	if (!accept || (accept[0] == '\0')) {
		*fmt = RC_ENCODE_JSON; /* server preference */
		return 0;
	}
	if (strlen(accept) >= sizeof(buf)) {
		return -1;
	}
	strcpy(buf, accept);
	item = strtok_r(buf, ",", &save);
	while (item) {
		rc_encode_format_t f;
		double q;

		if (rc_accept_item_format(item, &f) == 0) {
			q = rc_accept_q(item);
			if (q > best_q) {
				best_q = q;
				best = f;
				found = 1;
			}
		}
		item = strtok_r(NULL, ",", &save);
	}
	if (!found) {
		return -1;
	}
	*fmt = best;
	return 0;
}

int
rc_encode_print(const void *tree, rc_encode_format_t fmt, unsigned int wd_flags,
	char **out)
{
	LY_ERR ret;

	if (!out) {
		return -1;
	}
	/* Trees are sibling lists (sysrepo results, parsed bodies) — print the
	 * following siblings too, otherwise only the first top-level node would
	 * reach the wire. */
	ret = lyd_print_mem(out, ( const struct lyd_node * )tree,
		    (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON,
		    wd_flags | LYD_PRINT_SIBLINGS);
	if (ret != LY_SUCCESS) {
		*out = NULL;
		return -1;
	}
	return 0;
}

unsigned int
rc_encode_default_wd_flags(unsigned int wd_flags, const void *target)
{
	const struct lyd_node *n = ( const struct lyd_node * )target;

	if (n && n->schema &&
	        ((n->schema->nodetype & (LYS_LEAF | LYS_LEAFLIST)) != 0)) {
		return LYD_PRINT_WD_ALL;
	}
	return wd_flags;
}

int
rc_encode_wd_flag(const char *rfc_value, unsigned int *flag)
{
	if (!rfc_value || !flag) {
		return -1;
	}
	if (strcmp(rfc_value, "explicit") == 0) {
		*flag = LYD_PRINT_WD_EXPLICIT;
		return 0;
	}
	if (strcmp(rfc_value, "trim") == 0) {
		*flag = LYD_PRINT_WD_TRIM;
		return 0;
	}
	if (strcmp(rfc_value, "report-all") == 0) {
		*flag = LYD_PRINT_WD_ALL;
		return 0;
	}
	if (strcmp(rfc_value, "report-all-tagged") == 0) {
		*flag = LYD_PRINT_WD_ALL_TAG;
		return 0;
	}
	return -1;
}

int
rc_encode_parse(const void *ctx, const char *body, size_t len,
	rc_encode_format_t fmt, void **tree_out)
{
	LY_ERR ret;
	struct lyd_node *tree = NULL;

	if (!ctx || !body || !tree_out) {
		return -1;
	}
	ret = lyd_parse_data_mem_len(( const struct ly_ctx * )ctx, body,
		    ( uint32_t )len,
		    (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON,
		    LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, &tree);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	*tree_out = tree;
	return 0;
}

int
rc_encode_new_operation(const void *ctx, const char *op_xpath,
	void **tree_out)
{
	struct lyd_node *tree = NULL;

	if (!ctx || !op_xpath || !tree_out) {
		return -1;
	}
	if (lyd_new_path(NULL, ( const struct ly_ctx * )ctx, op_xpath, NULL,
		    0, &tree) != LY_SUCCESS) {
		return 1;
	}
	*tree_out = tree;
	return 0;
}

/* Resolve the RPC/action node inside a tree built by lyd_new_path:
 * the function returns the RPC node itself, but for an action under
 * a data parent it returns the parent and the action is its child —
 * lyd_parse_op wants the action node. Returns 0 on success. */
static int
rc_encode_operation_node(struct lyd_node *root, struct lyd_node **op_out)
{
	struct lyd_node *op = root;

	if (!(op->schema->nodetype & (LYS_RPC | LYS_ACTION))) {
		op = lyd_child_no_keys(root);
		if (!op || !(op->schema->nodetype & (LYS_RPC | LYS_ACTION))) {
			return -1;
		}
	}
	*op_out = op;
	return 0;
}

/* Parse the module-namespaced "input" envelope into @p op. */
static int
rc_encode_parse_op_input(const void *ctx, struct lyd_node *op,
	const char *body, size_t len, rc_encode_format_t fmt)
{
	struct lyd_node *envp = NULL;
	struct ly_in *in = NULL;
	int ret = -1;

	if (ly_in_new_memory_chunk(body, ( uint32_t )len, &in) !=
	        LY_SUCCESS) {
		return -1;
	}
	if (lyd_parse_op(( const struct ly_ctx * )ctx, op, in,
		    (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON,
		    LYD_TYPE_RPC_RESTCONF, LYD_PARSE_STRICT, &envp, NULL) ==
	        LY_SUCCESS) {
		ret = 0;
	}
	ly_in_free(in, 0);
	if (envp) {
		lyd_free_all(envp);
	}
	return ret;
}

int
rc_encode_parse_operation(const void *ctx, const char *body, size_t len,
	rc_encode_format_t fmt, const char *op_xpath, void **tree_out)
{
	struct lyd_node *root = NULL;
	struct lyd_node *op = NULL;

	if (!ctx || !body || !op_xpath || !tree_out) {
		return -1;
	}
	if (rc_encode_new_operation(ctx, op_xpath, ( void ** )&root) != 0) {
		return 1;
	}
	if (rc_encode_operation_node(root, &op) != 0) {
		lyd_free_all(root);
		return 1;
	}
	if (rc_encode_parse_op_input(ctx, op, body, len, fmt) != 0) {
		lyd_free_all(root);
		return -1;
	}
	*tree_out = root;
	return 0;
}

void
rc_encode_tree_free(void *tree)
{
	if (!tree) {
		return;
	}
	/* Trees are sibling lists (sysrepo results, parsed bodies) — free from
	 * any sibling onward; equivalent to lyd_free_tree for a single node. */
	lyd_free_siblings(( struct lyd_node * )tree);
}

int
rc_encode_root_is_operation(const void *tree)
{
	const struct lyd_node *root = ( const struct lyd_node * )tree;

	if (!root || !root->schema) {
		return 0;
	}
	return (root->schema->nodetype & (LYS_RPC | LYS_ACTION)) != 0;
}

int
rc_encode_root_is_leaf_list(const void *tree)
{
	const struct lyd_node *root = ( const struct lyd_node * )tree;

	if (!root || !root->schema) {
		return 0;
	}
	return (root->schema->nodetype & LYS_LEAFLIST) != 0;
}

#define RC_ENCODE_PRED_MAX 256
#define RC_ENCODE_KEY_MAX  128
#define RC_ENCODE_PAIR_MAX 8

struct rc_encode_pair {
	char key[RC_ENCODE_KEY_MAX];
	char value[RC_ENCODE_PRED_MAX];
};

/* Split one xpath segment into its module prefix and node name. The segment
 * may carry a predicate ("name[k='v']") — it is stripped. Copies at most
 * @p module_cap / @p name_cap bytes, NUL-terminated. Returns 0 on success,
 * -1 otherwise. */
static int
rc_encode_split_segment(const char *seg, size_t seg_len,
	char *module_out, size_t module_cap, char *name_out, size_t name_cap)
{
	const char *bracket = memchr(seg, '[', seg_len);
	const char *colon;
	const char *name_start;
	size_t name_len;

	if (bracket) {
		seg_len = ( size_t )(bracket - seg);
	}
	colon = memchr(seg, ':', seg_len);
	if (colon) {
		size_t m = ( size_t )(colon - seg);

		if (m >= module_cap) {
			return -1;
		}
		memcpy(module_out, seg, m);
		module_out[m] = '\0';
		name_start = colon + 1;
	} else {
		module_out[0] = '\0';
		name_start = seg;
	}
	name_len = ( size_t )(seg + seg_len - name_start);
	if ((name_len == 0) || (name_len >= name_cap)) {
		return -1;
	}
	memcpy(name_out, name_start, name_len);
	name_out[name_len] = '\0';
	return 0;
}

/* True if @p node's schema matches @p module / @p name (module empty = any). */
static int
rc_encode_schema_matches(const struct lyd_node *node,
	const char *module_name, const char *node_name)
{
	const struct lysc_node *schema = node->schema;

	if (!schema || (strcmp(schema->name, node_name) != 0)) {
		return 0;
	}
	if (module_name[0] &&
	        (!schema->module || (strcmp(schema->module->name,
			    module_name) != 0))) {
		return 0;
	}
	return 1;
}

/* Find the child of @p node whose schema name (and module, when given)
 * matches. Returns the borrowed child or NULL. */
static const struct lyd_node *
rc_encode_find_child(const struct lyd_node *node, const char *module_name,
	const char *node_name)
{
	const struct lyd_node *child;

	for (child = lyd_child(( struct lyd_node * )node);
	        child;
	        child = child->next) {
		if (rc_encode_schema_matches(child, module_name, node_name)) {
			return child;
		}
	}
	return NULL;
}

/* Read + split the segment starting at @p. Fills @p module / @p name and
 * @p advance_out (past the segment, or past the skipped slash) and @p last_out
 * (1 if this is the final segment). Returns 0 on success, 1 if @p sits on a
 * skipped slash (advance only), -1 on failure. */
static int
rc_encode_read_segment(const char *p, char *module, size_t module_cap,
	char *name, size_t name_cap, const char **advance_out, int *last_out)
{
	const char *slash = strchr(p, '/');
	const char *seg_end = slash ? slash : p + strlen(p);
	size_t seg_len = ( size_t )(seg_end - p);

	if (seg_len == 0) {
		if (!slash) {
			return -1;
		}
		*advance_out = slash + 1;
		*last_out = 0;
		return 1;
	}
	if (seg_len > 1024) {
		return -1;
	}
	if (rc_encode_split_segment(p, seg_len, module, module_cap,
		    name, name_cap) != 0) {
		return -1;
	}
	*advance_out = slash ? slash + 1 : NULL;
	*last_out = slash ? 0 : 1;
	return 0;
}

/* Descend from @current along the remaining xpath segments. Returns the
 * target node or NULL. */
static const struct lyd_node *
rc_encode_find_target_descent(const struct lyd_node *current,
	const char *p)
{
	char module[64];
	char name[128];
	const char *advance;
	int last;
	int step;

	for ( ;; ) {
		const struct lyd_node *next;

		step = rc_encode_read_segment(p, module, sizeof(module), name,
			    sizeof(name), &advance, &last);
		if (step != 0) {
			return NULL;
		}
		next = rc_encode_find_child(current, module, name);
		if (!next) {
			return NULL;
		}
		if (last) {
			return next;
		}
		current = next;
		p = advance;
	}
}

const void *
rc_encode_find_target(const void *tree, const char *xpath)
{
	const struct lyd_node *current = ( const struct lyd_node * )tree;
	const char *p;
	char module[64];
	char name[128];
	const char *advance;
	int last;
	int step;

	if (!current || !xpath) {
		return NULL;
	}
	p = xpath;
	while (*p == '/') {
		p++;
	}
	step = rc_encode_read_segment(p, module, sizeof(module), name,
		    sizeof(name), &advance, &last);
	if (step != 0) {
		return NULL;
	}
	if (!rc_encode_schema_matches(current, module, name)) {
		return NULL;
	}
	if (last) {
		return current;
	}
	return rc_encode_find_target_descent(current, advance);
}

/* Schema child matching module / name (empty module = any), or NULL. */
static const struct lysc_node *
rc_encode_schema_find_child(const struct lysc_node *parent,
	const char *module, const char *name)
{
	const struct lysc_node *child;

	for (child = lysc_node_child(parent); child; child = child->next) {
		if (strcmp(child->name, name) != 0) {
			continue;
		}
		if (module[0] &&
		        ((!child->module) ||
		        (strcmp(child->module->name, module) != 0))) {
			continue;
		}
		return child;
	}
	return NULL;
}

/* True if @p schema matches the module / name segment. */
static int
rc_encode_schema_matches_segment(const struct lysc_node *schema,
	const char *module, const char *name)
{
	if (strcmp(schema->name, name) != 0) {
		return 0;
	}
	if (module[0] && ((!schema->module) ||
	        (strcmp(schema->module->name, module) != 0))) {
		return 0;
	}
	return 1;
}

/* Resolve the schema node named by @p xpath, descending from @p tree's
 * schema. Returns NULL when any segment does not resolve. */
static const struct lysc_node *
rc_encode_find_target_schema(const struct lyd_node *tree, const char *xpath)
{
	const struct lysc_node *schema = tree->schema;
	const char *p;
	char module[64];
	char name[128];
	const char *advance;
	int last;
	int step;

	if (!tree->schema || !xpath) {
		return NULL;
	}
	p = xpath;
	while (*p == '/') {
		p++;
	}
	step = rc_encode_read_segment(p, module, sizeof(module), name,
		    sizeof(name), &advance, &last);
	if ((step != 0) ||
	        (!rc_encode_schema_matches_segment(schema, module, name))) {
		return NULL;
	}
	while (!last) {
		p = advance;
		step = rc_encode_read_segment(p, module, sizeof(module), name,
			    sizeof(name), &advance, &last);
		if (step != 0) {
			return NULL;
		}
		schema = rc_encode_schema_find_child(schema, module, name);
		if (!schema) {
			return NULL;
		}
	}
	return schema;
}

/* True when @p schema is a leaf/leaf-list carrying a YANG default. */
static int
rc_encode_schema_has_default(const struct lysc_node *schema)
{
	if (schema->nodetype & LYS_LEAF) {
		return (( const struct lysc_node_leaf * )schema)->dflt.str !=
		       NULL;
	}
	if (schema->nodetype & LYS_LEAFLIST) {
		return (( const struct lysc_node_leaflist * )schema)->dflts !=
		       NULL;
	}
	return 0;
}

int
rc_encode_materialize_leaf_default(void *tree, const char *xpath)
{
	const struct lysc_node *schema;

	if (!tree || !xpath) {
		return 0;
	}
	schema = rc_encode_find_target_schema(( const struct lyd_node * )tree,
		    xpath);
	if (!schema || !rc_encode_schema_has_default(schema)) {
		return 0;
	}
	if (rc_encode_find_target(tree, xpath)) {
		return 0; /* already instantiated */
	}
	/* Add the missing implicit nodes (default leaves/leaf-lists and
	 * their non-presence ancestors) to the fetched subtree. The router
	 * then prints with LYD_PRINT_WD_ALL, so a requested basic-mode
	 * cannot hide the default; container targets never reach here. */
	if (lyd_new_implicit_tree(( struct lyd_node * )tree, 0, NULL) !=
	        LY_SUCCESS) {
		return 0;
	}
	return 1;
}

int
rc_encode_wd_is_report_all(unsigned int wd_flags)
{
	return (wd_flags & (LYD_PRINT_WD_ALL | LYD_PRINT_WD_ALL_TAG)) != 0;
}

int
rc_encode_materialize_defaults(void *tree)
{
	if (!tree) {
		return -1;
	}
	if (lyd_new_implicit_tree(( struct lyd_node * )tree, 0, NULL) !=
	        LY_SUCCESS) {
		return -1;
	}
	return 0;
}

/* Last segment of @p xpath, written to @p out (cap includes NUL). */
static int
rc_encode_last_segment(const char *xpath, char *out, size_t cap)
{
	const char *seg;

	seg = strrchr(xpath, '/');
	seg = seg ? seg + 1 : xpath;
	if (strlen(seg) >= cap) {
		return -1;
	}
	memcpy(out, seg, strlen(seg) + 1);
	return 0;
}

/* Count sibling instances sharing @p target's schema. */
static size_t
rc_encode_count_siblings(const struct lyd_node *target)
{
	const struct lyd_node *first, *n;
	size_t count = 0;

	first = lyd_first_sibling(( struct lyd_node * )target);
	for (n = first; n; n = n->next) {
		if (n->schema == target->schema) {
			count++;
		}
	}
	return count;
}

/* Count the instances of the target identified by @p xpath in @p tree.
 * A predicate in the last segment (e.g. "interfaces[name='eth0']" or
 * "tags[.='v']") pins the retrieval to a single instance. Returns 0
 * (absent), 1 (single), 2 (more than one), or -1 (bad arguments). */
int
rc_encode_multi_instance_count(const void *tree, const char *xpath)
{
	const struct lyd_node *target;
	char last[1024];
	size_t count;

	if (!tree || !xpath || !xpath[0]) {
		return -1;
	}
	target = rc_encode_find_target(tree, xpath);
	if (!target) {
		return 0;
	}
	if (rc_encode_last_segment(xpath, last, sizeof(last)) != 0) {
		return -1;
	}
	if (memchr(last, '[', strlen(last))) {
		return 1;
	}
	count = rc_encode_count_siblings(target);
	if (count > 1) {
		return 2;
	}
	return (count == 1) ? 1 : 0;
}

/* Extract the predicate groups of the target segment of an xpath built by
 * rc_store_uri_to_xpath (format: "name[k='v'][k2='v2']" or "name[.='v']").
 * Each group is NUL-terminated in @p groups. Returns 0 on success, -1 on
 * failure. */
static int
rc_encode_xpath_target_preds(const char *xpath,
	char groups[][RC_ENCODE_PRED_MAX], size_t max, size_t *count_out)
{
	const char *slash = strrchr(xpath, '/');
	const char *p;
	size_t count = 0;

	p = slash ? slash + 1 : xpath;
	while (*p) {
		if (*p == '[') {
			const char *end = strchr(p, ']');
			size_t len;

			if (!end) {
				return -1;
			}
			len = ( size_t )(end - p - 1);
			if ((len == 0) || (len >= RC_ENCODE_PRED_MAX) ||
			        (count >= max)) {
				return -1;
			}
			memcpy(groups[count], p + 1, len);
			groups[count][len] = '\0';
			count++;
			p = end + 1;
		} else {
			p++;
		}
	}
	*count_out = count;
	return 0;
}

/* Parse one predicate group ("key='value'" or ".='value'") into @p key_out and
 * @p val_out. Returns 0 on success, -1 otherwise. */
static int
rc_encode_parse_pred(const char *group, char *key_out, size_t key_cap,
	char *val_out, size_t val_cap)
{
	const char *eq = strchr(group, '=');
	const char *q;
	const char *end;
	size_t klen;
	size_t vlen;

	if (!eq || (eq == group)) {
		return -1;
	}
	klen = ( size_t )(eq - group);
	if (klen >= key_cap) {
		return -1;
	}
	memcpy(key_out, group, klen);
	key_out[klen] = '\0';
	q = eq + 1;
	if ((*q != '\'') && (*q != '"')) {
		return -1;
	}
	end = strchr(q + 1, *q);
	if (!end) {
		return -1;
	}
	vlen = ( size_t )(end - q - 1);
	if (vlen >= val_cap) {
		return -1;
	}
	memcpy(val_out, q + 1, vlen);
	val_out[vlen] = '\0';
	return 0;
}

/* Collect the key leaf pairs of a list haut-niveau tree (schema order). */
static int
rc_encode_patch_collect_body(const struct lyd_node *root,
	struct rc_encode_pair *pairs, size_t max, size_t *count_out)
{
	const struct lyd_node *child;
	size_t count = 0;

	for (child = lyd_child(root); child; child = child->next) {
		const char *v;
		int written;

		if (!lysc_is_key(child->schema)) {
			continue;
		}
		if (count >= max) {
			return -1;
		}
		v = lyd_get_value(child);
		if (!v) {
			return -1;
		}
		/* Troncature : comparer des valeurs tronquées serait faux. */
		written = snprintf(pairs[count].key, RC_ENCODE_KEY_MAX, "%s",
			    child->schema->name);
		if ((written < 0) || (written >= RC_ENCODE_KEY_MAX)) {
			return -1;
		}
		written = snprintf(pairs[count].value, RC_ENCODE_PRED_MAX, "%s",
			    v);
		if ((written < 0) || (written >= RC_ENCODE_PRED_MAX)) {
			return -1;
		}
		count++;
	}
	*count_out = count;
	return 0;
}

/* Collect the (key, value) pairs of the URI predicate groups. */
static int
rc_encode_patch_collect_uri(char groups[][RC_ENCODE_PRED_MAX],
	size_t group_count, struct rc_encode_pair *pairs, size_t max,
	size_t *count_out)
{
	size_t count = 0;
	size_t i;

	for (i = 0; i < group_count; i++) {
		if (count >= max) {
			return -1;
		}
		if (rc_encode_parse_pred(groups[i], pairs[count].key,
			    RC_ENCODE_KEY_MAX, pairs[count].value,
			    RC_ENCODE_PRED_MAX) != 0) {
			return -1;
		}
		count++;
	}
	*count_out = count;
	return 0;
}

/* Bounded string equality over a fixed-size char[N] member: stops at
 * the first NUL (both strings must terminate within cap) or at cap.
 * Safer than strcmp on struct members, and avoids GCC 16's spurious
 * -Wstringop-overread on arrays of structs passed by pointer. */
static int
rc_encode_pair_str_equal(const char *a, const char *b, size_t cap)
{
	size_t i;

	for (i = 0; i < cap; i++) {
		if (a[i] != b[i]) {
			return 0;
		}
		if (a[i] == '\0') {
			return 1;
		}
	}
	return 0; /* ni l'une ni l'autre ne se termine dans cap */
}

static int
rc_encode_pair_equal(const struct rc_encode_pair *a,
	const struct rc_encode_pair *b)
{
	return rc_encode_pair_str_equal(a->key, b->key, RC_ENCODE_KEY_MAX) &&
	       rc_encode_pair_str_equal(a->value, b->value,
		    RC_ENCODE_PRED_MAX);
}

/* Every URI pair must appear in the body with the same value. */
static int
rc_encode_patch_compare(const struct rc_encode_pair *uri, size_t uri_count,
	const struct rc_encode_pair *body, size_t body_count)
{
	size_t i;

	if (uri_count != body_count) {
		return 0;
	}
	for (i = 0; i < uri_count; i++) {
		size_t j;
		int found = 0;

		for (j = 0; j < body_count; j++) {
			if (rc_encode_pair_equal(&uri[i], &body[j])) {
				found = 1;
				break;
			}
		}
		if (!found) {
			return 0;
		}
	}
	return 1;
}

/* Leaf-list: compatible iff the body value equals the predicate value. */
static int
rc_encode_patch_leaf_list(const struct lyd_node *root,
	char groups[][RC_ENCODE_PRED_MAX], size_t group_count)
{
	const char *body_value;
	char key[RC_ENCODE_KEY_MAX];
	char uri_value[RC_ENCODE_PRED_MAX];

	body_value = lyd_get_value(root);
	if (!body_value) {
		return -1;
	}
	if (group_count != 1) {
		return -1;
	}
	if (rc_encode_parse_pred(groups[0], key, RC_ENCODE_KEY_MAX, uri_value,
		    RC_ENCODE_PRED_MAX) != 0) {
		return -1;
	}
	if (strcmp(key, ".") != 0) {
		return -1;
	}
	return (strcmp(body_value, uri_value) == 0) ? 1 : 0;
}

int
rc_encode_patch_compatible(const void *tree, const char *xpath)
{
	const struct lyd_node *root = ( const struct lyd_node * )tree;
	const struct lysc_node *schema;
	char groups[RC_ENCODE_PAIR_MAX][RC_ENCODE_PRED_MAX];
	size_t group_count = 0;

	if (!root || !root->schema || !xpath) {
		return -1;
	}
	schema = root->schema;
	if (rc_encode_xpath_target_preds(xpath, groups, RC_ENCODE_PAIR_MAX,
		    &group_count) != 0) {
		return -1;
	}
	if (schema->nodetype & LYS_LEAFLIST) {
		return rc_encode_patch_leaf_list(root, groups, group_count);
	}
	if (schema->nodetype & LYS_LIST) {
		struct rc_encode_pair body[RC_ENCODE_PAIR_MAX] = {0};
		struct rc_encode_pair uri[RC_ENCODE_PAIR_MAX] = {0};
		size_t body_count = 0;
		size_t uri_count = 0;

		if (rc_encode_patch_collect_body(root, body, RC_ENCODE_PAIR_MAX,
			    &body_count) != 0) {
			return -1;
		}
		if (rc_encode_patch_collect_uri(groups, group_count, uri,
			    RC_ENCODE_PAIR_MAX, &uri_count) != 0) {
			return -1;
		}
		return rc_encode_patch_compare(uri, uri_count, body,
			    body_count);
	}
	return 1;  /* conteneur/feuille — pas de contrainte §4.6.1 */
}

/* Percent-encode one byte — unreserved (ALPHA/DIGIT/-/./_/~) passes through,
 * everything else becomes %XX (uppercase). Appends to @p out at @p *cur_io.
 * Returns 0 on success, -1 if capacity is exceeded. */
static int
rc_encode_is_unreserved(unsigned char c)
{
	return ((c >= 'A') && (c <= 'Z')) ||
	       ((c >= 'a') && (c <= 'z')) ||
	       ((c >= '0') && (c <= '9')) ||
	       (c == '-') || (c == '.') || (c == '_') ||
	       (c == '~');
}

static int
rc_encode_pct_byte(unsigned char c, char *out, size_t cap, size_t *cur_io)
{
	size_t cur = *cur_io;

	if (rc_encode_is_unreserved(c)) {
		if (cur + 1 >= cap) {
			return -1;
		}
		out[cur++] = ( char )c;
	} else {
		if (cur + 3 >= cap) {
			return -1;
		}
		snprintf(out + cur, cap - cur, "%%%02X", c);
		cur += 3;
	}
	*cur_io = cur;
	return 0;
}

/* Percent-encode @p s into @p out starting at @p *cur_io. Returns 0 on
 * success, -1 on capacity exceeded. */
static int
rc_encode_pct_encode(const char *s, char *out, size_t cap, size_t *cur_io)
{
	while (*s) {
		if (rc_encode_pct_byte(( unsigned char )*s++, out, cap,
			    cur_io) != 0) {
			return -1;
		}
	}
	return 0;
}

/* Collect the key leaves of a list haut-niveau in schema order — same motif
 * as rc_uri_list_keys (store.c): walk the schema children, keep the LYS_KEY
 * leaves, then find the matching leaf in the node by name. Returns the count
 * or -1. */
static int
rc_encode_list_key_nodes(const struct lyd_node *root,
	struct lyd_node **keys, int max)
{
	const struct lysc_node *child;
	int count = 0;

	for (child = lysc_node_child(root->schema); child;
	        child = child->next) {
		const struct lyd_node *kn;

		if (!lysc_is_key(child)) {
			continue;
		}
		if (count >= max) {
			return -1;
		}
		kn = rc_encode_find_child(root, "", child->name);
		if (!kn) {
			return -1;
		}
		keys[count++] = ( struct lyd_node * )kn;
	}
	return count;
}

static int
rc_encode_prepend_prefix(const char *mod_name, int prepend,
	char *out, size_t cap, size_t *cur)
{
	size_t m;

	if (!prepend) {
		return 0;
	}
	m = strlen(mod_name);
	if (*cur + m + 2 >= cap) {
		return -1;
	}
	memcpy(out + *cur, mod_name, m);
	*cur += m;
	out[(*cur)++] = ':';
	return 0;
}

static int
rc_encode_append_name(const char *name, char *out, size_t cap,
	size_t *cur)
{
	size_t n = strlen(name);

	if (*cur + n + 1 >= cap) {
		return -1;
	}
	memcpy(out + *cur, name, n);
	/* Keep the accumulator a valid C string at every step. */
	out[*cur + n] = '\0';
	*cur += n;
	return 0;
}

static int
rc_encode_list_segment(const struct lyd_node *root, char *out,
	size_t cap, size_t *cur)
{
	struct lyd_node *keys[8];
	int nkeys;
	int i;

	nkeys = rc_encode_list_key_nodes(root, keys, 8);
	if (nkeys < 0) {
		return -1;
	}
	if (nkeys == 0) {
		return 0;
	}
	if (*cur + 1 >= cap) {
		return -1;
	}
	out[(*cur)++] = '=';
	for (i = 0; i < nkeys; i++) {
		const char *v = lyd_get_value(keys[i]);

		if (!v) {
			return -1;
		}
		if (i > 0) {
			if (*cur + 1 >= cap) {
				return -1;
			}
			out[(*cur)++] = ',';
		}
		if (rc_encode_pct_encode(v, out, cap, cur) != 0) {
			return -1;
		}
	}
	return 0;
}

static int
rc_encode_leaf_list_segment(const struct lyd_node *root, char *out,
	size_t cap, size_t *cur)
{
	const char *v = lyd_get_value(( struct lyd_node * )root);

	if (!v) {
		return -1;
	}
	if (*cur + 1 >= cap) {
		return -1;
	}
	out[(*cur)++] = '=';
	return rc_encode_pct_encode(v, out, cap, cur);
}

static int
rc_encode_segment_tail(const struct lyd_node *root,
	const struct lysc_node *schema, char *out, size_t cap,
	size_t *cur)
{
	if (schema->nodetype & LYS_LIST) {
		return rc_encode_list_segment(root, out, cap, cur);
	}
	if (schema->nodetype & LYS_LEAFLIST) {
		return rc_encode_leaf_list_segment(root, out, cap, cur);
	}
	return 0;
}

static int
rc_encode_child_prefix(const struct lyd_node *root,
	const char *parent_module, char *out, size_t cap,
	size_t *cur)
{
	const struct lysc_node *schema = root->schema;
	const char *mod_name = schema->module ? schema->module->name : "";
	int prepend = (!parent_module || (parent_module[0] == '\0')) ||
	        (strcmp(mod_name, parent_module) != 0);

	if (rc_encode_prepend_prefix(mod_name, prepend, out, cap, cur) != 0) {
		return -1;
	}
	return rc_encode_append_name(schema->name, out, cap, cur);
}

int
rc_encode_child_segment(const void *tree, const char *parent_module,
	char *out, size_t cap)
{
	const struct lyd_node *root = ( const struct lyd_node * )tree;
	size_t cur = 0;
	int rc;

	if (!root || !root->schema || !out || (cap == 0)) {
		return -1;
	}
	if (rc_encode_child_prefix(root, parent_module, out, cap, &cur) != 0) {
		return -1;
	}
	rc = rc_encode_segment_tail(root, root->schema, out, cap, &cur);
	if (rc != 0) {
		return -1;
	}
	if (cur >= cap) {
		return -1;
	}
	out[cur] = '\0';
	return 0;
}

static const char *
rc_api_revision(const struct ly_ctx *ly_ctx)
{
	struct lys_module *ylv;

	ylv = ly_ctx_get_module_implemented(ly_ctx, "ietf-yang-library");
	if (!ylv || !ylv->revision) {
		return NULL;
	}
	return ylv->revision;
}

static int
rc_api_build(const struct ly_ctx *ly_ctx, const char *revision,
	struct lyd_node **root_out)
{
	struct lyd_node *root = NULL;
	struct lyd_node *data = NULL;
	struct lyd_node *ops = NULL;
	struct lyd_node *leaf = NULL;
	LY_ERR ret;

	ret = lyd_new_path(NULL, ly_ctx, "/ietf-restconf:restconf", NULL, 0,
		    &root);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	if ((lyd_new_inner(root, NULL, "data", 0, &data) != LY_SUCCESS) ||
	        (lyd_new_inner(root, NULL, "operations", 0,
			    &ops) != LY_SUCCESS) ||
	        (lyd_new_term(root, NULL, "yang-library-version", revision, 0,
			    &leaf) != LY_SUCCESS)) {
		lyd_free_tree(root);
		return -1;
	}
	*root_out = root;
	return 0;
}

int
rc_encode_capabilities(const void *ctx, const char * const *uris, size_t count,
	void **tree_out)
{
	const struct ly_ctx *ly_ctx = ( const struct ly_ctx * )ctx;
	struct lyd_node *root = NULL;
	struct lyd_node *caps = NULL;
	size_t i;
	LY_ERR ret;

	if (!ly_ctx || !tree_out || (!uris && (count > 0))) {
		return -1;
	}
	*tree_out = NULL;
	ret = lyd_new_path(NULL, ly_ctx,
		    "/ietf-restconf-monitoring:restconf-state", NULL, 0, &root);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	ret = lyd_new_inner(root, NULL, "capabilities", 0, &caps);
	if (ret != LY_SUCCESS) {
		lyd_free_tree(root);
		return -1;
	}
	for (i = 0; i < count; i++) {
		struct lyd_node *leaf = NULL;

		ret = lyd_new_term(caps, NULL, "capability", uris[i], 0, &leaf);
		if (ret != LY_SUCCESS) {
			lyd_free_tree(root);
			return -1;
		}
	}
	*tree_out = root;
	return 0;
}

/* §6.3.1/§9.2 — announce the NETCONF stream under an existing streams
 * container: stream { name = "NETCONF", access { encoding = "xml",
 * location } }. replay-support is omitted (default false — no replay
 * yet). Returns 0 on success, -1 on failure. */
static int
rc_encode_streams_add_netconf(struct lyd_node *streams,
	const char *location)
{
	struct lyd_node *stream = NULL;
	struct lyd_node *access = NULL;
	LY_ERR ret;

	ret = lyd_new_list(streams, NULL, "stream", 0, &stream, "NETCONF",
		    NULL);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	if (lyd_new_term(stream, NULL, "name", "NETCONF", 0, NULL) !=
	        LY_SUCCESS) {
		return -1;
	}
	ret = lyd_new_list(stream, NULL, "access", 0, &access, "xml", NULL);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	if (lyd_new_term(access, NULL, "location", location, 0, NULL) !=
	        LY_SUCCESS) {
		return -1;
	}
	return 0;
}

/* §9.1/§9.2 — monitoring tree: restconf-state with capabilities AND the
 * streams container (with the NETCONF stream when location is given),
 * so the whole restconf-state node is always served. Same
 * ownership/return contract as rc_encode_capabilities(). */
int
rc_encode_monitoring_tree(const void *ctx, const char * const *uris,
	size_t count, const char *location, void **tree_out)
{
	const struct ly_ctx *ly_ctx = ( const struct ly_ctx * )ctx;
	void *caps_tree = NULL;
	struct lyd_node *root;
	struct lyd_node *streams = NULL;

	if (!ly_ctx || !tree_out || (!uris && (count > 0))) {
		return -1;
	}
	if (rc_encode_capabilities(ctx, uris, count, &caps_tree) != 0) {
		return -1;
	}
	root = ( struct lyd_node * )caps_tree;
	if (lyd_new_inner(root, NULL, "streams", 0, &streams) != LY_SUCCESS) {
		rc_encode_tree_free(caps_tree);
		return -1;
	}
	if (location && (rc_encode_streams_add_netconf(streams, location) !=
	        0)) {
		rc_encode_tree_free(caps_tree);
		return -1;
	}
	*tree_out = root;
	return 0;
}

int
rc_encode_tree_dup(const void *tree, void **tree_out)
{
	struct lyd_node *dup = NULL;

	if (!tree || !tree_out) {
		return -1;
	}
	if (lyd_dup_single(( const struct lyd_node * )tree, NULL, 0, &dup) !=
	        LY_SUCCESS) {
		*tree_out = NULL;
		return -1;
	}
	*tree_out = dup;
	return 0;
}

/* §6.2/§9.2 — streams-only monitoring tree (GET /data/restconf-state/streams).
 */
int
rc_encode_streams_tree(const void *ctx, const char *location, void **tree_out)
{
	struct lyd_node *root = NULL;
	struct lyd_node *streams = NULL;
	LY_ERR ret;

	if (!ctx || !location || !tree_out) {
		return -1;
	}
	ret = lyd_new_path(NULL, ( const struct ly_ctx * )ctx,
		    "/ietf-restconf-monitoring:restconf-state", NULL, 0, &root);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	if ((lyd_new_inner(root, NULL, "streams", 0, &streams) != LY_SUCCESS) ||
	        (rc_encode_streams_add_netconf(streams, location) != 0)) {
		lyd_free_tree(root);
		return -1;
	}
	*tree_out = root;
	return 0;
}

/* RFC 3339 UTC timestamp (second precision) from a timespec. */
static void
rc_encode_event_time(const struct timespec *ts, char *buf, size_t cap)
{
	struct tm tmv;

	if (!ts || (gmtime_r(&ts->tv_sec, &tmv) == NULL)) {
		snprintf(buf, cap, "1970-01-01T00:00:00Z");
		return;
	}
	strftime(buf, cap, "%Y-%m-%dT%H:%M:%SZ", &tmv);
}

/* Growing buffer for SSE framing. */
typedef struct {
	char *buf;
	size_t cap;
	size_t len;
} rc_sse_buf_t;

static int
rc_sse_buf_grow(rc_sse_buf_t *b, size_t need)
{
	while ((b->len + need + 1) > b->cap) {
		size_t nc = b->cap ? b->cap * 2 : 1024;
		char *nr = realloc(b->buf, nc);

		if (!nr) {
			return -1;
		}
		b->buf = nr;
		b->cap = nc;
	}
	return 0;
}

static int
rc_sse_buf_str(rc_sse_buf_t *b, const char *str)
{
	size_t n = strlen(str);

	if (rc_sse_buf_grow(b, n) != 0) {
		return -1;
	}
	memcpy(b->buf + b->len, str, n);
	b->len += n;
	b->buf[b->len] = '\0';
	return 0;
}

/* One content line as an SSE `data:` line (empty lines skipped). */
static int
rc_sse_buf_line(rc_sse_buf_t *b, const char *line, size_t linelen)
{
	if (linelen == 0) {
		return 0;
	}
	if (rc_sse_buf_str(b, "data: ") != 0) {
		return -1;
	}
	if (rc_sse_buf_grow(b, linelen + 1) != 0) {
		return -1;
	}
	memcpy(b->buf + b->len, line, linelen);
	b->len += linelen;
	b->buf[b->len++] = '\n';
	b->buf[b->len] = '\0';
	return 0;
}

static int
rc_sse_frame_body(rc_sse_buf_t *b, const char *body)
{
	const char *p;

	for (p = body; *p; ) {
		const char *nl = strchr(p, '\n');
		size_t linelen = nl ? ( size_t )(nl - p) : strlen(p);

		if (rc_sse_buf_line(b, p, linelen) != 0) {
			return -1;
		}
		if (!nl) {
			break;
		}
		p = nl + 1;
	}
	return 0;
}

static int
rc_sse_frame_header(rc_sse_buf_t *b, const char *event_time)
{
	if (rc_sse_buf_str(b,
		    "data: <notification xmlns=\"urn:ietf:params:xml:ns:netconf:base:1.0\">\n")
	        !=
	        0) {
		return -1;
	}
	if (rc_sse_buf_str(b, "data:   <eventTime>") != 0) {
		return -1;
	}
	if (rc_sse_buf_str(b, event_time) != 0) {
		return -1;
	}
	return rc_sse_buf_str(b, "</eventTime>\n");
}

/* §6.4 — frame one notification as a Server-Sent Event. The content is
 * libyang-printed (rc_encode_print, XML); only the SSE framing and the
 * <notification>/<eventTime> envelope are assembled here. */
int
rc_encode_sse_event(const void *tree, const struct timespec *ts, char **out)
{
	char *body = NULL;
	char event_time[32];
	rc_sse_buf_t b = {NULL, 1024, 0};
	int rc = -1;

	if (!tree || !out) {
		return -1;
	}
	if (rc_encode_print(tree, RC_ENCODE_XML, 0, &body) != 0) {
		return -1;
	}
	rc_encode_event_time(ts, event_time, sizeof(event_time));
	b.buf = malloc(b.cap);
	if (!b.buf) {
		goto done;
	}
	b.buf[0] = '\0';
	if (rc_sse_frame_header(&b, event_time) != 0) {
		goto done;
	}
	if (rc_sse_frame_body(&b, body) != 0) {
		goto done;
	}
	if (rc_sse_buf_str(&b, "data: </notification>\n") != 0) {
		goto done;
	}
	if (rc_sse_buf_str(&b, "\n") != 0) {
		goto done;
	}
	*out = b.buf;
	rc = 0;
done:
	free(body);
	if (rc != 0) {
		free(b.buf);
		*out = NULL;
	}
	return rc;
}

int
rc_encode_api_resource_tree(const void *ctx, const char *revision,
	void **tree_out)
{
	const struct ly_ctx *ly_ctx = ( const struct ly_ctx * )ctx;
	struct lyd_node *root = NULL;

	if (!ly_ctx || !tree_out) {
		return -1;
	}
	*tree_out = NULL;
	if (!revision) {
		revision = rc_api_revision(ly_ctx);
		if (!revision) {
			return -1;
		}
	}
	if (rc_api_build(ly_ctx, revision, &root) != 0) {
		return -1;
	}
	*tree_out = root;
	return 0;
}

int
rc_encode_print_api(const void *tree, rc_encode_format_t fmt, char **out)
{
	LY_ERR ret;

	if (!tree || !out) {
		return -1;
	}
	ret = lyd_print_mem(out, ( const struct lyd_node * )tree,
		    (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON,
		    LYD_PRINT_EMPTY_CONT);
	if (ret != LY_SUCCESS) {
		*out = NULL;
		return -1;
	}
	return 0;
}

int
rc_encode_api_resource(const void *ctx, const char *revision,
	rc_encode_format_t fmt, char **out)
{
	void *tree = NULL;
	int ret;

	if (!out) {
		return -1;
	}
	if (rc_encode_api_resource_tree(ctx, revision, &tree) != 0) {
		*out = NULL;
		return -1;
	}
	ret = rc_encode_print_api(tree, fmt, out);
	rc_encode_tree_free(tree);
	return ret;
}

/* Append one empty leaf "<module>:<rpc>" to @p ops. The operations
 * container has no child schema (conceptual), so the leaf is opaque
 * with a JSON "[null]" value (RFC 8040 §3.3.2). */
static int
rc_encode_operations_add(struct lyd_node *ops, const struct ly_ctx *ly_ctx,
	const char *module, const char *rpc)
{
	struct lyd_node *leaf = NULL;

	if (lyd_new_opaq(ops, ly_ctx, rpc, "[null]", NULL, module, &leaf) !=
	        LY_SUCCESS) {
		return -1;
	}
	return 0;
}

/* Append the RPCs of one module to @p ops. Returns 0 / -1. */
static int
rc_encode_operations_module(struct lyd_node *ops, const struct ly_ctx *ly_ctx,
	struct lys_module *mod)
{
	struct lysc_node_action *rpc;

	if (!mod->implemented || !mod->compiled) {
		return 0;
	}
	/* RPCs live in mod->compiled->rpcs, not in the data list. */
	for (rpc = mod->compiled->rpcs; rpc; rpc = rpc->next) {
		if ((rpc->nodetype & LYS_RPC) &&
		        (rc_encode_operations_add(ops, ly_ctx, mod->name,
				    rpc->name) != 0)) {
			return -1;
		}
	}
	return 0;
}

int
rc_encode_operations_tree(const void *ctx, void **tree_out)
{
	const struct ly_ctx *ly_ctx = ( const struct ly_ctx * )ctx;
	struct lyd_node *restconf = NULL, *ops = NULL;
	uint32_t index = 0;
	LY_ERR ret;

	if (!ly_ctx || !tree_out) {
		return -1;
	}
	*tree_out = NULL;
	ret = lyd_new_path(NULL, ly_ctx, "/ietf-restconf:restconf", NULL, 0,
		    &restconf);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	ret = lyd_new_inner(restconf, NULL, "operations", 0, &ops);
	if (ret != LY_SUCCESS) {
		lyd_free_tree(restconf);
		return -1;
	}
	while (1) {
		struct lys_module *mod = ly_ctx_get_module_iter(ly_ctx,
			    &index);

		if (!mod) {
			break;
		}
		if (rc_encode_operations_module(ops, ly_ctx, mod) != 0) {
			lyd_free_tree(restconf);
			return -1;
		}
	}
	*tree_out = restconf;
	return 0;
}

static int
rc_error_build(const struct ly_ctx *ly_ctx, const char *error_type,
	const char *error_tag,
	const char *error_message, struct lyd_node **root_out)
{
	struct lyd_node *root = NULL;
	struct lyd_node *list = NULL;
	struct lyd_node *leaf = NULL;
	LY_ERR ret;

	ret = lyd_new_path(NULL, ly_ctx, "/ietf-restconf:errors", NULL, 0,
		    &root);
	if (ret != LY_SUCCESS) {
		return -1;
	}
	ret = lyd_new_list(root, NULL, "error", 0, &list);
	if (ret != LY_SUCCESS) {
		lyd_free_tree(root);
		return -1;
	}
	ret = lyd_new_term(list, NULL, "error-type", error_type, 0, &leaf);
	if (ret != LY_SUCCESS) {
		lyd_free_tree(root);
		return -1;
	}
	ret = lyd_new_term(list, NULL, "error-tag", error_tag, 0, &leaf);
	if (ret != LY_SUCCESS) {
		lyd_free_tree(root);
		return -1;
	}
	if (error_message && (error_message[0] != '\0')) {
		ret = lyd_new_term(list, NULL, "error-message", error_message,
			    0, &leaf);
		if (ret != LY_SUCCESS) {
			lyd_free_tree(root);
			return -1;
		}
	}
	*root_out = root;
	return 0;
}

const char *
rc_encode_error_tag(int status)
{
	switch (status) {
	case 400:
		return "invalid-value";
	case 401:
		return "unauthorized";
	case 404:
		return "unknown-element";
	case 405:
		return "operation-not-supported";
	case 406:
		return "invalid-value";
	case 409:
		return "resource-denied";
	case 412:
		return "operation-failed";
	case 413:
		return "too-big";
	case 415:
		return "invalid-value";
	default:
		return NULL;
	}
}

int
rc_encode_error_body(const void *ctx, const char *error_type,
	const char *error_tag,
	const char *error_message, rc_encode_format_t fmt, char **out)
{
	const struct ly_ctx *ly_ctx = ( const struct ly_ctx * )ctx;
	struct lyd_node *root = NULL;
	LY_ERR ret;

	if (!ly_ctx || !error_type || !error_tag || !out) {
		return -1;
	}
	if (rc_error_build(ly_ctx, error_type, error_tag, error_message,
		    &root) != 0) {
		*out = NULL;
		return -1;
	}
	ret = lyd_print_mem(out, root,
		    (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON, 0);
	lyd_free_tree(root);
	if (ret != LY_SUCCESS) {
		*out = NULL;
		return -1;
	}
	return 0;
}

/* ---- §4.8.3 fields -------------------------------------------------- */
/* Grammaire : fields-expr = path "(" fields-expr ")" / path ";" fields-expr /
 * path ; path = api-identifier [ "/" path ] ; api-identifier = [module-name
 * ":"] identifier ; identifier = (ALPHA / "_") *(ALPHA / DIGIT / "_" / "-" /
 * ".") avec la règle « XML » (§3.5.3.1 — identifiant ne commençant PAS par
 * « XML », insensible à la casse). expr est la valeur brute du paramètre
 * (aucun décodage — les identifiants sont validés tels quels). */

#define RC_FIELDS_MAX_EXPR 512
#define RC_FIELDS_MAX_SEGS 16
#define RC_FIELDS_MAX_SEL 32
#define RC_FIELDS_MAX_NAME 64

typedef struct {
	char module[RC_FIELDS_MAX_NAME];   /* "" = tout module */
	char name[RC_FIELDS_MAX_NAME];
} rc_fields_seg_t;

typedef struct rc_fields_sel {
	rc_fields_seg_t segs[RC_FIELDS_MAX_SEGS];
	size_t seg_count;
	struct rc_fields_sel *subs;       /* tableau malloc'd, sub_count entrées
	                                   */
	size_t sub_count;
} rc_fields_sel_t;

static int
rc_fields_ident_char(char c)
{
	return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) ||
	       ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-') ||
	       (c == '.');
}

/* Règle « XML » — identifiant ne commençant PAS par « XML », insensible à la
 * casse (§3.5.3.1). */
static int
rc_fields_xml_rule(const char *s, size_t len)
{
	return (len >= 3) && ((s[0] == 'X') || (s[0] == 'x')) &&
	       ((s[1] == 'M') || (s[1] == 'm')) &&
	       ((s[2] == 'L') || (s[2] == 'l'));
}

static int
rc_fields_first_char_ok(char c)
{
	return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) ||
	       (c == '_');
}

static int
rc_fields_ident_ok(const char *s, size_t len)
{
	size_t i;

	if (!s || (len == 0)) {
		return -1;
	}
	if (rc_fields_xml_rule(s, len)) {
		return -1;
	}
	if (!rc_fields_first_char_ok(s[0])) {
		return -1;
	}
	for (i = 1; i < len; i++) {
		if (!rc_fields_ident_char(s[i])) {
			return -1;
		}
	}
	return 0;
}

/* Fill *seg from a raw [module:]identifier run. Returns 0 on success. */
static int
rc_fields_fill_seg(const char *start, size_t len, rc_fields_seg_t *seg)
{
	const char *colon = memchr(start, ':', len);

	memset(seg, 0, sizeof(*seg));
	if (colon) {
		size_t m_len = ( size_t )(colon - start);
		size_t n_len = len - m_len - 1;

		if ((m_len == 0) || (n_len == 0) ||
		        (m_len >= sizeof(seg->module)) ||
		        (n_len >= sizeof(seg->name))) {
			return -1;
		}
		memcpy(seg->module, start, m_len);
		seg->module[m_len] = '\0';
		memcpy(seg->name, colon + 1, n_len);
		seg->name[n_len] = '\0';
		if (rc_fields_ident_ok(seg->module, m_len) != 0) {
			return -1;
		}
	} else {
		if (len >= sizeof(seg->name)) {
			return -1;
		}
		memcpy(seg->name, start, len);
		seg->name[len] = '\0';
	}
	return rc_fields_ident_ok(seg->name, strlen(seg->name));
}

static int
rc_fields_parse_api_id(const char **p_io, rc_fields_seg_t *seg)
{
	const char *p = *p_io;
	const char *start = p;
	size_t len;

	while (*p && (rc_fields_ident_char(*p) || (*p == ':'))) {
		p++;
	}
	len = ( size_t )(p - start);
	if (len == 0) {
		return -1;
	}
	if (rc_fields_fill_seg(start, len, seg) != 0) {
		return -1;
	}
	*p_io = p;
	return 0;
}

static int
rc_fields_parse_path(const char **p_io, rc_fields_sel_t *sel)
{
	const char *p = *p_io;

	memset(sel, 0, sizeof(*sel));
	if (rc_fields_parse_api_id(&p, &sel->segs[0]) != 0) {
		return -1;
	}
	sel->seg_count = 1;
	for ( ;; ) {
		if (*p != '/') {
			break;
		}
		p++;
		if (sel->seg_count >= RC_FIELDS_MAX_SEGS) {
			return -1;
		}
		if (rc_fields_parse_api_id(&p,
			    &sel->segs[sel->seg_count]) != 0) {
			return -1;
		}
		sel->seg_count++;
	}
	*p_io = p;
	return 0;
}

static void
rc_fields_sel_free(rc_fields_sel_t *sel)
{
	size_t i;

	if (!sel) {
		return;
	}
	for (i = 0; i < sel->sub_count; i++) {
		rc_fields_sel_free(&sel->subs[i]);
	}
	free(sel->subs);
	sel->subs = NULL;
	sel->sub_count = 0;
}

static void
rc_fields_expr_free(rc_fields_sel_t *sels, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++) {
		rc_fields_sel_free(&sels[i]);
	}
	free(sels);
}

/* Append *sel to the (realloc'd) selector array. Ownership of sel->subs is
 * transferred — the caller must clear sel after a successful push. */
static int
rc_fields_push(rc_fields_sel_t **sels_io, size_t *count_io, size_t *cap_io,
	const rc_fields_sel_t *sel)
{
	size_t count = *count_io, cap = *cap_io;

	if (count == cap) {
		size_t new_cap = (cap == 0) ? 4 : cap * 2;

		if (new_cap > RC_FIELDS_MAX_SEL) {
			return -1;
		}
		{
			rc_fields_sel_t *nr = realloc(*sels_io,
				    new_cap * sizeof(**sels_io));

			if (!nr) {
				return -1; /* keep *sels_io valid for the caller
				            */
			}
			*sels_io = nr;
		}
		*cap_io = new_cap;
	}
	(*sels_io)[count] = *sel;
	*count_io = count + 1;
	return 0;
}

static int
rc_fields_parse_expr(const char **p_io, rc_fields_sel_t **out,
	size_t *count_out)
{
	const char *p = *p_io;
	rc_fields_sel_t *sels = NULL;
	rc_fields_sel_t sel;
	size_t count = 0, cap = 0;

	memset(&sel, 0, sizeof(sel));
	for ( ;; ) {
		memset(&sel, 0, sizeof(sel));
		if (rc_fields_parse_path(&p, &sel) != 0) {
			goto fail;
		}
		if (*p == '(') {
			p++;
			if (rc_fields_parse_expr(&p, &sel.subs,
				    &sel.sub_count) != 0) {
				goto fail;
			}
			if (*p != ')') {
				goto fail;
			}
			p++;
		}
		if (rc_fields_push(&sels, &count, &cap, &sel) != 0) {
			goto fail;
		}
		sel.subs = NULL;
		sel.sub_count = 0;
		if (*p == ';') {
			p++;
			continue;
		}
		break;
	}
	*p_io = p;
	*out = sels;
	*count_out = count;
	return 0;

fail:
	rc_fields_expr_free(sels, count);
	rc_fields_sel_free(&sel);
	return -1;
}

static struct lyd_node *
rc_fields_dup_shell(const struct lyd_node *node, struct lyd_node *parent)
{
	struct lyd_node *dup = NULL;

	if (lyd_dup_single(node, parent, 0, &dup) != LY_SUCCESS) {
		return NULL;
	}
	return dup;
}

static struct lyd_node *
rc_fields_dup_recursive(const struct lyd_node *node,
	struct lyd_node *parent)
{
	struct lyd_node *dup = NULL;

	if (lyd_dup_single(node, parent, LYD_DUP_RECURSIVE,
		    &dup) != LY_SUCCESS) {
		return NULL;
	}
	return dup;
}

static int
rc_fields_seg_matches(const struct lyd_node *node,
	const rc_fields_seg_t *seg)
{
	const struct lysc_node *schema;

	if (!node || !node->schema) {
		return 0;
	}
	schema = node->schema;
	if (strcmp(schema->name, seg->name) != 0) {
		return 0;
	}
	if (seg->module[0]) {
		const char *mod = schema->module ? schema->module->name : NULL;

		if (!mod || (strcmp(mod, seg->module) != 0)) {
			return 0;
		}
	}
	return 1;
}

static int rc_fields_copy_paths(const struct lyd_node *old,
	struct lyd_node *new,
	const rc_fields_sel_t *sels, size_t count);

static int rc_fields_copy_rest(const struct lyd_node *old, struct lyd_node *new,
	const rc_fields_sel_t *sel, size_t start);

static int
rc_fields_copy_matched(const struct lyd_node *child, struct lyd_node *new,
	const rc_fields_sel_t *sel, size_t start)
{
	struct lyd_node *dup;

	if ((start == sel->seg_count - 1) && (sel->sub_count == 0)) {
		return (rc_fields_dup_recursive(child, new) != NULL) ? 0 : -1;
	}
	dup = rc_fields_dup_shell(child, new);
	if (!dup) {
		return -1;
	}
	if (start == sel->seg_count - 1) {
		if (rc_fields_copy_paths(child, dup, sel->subs,
			    sel->sub_count) != 0) {
			rc_encode_tree_free(dup);
			return -1;
		}
	} else {
		if (rc_fields_copy_rest(child, dup, sel, start + 1) != 0) {
			rc_encode_tree_free(dup);
			return -1;
		}
	}
	return 0;
}

static int
rc_fields_copy_rest(const struct lyd_node *old, struct lyd_node *new,
	const rc_fields_sel_t *sel, size_t start)
{
	const struct lyd_node *child;

	for (child = lyd_child(old); child; child = child->next) {
		if (lysc_is_key(child->schema)) {
			continue;   /* déjà dans le shell dup de la liste */
		}
		if (!rc_fields_seg_matches(child, &sel->segs[start])) {
			continue;
		}
		if (rc_fields_copy_matched(child, new, sel, start) != 0) {
			return -1;
		}
	}
	return 0;
}

static int
rc_fields_copy_paths(const struct lyd_node *old, struct lyd_node *new,
	const rc_fields_sel_t *sels, size_t count)
{
	size_t i;

	for (i = 0; i < count; i++) {
		if (rc_fields_copy_rest(old, new, &sels[i], 0) != 0) {
			return -1;
		}
	}
	return 0;
}

/* Parse + fully consume an expr. On success fills the output pointers;
 * the caller frees the selection array with rc_fields_expr_free.
 * Returns 0 on success, -1 otherwise (output pointers left untouched). */
static int
rc_fields_parse_checked(const char *expr, rc_fields_sel_t **sels_out,
	size_t *count_out)
{
	const char *p;
	rc_fields_sel_t *sels = NULL;
	size_t sel_count = 0;

	if (!expr || (strlen(expr) > RC_FIELDS_MAX_EXPR)) {
		return -1;
	}
	p = expr;
	if (rc_fields_parse_expr(&p, &sels, &sel_count) != 0) {
		return -1;
	}
	if ((*p != '\0') || (sel_count == 0)) {
		rc_fields_expr_free(sels, sel_count);
		return -1;
	}
	*sels_out = sels;
	*count_out = sel_count;
	return 0;
}

int
rc_encode_fields_validate(const char *expr)
{
	rc_fields_sel_t *sels = NULL;
	size_t sel_count = 0;

	if (rc_fields_parse_checked(expr, &sels, &sel_count) != 0) {
		return -1;
	}
	rc_fields_expr_free(sels, sel_count);
	return 0;
}

/* Build one pruned sibling from one source sibling: shell dup (target node +
 * metadata + list keys) then copy the matching descendants. Returns NULL on
 * failure (caller frees what it built). */
static struct lyd_node *
rc_fields_prune_one(const struct lyd_node *src, struct lyd_node *parent,
	const rc_fields_sel_t *sels, size_t sel_count)
{
	struct lyd_node *dst = rc_fields_dup_shell(src, parent);

	if (!dst) {
		return NULL;
	}
	if (rc_fields_copy_paths(src, dst, sels, sel_count) != 0) {
		lyd_free_tree(dst);
		return NULL;
	}
	return dst;
}

int
rc_encode_prune_fields(const void *tree, const char *expr,
	void **pruned_out)
{
	const struct lyd_node *src;
	rc_fields_sel_t *sels = NULL;
	size_t sel_count = 0;
	struct lyd_node *first = NULL, *prev = NULL;

	if (!tree || !expr || !pruned_out) {
		return -1;
	}
	*pruned_out = NULL;
	if (rc_fields_parse_checked(expr, &sels, &sel_count) != 0) {
		return -1;
	}
	/* The target resource is a sibling list (sysrepo results) — prune each
	 * top-level node independently, per RFC 8040 §4.8.3 ("descendant nodes
	 * pruned as specified"). */
	for (src = ( const struct lyd_node * )tree; src; src = src->next) {
		struct lyd_node *dst = rc_fields_prune_one(src, NULL, sels,
			    sel_count);

		if (!dst) {
			lyd_free_siblings(first);
			rc_fields_expr_free(sels, sel_count);
			return -2;
		}
		if (prev) {
			prev->next = dst;
			dst->prev = prev;
		} else {
			first = dst;
			dst->prev = dst;   /* placeholder — closed below */
		}
		prev = dst;
	}
	/* libyang chains top-level siblings circularly: the first node's ->prev
	 * points at the last (whose ->next is NULL). */
	if (first && (first != prev)) {
		first->prev = prev;
	}
	rc_fields_expr_free(sels, sel_count);
	*pruned_out = first;
	return 0;
}

/* Duplicate @p node (shell only) and, when depth > 1, its children
 * recursively with depth-1. Returns the new node or NULL on failure.
 * depth 1 keeps the node itself with no children. */
static struct lyd_node *
rc_depth_dup(const struct lyd_node *node, struct lyd_node *parent, int depth)
{
	struct lyd_node *dup = NULL;
	const struct lyd_node *child;
	struct lyd_node *last = NULL;

	if (lyd_dup_single(node, parent, 0, &dup) != LY_SUCCESS) {
		return NULL;
	}
	if (depth <= 1) {
		return dup;
	}
	for (child = lyd_child(( struct lyd_node * )node); child;
	        child = child->next) {
		struct lyd_node *cdup = rc_depth_dup(child, dup, depth - 1);

		if (!cdup) {
			lyd_free_siblings(dup);
			return NULL;
		}
		if (last) {
			last->next = cdup;
			cdup->prev = last;
		} else {
			lyd_insert_child(dup, cdup);
		}
		last = cdup;
	}
	return dup;
}

/* §4.8.2 — depth on a conceptual (synthetic) tree: keep @p depth levels
 * below the root (depth 1 = top-level nodes only, no children). The source
 * tree is NOT modified. On success fills *pruned_out with a NEW tree —
 * caller frees with rc_encode_tree_free(). Returns 0 on success, -1 on
 * invalid argument (NULL tree / depth < 1), -2 on tree failure. */
int
rc_encode_prune_depth(const void *tree, int depth, void **pruned_out)
{
	const struct lyd_node *src;
	struct lyd_node *first = NULL, *prev = NULL;

	if (!tree || !pruned_out || (depth < 1)) {
		return -1;
	}
	*pruned_out = NULL;
	for (src = ( const struct lyd_node * )tree; src; src = src->next) {
		struct lyd_node *dst = rc_depth_dup(src, NULL, depth);

		if (!dst) {
			lyd_free_siblings(first);
			return -2;
		}
		if (prev) {
			prev->next = dst;
			dst->prev = prev;
		} else {
			first = dst;
			dst->prev = dst;   /* placeholder — closed below */
		}
		prev = dst;
	}
	if (first && (first != prev)) {
		first->prev = prev;
	}
	*pruned_out = first;
	return 0;
}

/* §4.8.5/§4.8.6 — ordered-by-user node helpers. */

/* Build the anchor predicate for a duplicate-instance list/leaf-list (its
 * position, decimal). Returns 0 on success, -1 on failure. */
static int
rc_encode_anchor_dup_inst(const struct lyd_node *n, char *out, size_t cap)
{
	uint32_t pos = lyd_list_pos(n);
	int len;

	if (pos == 0) {
		return -1;
	}
	len = snprintf(out, cap, "%u", pos);
	return (len < 0 || ( size_t )len >= cap) ? -1 : 0;
}

/* Build the anchor predicate for an ordered-by-user leaf-list (raw value). */
static int
rc_encode_anchor_leaf_list(const struct lyd_node *n, char *out, size_t cap)
{
	const char *v = lyd_get_value(n);
	int len;

	if (!v) {
		return -1;
	}
	len = snprintf(out, cap, "%s", v);
	return (len < 0 || ( size_t )len >= cap) ? -1 : 0;
}

/* Build the anchor predicate for an ordered-by-user list ("[k='v']" per key,
 * schema order — mirrors sysrepo's predicate builder). */
static int
rc_encode_anchor_list(const struct lyd_node *n, char *out, size_t cap)
{
	size_t off = 0;
	const struct lyd_node *child;

	out[0] = '\0';
	for (child = lyd_child(( struct lyd_node * )n);
	        child;
	        child = child->next) {
		const char *value;
		const char *key_name;
		char quot;
		int needed;
		int written;

		if (!child->schema || !(child->schema->flags & LYS_KEY)) {
			continue;
		}
		value = lyd_get_value(child);
		if (!value) {
			return -1;
		}
		key_name = child->schema->name;
		quot = strchr(value, '\'') ? '"' : '\'';
		needed = snprintf(NULL, 0, "[%s=%c%s%c]", key_name, quot, value,
			    quot);
		if ((needed < 0) || (( size_t )needed >= cap - off)) {
			return -1;
		}
		written = snprintf(out + off, cap - off, "[%s=%c%s%c]",
			    key_name, quot, value, quot);
		if (written < 0) {
			return -1;
		}
		off += ( size_t )written;
	}
	if (off == 0) {
		return -1;
	}
	return 0;
}

int
rc_encode_userord_kind(const void *node)
{
	const struct lyd_node *n = ( const struct lyd_node * )node;
	const struct lysc_node *schema;

	if (!n || !n->schema) {
		return RC_USERORD_NONE;
	}
	schema = n->schema;
	if (!lysc_is_userordered(schema)) {
		return RC_USERORD_NONE;
	}
	if (lysc_is_dup_inst_list(schema)) {
		return RC_USERORD_DUP_INST;
	}
	if (schema->nodetype == LYS_LIST) {
		return RC_USERORD_LIST;
	}
	return RC_USERORD_LEAFLIST;
}

int
rc_encode_userord_anchor(const void *node, char *out, size_t cap)
{
	const struct lyd_node *n = ( const struct lyd_node * )node;
	int kind;

	if (!n || !n->schema || !out || (cap == 0)) {
		return -1;
	}
	kind = rc_encode_userord_kind(node);
	if (kind == RC_USERORD_NONE) {
		return -1;
	}
	if (kind == RC_USERORD_DUP_INST) {
		return rc_encode_anchor_dup_inst(n, out, cap);
	}
	if (kind == RC_USERORD_LEAFLIST) {
		return rc_encode_anchor_leaf_list(n, out, cap);
	}
	return rc_encode_anchor_list(n, out, cap);
}

/* Split one segment at @p (ending at @p seg_end) into module/name and the
 * raw predicate suffix ("[...]", or ""). Returns 0 on success, -1 on
 * failure. */
static int
rc_encode_split_segment_full(const char *p, const char *seg_end,
	char *module, size_t module_cap, char *name, size_t name_cap,
	char *preds, size_t preds_cap)
{
	size_t seg_len = ( size_t )(seg_end - p);
	const char *bracket;

	if ((seg_len == 0) || (seg_len > 1024)) {
		return -1;
	}
	if (rc_encode_split_segment(p, seg_len, module, module_cap,
		    name, name_cap) != 0) {
		return -1;
	}
	bracket = memchr(p, '[', seg_len);
	if (!bracket) {
		preds[0] = '\0';
		return 0;
	}
	{
		size_t plen = ( size_t )(seg_end - bracket);

		if (plen >= preds_cap) {
			return -1;
		}
		memcpy(preds, bracket, plen);
		preds[plen] = '\0';
	}
	return 0;
}

/* List predicate match: every URI predicate pair must appear in the body
 * (subset semantics — the URI may carry fewer keys than the body). Returns
 * 1 if the child matches, 0 if not, -1 on error. */
static int
rc_encode_pred_list_match(const struct lyd_node *child,
	char groups[][RC_ENCODE_PRED_MAX], size_t group_count)
{
	struct rc_encode_pair body[RC_ENCODE_PAIR_MAX] = {0};
	struct rc_encode_pair uri[RC_ENCODE_PAIR_MAX] = {0};
	size_t body_count = 0;
	size_t uri_count = 0;
	size_t i;

	if (rc_encode_patch_collect_body(child, body, RC_ENCODE_PAIR_MAX,
		    &body_count) != 0) {
		return -1;
	}
	if (rc_encode_patch_collect_uri(groups, group_count, uri,
		    RC_ENCODE_PAIR_MAX, &uri_count) != 0) {
		return -1;
	}
	for (i = 0; i < uri_count; i++) {
		size_t j;
		int found = 0;

		for (j = 0; j < body_count; j++) {
			if (rc_encode_pair_equal(&uri[i], &body[j])) {
				found = 1;
				break;
			}
		}
		if (!found) {
			return 0;
		}
	}
	return 1;
}

/* Predicate match against a child node. @p preds is the raw "[...]" suffix
 * of the segment (or ""). Returns 1 if the child matches, 0 if not, -1 on
 * error. */
static int
rc_encode_pred_match(const struct lyd_node *child, const char *preds)
{
	char groups[RC_ENCODE_PAIR_MAX][RC_ENCODE_PRED_MAX];
	size_t group_count = 0;

	if (!preds || !preds[0]) {
		return 1;
	}
	if (rc_encode_xpath_target_preds(preds, groups, RC_ENCODE_PAIR_MAX,
		    &group_count) != 0) {
		return -1;
	}
	if (group_count == 0) {
		return 1;
	}
	if (child->schema->nodetype & LYS_LEAFLIST) {
		return rc_encode_patch_leaf_list(child, groups, group_count);
	}
	if (child->schema->nodetype & LYS_LIST) {
		return rc_encode_pred_list_match(child, groups, group_count);
	}
	return 0;
}

/* Descend from @p current along the remaining xpath segments (@p p points
 * at the first segment). Each level filters children by the segment's
 * schema and predicate suffix. Returns the leaf matching the last segment,
 * or NULL. */
static const struct lyd_node *
rc_encode_descend_filtered(const struct lyd_node *current, const char *p)
{
	const char *slash = strchr(p, '/');
	const char *seg_end = slash ? slash : p + strlen(p);
	char module[64], name[128], preds[2300];
	const struct lyd_node *child;

	if (rc_encode_split_segment_full(p, seg_end, module, sizeof(module),
		    name, sizeof(name), preds, sizeof(preds)) != 0) {
		return NULL;
	}
	for (child = lyd_child(( struct lyd_node * )current);
	        child;
	        child = child->next) {
		const struct lyd_node *found;

		if (!rc_encode_schema_matches(child, module, name)) {
			continue;
		}
		if (rc_encode_pred_match(child, preds) != 1) {
			continue;
		}
		if (!slash) {
			return child;
		}
		found = rc_encode_descend_filtered(child, slash + 1);
		if (found) {
			return found;
		}
	}
	return NULL;
}

const void *
rc_encode_find_instance(const void *tree, const char *xpath)
{
	const struct lyd_node *current = ( const struct lyd_node * )tree;
	const char *p;
	const char *slash;
	const char *seg_end;
	char module[64], name[128], preds[2300];

	if (!current || !xpath || !current->schema) {
		return NULL;
	}
	p = xpath;
	while (*p == '/') {
		p++;
	}
	slash = strchr(p, '/');
	seg_end = slash ? slash : p + strlen(p);
	if (rc_encode_split_segment_full(p, seg_end, module, sizeof(module),
		    name, sizeof(name), preds, sizeof(preds)) != 0) {
		return NULL;
	}
	if (!rc_encode_schema_matches(current, module, name)) {
		return NULL;
	}
	if (rc_encode_pred_match(current, preds) != 1) {
		return NULL;
	}
	if (!slash) {
		return current;
	}
	return rc_encode_descend_filtered(current, slash + 1);
}

/* Set the meta @p name to @p val on @p n, reusing an existing meta of the
 * same name. Returns 0 on success, -1 on failure. */
static int
rc_encode_set_meta(struct lyd_node *n, const char *name, const char *val)
{
	struct lyd_meta *meta = lyd_find_meta(n->meta, NULL, name);

	if (meta) {
		return lyd_change_meta(meta, val) ? -1 : 0;
	}
	return lyd_new_meta(NULL, n, NULL, name, val, 0, NULL) ? -1 : 0;
}

static int
rc_encode_insert_is_first_last(const char *insert)
{
	return (strcmp(insert, "first") == 0) ||
	       (strcmp(insert, "last") == 0);
}

static int
rc_encode_insert_is_before_after(const char *insert)
{
	return (strcmp(insert, "before") == 0) ||
	       (strcmp(insert, "after") == 0);
}

static const char *
rc_encode_anchor_meta_name(int kind)
{
	if (kind == RC_USERORD_DUP_INST) {
		return "yang:position";
	}
	if (kind == RC_USERORD_LIST) {
		return "yang:key";
	}
	return "yang:value";
}

static int
rc_encode_stage_insert_inner(struct lyd_node *n, const char *insert,
	const char *anchor)
{
	int kind = rc_encode_userord_kind(n);

	if (kind == RC_USERORD_NONE) {
		return -1;
	}
	if (rc_encode_insert_is_first_last(insert)) {
		return rc_encode_set_meta(n, "yang:insert", insert);
	}
	if (!rc_encode_insert_is_before_after(insert)) {
		return -1;
	}
	if (!anchor || !anchor[0]) {
		return -1;
	}
	if (rc_encode_set_meta(n, "yang:insert", insert) != 0) {
		return -1;
	}
	return rc_encode_set_meta(n, rc_encode_anchor_meta_name(kind), anchor);
}

int
rc_encode_stage_insert(void *node, const char *insert, const char *anchor)
{
	struct lyd_node *n = ( struct lyd_node * )node;

	if (!n || !n->schema || !insert) {
		return -1;
	}
	if (insert[0] == '\0') {
		return 0;
	}
	return rc_encode_stage_insert_inner(n, insert, anchor);
}

const void *
rc_encode_find_child_instance(const void *parent_tree,
	const char *last_segment)
{
	const struct lyd_node *parent = ( const struct lyd_node * )parent_tree;

	if (!parent || !last_segment || !last_segment[0]) {
		return NULL;
	}
	return rc_encode_descend_filtered(parent, last_segment);
}

const void *
rc_encode_find_top_instance(const void *tree, const char *last_segment)
{
	const struct lyd_node *tree_n = ( const struct lyd_node * )tree;
	const struct lyd_node *current = tree_n;
	char module[64], name[128], preds[2300];
	const char *seg_end;

	if (!tree_n || !last_segment || !last_segment[0]) {
		return NULL;
	}
	seg_end = last_segment + strlen(last_segment);
	if (rc_encode_split_segment_full(last_segment, seg_end, module,
		    sizeof(module), name, sizeof(name), preds,
		    sizeof(preds)) != 0) {
		return NULL;
	}
	do {
		if (rc_encode_schema_matches(current, module, name) &&
		        (rc_encode_pred_match(current, preds) == 1)) {
			return current;
		}
		current = current->next;
	} while (current && (current != tree_n));
	return NULL;
}

static const struct lyd_node *
rc_encode_probe_target(const struct lyd_node *parent,
	const char *last_segment)
{
	const struct lyd_node *target;

	target = rc_encode_find_child_instance(parent, last_segment);
	if (!target) {
		target = rc_encode_find_top_instance(parent, last_segment);
	}
	return target;
}

static int
rc_encode_probe_first(int *first_out, char *anchor_out)
{
	if (first_out) {
		*first_out = 1;
	}
	anchor_out[0] = '\0';
	return 0;
}

/* Walk from the first sibling of @p target to @p target, remembering the
 * last same-schema sibling (the predecessor). Returns the predecessor,
 * NULL if @p target is the first instance, or NULL with *unreachable set
 * if @p target cannot be reached in the chain. */
static const struct lyd_node *
rc_encode_probe_pred(const struct lyd_node *target, int *unreachable)
{
	const struct lyd_node *start, *sib, *pred = NULL;

	start = lyd_first_sibling(target);
	if (!start) {
		*unreachable = 1;
		return NULL;
	}
	*unreachable = 0;
	for (sib = start; sib && sib != target; sib = sib->next) {
		if (sib->schema == target->schema) {
			pred = sib;
		}
	}
	if (!sib) {
		/* chain exhausted without hitting target */
		*unreachable = 1;
		return NULL;
	}
	return pred;
}

int
rc_encode_probe_predecessor(const void *parent_tree,
	const char *last_segment, char *anchor_out, size_t cap,
	int *first_out)
{
	const struct lyd_node *parent = ( const struct lyd_node * )parent_tree;
	const struct lyd_node *target, *pred;
	int unreachable = 0;

	if (!parent || !last_segment || !anchor_out || (cap == 0)) {
		return -1;
	}
	target = rc_encode_probe_target(parent, last_segment);
	if (!target || !target->schema) {
		return -1;
	}
	pred = rc_encode_probe_pred(target, &unreachable);
	if (unreachable) {
		return -1;
	}
	if (!pred) {
		return rc_encode_probe_first(first_out, anchor_out);
	}
	if (first_out) {
		*first_out = 0;
	}
	return rc_encode_userord_anchor(pred, anchor_out, cap);
}

int
rc_encode_is_nested(const void *node)
{
	const struct lyd_node *n = ( const struct lyd_node * )node;

	if (!n || !n->schema) {
		return 0;
	}
	return lysc_data_parent(n->schema) ? 1 : 0;
}

int
rc_encode_re_root(const void *ctx, const char *parent_xpath, void *body_root,
	void **tree_out)
{
	struct lyd_node *body = ( struct lyd_node * )body_root;
	struct lyd_node *new_parent = NULL;
	struct lyd_node *parent_node = NULL;

	if (!body || !parent_xpath || !tree_out) {
		return -1;
	}
	*tree_out = NULL;
	if (!rc_encode_is_nested(body)) {
		*tree_out = body;
		return 0;
	}
	if (lyd_new_path2(NULL, ( const struct ly_ctx * )ctx, parent_xpath,
		    NULL,
		    0, 0, 0, &new_parent, &parent_node)) {
		return -1;
	}
	if (!new_parent || !parent_node) {
		return -1;
	}
	if (lyd_insert_child(parent_node, body)) {
		/* free the freshly built parent chain */
		if (new_parent) {
			lyd_free_siblings(new_parent);
		}
		return -1;
	}
	*tree_out = new_parent;
	return 0;
}
