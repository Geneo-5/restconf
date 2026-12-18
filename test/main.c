/*
 * restconf unit tests — criterion entry point. All Test() definitions in the
 * test sources are discovered automatically; this is the only main.
 */

#include <criterion/criterion.h>

int
main(int argc, char **argv)
{
	if (criterion_handle_args(argc, argv, true) == 0) {
		return 0;
	}
	struct criterion_test_set *tests = criterion_initialize();
	int ok = criterion_run_all_tests(tests);

	criterion_finalize(tests);
	return ok ? 0 : 1;
}
