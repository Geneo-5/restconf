/*
 * Thread-model proof (roadmap point `thread-model`): the server runs in a
 * single thread. rc_router_new() connects to sysrepo and attaches every
 * subscription (NACM, RUNNING change, notifications) — all with
 * SR_SUBSCR_NO_THREAD, drained from the main loop. This test counts the
 * process threads (/proc/self/task) before and after router init: no
 * sysrepo worker may appear, and none may leak on rc_router_free().
 * (Criterion itself runs one harness thread, so the invariant is
 * "no growth across init/free", not an absolute count of one.)
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <dirent.h>
#include <stddef.h>
#include <unistd.h>
#include <string.h>

#include "router.h"

#if defined (__linux__)
static size_t
count_threads(void)
{
	DIR *d = opendir("/proc/self/task");
	struct dirent *de;
	size_t n = 0;

	if (!d) {
		return 0;
	}
	while ((de = readdir(d)) != NULL) {
		if ((strcmp(de->d_name, ".") != 0) &&
		        (strcmp(de->d_name, "..") != 0)) {
			n++;
		}
	}
	closedir(d);
	return n;
}

#endif

Test(ThreadModel, router_init_spawns_no_worker_thread)
{
#if defined (__linux__)
	rc_router_t *r;
	size_t before, after_init, after_free;

	before = count_threads();
	cr_assert_neq(before, 0, "thread count before init");
	/* Router init can race a previous test's session teardown in the
	 * shared test process; retry a couple of times before failing. */
	r = NULL;
	for (int attempt = 0; (attempt < 3) && !r; attempt++) {
		if (attempt) {
			const struct timespec backoff = { 0, 100000000L };

			nanosleep(&backoff, NULL);
		}
		r = rc_router_new("/restconf");
	}
	cr_assert_not_null(r, "router init");
	after_init = count_threads();
	cr_assert_eq(after_init, before,
		"router init must not spawn a sysrepo worker thread "
		"(NACM, RUNNING change and notification subscriptions are "
		"all SR_SUBSCR_NO_THREAD)");
	rc_router_free(r);
	after_free = count_threads();
	cr_assert_eq(after_free, before,
		"router free must not leak threads");
#else
	cr_skip("thread counting via /proc is Linux-only");
#endif
}
