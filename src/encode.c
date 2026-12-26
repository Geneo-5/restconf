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
		*sels_io = realloc(*sels_io, new_cap * sizeof(**sels_io));
		if (!*sels_io) {
			return -1;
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
