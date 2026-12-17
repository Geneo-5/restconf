/*
 * store — sysrepo backend boundary. See store.h for the contract.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <sysrepo.h>

#include "encode.h"
#include "store.h"

struct rc_store {
    sr_conn_ctx_t *conn;
    rc_store_session_t *caps_session;   /* retained operational session backing pushed capabilities */
};

struct rc_store_session {
    sr_session_ctx_t *session;
};

struct rc_store_data {
    sr_data_t *data;
};

int
rc_store_connect(rc_store_t **out)
{
    rc_store_t *store;
    sr_conn_ctx_t *conn = NULL;
    int ret;

    if (!out) {
        return -1;
    }
    ret = sr_connect(0, &conn);
    if (ret != SR_ERR_OK) {
        return ret;
    }
    store = calloc(1, sizeof(*store));
    if (!store) {
        sr_disconnect(conn);
        return -1;
    }
    store->conn = conn;
    *out = store;
    return 0;
}

void
rc_store_disconnect(rc_store_t *store)
{
    if (!store) {
        return;
    }
    /* stopping the retained capabilities session frees the pushed operational
     * data — do it before disconnect, while the connection is still usable */
    rc_store_session_stop(store->caps_session);
    sr_disconnect(store->conn);
    free(store);
}

int
rc_store_session_start(rc_store_t *store, rc_store_ds_t datastore, rc_store_session_t **out)
{
    rc_store_session_t *session;
    sr_session_ctx_t *raw = NULL;
    int ret;

    if (!store || !out) {
        return -1;
    }
    ret = sr_session_start(store->conn, (sr_datastore_t)datastore, &raw);
    if (ret != SR_ERR_OK) {
        return ret;
    }
    session = calloc(1, sizeof(*session));
    if (!session) {
        sr_session_stop(raw);
        return -1;
    }
    session->session = raw;
    *out = session;
    return 0;
}

const void *
rc_store_session_raw(rc_store_session_t *session)
{
    if (!session) {
        return NULL;
    }
    return session->session;
}

void
rc_store_session_stop(rc_store_session_t *session)
{
    if (!session) {
        return;
    }
    sr_session_stop(session->session);
    free(session);
}

int
rc_store_get_data(rc_store_session_t *session, const char *xpath, uint32_t max_depth,
        uint32_t oper_flags, rc_store_data_t **out)
{
    sr_data_t *data = NULL;
    rc_store_data_t *handle;
    int ret;

    if (!session || !out) {
        return -1;
    }
    ret = sr_get_data(session->session, xpath, max_depth, 0, oper_flags, &data);
    if (ret != SR_ERR_OK) {
        return ret;
    }
    if (!data) {
        *out = NULL;
        return 0;
    }
    handle = calloc(1, sizeof(*handle));
    if (!handle) {
        sr_release_data(data);
        return -1;
    }
    handle->data = data;
    *out = handle;
    return 0;
}

int
rc_store_delete_item(rc_store_session_t *session, const char *path, uint32_t opts)
{
    if (!session || !path) {
        return -1;
    }
    return sr_delete_item(session->session, path, opts);
}

int
rc_store_rpc(rc_store_session_t *session, const void *input, rc_store_data_t **out)
{
    sr_data_t *data = NULL;
    rc_store_data_t *handle;
    int ret;

    if (!session || !out) {
        return -1;
    }
    ret = sr_rpc_send_tree(session->session, (struct lyd_node *)input, 0, &data);
    if (ret != SR_ERR_OK) {
        return ret;
    }
    if (!data) {
        *out = NULL;
        return 0;
    }
    handle = calloc(1, sizeof(*handle));
    if (!handle) {
        sr_release_data(data);
        return -1;
    }
    handle->data = data;
    *out = handle;
    return 0;
}

int
rc_store_edit_batch(rc_store_session_t *session, const void *edit, const char *default_operation)
{
    if (!session || !edit) {
        return -1;
    }
    return sr_edit_batch(session->session, (const struct lyd_node *)edit, default_operation);
}

int
rc_store_apply_changes(rc_store_session_t *session, uint32_t timeout_ms)
{
    if (!session) {
        return -1;
    }
    return sr_apply_changes(session->session, timeout_ms);
}

int
rc_store_discard_changes(rc_store_session_t *session)
{
    if (!session) {
        return -1;
    }
    return sr_discard_changes(session->session);
}

int
rc_store_push_oper(rc_store_t *store, const void *tree)
{
    rc_store_session_t *session = NULL;
    int ret;

    if (!store || !tree) {
        return -1;
    }
    /* a previous retained push session would be stopped — and stopping frees
     * the stored operational data — so replace it atomically */
    rc_store_session_stop(store->caps_session);
    store->caps_session = NULL;

    ret = rc_store_session_start(store, RC_DS_OPERATIONAL, &session);
    if (ret != 0) {
        /* ownership passes to the store — free on every path */
        rc_encode_tree_free((void *)tree);
        return ret;
    }
    ret = rc_store_edit_batch(session, tree, "merge");
    /* sysrepo borrowed the tree — free it on every path. */
    rc_encode_tree_free((void *)tree);
    if (ret != SR_ERR_OK) {
        rc_store_session_stop(session);
        return ret;
    }
    ret = rc_store_apply_changes(session, 0);
    if (ret != SR_ERR_OK) {
        rc_store_session_stop(session);
        return ret;
    }
    /* retained for the process lifetime — stopping the session would free the
     * pushed operational data (sysrepo frees push oper entries on stop) */
    store->caps_session = session;
    return 0;
}

const void *
rc_store_data_tree(rc_store_data_t *data)
{
    if (!data) {
        return NULL;
    }
    return data->data->tree;
}

void
rc_store_data_free(rc_store_data_t *data)
{
    if (!data) {
        return;
    }
    sr_release_data(data->data);
    free(data);
}

const void *
rc_store_acquire_context(rc_store_t *store)
{
    if (!store) {
        return NULL;
    }
    return sr_acquire_context(store->conn);
}

void
rc_store_release_context(rc_store_t *store)
{
    if (!store) {
        return;
    }
    sr_release_context(store->conn);
}
