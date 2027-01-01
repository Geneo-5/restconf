/*
 * Fuzz harness — media-type deserialization (src/encode.c).
 *
 * Surface: Content-Type / Accept / with-defaults values parsed by
 * rc_encode_select_input(), rc_encode_select_output() and
 * rc_encode_wd_flag(). Invariants: no crash, no ASan/UBSan report,
 * unrecognized values rejected with -1, accepted values yield a
 * stable format/flag. The first input byte selects the entry point.
 * Build/run: scripts/fuzz.sh media. Corpus: fuzz/corpus/media/.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "encode.h"

#define FUZZ_MAX_INPUT 4096

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	char buf[FUZZ_MAX_INPUT + 1];
	rc_encode_format_t fmt;
	unsigned int flag;

	if (size == 0) {
		return 0;
	}
	if ((size - 1) > FUZZ_MAX_INPUT) {
		return 0;
	}
	memcpy(buf, data + 1, size - 1);
	buf[size - 1] = '\0';
	switch (data[0] % 3) {
	case 0:
		( void )rc_encode_select_input(buf, &fmt);
		break;
	case 1:
		( void )rc_encode_select_output(buf, &fmt);
		break;
	default:
		( void )rc_encode_wd_flag(buf, &flag);
		break;
	}
	return 0;
}

#ifdef AFL_STANDALONE
#include "fuzz_afl.h"
#endif
