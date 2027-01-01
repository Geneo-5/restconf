/*
 * AFL++ standalone entry point — shared by every fuzz/fuzz_*.c harness.
 *
 * Included at the end of a harness, only when AFL_STANDALONE is defined
 * (scripts/afl-fuzz.sh builds with afl-clang-fast, no libFuzzer runtime).
 * Reads the whole input from argv[1] (afl-fuzz substitutes @@) or from
 * stdin when no file is given, then feeds it to the harness's
 * LLVMFuzzerTestOneInput() unchanged: one input, one call, no fork
 * server bookkeeping of its own — afl-fuzz owns the fork server.
 * The libFuzzer build (scripts/fuzz.sh) does not define
 * AFL_STANDALONE and never sees this header.
 */
#ifndef FUZZ_AFL_H
#define FUZZ_AFL_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int
fuzz_afl_read_file(const char *path, uint8_t **out, size_t *len_out)
{
	FILE *f = fopen(path, "rbe"); /* close-on-exec */

	if (!f) {
		return -1;
	}
	size_t cap = 4096, len = 0;
	uint8_t *buf = malloc(cap);

	if (!buf) {
		fclose(f);
		return -1;
	}
	for (;;) {
		if (len == cap) {
			uint8_t *next = realloc(buf, cap * 2);

			if (!next) {
				free(buf);
				fclose(f);
				return -1;
			}
			buf = next;
			cap *= 2;
		}
		size_t rd = fread(buf + len, 1, cap - len, f);

		len += rd;
		if (rd == 0) {
			break;
		}
	}
	fclose(f);
	*out = buf;
	*len_out = len;
	return 0;
}

static int
fuzz_afl_read_stdin(uint8_t **out, size_t *len_out)
{
	return fuzz_afl_read_file("/dev/stdin", out, len_out);
}

int
main(int argc, char **argv)
{
	uint8_t *data = NULL;
	size_t size = 0;
	int rc = (argc >= 2) ? fuzz_afl_read_file(argv[1], &data, &size)
			      : fuzz_afl_read_stdin(&data, &size);

	if (rc != 0) {
		return 2;
	}
	int result = LLVMFuzzerTestOneInput(data, size);

	free(data);
	return result;
}

#endif /* FUZZ_AFL_H */
