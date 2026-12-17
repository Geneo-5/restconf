/*
 * restconf unit tests — single entry point running every layer's group.
 * Each layer exposes rc_run_<layer>_tests() returning the failure count.
 */

#include <stdio.h>

int rc_run_encode_tests(void);
int rc_run_http_tests(void);

int
main(void)
{
    int failures = 0;

    failures += rc_run_encode_tests();
    failures += rc_run_http_tests();
    if (failures > 0) {
        fprintf(stderr, "restconf-test: %d test(s) failed\n", failures);
        return 1;
    }
    return 0;
}
