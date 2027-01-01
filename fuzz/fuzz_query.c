/*
 * Fuzz harness — query strings, URI point and conditional headers
 * (src/router.c, src/store.c).
 *
 * Surface: API/mutation query parsing (rc_router_api_parse_query,
 * rc_router_parse_mutation_query, rc_router_edit_query_allowed),
 * percent-decoded §4.8.6 point (rc_store_uri_point), and If-Match /
 * If-None-Match matching (rc_router_etag_matches*). Invariants: no
 * crash, no ASan/UBSan report, malformed input rejected with -1 (or
 * 0 for the matchers), outputs bounded by the caps passed here.
 * The first input byte selects the entry point. Build/run:
 * scripts/fuzz.sh query. Corpus: fuzz/corpus/query/.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "router.h"
#include "store.h"

#define FUZZ_MAX_INPUT 4096

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char buf[FUZZ_MAX_INPUT + 1];
	char fields[256];
	char insert_out[64];
	char point_out[256];
	char decoded[256];
	int depth = 0;

	if (size == 0) {
		return 0;
	}
	if ((size - 1) > FUZZ_MAX_INPUT) {
		return 0;
	}
	memcpy(buf, data + 1, size - 1);
	buf[size - 1] = '\0';
	switch (data[0] % 6) {
	case 0:
		( void )rc_router_api_parse_query(buf, fields, sizeof(fields),
			&depth);
		break;
	case 1:
		( void )rc_router_parse_mutation_query(buf, insert_out,
			sizeof(insert_out), point_out, sizeof(point_out));
		break;
	case 2:
		( void )rc_router_edit_query_allowed("POST", buf, insert_out,
			sizeof(insert_out), point_out, sizeof(point_out));
		( void )rc_router_edit_query_allowed("PUT", buf, insert_out,
			sizeof(insert_out), point_out, sizeof(point_out));
		( void )rc_router_edit_query_allowed("PATCH", buf, insert_out,
			sizeof(insert_out), point_out, sizeof(point_out));
		( void )rc_router_edit_query_allowed("DELETE", buf, insert_out,
			sizeof(insert_out), point_out, sizeof(point_out));
		break;
	case 3:
		( void )rc_store_uri_point(buf, decoded, sizeof(decoded));
		break;
	case 4:
		( void )rc_router_etag_matches(buf, "\"running-42-j\"");
		( void )rc_router_etag_matches_strong(buf, "\"running-42-j\"");
		break;
	default:
		( void )rc_router_etag_matches("\"running-42-j\", *", buf);
		( void )rc_router_etag_matches_strong("\"running-42-j\", *",
			buf);
		break;
	}
	return 0;
}

#ifdef AFL_STANDALONE
#include "fuzz_afl.h"
#endif
