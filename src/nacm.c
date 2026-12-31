/*
 * nacm — NACM enforcement (RFC 8341) behind the sysrepo boundary.
 * See nacm.h for the contract and the identity-mapping decision.
 */

#define _POSIX_C_SOURCE 200809L

#include <string.h>
#include <strings.h>
#include <sysrepo.h>
#include <sysrepo/netconf_acm.h>

#include "nacm.h"
#include "store.h"
#include "store_internal.h"

static rc_nacm_op_t
rc_nacm_map_post(rc_nacm_target_t target)
{
	return (target ==
	       RC_NACM_TARGET_OPERATION) ? RC_NACM_OP_EXECUTE :
	       RC_NACM_OP_CREATE;
}

static rc_nacm_op_t
rc_nacm_map_put(rc_nacm_target_t target)
{
	return (target ==
	       RC_NACM_TARGET_DATA) ? RC_NACM_OP_CREATE : RC_NACM_OP_UPDATE;
}

rc_nacm_op_t
rc_nacm_map_op(const char *method, rc_nacm_target_t target)
{
	if (!method) {
		return RC_NACM_OP_NONE;
	}
	if (strcmp(method, "OPTIONS") == 0) {
		return RC_NACM_OP_NONE;
	}
	if ((strcmp(method, "HEAD") == 0) || (strcmp(method, "GET") == 0)) {
		return RC_NACM_OP_READ;
	}
	if (strcmp(method, "POST") == 0) {
		return rc_nacm_map_post(target);
	}
	if (strcmp(method, "PUT") == 0) {
		return rc_nacm_map_put(target);
	}
	if (strcmp(method, "PATCH") == 0) {
		return RC_NACM_OP_UPDATE;
	}
	if (strcmp(method, "DELETE") == 0) {
		return RC_NACM_OP_DELETE;
	}
	return RC_NACM_OP_NONE;
}

int
rc_nacm_init(rc_store_session_t *session, rc_nacm_sub_t **sub_out)
{
	return sr_nacm_init(( sr_session_ctx_t * )rc_store_session_raw(session),
		    SR_SUBSCR_NO_THREAD, ( sr_subscription_ctx_t ** )sub_out);
}

int
rc_nacm_process_events(rc_nacm_sub_t *sub)
{
	struct timespec wake_up_in;

	if (!sub) {
		return -1;
	}
	return sr_subscription_process_events(( sr_subscription_ctx_t * )sub,
		    NULL, &wake_up_in);
}

void
rc_nacm_unsubscribe(rc_nacm_sub_t *sub)
{
	if (sub) {
		sr_unsubscribe(( sr_subscription_ctx_t * )sub);
	}
}

void
rc_nacm_destroy(void)
{
	sr_nacm_destroy();
}

int
rc_nacm_set_user(rc_store_session_t *session, const char *user)
{
	return sr_nacm_set_user(( sr_session_ctx_t * )rc_store_session_raw(
		    session), user);
}

int
rc_nacm_check_operation(rc_store_session_t *session, const void *op)
{
	return sr_nacm_check_operation(
		    ( sr_session_ctx_t * )rc_store_session_raw(
		    session), ( const struct lyd_node * )op);
}

int
rc_nacm_filter_data_read(rc_store_session_t *session, void **data)
{
	return sr_nacm_filter_data_read(
		    ( sr_session_ctx_t * )rc_store_session_raw(session),
		    ( struct lyd_node ** )data);
}
