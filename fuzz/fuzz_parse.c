/*
 * Fuzz harness — edit-config / RPC body deserialization (src/encode.c).
 *
 * Surface: JSON and XML data bodies parsed by rc_encode_parse()
 * (lyd_parse_data_mem_len, LYD_PARSE_STRICT|LYD_PARSE_ONLY) against a
 * real libyang context, plus the tree probes applied to a successful
 * parse (rc_encode_root_is_operation, rc_encode_root_is_leaf_list).
 * This is the one path shared by edit-config bodies and RPC bodies:
 * both arrive as yang-data trees. Invariants: no crash, no
 * ASan/UBSan report, parse failures return -1 with *tree_out NULL,
 * successful parses free cleanly via rc_encode_tree_free.
 * The first input byte selects JSON (even) or XML (odd). Build/run:
 * scripts/fuzz.sh parse. Corpus: fuzz/corpus/parse/.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <libyang/libyang.h>

#include "encode.h"

#define FUZZ_MAX_INPUT 65536

static struct ly_ctx *fuzz_ctx;

static struct ly_ctx *
fuzz_get_ctx(void)
{
	if (!fuzz_ctx) {
		if (ly_ctx_new(FUZZ_YANG_SEARCH, 0, &fuzz_ctx) != LY_SUCCESS) {
			return NULL;
		}
		if ((ly_ctx_compile(fuzz_ctx) != LY_SUCCESS) ||
		        !ly_ctx_load_module(fuzz_ctx, "ietf-netconf-acm", NULL,
			NULL) ||
		        !ly_ctx_load_module(fuzz_ctx, "ietf-yang-library", NULL,
			NULL) ||
		        !ly_ctx_load_module(fuzz_ctx, "ietf-restconf", NULL,
			NULL)) {
			ly_ctx_destroy(fuzz_ctx);
			fuzz_ctx = NULL;
			return NULL;
		}
	}
	return fuzz_ctx;
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	struct ly_ctx *ctx;
	char *body;
	void *tree = NULL;
	rc_encode_format_t fmt;

	if (size == 0) {
		return 0;
	}
	ctx = fuzz_get_ctx();
	if (!ctx) {
		return 0;
	}
	if ((size - 1) > FUZZ_MAX_INPUT) {
		return 0;
	}
	body = malloc(size);
	if (!body) {
		return 0;
	}
	memcpy(body, data + 1, size - 1);
	body[size - 1] = '\0';
	fmt = (data[0] & 1) ? RC_ENCODE_XML : RC_ENCODE_JSON;
	if (rc_encode_parse(ctx, body, size - 1, fmt, &tree) == 0) {
		( void )rc_encode_root_is_operation(tree);
		( void )rc_encode_root_is_leaf_list(tree);
		rc_encode_tree_free(tree);
	}
	free(body);
	return 0;
}

#ifdef AFL_STANDALONE
#include "fuzz_afl.h"
#endif
