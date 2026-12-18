/*
 * restconf unit tests — criterion entry point. All Test() definitions in the
 * test sources are discovered automatically; this is the only main.
 *
 * Follows the stock criterion main exactly: initialize first, then handle
 * args, then run. criterion_run_all_tests returns 1 on success and 0 on
 * failure, so the process exits 0 only when every test passed.
 */

#include <criterion/criterion.h>

int
main(int argc, char **argv)
{
	struct criterion_test_set *tests = criterion_initialize();
	int ok = criterion_handle_args(argc, argv, true);

	if (ok == 0) {
		criterion_finalize(tests);
		return 0;
	}
	int rc = criterion_run_all_tests(tests);

	criterion_finalize(tests);
	return rc == 0;
}
