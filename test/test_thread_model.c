/*
 * Thread-model proof (roadmap point `thread-model`): the server loop
 * stays single-threaded. rc_router_new() connects to sysrepo and attaches
 * every subscription: NACM and notifications are SR_SUBSCR_NO_THREAD
 * (drained from the main loop), but the RUNNING change subscription is
 * deliberately threaded — a NO_THREAD DONE_ONLY subscription would make
 * every sr_apply_changes() wait out the 5 s callback timeout, because
 * the only loop that could drain it is blocked inside the apply. All
 * modules share one subscription structure, so sysrepo creates exactly
 * one worker; its callback only enqueues into a lock-free SPSC ring.
 * This test counts the process threads (/proc/self/task) before and
 * after router init: exactly one worker may appear, and it must be
 * joined on rc_router_free().
 * (Criterion itself runs one harness thread, so the invariant is
 * "delta across init/free", not an absolute count of one.)
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <dirent.h>
#include <stddef.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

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

Test(ThreadModel, router_init_spawns_one_sysrepo_worker)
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
			const struct timespec backoff = {0, 100000000L};

			nanosleep(&backoff, NULL);
		}
		r = rc_router_new("/restconf");
	}
	cr_assert_not_null(r, "router init");
	after_init = count_threads();
	cr_assert_eq(after_init, before + 1,
		"router init must spawn exactly one sysrepo worker thread "
		"(RUNNING change subscription; NACM and notifications stay "
		"SR_SUBSCR_NO_THREAD)");
	rc_router_free(r);
	/* sr_unsubscribe() joins the worker when its wake-up succeeds,
	 * but on a failed wake-up it returns with the (already
	 * unsubscribed, callback-free) worker still exiting: poll for
	 * prompt exit, then assert strictly — a real leak survives. */
	{
		struct timespec deadline, now;
		struct timespec pause = {0, 10000000L}; /* 10 ms */

		clock_gettime(CLOCK_MONOTONIC, &deadline);
		deadline.tv_sec += 30;
		while ((count_threads() != before) &&
		        (clock_gettime(CLOCK_MONOTONIC, &now) == 0) &&
		        ((now.tv_sec < deadline.tv_sec) ||
		        ((now.tv_sec == deadline.tv_sec) &&
		        (now.tv_nsec < deadline.tv_nsec)))) {
			nanosleep(&pause, NULL);
		}
	}
	after_free = count_threads();
	cr_assert_eq(after_free, before,
		"router free must not leak threads");
#else
	cr_skip("thread counting via /proc is Linux-only");
#endif
}
