/*
 * encode — UN chemin d'encodage YANG ↔ JSON/XML (libyang uniquement).
 * See encode.h for the contract.
 */

#define _POSIX_C_SOURCE 200809L

#include <libyang/libyang.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "encode.h"

#define RC_ACCEPT_MAX 2048      /* bound on the Accept header we parse */

const char *
rc_encode_media_type(rc_encode_format_t fmt)
{
    return (fmt == RC_ENCODE_XML) ? "application/yang-data+xml" : "application/yang-data+json";
}

static int
rc_media_type_matches(const char *value, const char *subtype)
{
    size_t prefix = strlen("application/yang-data+");
    size_t need = prefix + strlen(subtype);

    if (!value || (strncmp(value, "application/yang-data+", prefix) != 0)) {
        return 0;
    }
    /* allow an optional "; charset=..." suffix after the subtype */
    if (strncmp(value + prefix, subtype, strlen(subtype)) != 0) {
        return 0;
    }
    if ((value[need] == '\0') || (value[need] == ';') || (value[need] == ' ') || (value[need] == '\t')) {
        return 1;
    }
    return 0;
}

int
rc_encode_select_input(const char *content_type, rc_encode_format_t *fmt)
{
    if (!content_type || !fmt) {
        return -1;
    }
    if (rc_media_type_matches(content_type, "json")) {
        *fmt = RC_ENCODE_JSON;
        return 0;
    }
    if (rc_media_type_matches(content_type, "xml")) {
        *fmt = RC_ENCODE_XML;
        return 0;
    }
    return -1;
}

static double
rc_accept_q(const char *item)
{
    const char *q = strstr(item, "q=");
    double qv = 1.0;

    if (!q) {
        return qv;
    }
    qv = strtod(q + 2, NULL);
    if (qv < 0.0) {
        qv = 0.0;
    }
    if (qv > 1.0) {
        qv = 1.0;
    }
    return qv;
}

static void
rc_trim(char *s, size_t *len)
{
    size_t n = *len;

    while (n > 0 && (s[0] == ' ' || s[0] == '\t')) {
        memmove(s, s + 1, n - 1);
        n--;
    }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
        n--;
    }
    s[n] = '\0';
    *len = n;
}

static int
rc_accept_item_format(const char *item, rc_encode_format_t *fmt)
{
    char media[RC_ACCEPT_MAX];
    const char *semi;
    size_t len;

    semi = strchr(item, ';');
    len = semi ? (size_t)(semi - item) : strlen(item);
    if ((len == 0) || (len >= sizeof(media))) {
        return -1;
    }
    memcpy(media, item, len);
    media[len] = '\0';
    rc_trim(media, &len);
    if (len == 0) {
        return -1;
    }
    if ((strcmp(media, "*/*") == 0) || (strcmp(media, "application/yang-data/*") == 0)) {
        *fmt = RC_ENCODE_JSON;      /* server preference within the wildcard */
        return 0;
    }
    if (rc_media_type_matches(media, "json")) {
        *fmt = RC_ENCODE_JSON;
        return 0;
    }
    if (rc_media_type_matches(media, "xml")) {
        *fmt = RC_ENCODE_XML;
        return 0;
    }
    return -1;
}

int
rc_encode_select_output(const char *accept, rc_encode_format_t *fmt)
{
    char buf[RC_ACCEPT_MAX];
    char *save = NULL;
    char *item;
    rc_encode_format_t best = RC_ENCODE_JSON;
    double best_q = -1.0;
    int found = 0;

    if (!fmt) {
        return -1;
    }
    if (!accept || (accept[0] == '\0')) {
        *fmt = RC_ENCODE_JSON;      /* server preference */
        return 0;
    }
    if (strlen(accept) >= sizeof(buf)) {
        return -1;
    }
    strcpy(buf, accept);
    item = strtok_r(buf, ",", &save);
    while (item) {
        rc_encode_format_t f;
        double q;

        if (rc_accept_item_format(item, &f) == 0) {
            q = rc_accept_q(item);
            if (q > best_q) {
                best_q = q;
                best = f;
                found = 1;
            }
        }
        item = strtok_r(NULL, ",", &save);
    }
    if (!found) {
        return -1;
    }
    *fmt = best;
    return 0;
}

int
rc_encode_print(const void *tree, rc_encode_format_t fmt, unsigned int wd_flags, char **out)
{
    LY_ERR ret;

    if (!out) {
        return -1;
    }
    ret = lyd_print_mem(out, (const struct lyd_node *)tree,
            (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON, wd_flags);
    if (ret != LY_SUCCESS) {
        *out = NULL;
        return -1;
    }
    return 0;
}

int
rc_encode_parse(const void *ctx, const char *body, size_t len, rc_encode_format_t fmt, void **tree_out)
{
    LY_ERR ret;
    struct lyd_node *tree = NULL;

    if (!ctx || !body || !tree_out) {
        return -1;
    }
    ret = lyd_parse_data_mem_len((const struct ly_ctx *)ctx, body, (uint32_t)len,
            (fmt == RC_ENCODE_XML) ? LYD_XML : LYD_JSON,
            LYD_PARSE_STRICT | LYD_PARSE_ONLY, 0, &tree);
    if (ret != LY_SUCCESS) {
        return -1;
    }
    *tree_out = tree;
    return 0;
}

void
rc_encode_tree_free(void *tree)
{
    if (!tree) {
        return;
    }
    lyd_free_tree((struct lyd_node *)tree);
}
