/*
 * Fuzz harness — Bearer/JWT deserialization (src/auth.c).
 *
 * Surface: "Authorization: Bearer <token>" values parsed and verified
 * by rc_auth_validate() against the test-only file keyring
 * (RESTCONF_JWT_KEYRING=0, RESTCONF_JWT_FILE_KEY_DIR="test-keys").
 * Run from the repository root so test-keys/ resolves. Invariants: no
 * crash, no ASan/UBSan report, rejected tokens return -1, accepted
 * tokens fill *identity completely (caller frees via
 * rc_identity_free). Oversized tokens (> RESTCONF_JWT_MAX_SIZE) are
 * rejected before any key lookup. Build/run: scripts/fuzz.sh auth.
 * Corpus: fuzz/corpus/auth/.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "auth.h"

#define FUZZ_MAX_INPUT 32768

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char buf[FUZZ_MAX_INPUT + 1];
	rc_identity_t identity;

	if (size > FUZZ_MAX_INPUT) {
		return 0;
	}
	memcpy(buf, data, size);
	buf[size] = '\0';
	memset(&identity, 0, sizeof(identity));
	if (rc_auth_validate(buf, &identity) == 0) {
		rc_identity_free(&identity);
	}
	return 0;
}

#ifdef AFL_STANDALONE
#include "fuzz_afl.h"
#endif
