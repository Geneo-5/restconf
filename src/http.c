/*
 * http — h2c listener behind the nghttp2 boundary (thread 1 of the 2-thread
 * model). Contract: http.h. Speaks HTTP/2 Cleartext only — TLS is terminated
 * by the reverse proxy in front of this process, never here.
 *
 * Bounded by design (ANSSI): fixed header/body/path bounds, snprintf, no
 * unbounded reads, EINTR handled, everything closed on the way out. A slow
 * handler stalls every connection — the accepted price of the 2-thread model.
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <nghttp2/nghttp2.h>

#include "http.h"

#define RC_HTTP_MAX_CONNS      64
#define RC_HTTP_READ_BUF       16384
#define RC_HTTP_WRITE_DEADLINE_MS 5000
#define RC_HTTP_IDLE_TIMEOUT_S 30
#define RC_HTTP_POLL_MS        250

/* poison kinds — driving the uniforme rejection status */
#define RC_POISON_NONE   0
#define RC_POISON_BODY   1     /* body bound exceeded → 413 */
#define RC_POISON_OTHER  2     /* anything else → 400 */

typedef struct {
    const unsigned char *data;
    size_t len;
    size_t off;
} rc_mem_body_t;

typedef struct {
    int fd;                          /* -1 = free slot */
    nghttp2_session *session;
    rc_http_handler_t handler;
    void *user;
    size_t max_body;
    int assembling;
    int dispatched;
    int poison;
    int32_t stream_id;
    char method[RC_HTTP_METHOD_MAX];
    char path[RC_HTTP_PATH_MAX];
    size_t header_count;
    rc_http_header_t headers[RC_HTTP_MAX_HEADERS];
    unsigned char *body;             /* assembly buffer — http-owned */
    size_t body_len;
    size_t body_cap;
    unsigned char *resp_copy;        /* submit-time copy — http-owned */
    unsigned char *resp_body;        /* router buffer — http-owned after dispatch */
    rc_mem_body_t mem_body;          /* lives across submit → flush */
    struct timespec last_activity;
} rc_conn_t;

/* ------------------------------------------------------------------ */
/* bounded copy                                                        */
/* ------------------------------------------------------------------ */

static int
rc_copy_bounded(char *dst, size_t dst_cap, const uint8_t *src, size_t len)
{
    if (len >= dst_cap) {
        return -1;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
    return 0;
}

/* ------------------------------------------------------------------ */
/* bind parsing                                                        */
/* ------------------------------------------------------------------ */

static int
rc_parse_unix_spec(const char *s, rc_http_bind_t *out)
{
    if (s[0] != '/') {
        return -1;
    }
    if ((strlen(s) >= sizeof(((struct sockaddr_un *)0)->sun_path) - 1) ||
            (strlen(s) >= sizeof(out->sock_path))) {
        return -1;
    }
    out->kind = RC_BIND_UNIX;
    snprintf(out->sock_path, sizeof(out->sock_path), "%s", s);
    return 0;
}

static int
rc_parse_tcp_spec(const char *s, rc_http_bind_t *out)
{
    const char *colon = strrchr(s, ':');
    char *end = NULL;
    long port;
    size_t hostlen;

    if (!colon) {
        return -1;
    }
    hostlen = (size_t)(colon - s);
    if ((hostlen == 0) || (hostlen >= sizeof(out->host))) {
        return -1;
    }
    if (s[0] == '[') {
        return -1;      /* bracketed IPv6 not supported — plain host/IP only */
    }
    port = strtol(colon + 1, &end, 10);
    if (!end || (*end != '\0') || (port < 1) || (port > 65535)) {
        return -1;
    }
    snprintf(out->host, sizeof(out->host), "%.*s", (int)hostlen, s);
    out->port = (uint16_t)port;
    out->kind = RC_BIND_TCP;
    return 0;
}

int
rc_http_parse_bind(const char *spec, rc_http_bind_t *out)
{
    const char *s;

    if (!spec || !out) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    s = spec;
    if (strncmp(s, "tcp:", 4) == 0) {
        s += 4;
    } else if (strncmp(s, "unix:", 5) == 0) {
        return rc_parse_unix_spec(s + 5, out);
    }
    return rc_parse_tcp_spec(s, out);
}

/* ------------------------------------------------------------------ */
/* assembly                                                            */
/* ------------------------------------------------------------------ */

static void
rc_assembly_reset(rc_conn_t *c, int32_t stream_id)
{
    free(c->body);
    c->body = NULL;
    c->body_len = 0;
    c->body_cap = 0;
    c->method[0] = '\0';
    c->path[0] = '\0';
    c->header_count = 0;
    c->poison = RC_POISON_NONE;
    c->assembling = 1;
    c->dispatched = 0;
    c->stream_id = stream_id;
}

static int
rc_assembly_header(rc_conn_t *c, const uint8_t *name, size_t namelen,
        const uint8_t *value, size_t valuelen)
{
    rc_http_header_t *h;

    if (c->header_count >= RC_HTTP_MAX_HEADERS) {
        return RC_POISON_OTHER;
    }
    h = &c->headers[c->header_count];
    if ((rc_copy_bounded(h->name, sizeof(h->name), name, namelen) != 0) ||
            (rc_copy_bounded(h->value, sizeof(h->value), value, valuelen) != 0)) {
        return RC_POISON_OTHER;
    }
    c->header_count++;
    return RC_POISON_NONE;
}

static int
rc_assembly_pseudo(rc_conn_t *c, const uint8_t *name, size_t namelen,
        const uint8_t *value, size_t valuelen)
{
    if ((namelen == 7) && (memcmp(name, ":method", 7) == 0)) {
        if (rc_copy_bounded(c->method, sizeof(c->method), value, valuelen) != 0) {
            return RC_POISON_OTHER;
        }
        return RC_POISON_NONE;
    }
    if ((namelen == 5) && (memcmp(name, ":path", 5) == 0)) {
        if (rc_copy_bounded(c->path, sizeof(c->path), value, valuelen) != 0) {
            return RC_POISON_OTHER;
        }
        return RC_POISON_NONE;
    }
    return RC_POISON_NONE;   /* other pseudo-headers ignored */
}

static int
rc_assembly_body(rc_conn_t *c, const uint8_t *data, size_t len)
{
    size_t need;
    size_t new_cap;
    unsigned char *nb;

    if (c->body_len + len > c->max_body) {
        return RC_POISON_BODY;
    }
    need = c->body_len + len;
    if (need <= c->body_cap) {
        memcpy(c->body + c->body_len, data, len);
        c->body_len = need;
        return RC_POISON_NONE;
    }
    new_cap = c->body_cap ? c->body_cap : 4096;
    while (new_cap < need) {
        new_cap *= 2;
    }
    nb = realloc(c->body, new_cap);
    if (!nb) {
        return RC_POISON_OTHER;
    }
    c->body = nb;
    c->body_cap = new_cap;
    memcpy(c->body + c->body_len, data, len);
    c->body_len = need;
    return RC_POISON_NONE;
}

/* ------------------------------------------------------------------ */
/* nghttp2 callbacks                                                   */
/* ------------------------------------------------------------------ */

static int
rc_on_begin_headers(nghttp2_session *session, const nghttp2_frame *frame, void *user_data)
{
    rc_conn_t *c = (rc_conn_t *)user_data;

    (void)session;
    rc_assembly_reset(c, frame->hd.stream_id);
    return 0;
}

static int
rc_on_header(nghttp2_session *session, const nghttp2_frame *frame,
        const uint8_t *name, size_t namelen,
        const uint8_t *value, size_t valuelen,
        uint8_t flags, void *user_data)
{
    rc_conn_t *c = (rc_conn_t *)user_data;
    int poison;

    (void)session;
    (void)frame;
    (void)flags;
    if (!c->assembling) {
        return 0;
    }
    if ((namelen >= 1) && (name[0] == ':')) {
        poison = rc_assembly_pseudo(c, name, namelen, value, valuelen);
    } else {
        poison = rc_assembly_header(c, name, namelen, value, valuelen);
    }
    if ((poison != RC_POISON_NONE) && (c->poison == RC_POISON_NONE)) {
        c->poison = poison;
    }
    return 0;
}

static int
rc_on_data_chunk(nghttp2_session *session, uint8_t flags, int32_t stream_id,
        const uint8_t *data, size_t len, void *user_data)
{
    rc_conn_t *c = (rc_conn_t *)user_data;
    int poison;

    (void)session;
    (void)flags;
    (void)stream_id;
    if (!c->assembling || (c->poison != RC_POISON_NONE)) {
        return 0;
    }
    poison = rc_assembly_body(c, data, len);
    if (poison != RC_POISON_NONE) {
        c->poison = poison;
    }
    return 0;
}

static int
rc_on_frame_recv(nghttp2_session *session, const nghttp2_frame *frame, void *user_data)
{
    rc_conn_t *c = (rc_conn_t *)user_data;

    (void)session;
    if ((frame->hd.flags & NGHTTP2_FLAG_END_STREAM) && c->assembling && !c->dispatched) {
        c->dispatched = 1;
    }
    return 0;
}

static int
rc_on_error(nghttp2_session *session, const char *msg, size_t len, void *user_data)
{
    (void)session;
    (void)user_data;
    fprintf(stderr, "restconf: nghttp2: %.*s\n", (int)len, msg);
    return 0;
}

static nghttp2_ssize
rc_dummy_send(nghttp2_session *session, const uint8_t *data, size_t length, int flags, void *user_data)
{
    (void)session;
    (void)data;
    (void)length;
    (void)flags;
    (void)user_data;
    return NGHTTP2_ERR_WOULDBLOCK;
}

/* ------------------------------------------------------------------ */
/* response                                                            */
/* ------------------------------------------------------------------ */

static nghttp2_ssize
rc_mem_read(nghttp2_session *session, int32_t stream_id, uint8_t *buf, size_t length,
        uint32_t *data_flags, nghttp2_data_source *source, void *user_data)
{
    rc_mem_body_t *mb = (rc_mem_body_t *)source->ptr;
    size_t remaining;
    size_t n;

    (void)session;
    (void)stream_id;
    (void)user_data;
    remaining = mb->len - mb->off;
    n = (length < remaining) ? length : remaining;
    memcpy(buf, mb->data + mb->off, n);
    mb->off += n;
    *data_flags = (mb->off >= mb->len) ? NGHTTP2_DATA_FLAG_EOF : NGHTTP2_DATA_FLAG_NONE;
    return (nghttp2_ssize)n;
}

static int
rc_has_content_length(const rc_http_response_t *resp)
{
    size_t i;

    for (i = 0; i < resp->header_count; i++) {
        if (strcasecmp(resp->headers[i].name, "content-length") == 0) {
            return 1;
        }
    }
    return 0;
}

static size_t
rc_build_nva(const rc_http_response_t *resp, nghttp2_nv *nva, size_t max, char *status_buf, size_t status_cap)
{
    size_t nv = 0;
    size_t i;

    snprintf(status_buf, status_cap, "%d", resp->status);
    if (nv < max) {
        nva[nv].name = (uint8_t *)":status";
        nva[nv].value = (uint8_t *)status_buf;
        nva[nv].namelen = 7;
        nva[nv].valuelen = strlen(status_buf);
        nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
        nv++;
    }
    for (i = 0; i < resp->header_count && nv < max; i++) {
        const rc_http_header_t *h = &resp->headers[i];

        if (h->name[0] == ':') {
            continue;   /* router must not set pseudo-headers — skip defensively */
        }
        nva[nv].name = (uint8_t *)h->name;
        nva[nv].value = (uint8_t *)h->value;
        nva[nv].namelen = strlen(h->name);
        nva[nv].valuelen = strlen(h->value);
        nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
        nv++;
    }
    return nv;
}

static void
rc_submit_response(rc_conn_t *c, const rc_http_response_t *resp)
{
    nghttp2_nv nva[RC_HTTP_MAX_RESP_HEADERS + 2];
    char status_buf[16];
    char cl_buf[24];
    size_t nv;
    nghttp2_data_provider2 prd;

    /* copy the router body — submit copies the provider, flush dereferences it */
    free(c->resp_copy);
    c->resp_copy = NULL;
    if (resp->body && (resp->body_len > 0)) {
        c->resp_copy = malloc(resp->body_len);
        if (c->resp_copy) {
            memcpy(c->resp_copy, resp->body, resp->body_len);
        }
    }

    nv = rc_build_nva(resp, nva, sizeof(nva) / sizeof(nva[0]), status_buf, sizeof(status_buf));
    if (!rc_has_content_length(resp) && (nv < sizeof(nva) / sizeof(nva[0]))) {
        size_t body_len = c->resp_copy ? resp->body_len : 0;

        snprintf(cl_buf, sizeof(cl_buf), "%zu", body_len);
        nva[nv].name = (uint8_t *)"content-length";
        nva[nv].value = (uint8_t *)cl_buf;
        nva[nv].namelen = 14;
        nva[nv].valuelen = strlen(cl_buf);
        nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
        nv++;
    }

    c->mem_body.data = c->resp_copy;
    c->mem_body.len = c->resp_copy ? resp->body_len : 0;
    c->mem_body.off = 0;
    prd.source.ptr = &c->mem_body;
    prd.read_callback = rc_mem_read;

    if (c->mem_body.len > 0) {
        nghttp2_submit_response2(c->session, c->stream_id, nva, nv, &prd);
    } else {
        nghttp2_submit_response2(c->session, c->stream_id, nva, nv, NULL);
    }
}

static void
rc_send_uniforme(rc_conn_t *c, int status)
{
    rc_http_response_t resp;

    memset(&resp, 0, sizeof(resp));
    resp.status = status;
    rc_submit_response(c, &resp);
}

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

static void
rc_dispatch(rc_conn_t *c)
{
    rc_http_request_t req;
    rc_http_response_t resp;
    int rc;

    memset(&req, 0, sizeof(req));
    snprintf(req.method, sizeof(req.method), "%s", c->method);
    snprintf(req.path, sizeof(req.path), "%s", c->path);
    req.header_count = c->header_count;
    memcpy(req.headers, c->headers, sizeof(req.headers));
    req.body = c->body;      /* http-owned — router must not free */
    req.body_len = c->body_len;

    if ((c->poison != RC_POISON_NONE) || (req.method[0] == '\0') || (req.path[0] == '\0')) {
        int status = (c->poison == RC_POISON_BODY) ? 413 : 400;

        free(c->body);
        c->body = NULL;
        c->body_len = 0;
        rc_send_uniforme(c, status);
        return;
    }

    memset(&resp, 0, sizeof(resp));
    rc = c->handler(&req, &resp, c->user);
    free(c->body);
    c->body = NULL;
    c->body_len = 0;

    if ((rc != 0) || (resp.status < 100) || (resp.status > 599)) {
        free(resp.body);
        rc_send_uniforme(c, 500);
        return;
    }
    if (resp.body && (resp.body_len > c->max_body)) {
        free(resp.body);
        rc_send_uniforme(c, 500);
        return;
    }

    c->resp_body = resp.body;   /* http frees after flush */
    rc_submit_response(c, &resp);
}

/* ------------------------------------------------------------------ */
/* write                                                               */
/* ------------------------------------------------------------------ */

static int
rc_write(rc_conn_t *c, const uint8_t *data, size_t len)
{
    size_t off = 0;

    while (off < len) {
        ssize_t w = write(c->fd, data + off, len - off);

        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if ((w < 0) && (errno == EINTR)) {
            continue;
        }
        if ((w < 0) && (errno == EAGAIN)) {
            struct pollfd p;
            int r;

            p.fd = c->fd;
            p.events = POLLOUT;
            p.revents = 0;
            r = poll(&p, 1, RC_HTTP_WRITE_DEADLINE_MS);
            if ((r < 0) && (errno == EINTR)) {
                continue;
            }
            if (r <= 0) {
                return -1;
            }
            continue;
        }
        return -1;
    }
    return 0;
}

static int
rc_flush(rc_conn_t *c)
{
    for ( ;; ) {
        const uint8_t *out = NULL;
        ssize_t n = nghttp2_session_mem_send(c->session, &out);

        if (n == 0) {
            return 0;
        }
        if (n < 0) {
            return -1;
        }
        if (rc_write(c, out, (size_t)n) != 0) {
            return -1;
        }
    }
}

/* ------------------------------------------------------------------ */
/* connection lifecycle                                                */
/* ------------------------------------------------------------------ */

static void
rc_conn_teardown(rc_conn_t *c)
{
    free(c->body);
    free(c->resp_copy);
    free(c->resp_body);
    c->body = NULL;
    c->resp_copy = NULL;
    c->resp_body = NULL;
    if (c->session) {
        nghttp2_session_del(c->session);
        c->session = NULL;
    }
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
    c->assembling = 0;
    c->dispatched = 0;
    c->poison = RC_POISON_NONE;
}

static int
rc_conn_read_loop(rc_conn_t *c)
{
    uint8_t buf[RC_HTTP_READ_BUF];

    for ( ;; ) {
        ssize_t n = read(c->fd, buf, sizeof(buf));

        if (n > 0) {
            size_t off = 0;

            while (off < (size_t)n) {
                ssize_t processed = nghttp2_session_mem_recv(c->session, buf + off, (size_t)n - off);

                if (processed <= 0) {
                    return -1;
                }
                off += (size_t)processed;
            }
            clock_gettime(CLOCK_MONOTONIC, &c->last_activity);
            continue;
        }
        if (n == 0) {
            return -1;      /* peer gone */
        }
        if (errno == EINTR) {
            continue;
        }
        if (errno == EAGAIN) {
            return 0;
        }
        return -1;
    }
}

static void
rc_conn_service(rc_conn_t *c)
{
    int rr = rc_conn_read_loop(c);

    if (rr < 0) {
        /* peer gone or unrecoverable — drop the connection */
        rc_conn_teardown(c);
        c->fd = -1;
        return;
    }
    if (!c->dispatched) {
        /* request not complete yet — keep the connection in the table */
        return;
    }
    rc_dispatch(c);
    rc_flush(c);

    /* graceful close — signal EOF and drain any late data so the kernel
     * does not send RST instead of FIN */
    shutdown(c->fd, SHUT_WR);
    {
        struct pollfd dp;
        uint8_t drain[4096];

        dp.fd = c->fd;
        dp.events = POLLIN;
        dp.revents = 0;
        if ((poll(&dp, 1, 0) > 0) && (dp.revents & (POLLIN | POLLHUP | POLLERR))) {
            while (read(c->fd, drain, sizeof(drain)) > 0) {}
        }
    }
    rc_conn_teardown(c);
    c->fd = -1;
}

/* ------------------------------------------------------------------ */
/* connection setup                                                    */
/* ------------------------------------------------------------------ */

static int
rc_conn_setup_session(rc_conn_t *c)
{
    nghttp2_session_callbacks *cbs;

    cbs = NULL;
    if (nghttp2_session_callbacks_new(&cbs) != 0) {
        return -1;
    }
    nghttp2_session_callbacks_set_on_begin_headers_callback(cbs, rc_on_begin_headers);
    nghttp2_session_callbacks_set_on_header_callback(cbs, rc_on_header);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs, rc_on_data_chunk);
    nghttp2_session_callbacks_set_on_frame_recv_callback(cbs, rc_on_frame_recv);
    nghttp2_session_callbacks_set_error_callback(cbs, rc_on_error);
    nghttp2_session_callbacks_set_send_callback2(cbs, rc_dummy_send);
    if (nghttp2_session_server_new(&c->session, cbs, c) != 0) {
        nghttp2_session_callbacks_del(cbs);
        c->session = NULL;
        return -1;
    }
    nghttp2_session_callbacks_del(cbs);   /* session copies members */

    /* emit the server preface (SETTINGS) immediately — the client blocks
     * on it before sending anything. nghttp2 does not queue one on its
     * own for a server; submit it explicitly. */
    {
        nghttp2_settings_entry iv[1] = {
            {
                NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100
            }
        };

        if (nghttp2_submit_settings(c->session, NGHTTP2_FLAG_NONE, iv, 1) != 0) {
            nghttp2_session_del(c->session);
            c->session = NULL;
            return -1;
        }
    }
    return 0;
}

static int
rc_conn_accept(rc_conn_t *conns, size_t max, int listen_fd, size_t max_body,
        rc_http_handler_t handler, void *user)
{
    struct sockaddr_storage ss;
    socklen_t sl = sizeof(ss);
    int fd;
    size_t i;

    fd = accept(listen_fd, (struct sockaddr *)&ss, &sl);
    if (fd < 0) {
        if ((errno == EINTR) || (errno == EAGAIN)) {
            return 0;
        }
        return -1;
    }
    if (fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        close(fd);
        return -1;
    }
    for (i = 0; i < max; i++) {
        if (conns[i].fd >= 0) {
            continue;
        }
        conns[i].fd = fd;
        conns[i].handler = handler;
        conns[i].user = user;
        conns[i].max_body = max_body;
        conns[i].assembling = 0;
        conns[i].dispatched = 0;
        conns[i].poison = RC_POISON_NONE;
        conns[i].body = NULL;
        conns[i].body_len = 0;
        conns[i].body_cap = 0;
        conns[i].resp_copy = NULL;
        conns[i].resp_body = NULL;
        conns[i].header_count = 0;
        clock_gettime(CLOCK_MONOTONIC, &conns[i].last_activity);

        if (rc_conn_setup_session(&conns[i]) != 0) {
            close(fd);
            conns[i].fd = -1;
            conns[i].session = NULL;
            return -1;
        }
        if (rc_flush(&conns[i]) != 0) {
            fprintf(stderr, "restconf: accept flush failed fd=%d\n", conns[i].fd);
            rc_conn_teardown(&conns[i]);
            conns[i].fd = -1;
            return 1;
        }
        return 1;
    }
    close(fd);   /* table full — drop */
    return 0;
}

/* ------------------------------------------------------------------ */
/* listen                                                              */
/* ------------------------------------------------------------------ */

static int
rc_listen_tcp_one(const struct addrinfo *res, uint16_t port)
{
    int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);

    if (fd < 0) {
        return -1;
    }
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &(int) {1}, sizeof(int)) < 0) {
        close(fd);
        return -1;
    }
    if (bind(fd, res->ai_addr, res->ai_addrlen) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    (void)port;
    return fd;
}

static int
rc_listen_tcp(const rc_http_bind_t *b)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    char port_buf[8];
    int fd = -1;
    struct addrinfo *p;

    snprintf(port_buf, sizeof(port_buf), "%u", (unsigned int)b->port);
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(b->host, port_buf, &hints, &res) != 0) {
        return -1;
    }
    for (p = res; p != NULL; p = p->ai_next) {
        fd = rc_listen_tcp_one(p, b->port);
        if (fd >= 0) {
            break;
        }
    }
    freeaddrinfo(res);
    return fd;
}

static int
rc_listen_unix(const char *path)
{
    struct sockaddr_un addr;
    int fd;

    if (access(path, F_OK) == 0) {
        struct stat st;

        if ((stat(path, &st) != 0) || !S_ISSOCK(st.st_mode)) {
            return -1;   /* exists but is not a socket — refuse to clobber */
        }
        if (unlink(path) != 0) {
            return -1;
        }
    }
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        return -1;
    }
    size_t plen = strlen(path);

    if (plen >= sizeof(addr.sun_path)) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, plen);
    addr.sun_path[plen] = '\0';
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 16) < 0) {
        close(fd);
        unlink(path);
        return -1;
    }
    chmod(path, 0660);   /* best effort — integrator controls the real perms */
    return fd;
}

/* ------------------------------------------------------------------ */
/* serve                                                               */
/* ------------------------------------------------------------------ */

static size_t
rc_build_pfds(rc_conn_t *conns, struct pollfd *pfds, int listen_fd)
{
    size_t npfds = 0;
    size_t i;

    pfds[npfds].fd = listen_fd;
    pfds[npfds].events = POLLIN;
    pfds[npfds].revents = 0;
    npfds++;
    for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
        if (conns[i].fd < 0) {
            continue;
        }
        pfds[npfds].fd = conns[i].fd;
        pfds[npfds].events = POLLIN;
        pfds[npfds].revents = 0;
        npfds++;
    }
    return npfds;
}

static void
rc_serve_iteration(rc_conn_t *conns, struct pollfd *pfds, size_t npfds, int listen_fd,
        size_t max_body, rc_http_handler_t handler, void *user)
{
    size_t i;
    size_t j;

    if (pfds[0].revents & POLLIN) {
        (void)rc_conn_accept(conns, RC_HTTP_MAX_CONNS, listen_fd, max_body, handler, user);
    }
    for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
        if (conns[i].fd < 0) {
            continue;
        }
        for (j = 1; j < npfds; j++) {
            if ((pfds[j].fd == conns[i].fd) && (pfds[j].revents & (POLLIN | POLLHUP | POLLERR))) {
                rc_conn_service(&conns[i]);
                break;
            }
        }
    }
}

static void
rc_sweep_idle(rc_conn_t *conns, size_t max)
{
    struct timespec now;
    size_t i;

    clock_gettime(CLOCK_MONOTONIC, &now);
    for (i = 0; i < max; i++) {
        long elapsed;

        if (conns[i].fd < 0) {
            continue;
        }
        elapsed = (now.tv_sec - conns[i].last_activity.tv_sec);
        if (elapsed >= RC_HTTP_IDLE_TIMEOUT_S) {
            rc_conn_teardown(&conns[i]);
        }
    }
}

static int
rc_serve_setup(const rc_http_config_t *cfg, size_t *max_body_out)
{
    size_t max_body = cfg->max_body ? cfg->max_body : RC_HTTP_MAX_BODY;

    if (max_body > RC_HTTP_MAX_BODY) {
        max_body = RC_HTTP_MAX_BODY;
    }
    *max_body_out = max_body;
    if (cfg->bind.kind == RC_BIND_UNIX) {
        return rc_listen_unix(cfg->bind.sock_path);
    }
    return rc_listen_tcp(&cfg->bind);
}

int
rc_http_serve(const rc_http_config_t *cfg, rc_http_handler_t handler, void *user)
{
    rc_conn_t conns[RC_HTTP_MAX_CONNS];
    size_t max_body;
    int listen_fd;
    size_t i;

    if (!cfg || !handler) {
        return -1;
    }
    listen_fd = rc_serve_setup(cfg, &max_body);
    if (listen_fd < 0) {
        return -1;
    }
    for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
        conns[i].fd = -1;
        conns[i].session = NULL;
    }

    for ( ;; ) {
        struct pollfd pfds[RC_HTTP_MAX_CONNS + 1];
        size_t npfds;
        int r;

        npfds = rc_build_pfds(conns, pfds, listen_fd);
        rc_sweep_idle(conns, RC_HTTP_MAX_CONNS);

        r = poll(pfds, npfds, RC_HTTP_POLL_MS);
        if ((r < 0) && (errno == EINTR)) {
            continue;
        }
        if (r < 0) {
            continue;   /* transient — keep serving */
        }

        rc_serve_iteration(conns, pfds, npfds, listen_fd, max_body, handler, user);
    }
}
