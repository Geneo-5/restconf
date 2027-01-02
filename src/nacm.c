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
	switch (target) {
	case RC_NACM_TARGET_DATA:
		/* §3.2.3: PUT on a data node creates or updates it. */
		return RC_NACM_OP_CREATE_UPDATE;
	case RC_NACM_TARGET_DATASTORE:
		return RC_NACM_OP_UPDATE;
	default: /* RC_NACM_TARGET_OPERATION — operations are POST-only */
		return RC_NACM_OP_NONE;
	}
}

/* PATCH/DELETE on data/datastore only — operations are POST-only. */
static rc_nacm_op_t
rc_nacm_map_patch_delete(const char *method, rc_nacm_target_t target)
{
	if (target == RC_NACM_TARGET_OPERATION) {
		return RC_NACM_OP_NONE;
	}
	return (strcmp(method, "PATCH") == 0) ? RC_NACM_OP_UPDATE :
	       RC_NACM_OP_DELETE;
}

rc_nacm_op_t
rc_nacm_map_op(const char *method, rc_nacm_target_t target)
{
	if (!method || (strcmp(method, "OPTIONS") == 0)) {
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
	if ((strcmp(method, "PATCH") == 0) || (strcmp(method, "DELETE") == 0)) {
		return rc_nacm_map_patch_delete(method, target);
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
	if (!session || ((user != NULL) && (user[0] == '\0'))) {
		return SR_ERR_INVAL_ARG;
	}
	return sr_nacm_set_user(( sr_session_ctx_t * )rc_store_session_raw(
		    session), user);
}

int
rc_nacm_check_operation(rc_store_session_t *session, const void *op)
{
	if (!session || !op) {
		return SR_ERR_INVAL_ARG;
	}
	return sr_nacm_check_operation(
		    ( sr_session_ctx_t * )rc_store_session_raw(
		    session), ( const struct lyd_node * )op);
}

int
rc_nacm_filter_data_read(rc_store_session_t *session, void **data)
{
	if (!session || !data) {
		return SR_ERR_INVAL_ARG;
	}
	return sr_nacm_filter_data_read(
		    ( sr_session_ctx_t * )rc_store_session_raw(session),
		    ( struct lyd_node ** )data);
}
