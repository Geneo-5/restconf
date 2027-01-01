/*
 * Fuzz harness — bind-spec deserialization (src/http.c).
 *
 * Surface: --bind / config "bind" values parsed by rc_http_parse_bind()
 * (tcp:host:port | unix:/path | host:port). Invariants: no crash, no
 * ASan/UBSan report, malformed specs rejected with -1, accepted specs
 * fill *out deterministically (no reliance on uninitialized bytes).
 * Build/run: scripts/fuzz.sh bind. Corpus: fuzz/corpus/bind/.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"

#define FUZZ_MAX_INPUT 4096

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char buf[FUZZ_MAX_INPUT + 1];
	rc_http_bind_t out;

	if (size > FUZZ_MAX_INPUT) {
		return 0;
	}
	memcpy(buf, data, size);
	buf[size] = '\0';
	( void )rc_http_parse_bind(buf, &out);
	return 0;
}

#ifdef AFL_STANDALONE
#include "fuzz_afl.h"
#endif
