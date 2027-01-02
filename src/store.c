/*
 * store — sysrepo backend boundary. See store.h for the contract.
 */

#define _POSIX_C_SOURCE 200809L

#include <libyang/libyang.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sysrepo.h>

#include "encode.h"
#include "store.h"

struct rc_store {
	sr_conn_ctx_t *conn;
	rc_store_session_t *caps_session; /* retained operational session
	                                     backing pushed capabilities */
};

struct rc_store_session {
	sr_session_ctx_t *session;
};

struct rc_store_data {
	sr_data_t *data;
};

int
rc_store_connect(rc_store_t **out)
{
	rc_store_t *store;
	sr_conn_ctx_t *conn = NULL;
	int ret;

	if (!out) {
		return -1;
	}
	ret = sr_connect(0, &conn);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	store = calloc(1, sizeof(*store));
	if (!store) {
		sr_disconnect(conn);
		return -1;
	}
	store->conn = conn;
	*out = store;
	return 0;
}

void
rc_store_disconnect(rc_store_t *store)
{
	if (!store) {
		return;
	}
	/* stopping the retained capabilities session frees the pushed
	    operational
	 * data — do it before disconnect, while the connection is still usable
	 */
	rc_store_session_stop(store->caps_session);
	sr_disconnect(store->conn);
	free(store);
}

int
rc_store_session_start(rc_store_t *store, rc_store_ds_t datastore,
	rc_store_session_t **out)
{
	rc_store_session_t *session;
	sr_session_ctx_t *raw = NULL;
	int ret;

	if (!store || !out) {
		return -1;
	}
	ret = sr_session_start(store->conn, ( sr_datastore_t )datastore, &raw);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	session = calloc(1, sizeof(*session));
	if (!session) {
		sr_session_stop(raw);
		return -1;
	}
	session->session = raw;
	*out = session;
	return 0;
}

const void *
rc_store_session_raw(rc_store_session_t *session)
{
	if (!session) {
		return NULL;
	}
	return session->session;
}

void
rc_store_session_stop(rc_store_session_t *session)
{
	if (!session) {
		return;
	}
	sr_session_stop(session->session);
	free(session);
}

int
rc_store_session_set_orig(rc_store_session_t *session, const char *identity,
	uint32_t nc_id)
{
	sr_session_ctx_t *raw;
	int ret;

	if (!session || !identity) {
		return -1;
	}
	raw = session->session;
	ret = sr_session_set_orig_name(raw, "netopeer2");
	if (ret != SR_ERR_OK) {
		return ret;
	}
	ret = sr_session_push_orig_data(raw, sizeof nc_id, &nc_id);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	return sr_session_push_orig_data(raw,
		    ( uint32_t )(strlen(identity) + 1),
		    identity);
}

int
rc_store_get_data(rc_store_session_t *session, const char *xpath,
	uint32_t max_depth,
	uint32_t oper_flags, rc_store_data_t **out)
{
	sr_data_t *data = NULL;
	rc_store_data_t *handle;
	int ret;

	if (!session || !out) {
		return -1;
	}
	ret = sr_get_data(session->session, xpath, max_depth, 0, oper_flags,
		    &data);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	if (!data) {
		*out = NULL;
		return 0;
	}
	handle = calloc(1, sizeof(*handle));
	if (!handle) {
		sr_release_data(data);
		return -1;
	}
	handle->data = data;
	*out = handle;
	return 0;
}

int
rc_store_delete_item(rc_store_session_t *session, const char *path,
	uint32_t opts)
{
	if (!session || !path) {
		return -1;
	}
	return sr_delete_item(session->session, path, opts);
}

int
rc_store_rpc(rc_store_session_t *session, const void *input,
	rc_store_data_t **out)
{
	sr_data_t *data = NULL;
	rc_store_data_t *handle;
	int ret;

	if (!session || !out) {
		return -1;
	}
	ret = sr_rpc_send_tree(session->session, ( struct lyd_node * )input, 0,
		    &data);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	if (!data) {
		*out = NULL;
		return 0;
	}
	handle = calloc(1, sizeof(*handle));
	if (!handle) {
		sr_release_data(data);
		return -1;
	}
	handle->data = data;
	*out = handle;
	return 0;
}

int
rc_store_edit_batch(rc_store_session_t *session, const void *edit,
	const char *default_operation)
{
	if (!session || !edit) {
		return -1;
	}
	return sr_edit_batch(session->session, ( const struct lyd_node * )edit,
		    default_operation);
}

int
rc_store_apply_changes(rc_store_session_t *session, uint32_t timeout_ms)
{
	if (!session) {
		return -1;
	}
	return sr_apply_changes(session->session, timeout_ms);
}

int
rc_store_discard_changes(rc_store_session_t *session)
{
	if (!session) {
		return -1;
	}
	return sr_discard_changes(session->session);
}

int
rc_store_push_oper(rc_store_t *store, const void *tree)
{
	rc_store_session_t *session = NULL;
	int ret;

	if (!store || !tree) {
		return -1;
	}
	/* a previous retained push session would be stopped — and stopping
	    frees
	 * the stored operational data — so replace it atomically */
	rc_store_session_stop(store->caps_session);
	store->caps_session = NULL;

	ret = rc_store_session_start(store, RC_DS_OPERATIONAL, &session);
	if (ret != 0) {
		/* ownership passes to the store — free on every path */
		rc_encode_tree_free(( void * )tree);
		return ret;
	}
	ret = rc_store_edit_batch(session, tree, "merge");
	/* sysrepo borrowed the tree — free it on every path. */
	rc_encode_tree_free(( void * )tree);
	if (ret != SR_ERR_OK) {
		rc_store_session_stop(session);
		return ret;
	}
	ret = rc_store_apply_changes(session, 0);
	if (ret != SR_ERR_OK) {
		rc_store_session_stop(session);
		return ret;
	}
	/* retained for the process lifetime — stopping the session would free
	    the
	 * pushed operational data (sysrepo frees push oper entries on stop) */
	store->caps_session = session;
	return 0;
}

const void *
rc_store_data_tree(rc_store_data_t *data)
{
	if (!data) {
		return NULL;
	}
	return data->data->tree;
}

void *
rc_store_data_tree_mut(rc_store_data_t *data)
{
	if (!data) {
		return NULL;
	}
	return data->data->tree;
}

void
rc_store_data_free(rc_store_data_t *data)
{
	if (!data) {
		return;
	}
	sr_release_data(data->data);
	free(data);
}

const void *
rc_store_acquire_context(rc_store_t *store)
{
	if (!store) {
		return NULL;
	}
	return sr_acquire_context(store->conn);
}

void
rc_store_release_context(rc_store_t *store)
{
	if (!store) {
		return;
	}
	sr_release_context(store->conn);
}

/* ---- URI → XPath conversion ----------------------------------------
 *
 * RFC 8040 §3.5.3 defines the RESTCONF URI path format (percent-encoded,
 * "module:identifier" or "identifier", list instances as
 * "name=key1,key2" in the key order, leaf-lists as "name=value"). sysrepo
 * expects a libyang XPath ("/module:container/list[key1='v1']/leaf",
 * leaf-lists as "name[.='v']"). This section owns the decoding, the ABNF
 * validation, the schema resolution and the predicate construction — the
 * router passes the RAW path and never sees libyang.
 */

/* Bounded percent-decoding — invalid sequences are rejected (-1). */
static int
rc_uri_hex(int c)
{
	if ((c >= '0') && (c <= '9')) {
		return c - '0';
	}
	if ((c >= 'A') && (c <= 'F')) {
		return c - 'A' + 10;
	}
	if ((c >= 'a') && (c <= 'f')) {
		return c - 'a' + 10;
	}
	return -1;
}

/* Decode one percent-escape at src[si]. On success fills *byte_out and
 * advances si by 3; returns 0. Returns -1 on a truncated or non-hex escape. */
static int
rc_uri_decode_escape(const char *src, size_t src_len, size_t si,
	unsigned char *byte_out)
{
	int hi;
	int lo;

	if (si + 2 >= src_len) {
		return -1;
	}
	hi = rc_uri_hex(( unsigned char )src[si + 1]);
	lo = rc_uri_hex(( unsigned char )src[si + 2]);
	if ((hi < 0) || (lo < 0)) {
		return -1;
	}
	*byte_out = ( unsigned char )((hi << 4) | lo);
	return 0;
}

static int
rc_uri_decode(const char *src, size_t src_len, char *out, size_t cap,
	size_t *out_len_out)
{
	size_t di = 0;
	size_t si = 0;

	if (!out || (cap == 0)) {
		return -1;
	}
	while (si < src_len) {
		if (src[si] == '%') {
			unsigned char byte;

			if (rc_uri_decode_escape(src, src_len, si,
				    &byte) != 0) {
				return -1;
			}
			if (di + 1 >= cap) {
				return -1;
			}
			out[di++] = ( char )byte;
			si += 3;
			continue;
		}
		if (di + 1 >= cap) {
			return -1;
		}
		out[di++] = src[si++];
	}
	out[di] = '\0';
	if (out_len_out) {
		*out_len_out = di;
	}
	return 0;
}

/* RFC 8040 §3.5.3 — identifier = (ALPHA / "_") *(ALPHA / DIGIT / "_" / "-" /
    "."),
 * and any identifier starting with "XML" (case-insensitive) is forbidden. */
static int
rc_uri_first_char_ok(char c)
{
	return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) ||
	       (c == '_');
}

static int
rc_uri_rest_char_ok(char c)
{
	return ((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) ||
	       ((c >= '0') && (c <= '9')) || (c == '_') || (c == '-') ||
	       (c == '.');
}

static int
rc_uri_valid_identifier(const char *s)
{
	size_t i;

	if (!s || (s[0] == '\0')) {
		return -1;
	}
	if (strncasecmp(s, "xml", 3) == 0) {
		return -1;
	}
	if (!rc_uri_first_char_ok(s[0])) {
		return -1;
	}
	for (i = 1; s[i]; i++) {
		if (!rc_uri_rest_char_ok(s[i])) {
			return -1;
		}
	}
	return 0;
}

/* libyang quoting — single quotes, unless the value contains a single quote
 * (then double quotes), unless it also contains a double quote (then
 *   impossible). */
static int
rc_uri_quote(const char *value, char *out, size_t cap)
{
	int single = 0;
	int double_ = 0;
	size_t i;
	int n;

	for (i = 0; value[i]; i++) {
		if (value[i] == '\'') {
			single = 1;
		}
		if (value[i] == '"') {
			double_ = 1;
		}
	}
	if (single && double_) {
		return -1;
	}
	if (single) {
		n = snprintf(out, cap, "\"%s\"", value);
	} else {
		n = snprintf(out, cap, "'%s'", value);
	}
	if ((n < 0) || (( size_t )n >= cap)) {
		return -1;
	}
	return 0;
}

/* Resolve a node — top-level non-prefixed walks implemented modules (break at
 * the first match, mirroring libyang's JSON moveto); nested inherits the
 * parent's module. A prefixed segment resolves by module name. */
static const struct lysc_node *
rc_uri_resolve(const struct ly_ctx *ctx, const struct lysc_node *parent,
	const char *module_name, const char *name)
{
	if (parent) {
		if (module_name) {
			return lys_find_child(ctx, parent, NULL, module_name,
				    ( uint32_t )strlen(module_name), name, 0,
				    0);
		}
		return lys_find_child(ctx, parent, parent->module, NULL, 0,
			    name, 0, 0);
	}
	if (module_name) {
		return lys_find_child(ctx, NULL, NULL, module_name,
			    ( uint32_t )strlen(module_name), name, 0, 0);
	}
	{
		uint32_t idx = 0;
		const struct lys_module *mod;
		const struct lysc_node *found = NULL;

		while ((mod = ly_ctx_get_module_iter(ctx, &idx)) != NULL) {
			if (!mod->implemented) {
				continue;
			}
			found = lys_find_child(ctx, NULL, mod, NULL, 0, name, 0,
				    0);
			if (found) {
				break;
			}
		}
		return found;
	}
}

/* Collect the key leaf names of a list in child order (mirrors sysrepo —
 * SR_CTX_SET_PRIV_PARSED is not set, so the parsed schema is unreachable). */
static int
rc_uri_list_keys(const struct lysc_node *list, const char **keys, int max)
{
	const struct lysc_node *child;
	int count = 0;

	if (!list) {
		return -1;
	}
	for (child = lysc_node_child(list); child && (count < max);
	        child = child->next) {
		if (child->flags & LYS_KEY) {
			keys[count++] = child->name;
		}
	}
	return count;
}

/* Write one predicate for a decoded value — list: [key='value'], leaf-list:
 * [.='value']. Returns 0 on success, -1 on any failure. */
static int
rc_uri_emit_predicate(const char *key, const char *decoded, char *out,
	size_t cap, size_t *out_len_io)
{
	char quoted[1024 + 2];
	size_t cur = *out_len_io;
	size_t need;

	if (rc_uri_quote(decoded, quoted, sizeof(quoted)) != 0) {
		return -1;
	}
	if (key) {
		need = 1 + strlen(key) + 1 + strlen(quoted) + 1;
	} else {
		need = 1 + 1 + 1 + strlen(quoted) + 1;
	}
	if (cur + need + 1 > cap) {
		return -1;
	}
	out[cur++] = '[';
	if (key) {
		memcpy(out + cur, key, strlen(key));
		/* Keep the accumulator a valid C string at every step. */
		out[cur + strlen(key)] = '\0';
		cur += strlen(key);
		out[cur++] = '=';
	} else {
		out[cur++] = '.';
		out[cur++] = '=';
	}
	memcpy(out + cur, quoted, strlen(quoted));
	out[cur + strlen(quoted)] = '\0';
	cur += strlen(quoted);
	out[cur++] = ']';
	*out_len_io = cur;
	return 0;
}

/* Decode and control-byte-check one instance value. The decoded length is
 * trusted over NUL termination — a %00 in the input must be seen, not
 * truncate the scan. */
static int
rc_uri_decode_value(const char *raw, size_t len, char *decoded, size_t cap)
{
	size_t i;
	size_t decoded_len = 0;

	if (rc_uri_decode(raw, len, decoded, cap, &decoded_len) != 0) {
		return -1;
	}
	for (i = 0; i < decoded_len; i++) {
		if (( unsigned char )decoded[i] < 0x20) {
			return -1; /* control bytes in a value — reject */
		}
	}
	return 0;
}

/* Validate the node for instance emission — list (collect key names) or
 * leaf-list. Fills *key_count_out and *is_list_out. Returns 0 on success. */
static int
rc_uri_instance_setup(const struct lysc_node *node, const char **keys,
	int max, int *key_count_out, int *is_list_out)
{
	int is_list = (node->nodetype == LYS_LIST);

	if (is_list) {
		int n = rc_uri_list_keys(node, keys, max);

		if ((n < 0) || (n == 0)) {
			return -1; /* keyless list — a single instance cannot be
			              accessed */
		}
		*key_count_out = n;
	} else if (node->nodetype != LYS_LEAFLIST) {
		return -1; /* instance on a non-list/leaf-list node */
	} else {
		*key_count_out = 0;
	}
	*is_list_out = is_list;
	return 0;
}

/* Emit one decoded value — list: predicate on keys[*ki]; leaf-list: dot-equals.
 * Advances *ki. Returns 0 on success, -1 on any failure. */
static int
rc_uri_emit_one_value(int is_list, const char **keys, int key_count, int *ki,
	const char *decoded, char *out, size_t cap, size_t *out_len_io)
{
	if (is_list) {
		if (*ki >= key_count) {
			return -1; /* more values than keys — partial not
			              supported */
		}
		if (rc_uri_emit_predicate(keys[*ki], decoded, out, cap,
			    out_len_io) != 0) {
			return -1;
		}
	} else {
		if (*ki != 0) {
			return -1; /* leaf-list — exactly one value */
		}
		if (rc_uri_emit_predicate(NULL, decoded, out, cap,
			    out_len_io) != 0) {
			return -1;
		}
	}
	(*ki)++;
	return 0;
}

/* Process one comma-separated value — decode, emit, advance *pos_io past it.
 * Fills *comma_out (NULL at the last value). Returns 0 on success, -1 on
 * any failure. */
static int
rc_uri_emit_one_iteration(const char *inst_raw, size_t inst_raw_len,
	size_t *pos_io, int is_list, const char **keys, int key_count, int *ki,
	char *out, size_t cap, size_t *out_len_io, const char **comma_out)
{
	size_t pos = *pos_io;
	const char *comma;
	size_t val_len;
	char decoded[1024];

	comma = (pos < inst_raw_len) ? memchr(inst_raw + pos, ',',
		    inst_raw_len - pos) : NULL;
	val_len = comma ? ( size_t )(comma - (inst_raw + pos)) : inst_raw_len -
	        pos;
	if (rc_uri_decode_value(inst_raw + pos, val_len, decoded,
		    sizeof(decoded)) != 0) {
		return -1;
	}
	if (rc_uri_emit_one_value(is_list, keys, key_count, ki, decoded, out,
		    cap,
		    out_len_io) != 0) {
		return -1;
	}
	*comma_out = comma;
	if (comma) {
		*pos_io = pos + val_len + 1;
	}
	return 0;
}

/* Emit the instance predicate(s) for a list or leaf-list segment. Splits the
 * RAW instance on ',' (a raw comma — %2C does not match), decodes each value,
 * rejects control bytes, and writes one predicate per key. Returns 0 on
 * success, -1 on any failure. */
static int
rc_uri_emit_instance(const struct lysc_node *node, const char *inst_raw,
	size_t inst_raw_len, char *out, size_t cap, size_t *out_len_io)
{
	size_t pos = 0;
	const char *keys[8];
	int key_count = 0;
	int is_list = 0;
	int ki = 0;

	if (rc_uri_instance_setup(node, keys, 8, &key_count, &is_list) != 0) {
		return -1;
	}
	for ( ;; ) {
		const char *comma;

		if (rc_uri_emit_one_iteration(inst_raw, inst_raw_len, &pos,
			    is_list,
			    keys, key_count, &ki, out, cap, out_len_io,
			    &comma) != 0) {
			return -1;
		}
		if (!comma) {
			break;
		}
	}
	if (is_list && (ki != key_count)) {
		return -1; /* fewer values than keys — partial not supported */
	}
	if (!is_list && (ki != 1)) {
		return -1;
	}
	return 0;
}

/* Extract and decode the identifier part — fills module (possibly "") and
 * node. Returns 0 on success, -1 on any failure. */
static int
rc_uri_parse_ident(const char *ident_raw, size_t ident_raw_len, char *module,
	size_t module_cap, char *node, size_t node_cap)
{
	const char *colon;
	size_t m_len;
	size_t n_len;

	colon = strchr(ident_raw, ':');
	if (!colon) {
		if (rc_uri_decode(ident_raw, ident_raw_len, node,
			    node_cap, NULL) != 0) {
			return -1;
		}
		module[0] = '\0';
		return 0;
	}
	m_len = ( size_t )(colon - ident_raw);
	n_len = ident_raw_len - m_len - 1;
	if ((m_len == 0) || (m_len >= module_cap) || (n_len == 0) ||
	        (n_len >= node_cap)) {
		return -1;
	}
	if (rc_uri_decode(ident_raw, m_len, module, module_cap, NULL) != 0) {
		return -1;
	}
	if (rc_uri_decode(colon + 1, n_len, node, node_cap, NULL) != 0) {
		return -1;
	}
	if (rc_uri_valid_identifier(module) != 0) {
		return -1;
	}
	return 0;
}

/* Write "/[module:]name" — advances *cur_io. Returns 0 on success, -1 on
 * capacity overflow. */
static int
rc_uri_write_name(const char *module, const char *node, char *out,
	size_t cap, size_t *cur_io)
{
	size_t cur = *cur_io;
	size_t need = 1 + (module[0] ? strlen(module) + 1 : 0) + strlen(node);

	if (cur + need + 1 > cap) {
		return -1;
	}
	out[cur++] = '/';
	if (module[0]) {
		memcpy(out + cur, module, strlen(module));
		/* Keep the accumulator a valid C string at every step. */
		out[cur + strlen(module)] = '\0';
		cur += strlen(module);
		out[cur++] = ':';
	}
	memcpy(out + cur, node, strlen(node));
	out[cur + strlen(node)] = '\0';
	cur += strlen(node);
	*cur_io = cur;
	return 0;
}

/* Split a segment at the first raw '=' — fills ident_raw (NUL-terminated)
 * and the instance pointer and length (NULL and 0 when there is no '=').
 * Returns 0 on success, -1 on any failure. */
static int
rc_uri_split_segment(const char *seg, size_t seg_len, char *ident_raw,
	size_t ident_cap, const char **inst_raw_out, size_t *inst_raw_len_out)
{
	const char *eq;
	size_t ident_raw_len;

	eq = memchr(seg, '=', seg_len);
	ident_raw_len = eq ? ( size_t )(eq - seg) : seg_len;
	if ((ident_raw_len == 0) || (ident_raw_len >= ident_cap)) {
		return -1;
	}
	memcpy(ident_raw, seg, ident_raw_len);
	ident_raw[ident_raw_len] = '\0';
	if (eq) {
		*inst_raw_out = eq + 1;
		*inst_raw_len_out = seg_len - ident_raw_len - 1;
	} else {
		*inst_raw_out = NULL;
		*inst_raw_len_out = 0;
	}
	return 0;
}

/* Emit one path segment — decode, validate, resolve, write "/[module:]name"
 * and the instance predicate(s). Updates *out_len_io and *node_out (the
 * resolved schema node — the parent of the next segment). Returns 0 on
 * success, -1 on any failure. */
static int
rc_uri_emit_segment(const struct ly_ctx *ctx, const struct lysc_node *parent,
	const char *seg, size_t seg_len, char *out, size_t cap,
	size_t *out_len_io, const struct lysc_node **node_out)
{
	const char *inst_raw;
	size_t inst_raw_len;
	char ident_raw[256];
	char module[128];
	char node[128];
	const struct lysc_node *node_schema;

	if (rc_uri_split_segment(seg, seg_len, ident_raw, sizeof(ident_raw),
		    &inst_raw, &inst_raw_len) != 0) {
		return -1;
	}
	if (rc_uri_parse_ident(ident_raw, strlen(ident_raw), module,
		    sizeof(module), node, sizeof(node)) != 0) {
		return -1;
	}
	if (rc_uri_valid_identifier(node) != 0) {
		return -1;
	}
	node_schema = rc_uri_resolve(ctx, parent, (module[0] ? module : NULL),
		    node);
	if (!node_schema) {
		return -1;
	}
	if (rc_uri_write_name(module, node, out, cap, out_len_io) != 0) {
		return -1;
	}
	if (inst_raw) {
		if (rc_uri_emit_instance(node_schema, inst_raw, inst_raw_len,
			    out,
			    cap, out_len_io) != 0) {
			return -1;
		}
	}
	*node_out = node_schema;
	return 0;
}

/* Fill "/" when nothing was emitted — returns 0 on success, -1 on capacity. */
static int
rc_uri_fill_root(char *out, size_t cap, size_t *out_len_io)
{
	if (cap < 2) {
		return -1;
	}
	out[0] = '/';
	out[1] = '\0';
	*out_len_io = 1;
	return 0;
}

/* Advance to the next non-empty segment — fills the segment pointer and length
    and
 * advances *pos_io. Returns 0 on success, -1 when nothing remains. */
static int
rc_uri_next_segment(const char *uri_path, size_t uri_len, size_t *pos_io,
	const char **seg_out, size_t *seg_len_out)
{
	size_t pos = *pos_io;
	size_t seg_start;

	while ((pos < uri_len) && (uri_path[pos] == '/')) {
		pos++;
	}
	if (pos >= uri_len) {
		return -1;
	}
	seg_start = pos;
	while ((pos < uri_len) && (uri_path[pos] != '/')) {
		pos++;
	}
	*seg_out = uri_path + seg_start;
	*seg_len_out = pos - seg_start;
	*pos_io = pos;
	return 0;
}

/* Walk the raw path segment by segment — emit each into @p out. Returns 0 on
 * success, -1 on any failure. @p parent is left pointing at the last resolved
 * schema node (NULL when nothing was emitted). */
static int
rc_uri_walk_segments(const struct ly_ctx *ctx, const char *uri_path,
	size_t uri_len, char *out, size_t cap, size_t *out_len_io,
	const struct lysc_node **parent_out)
{
	const struct lysc_node *parent = NULL;
	size_t pos = 0;
	size_t out_len = 0;

	for ( ;; ) {
		const char *seg;
		size_t seg_len;

		if (rc_uri_next_segment(uri_path, uri_len, &pos, &seg,
			    &seg_len) != 0) {
			break;
		}
		if (rc_uri_emit_segment(ctx, parent, seg, seg_len, out, cap,
			    &out_len,
			    &parent) != 0) {
			return -1;
		}
	}
	if (out_len == 0) {
		if (rc_uri_fill_root(out, cap, &out_len) != 0) {
			return -1;
		}
	}
	*parent_out = parent;
	*out_len_io = out_len;
	return 0;
}

int
rc_store_uri_point(const char *raw, char *out, size_t cap)
{
	size_t len;
	size_t out_len = 0;

	if (!raw || !out || (cap == 0)) {
		return -1;
	}
	len = strlen(raw);
	if ((len == 0) || (len >= 2048)) {
		return -1;
	}
	if (rc_uri_decode(raw, len, out, cap, &out_len) != 0) {
		return -1;
	}
	if ((out_len < 2) || (out[0] != '/')) {
		return -1;
	}
	return 0;
}

int
rc_store_uri_to_xpath(rc_store_t *store, const char *uri_path, char *out,
	size_t cap)
{
	const struct ly_ctx *ctx;
	const struct lysc_node *parent;
	size_t out_len;
	int ret = -1;

	if (!store || !uri_path || !out || (cap == 0)) {
		return -1;
	}
	ctx = rc_store_acquire_context(store);
	if (!ctx) {
		return -1;
	}
	if (rc_uri_walk_segments(ctx, uri_path, strlen(uri_path), out, cap,
		    &out_len, &parent) == 0) {
		out[out_len] = '\0';
		ret = 0;
	}
	rc_store_release_context(store);
	return ret;
}

int
rc_store_xpath_is_operation(rc_store_t *store, const char *yang_path)
{
	const struct ly_ctx *ctx;
	const struct lysc_node *node;
	int ret = -1;

	if (!store || !yang_path || (yang_path[0] != '/')) {
		return -1;
	}
	ctx = rc_store_acquire_context(store);
	if (!ctx) {
		return -1;
	}
	node = lys_find_path(ctx, NULL, yang_path, 0);
	ret = node ? ((node->nodetype & (LYS_RPC | LYS_ACTION)) != 0) : 0;
	rc_store_release_context(store);
	return ret;
}

/* ------------------------------------------------------------------ */
/* RUNNING module-change subscription (one sysrepo worker thread)      */
/* ------------------------------------------------------------------ */

/* Lock-free SPSC ring between the sysrepo worker thread (producer,
 * sysrepo's single listen thread for the whole subscription structure)
 * and the main loop (consumer). The worker only enqueues; it never
 * touches router state, so no mutex is needed and the writer is never
 * blocked by us. When full, events are dropped and counted — ETag
 * freshness degrades, correctness never depends on the ring. */
#define RC_STORE_CHANGE_RING_CAP 256
#define RC_STORE_CHANGE_RING_MASK (RC_STORE_CHANGE_RING_CAP - 1)

struct rc_store_sub {
	sr_session_ctx_t *session; /* retained RUNNING session */
	sr_subscription_ctx_t *subscription;
	rc_store_change_cb cb;
	void *priv;
	_Atomic uint64_t head; /* consumer index (main loop only) */
	_Atomic uint64_t tail; /* producer index (worker thread only) */
	void *slots[RC_STORE_CHANGE_RING_CAP];
	_Atomic uint64_t dropped;
};

/* Producer: publish one DONE event. Never blocks, never fails. */
static void
rc_store_change_ring_push(rc_store_sub_t *sub)
{
	uint64_t tail = atomic_load_explicit(&sub->tail,
		    memory_order_relaxed);
	uint64_t head = atomic_load_explicit(&sub->head,
		    memory_order_acquire);

	if ((tail - head) >= RC_STORE_CHANGE_RING_CAP) {
		atomic_fetch_add_explicit(&sub->dropped, 1,
			memory_order_relaxed);
		return;
	}
	sub->slots[tail & RC_STORE_CHANGE_RING_MASK] = sub->priv;
	atomic_store_explicit(&sub->tail, tail + 1, memory_order_release);
}

/* Consumer: drain every queued event and invoke the callback in the
 * main loop. The release store on head publishes the freed slot to the
 * producer's next acquire load. */
static void
rc_store_change_ring_drain(rc_store_sub_t *sub)
{
	while (1) {
		uint64_t head = atomic_load_explicit(&sub->head,
			    memory_order_relaxed);
		uint64_t tail = atomic_load_explicit(&sub->tail,
			    memory_order_acquire);
		void *priv;

		if (head == tail) {
			return;
		}
		priv = sub->slots[head & RC_STORE_CHANGE_RING_MASK];
		atomic_store_explicit(&sub->head, head + 1,
			memory_order_release);
		if (sub->cb) {
			sub->cb(priv);
		}
	}
}

static int
rc_store_change_done_cb(sr_session_ctx_t *session, uint32_t sub_id,
	const char *module_name, const char *xpath, sr_event_t event,
	uint32_t operation_id, void *private_data)
{
	rc_store_sub_t *sub = private_data;

	( void )session;
	( void )sub_id;
	( void )module_name;
	( void )xpath;
	( void )operation_id;
	if ((event == SR_EV_DONE) && sub) {
		rc_store_change_ring_push(sub);
	}
	return SR_ERR_OK;
}

static int
rc_store_subscribe_one_module(rc_store_sub_t *sub, const char *module_name)
{
	/* Threaded on purpose: a NO_THREAD DONE_ONLY subscription would
	 * make every sr_apply_changes() wait out the 5 s callback timeout
	 * (SR_CHANGE_CB_TIMEOUT), since the only loop able to drain it is
	 * blocked inside the apply itself. Every module shares one
	 * subscription structure, so sysrepo starts exactly one worker
	 * thread for all of them. */
	return sr_module_change_subscribe(sub->session, module_name, NULL,
		    rc_store_change_done_cb, sub, 0,
		    SR_SUBSCR_PASSIVE | SR_SUBSCR_DONE_ONLY,
		    &sub->subscription);
}

static rc_store_sub_t *
rc_store_sub_alloc(sr_session_ctx_t *raw, rc_store_change_cb cb, void *priv)
{
	rc_store_sub_t *sub = calloc(1, sizeof(*sub));

	if (!sub) {
		return NULL;
	}
	sub->session = raw;
	sub->cb = cb;
	sub->priv = priv;
	return sub;
}

static int
rc_store_subscribe_all_modules(rc_store_t *store, rc_store_sub_t *sub)
{
	const struct ly_ctx *ctx;
	struct lys_module *mod;
	uint32_t idx = 0;
	int subscribed = 0;

	ctx = rc_store_acquire_context(store);
	if (!ctx) {
		return 0;
	}
	while ((mod = ly_ctx_get_module_iter(ctx, &idx)) != NULL) {
		if (mod->implemented &&
		        (rc_store_subscribe_one_module(sub, mod->name) ==
		        SR_ERR_OK)) {
			subscribed++;
		}
	}
	rc_store_release_context(store);
	return subscribed;
}

int
rc_store_subscribe_running_changes(rc_store_t *store, rc_store_change_cb cb,
	void *priv, rc_store_sub_t **out)
{
	rc_store_sub_t *sub;
	sr_session_ctx_t *raw = NULL;
	int ret;

	if (!store || !cb || !out) {
		return -1;
	}
	ret = sr_session_start(store->conn, SR_DS_RUNNING, &raw);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	sub = rc_store_sub_alloc(raw, cb, priv);
	if (!sub) {
		sr_session_stop(raw);
		return -1;
	}
	if (rc_store_subscribe_all_modules(store, sub) == 0) {
		sr_session_stop(raw);
		free(sub);
		return SR_ERR_INTERNAL;
	}
	*out = sub;
	return 0;
}

int
rc_store_process_change_events(rc_store_sub_t *sub)
{
	if (!sub) {
		return -1;
	}
	rc_store_change_ring_drain(sub);
	return 0;
}

uint64_t
rc_store_change_dropped(const rc_store_sub_t *sub)
{
	if (!sub) {
		return 0;
	}
	return atomic_load_explicit(( _Atomic uint64_t * )&sub->dropped,
		    memory_order_relaxed);
}

void
rc_store_sub_free(rc_store_sub_t *sub)
{
	if (!sub) {
		return;
	}
	/* sr_unsubscribe() joins the worker thread: after this point no
	 * producer can enqueue into the ring. */
	if (sub->subscription) {
		sr_unsubscribe(sub->subscription);
	}
	if (sub->session) {
		sr_session_stop(sub->session);
	}
	free(sub);
}

/* ------------------------------------------------------------------ */
/* Notification subscription (no thread)                               */
/* ------------------------------------------------------------------ */

struct rc_store_notif_sub {
	sr_session_ctx_t *session; /* retained session */
	sr_subscription_ctx_t *subscription;
	rc_store_notif_cb cb;
	void *priv;
};

static void
rc_store_notif_tree_cb(sr_session_ctx_t *session, uint32_t sub_id,
	const sr_ev_notif_type_t notif_type, const struct lyd_node *notif,
	struct timespec *timestamp, void *private_data)
{
	rc_store_notif_sub_t *sub = private_data;
	struct lyd_node *dup = NULL;

	( void )session;
	( void )sub_id;
	if ((notif_type != SR_EV_NOTIF_REALTIME) || !notif || !sub ||
	        !sub->cb) {
		return;
	}
	/* the callback tree is owned by sysrepo and valid only here:
	 * duplicate it so the consumer can encode it later (main loop) */
	if (lyd_dup_single(notif, NULL, 0, &dup) != LY_SUCCESS) {
		return;
	}
	sub->cb(sub->priv, dup, timestamp);
}

static int
rc_store_subscribe_one_notif_module(rc_store_notif_sub_t *sub,
	const char *module_name)
{
	return sr_notif_subscribe_tree(sub->session, module_name, NULL, NULL,
		    NULL, rc_store_notif_tree_cb, sub, SR_SUBSCR_NO_THREAD,
		    &sub->subscription);
}

static int
rc_store_node_has_notif(const struct lysc_node *node)
{
	for ( ; node; node = node->next) {
		if (node->flags & LYS_NOTIF) {
			return 1;
		}
		if (rc_store_node_has_notif(lysc_node_child(node))) {
			return 1;
		}
	}
	return 0;
}

static int
rc_store_subscribe_notif_modules(rc_store_t *store,
	rc_store_notif_sub_t *sub)
{
	const struct ly_ctx *ctx;
	struct lys_module *mod;
	uint32_t idx = 0;
	int subscribed = 0;

	ctx = rc_store_acquire_context(store);
	if (!ctx) {
		return 0;
	}
	while ((mod = ly_ctx_get_module_iter(ctx, &idx)) != NULL) {
		if (mod->implemented && mod->compiled &&
		        ((mod->compiled->notifs != NULL) ||
		        rc_store_node_has_notif(mod->compiled->data)) &&
		        (rc_store_subscribe_one_notif_module(sub,
				    mod->name) == SR_ERR_OK)) {
			subscribed++;
		}
	}
	rc_store_release_context(store);
	return subscribed;
}

int
rc_store_subscribe_notifications(rc_store_t *store, rc_store_notif_cb cb,
	void *priv, rc_store_notif_sub_t **out)
{
	rc_store_notif_sub_t *sub;
	sr_session_ctx_t *raw = NULL;
	int ret;

	if (!store || !cb || !out) {
		return -1;
	}
	ret = sr_session_start(store->conn, SR_DS_RUNNING, &raw);
	if (ret != SR_ERR_OK) {
		return ret;
	}
	sub = calloc(1, sizeof(*sub));
	if (!sub) {
		sr_session_stop(raw);
		return -1;
	}
	sub->session = raw;
	sub->cb = cb;
	sub->priv = priv;
	if (rc_store_subscribe_notif_modules(store, sub) == 0) {
		sr_session_stop(raw);
		free(sub);
		return SR_ERR_INTERNAL;
	}
	*out = sub;
	return 0;
}

int
rc_store_process_notif_events(rc_store_notif_sub_t *sub)
{
	struct timespec wake_up_in;

	if (!sub || !sub->subscription) {
		return -1;
	}
	return sr_subscription_process_events(sub->subscription, NULL,
		    &wake_up_in);
}

void
rc_store_notif_sub_free(rc_store_notif_sub_t *sub)
{
	if (!sub) {
		return;
	}
	if (sub->subscription) {
		sr_unsubscribe(sub->subscription);
	}
	if (sub->session) {
		sr_session_stop(sub->session);
	}
	free(sub);
}

int
rc_store_running_locked(rc_store_t *store)
{
	int is_locked = 0;

	if (!store) {
		return -1;
	}
	if (sr_get_lock(store->conn, SR_DS_RUNNING, NULL, &is_locked, NULL,
		    NULL) != SR_ERR_OK) {
		return -1;
	}
	return is_locked ? 1 : 0;
}
