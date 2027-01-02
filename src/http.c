/*
 * http — h2c listener behind the nghttp2 boundary (thread 1 of the 2-thread
 * model). Contract: http.h. Speaks HTTP/2 Cleartext only — TLS is terminated
 * by the reverse proxy in front of this process, never here.
 *
 * Multiplexing: a single connection carries many streams (the reverse proxy
 * relies on this — a page fires many parallel requests). Each stream gets its
 * own bounded assembly state from a fixed per-connection pool; completed
 * streams are dispatched synchronously right after the bytes that completed
 * them are drained, and the connection stays alive for the next stream.
 * A slow handler still stalls every connection — the accepted price of the
 * 2-thread model.
 *
 * Bounded by design (ANSSI): fixed header/body/path/stream bounds, snprintf,
 * no unbounded reads, EINTR handled, everything closed on the way out.
 *
 * Request headers are held reference-counted (nghttp2_rcbuf, incref'd
 * at receipt via on_header_callback2, no string copy during assembly)
 * and materialised once, bounded, at dispatch. They are decref'd in
 * rc_stream_release() — always before nghttp2_session_del(), because
 * this server uses the default-memory session (not the new3 variant
 * whose free function would keep rcbufs alive after session destruction).
 * The body is NOT reference-counted: bounded copy only.
 */

#define _GNU_SOURCE /* signalfd, accept4, SOCK_CLOEXEC */

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <nghttp2/nghttp2.h>

#include "http.h"

#define RC_HTTP_MAX_CONNS      64
#define RC_HTTP_MAX_STREAMS    16
#define RC_HTTP_READ_BUF       16384
#define RC_HTTP_WRITE_DEADLINE_MS 5000
#define RC_HTTP_IDLE_TIMEOUT_S 30
#define RC_HTTP_POLL_MS        250
/* Read cap per service round: one connection may not monopolise the
 * loop by streaming forever; the remainder waits for the next poll. */
#define RC_HTTP_MAX_READS_PER_ROUND 64

/* poison kinds — driving the uniforme rejection status */
#define RC_POISON_NONE   0
#define RC_POISON_BODY   1     /* body bound exceeded → 413 */
#define RC_POISON_OTHER  2     /* anything else → 400 */

typedef struct rc_stream rc_stream_t;

/* Process-wide assembled-body budget, shared by every connection of
 * one rc_http_serve() run (single thread — no synchronisation). */
typedef struct {
	size_t cap;
	size_t used; /* sum of body_len over live streams */
} rc_budget_t;

typedef struct {
	const unsigned char *data;
	size_t len;
	size_t off;
	rc_stream_t *owner; /* slot whose resp_done flips on EOF */
} rc_mem_body_t;

/* One request header held as reference-counted nghttp2 buffers. */
typedef struct {
	nghttp2_rcbuf *name;
	nghttp2_rcbuf *value;
} rc_header_rcbuf_t;

/* Per-stream assembly state — one slot from the connection's fixed pool.
 * Headers and pseudo-headers are held reference-counted (incref'd at
 * receipt) and materialised into plain strings once, at dispatch.
 * A submitted response keeps its slot until its provider reports EOF
 * (resp_done) or the stream closes: flow control may hold the tail
 * for an arbitrary time, and the session's provider points into the
 * slot. */
typedef struct rc_stream {
	int32_t stream_id;
	int in_use;
	struct timespec created; /* allocation time — incomplete-stream sweep */
	struct rc_conn *conn;    /* owning connection (budget accounting) */
	int ready;          /* END_STREAM seen — dispatch me */
	int poison;
	int gate_done;      /* body_gate evaluated (first DATA chunk) */
	int drop_body;      /* gate said drop: discard body bytes, no assembly
	                     */
	nghttp2_rcbuf *method_rcbuf;
	nghttp2_rcbuf *path_rcbuf;
	size_t header_count;
	rc_header_rcbuf_t *headers; /* heap array — http-owned */
	unsigned char *body;     /* assembly buffer — http-owned */
	size_t body_len;
	size_t body_cap;
	unsigned char *resp_copy; /* submit-time copy — http-owned */
	rc_mem_body_t mem_body;  /* lives across submit → flush */
	int resp_done;           /* provider reported EOF (or empty body) */
	/* long-lived (SSE) state — set when resp->stream is submitted */
	int streaming;
	rc_http_stream_t *provider; /* http-owned after submit */
	unsigned char *chunk;    /* prefetched chunk — http-owned */
	size_t chunk_len;
	size_t chunk_off;
	int eof;                 /* provider signalled end of stream */
} rc_stream_t;

/* Connection — fd + nghttp2 session + the stream pool. No assembly here. */
typedef struct rc_conn {
	int fd;                      /* -1 = free slot */
	nghttp2_session *session;
	rc_http_handler_t handler;
	void *user;
	rc_http_body_gate_t body_gate;
	size_t max_body;
	rc_budget_t *budget;         /* process-wide assembled-body budget */
	int teardown;                /* pool overflow beyond reject list — drop
	                              */
	struct timespec last_activity;
	rc_stream_t streams[RC_HTTP_MAX_STREAMS];
	int32_t reject[RC_HTTP_MAX_STREAMS]; /* streams refused (pool full) */
	size_t reject_count;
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
	if ((strlen(s) >= sizeof((( struct sockaddr_un * )0)->sun_path) - 1) ||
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
	hostlen = ( size_t )(colon - s);
	if ((hostlen == 0) || (hostlen >= sizeof(out->host))) {
		return -1;
	}
	if ((s[0] == '[') || (strchr(s, ':') != colon)) {
		return -1; /* bracketed/unbracketed IPv6 not supported —
		              plain host/IP only */
	}
	port = strtol(colon + 1, &end, 10);
	if (!end || (*end != '\0') || (port < 1) || (port > 65535)) {
		return -1;
	}
	snprintf(out->host, sizeof(out->host), "%.*s", ( int )hostlen, s);
	out->port = ( uint16_t )port;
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

static int
rc_addr_is_loopback(const struct sockaddr *addr)
{
	if (addr->sa_family == AF_INET) {
		struct sockaddr_in in;

		memcpy(&in, addr, sizeof(in));
		return (ntohl(in.sin_addr.s_addr) >> 24) == 127;
	}
	if (addr->sa_family == AF_INET6) {
		struct sockaddr_in6 in6;

		memcpy(&in6, addr, sizeof(in6));
		return IN6_IS_ADDR_LOOPBACK(&in6.sin6_addr);
	}
	return 0;
}

int
rc_http_bind_is_local(const rc_http_bind_t *bind)
{
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	struct addrinfo *p;
	char port_buf[8];
	int local = 1;

	if (!bind) {
		return 0;
	}
	if (bind->kind == RC_BIND_UNIX) {
		return 1; /* socket files are local by construction */
	}
	snprintf(port_buf, sizeof(port_buf), "%u", ( unsigned int )bind->port);
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(bind->host, port_buf, &hints, &res) != 0) {
		return 0; /* fail closed: unresolvable is not proven local */
	}
	for (p = res; p != NULL; p = p->ai_next) {
		if (!rc_addr_is_loopback(p->ai_addr)) {
			local = 0;
			break;
		}
	}
	freeaddrinfo(res);
	return local;
}

/* ------------------------------------------------------------------ */
/* stream allocator                                                    */
/* ------------------------------------------------------------------ */

static rc_stream_t *
rc_stream_find(rc_conn_t *c, int32_t id)
{
	size_t i;

	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (c->streams[i].in_use && (c->streams[i].stream_id == id)) {
			return &c->streams[i];
		}
	}
	return NULL;
}

static void
rc_stream_init(rc_conn_t *conn, rc_stream_t *s, int32_t id)
{
	memset(s, 0, sizeof(*s));
	s->in_use = 1;
	s->stream_id = id;
	s->conn = conn;
	clock_gettime(CLOCK_MONOTONIC, &s->created);
	s->headers = malloc(RC_HTTP_MAX_HEADERS *
		    sizeof(rc_header_rcbuf_t));
	if (!s->headers) {
		s->poison = RC_POISON_OTHER; /* uniforme reject at dispatch */
	}
}

static rc_stream_t *
rc_stream_alloc(rc_conn_t *c, int32_t id)
{
	size_t i;

	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (c->streams[i].in_use && (c->streams[i].stream_id == id)) {
			return &c->streams[i]; /* already assembling — caller
			                          decides */
		}
	}
	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (!c->streams[i].in_use) {
			rc_stream_init(c, &c->streams[i], id);
			return &c->streams[i];
		}
	}
	return NULL;
}

/* Drop every reference this stream took on nghttp2 buffers. Called
 * exactly once, from rc_stream_release() — always before the session
 * that owns the buffers is destroyed (rc_conn_teardown releases
 * streams before nghttp2_session_del()). */
static void
rc_decref_stream_headers(rc_stream_t *s)
{
	size_t i;

	if (s->method_rcbuf) {
		nghttp2_rcbuf_decref(s->method_rcbuf);
		s->method_rcbuf = NULL;
	}
	if (s->path_rcbuf) {
		nghttp2_rcbuf_decref(s->path_rcbuf);
		s->path_rcbuf = NULL;
	}
	if (s->headers) {
		for (i = 0; i < s->header_count; i++) {
			nghttp2_rcbuf_decref(s->headers[i].name);
			nghttp2_rcbuf_decref(s->headers[i].value);
		}
	}
	s->header_count = 0;
}

/* Dispose of a provider taken over by http. When on_close is set it
 * owns provider->user (it frees it); otherwise http frees the user
 * itself. Always frees the provider struct. Exactly once per provider:
 * the caller NULLs s->provider / the slot is memset afterwards. */
static void
rc_provider_dispose(rc_http_stream_t *provider)
{
	if (!provider) {
		return;
	}
	if (provider->on_close) {
		provider->on_close(provider->user);
	} else {
		free(provider->user);
	}
	free(provider);
}

/* Free the assembled body, returning its bytes to the global budget.
 * Every body free goes through here so the budget never leaks. */
static void
rc_stream_free_body(rc_stream_t *s)
{
	if (s->body_len && s->conn && s->conn->budget &&
	        (s->conn->budget->used >= s->body_len)) {
		s->conn->budget->used -= s->body_len;
	}
	free(s->body);
	s->body = NULL;
	s->body_len = 0;
}

/* Release the slot completely — heap + assembly + submit artifacts.
 * Idempotent: a second call on a cleared slot is a no-op. A live SSE
 * provider is closed via on_close (which owns its user) then freed. */
static void
rc_stream_release(rc_stream_t *s)
{
	if (!s->in_use) {
		return;
	}
	if (s->provider) {
		rc_provider_dispose(s->provider);
		s->provider = NULL;
	}
	rc_decref_stream_headers(s);
	free(s->headers);
	rc_stream_free_body(s);
	free(s->resp_copy);
	free(s->chunk);
	memset(s, 0, sizeof(*s));
}

/* ------------------------------------------------------------------ */
/* assembly                                                            */
/* ------------------------------------------------------------------ */

static int
rc_assembly_header(rc_stream_t *s, nghttp2_rcbuf *name, nghttp2_rcbuf *value)
{
	nghttp2_vec nv;
	nghttp2_vec vv;
	rc_header_rcbuf_t *h;

	/* Bounds enforced before incref: an oversize field poisons the
	 * stream and is not kept — the library drops its own reference
	 * when the callback returns. */
	if (!s->headers || (s->header_count >= RC_HTTP_MAX_HEADERS)) {
		return RC_POISON_OTHER;
	}
	nv = nghttp2_rcbuf_get_buf(name);
	vv = nghttp2_rcbuf_get_buf(value);
	if ((nv.len >= RC_HTTP_NAME_MAX) || (vv.len >= RC_HTTP_VALUE_MAX)) {
		return RC_POISON_OTHER;
	}
	h = &s->headers[s->header_count];
	nghttp2_rcbuf_incref(name);
	nghttp2_rcbuf_incref(value);
	h->name = name;
	h->value = value;
	s->header_count++;
	return RC_POISON_NONE;
}

/* Keep a pseudo-header value reference-counted, replacing any earlier
 * one (last wins, as with the former bounded copy). */
static int
rc_keep_pseudo(nghttp2_rcbuf **slot, nghttp2_rcbuf *value, size_t cap)
{
	nghttp2_vec vv = nghttp2_rcbuf_get_buf(value);

	if (vv.len >= cap) {
		return RC_POISON_OTHER;
	}
	if (*slot) {
		nghttp2_rcbuf_decref(*slot);
	}
	nghttp2_rcbuf_incref(value);
	*slot = value;
	return RC_POISON_NONE;
}

static int
rc_assembly_pseudo(rc_stream_t *s, nghttp2_rcbuf *name, nghttp2_rcbuf *value)
{
	nghttp2_vec nv = nghttp2_rcbuf_get_buf(name);

	if ((nv.len == 7) && (memcmp(nv.base, ":method", 7) == 0)) {
		return rc_keep_pseudo(&s->method_rcbuf, value,
			    RC_HTTP_METHOD_MAX);
	}
	if ((nv.len == 5) && (memcmp(nv.base, ":path", 5) == 0)) {
		return rc_keep_pseudo(&s->path_rcbuf, value, RC_HTTP_PATH_MAX);
	}
	return RC_POISON_NONE; /* other pseudo-headers ignored */
}

static int
rc_assembly_body(rc_stream_t *s, const uint8_t *data, size_t len,
	size_t max_body)
{
	size_t need;
	size_t new_cap;
	unsigned char *nb;

	if (s->body_len + len > max_body) {
		return RC_POISON_BODY;
	}
	need = s->body_len + len;
	if (need <= s->body_cap) {
		memcpy(s->body + s->body_len, data, len);
		s->body_len = need;
		return RC_POISON_NONE;
	}
	new_cap = s->body_cap ? s->body_cap : 4096;
	while (new_cap < need) {
		new_cap *= 2;
	}
	nb = realloc(s->body, new_cap);
	if (!nb) {
		return RC_POISON_OTHER;
	}
	s->body = nb;
	s->body_cap = new_cap;
	memcpy(s->body + s->body_len, data, len);
	s->body_len = need;
	return RC_POISON_NONE;
}

/* ------------------------------------------------------------------ */
/* materialisation                                                     */
/* ------------------------------------------------------------------ */

/* Materialise one reference-counted buffer into a bounded string.
 * A NULL rcbuf materialises as the empty string. */
static int
rc_materialize_rcbuf(char *dst, size_t dst_cap, nghttp2_rcbuf *rcbuf)
{
	nghttp2_vec v;

	if (!rcbuf) {
		dst[0] = '\0';
		return 0;
	}
	v = nghttp2_rcbuf_get_buf(rcbuf);
	return rc_copy_bounded(dst, dst_cap, v.base, v.len);
}

static int
rc_materialize_headers(rc_stream_t *s, rc_http_request_t *req)
{
	size_t i;

	req->header_count = s->header_count;
	for (i = 0; i < s->header_count; i++) {
		if ((rc_materialize_rcbuf(req->headers[i].name,
			    sizeof(req->headers[i].name),
			    s->headers[i].name) != 0) ||
		        (rc_materialize_rcbuf(req->headers[i].value,
				    sizeof(req->headers[i].value),
				    s->headers[i].value) != 0)) {
			return -1;
		}
	}
	return 0;
}

/* Materialise method/path/headers (body untouched — caller fills it).
 * Used at dispatch and, for the body gate, on the first DATA chunk. */
static int
rc_materialize_request(rc_stream_t *s, rc_http_request_t *req)
{
	if ((rc_materialize_rcbuf(req->method, sizeof(req->method),
		    s->method_rcbuf) != 0) ||
	        (rc_materialize_rcbuf(req->path, sizeof(req->path),
			    s->path_rcbuf) != 0)) {
		return -1;
	}
	return rc_materialize_headers(s, req);
}

/* ------------------------------------------------------------------ */
/* nghttp2 callbacks                                                   */
/* ------------------------------------------------------------------ */

static int
rc_on_begin_headers(nghttp2_session *session, const nghttp2_frame *frame,
	void *user_data)
{
	rc_conn_t *c = ( rc_conn_t * )user_data;
	rc_stream_t *s = rc_stream_alloc(c, frame->hd.stream_id);

	( void )session;
	if (!s) {
		/* pool full — refuse this stream; other streams survive */
		if (c->reject_count < RC_HTTP_MAX_STREAMS) {
			c->reject[c->reject_count++] = frame->hd.stream_id;
		} else {
			c->teardown = 1; /* reject list exhausted — drop the
			                    connection */
		}
	}
	return 0;
}

static int
rc_on_header2(nghttp2_session *session, const nghttp2_frame *frame,
	nghttp2_rcbuf *name, nghttp2_rcbuf *value, uint8_t flags,
	void *user_data)
{
	rc_conn_t *c = ( rc_conn_t * )user_data;
	rc_stream_t *s;
	nghttp2_vec nv;
	int poison;

	( void )session;
	( void )flags;
	s = rc_stream_find(c, frame->hd.stream_id);
	if (!s || s->ready) {
		return 0;
	}
	nv = nghttp2_rcbuf_get_buf(name);
	if ((nv.len >= 1) && (nv.base[0] == ':')) {
		poison = rc_assembly_pseudo(s, name, value);
	} else {
		poison = rc_assembly_header(s, name, value);
	}
	if ((poison != RC_POISON_NONE) && (s->poison == RC_POISON_NONE)) {
		s->poison = poison;
	}
	return 0;
}

/* Global budget: per-stream bounds alone allow
 * MAX_CONNS * MAX_STREAMS * max_body assembled at once. */
static int
rc_body_within_budget(rc_conn_t *c, size_t len)
{
	return !c->budget || (c->budget->used + len <= c->budget->cap);
}

/* Budget-check, assemble and account one DATA chunk. Returns a
 * poison kind (RC_POISON_NONE on success). */
static int
rc_stream_append_body(rc_conn_t *c, rc_stream_t *s, const uint8_t *data,
	size_t len)
{
	int poison;

	if (!rc_body_within_budget(c, len)) {
		return RC_POISON_BODY;
	}
	poison = rc_assembly_body(s, data, len, c->max_body);
	if (poison != RC_POISON_NONE) {
		return poison;
	}
	if (c->budget) {
		c->budget->used += len;
	}
	return RC_POISON_NONE;
}

static int
rc_on_data_chunk(nghttp2_session *session, uint8_t flags, int32_t stream_id,
	const uint8_t *data, size_t len, void *user_data)
{
	rc_conn_t *c = ( rc_conn_t * )user_data;
	rc_stream_t *s;
	int poison;

	( void )session;
	( void )flags;
	s = rc_stream_find(c, stream_id);
	if (!s || s->ready || (s->poison != RC_POISON_NONE) ||
	        s->drop_body) {
		return 0;
	}
	if (!s->gate_done) {
		s->gate_done = 1;
		if (c->body_gate) {
			rc_http_request_t gate_req;

			/* Headers are complete before the first DATA
			 * chunk — evaluate the gate on them now, so a
			 * refused body is never assembled. */
			memset(&gate_req, 0, sizeof(gate_req));
			if (rc_materialize_request(s, &gate_req) != 0) {
				s->poison = RC_POISON_OTHER;
				return 0;
			}
			if (c->body_gate(&gate_req, c->user) == 0) {
				s->drop_body = 1;
				return 0;
			}
		}
	}
	poison = rc_stream_append_body(c, s, data, len);
	if (poison != RC_POISON_NONE) {
		s->poison = poison;
	}
	return 0;
}

static int
rc_on_frame_recv(nghttp2_session *session, const nghttp2_frame *frame,
	void *user_data)
{
	rc_conn_t *c = ( rc_conn_t * )user_data;
	rc_stream_t *s;

	( void )session;
	if (frame->hd.type == NGHTTP2_RST_STREAM) {
		/* Peer reset: nghttp2 stops calling the data provider for
		 * this stream, so a memory response's slot may go now.
		 * An SSE provider is left to on_stream_close, which is
		 * the single cleanup path for long-lived streams. */
		s = rc_stream_find(c, frame->hd.stream_id);
		if (s && !s->streaming) {
			rc_stream_release(s);
		}
		return 0;
	}
	if (frame->hd.flags & NGHTTP2_FLAG_END_STREAM) {
		s = rc_stream_find(c, frame->hd.stream_id);
		if (s && !s->ready) {
			s->ready = 1;
		}
	}
	return 0;
}

static int
rc_on_error(nghttp2_session *session, const char *msg, size_t len,
	void *user_data)
{
	( void )session;
	( void )user_data;
	fprintf(stderr, "restconf: nghttp2: %.*s\n", ( int )len, msg);
	return 0;
}

static nghttp2_ssize
rc_dummy_send(nghttp2_session *session, const uint8_t *data, size_t length,
	int flags, void *user_data)
{
	( void )session;
	( void )data;
	( void )length;
	( void )flags;
	( void )user_data;
	return NGHTTP2_ERR_WOULDBLOCK;
}

/* ------------------------------------------------------------------ */
/* response                                                            */
/* ------------------------------------------------------------------ */

static nghttp2_ssize
rc_mem_read(nghttp2_session *session, int32_t stream_id, uint8_t *buf,
	size_t length,
	uint32_t *data_flags, nghttp2_data_source *source, void *user_data)
{
	rc_mem_body_t *mb = ( rc_mem_body_t * )source->ptr;
	size_t remaining;
	size_t n;

	( void )session;
	( void )stream_id;
	( void )user_data;
	remaining = mb->len - mb->off;
	n = (length < remaining) ? length : remaining;
	memcpy(buf, mb->data + mb->off, n);
	mb->off += n;
	*data_flags = (mb->off >=
	        mb->len) ? NGHTTP2_DATA_FLAG_EOF : NGHTTP2_DATA_FLAG_NONE;
	if ((*data_flags == NGHTTP2_DATA_FLAG_EOF) && mb->owner) {
		mb->owner->resp_done = 1;
	}
	return ( nghttp2_ssize )n;
}

static void
rc_stream_serve_chunk(rc_stream_t *s, uint8_t *buf, size_t length,
	uint32_t *data_flags, size_t *n_out)
{
	size_t remaining = s->chunk_len - s->chunk_off;
	size_t n = (length < remaining) ? length : remaining;

	memcpy(buf, s->chunk + s->chunk_off, n);
	s->chunk_off += n;
	*data_flags = (s->chunk_off >= s->chunk_len && s->eof) ?
	        NGHTTP2_DATA_FLAG_EOF : NGHTTP2_DATA_FLAG_NONE;
	*n_out = n;
}

/* SSE read callback: serve the prefetched chunk; when nothing is
 * ready, pull once — defer if still empty (resumed by the pump), EOF
 * when the provider signals the end. */
static nghttp2_ssize
rc_stream_read(nghttp2_session *session, int32_t stream_id, uint8_t *buf,
	size_t length, uint32_t *data_flags, nghttp2_data_source *source,
	void *user_data)
{
	rc_stream_t *s = ( rc_stream_t * )source->ptr;
	size_t n = 0;

	( void )session;
	( void )stream_id;
	( void )user_data;
	if (s->chunk_off < s->chunk_len) {
		rc_stream_serve_chunk(s, buf, length, data_flags, &n);
		return ( nghttp2_ssize )n;
	}
	if (!s->provider || !s->provider->next) {
		*data_flags = NGHTTP2_DATA_FLAG_EOF;
		return 0;
	}
	switch (s->provider->next(s->provider->user, &s->chunk,
		    &s->chunk_len)) {
	case 1:
		if (s->chunk_len == 0) {
			return NGHTTP2_ERR_DEFERRED;
		}
		s->chunk_off = 0;
		rc_stream_serve_chunk(s, buf, length, data_flags, &n);
		return ( nghttp2_ssize )n;
	case -1:
		s->eof = 1;
		*data_flags = NGHTTP2_DATA_FLAG_EOF;
		return 0;
	default:
		return NGHTTP2_ERR_DEFERRED;
	}
}

static int
rc_on_stream_close(nghttp2_session *session, int32_t stream_id,
	uint32_t app_error_code, void *user_data)
{
	rc_conn_t *c = ( rc_conn_t * )user_data;
	rc_stream_t *s = rc_stream_find(c, stream_id);

	( void )session;
	( void )app_error_code;
	/* Single cleanup path for every closed stream (normal EOF,
	 * RST_STREAM, connection drop). rc_stream_release is
	 * idempotent, so a slot already freed by the RST fast path or
	 * the dispatch post-flush pass is untouched. */
	if (s) {
		rc_stream_release(s);
	}
	return 0;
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
rc_build_nva(const rc_http_response_t *resp, nghttp2_nv *nva, size_t max,
	char *status_buf, size_t status_cap)
{
	size_t nv = 0;
	size_t i;

	snprintf(status_buf, status_cap, "%d", resp->status);
	if (nv < max) {
		nva[nv].name = ( uint8_t * )":status";
		nva[nv].value = ( uint8_t * )status_buf;
		nva[nv].namelen = 7;
		nva[nv].valuelen = strlen(status_buf);
		nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
		nv++;
	}
	for (i = 0; i < resp->header_count && nv < max; i++) {
		const rc_http_header_t *h = &resp->headers[i];

		if (h->name[0] == ':') {
			continue; /* router must not set pseudo-headers — skip
			             defensively */
		}
		nva[nv].name = ( uint8_t * )h->name;
		nva[nv].value = ( uint8_t * )h->value;
		nva[nv].namelen = strlen(h->name);
		nva[nv].valuelen = strlen(h->value);
		nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
		nv++;
	}
	return nv;
}

static void
rc_submit_stream_response(rc_conn_t *c, rc_stream_t *s,
	const rc_http_response_t *resp)
{
	nghttp2_nv nva[RC_HTTP_MAX_RESP_HEADERS + 2];
	char status_buf[16];
	size_t nv;
	nghttp2_data_provider2 prd;

	/* long-lived response: no content-length (unknown length); the
	 * provider pulls chunks as they arrive, deferring when empty */
	nv = rc_build_nva(resp, nva, sizeof(nva) / sizeof(nva[0]), status_buf,
		    sizeof(status_buf));
	s->streaming = 1;
	s->provider = resp->stream; /* http owns it now */
	s->resp_done = 0;
	s->chunk = NULL;
	s->chunk_len = 0;
	s->chunk_off = 0;
	s->eof = 0;
	prd.source.ptr = s;
	prd.read_callback = rc_stream_read;
	if (nghttp2_submit_response2(c->session, s->stream_id, nva, nv,
		    &prd) != 0) {
		/* Provider never attached: dispose it here — no
		 * on_stream_close will clean it up. */
		rc_provider_dispose(s->provider);
		s->provider = NULL;
		s->streaming = 0;
		s->resp_done = 1;
	}
}

/* Append a content-length header when the router did not set one. */
static size_t
rc_append_content_length(const rc_http_response_t *resp, nghttp2_nv *nva,
	size_t nv, size_t max, char *cl_buf, size_t cl_cap, rc_stream_t *s)
{
	if (rc_has_content_length(resp) || (nv >= max)) {
		return nv;
	}
	snprintf(cl_buf, cl_cap, "%zu",
		s->resp_copy ? resp->body_len : 0);
	nva[nv].name = ( uint8_t * )"content-length";
	nva[nv].value = ( uint8_t * )cl_buf;
	nva[nv].namelen = 14;
	nva[nv].valuelen = strlen(cl_buf);
	nva[nv].flags = NGHTTP2_NV_FLAG_NONE;
	return nv + 1;
}

/* Submit a bounded memory response: copy the router body into the
 * slot, arm the mem provider, submit. resp_done flips on EOF (or at
 * once for an empty body / a rejected submit). */
static void
rc_submit_mem_response(rc_conn_t *c, rc_stream_t *s,
	const rc_http_response_t *resp)
{
	nghttp2_nv nva[RC_HTTP_MAX_RESP_HEADERS + 2];
	char status_buf[16];
	char cl_buf[24];
	size_t nv;
	nghttp2_data_provider2 prd;

	/* copy the router body — submit copies the provider, flush dereferences
	   it */
	free(s->resp_copy);
	s->resp_copy = NULL;
	if (resp->body && (resp->body_len > 0)) {
		s->resp_copy = malloc(resp->body_len);
		if (s->resp_copy) {
			memcpy(s->resp_copy, resp->body, resp->body_len);
		}
	}
	nv = rc_build_nva(resp, nva, sizeof(nva) / sizeof(nva[0]), status_buf,
		    sizeof(status_buf));
	nv = rc_append_content_length(resp, nva, nv,
		    sizeof(nva) / sizeof(nva[0]), cl_buf, sizeof(cl_buf), s);
	s->mem_body.data = s->resp_copy;
	s->mem_body.len = s->resp_copy ? resp->body_len : 0;
	s->mem_body.off = 0;
	s->mem_body.owner = s;
	s->resp_done = (s->mem_body.len == 0);
	prd.source.ptr = &s->mem_body;
	prd.read_callback = rc_mem_read;
	if ((s->mem_body.len > 0) &&
	        (nghttp2_submit_response2(c->session, s->stream_id, nva, nv,
			    &prd) != 0)) {
		/* Provider never attached: the copy is orphaned. */
		free(s->resp_copy);
		s->resp_copy = NULL;
		s->mem_body.data = NULL;
		s->mem_body.len = 0;
		s->resp_done = 1;
	} else if (s->mem_body.len == 0) {
		( void )nghttp2_submit_response2(c->session, s->stream_id,
			nva, nv, NULL);
	}
}

static void
rc_submit_response(rc_conn_t *c, rc_stream_t *s, const rc_http_response_t *resp)
{
	if (resp->stream) {
		rc_submit_stream_response(c, s, resp);
		return;
	}
	rc_submit_mem_response(c, s, resp);
}

static void
rc_send_uniforme(rc_conn_t *c, rc_stream_t *s, int status)
{
	rc_http_response_t resp;

	memset(&resp, 0, sizeof(resp));
	resp.status = status;
	rc_submit_response(c, s, &resp);
}

/* ------------------------------------------------------------------ */
/* write                                                               */
/* ------------------------------------------------------------------ */

/* Wait for the socket to become writable before the absolute
 * deadline. Returns 0 to retry the write, -1 on timeout/error. */
static int
rc_write_wait_writable(rc_conn_t *c, const struct timespec *deadline)
{
	struct pollfd p;
	struct timespec now;
	int r;
	int timeout_ms;

	clock_gettime(CLOCK_MONOTONIC, &now);
	timeout_ms = ( int )((deadline->tv_sec - now.tv_sec) * 1000 +
	        (deadline->tv_nsec - now.tv_nsec) / 1000000L);
	if (timeout_ms <= 0) {
		return -1;
	}
	p.fd = c->fd;
	p.events = POLLOUT;
	p.revents = 0;
	r = poll(&p, 1, timeout_ms);
	if ((r < 0) && (errno == EINTR)) {
		return 0; /* retry against the same deadline */
	}
	return (r <= 0) ? -1 : 0;
}

static int
rc_write(rc_conn_t *c, const uint8_t *data, size_t len)
{
	size_t off = 0;
	struct timespec deadline;

	/* Absolute deadline: re-arming the poll timeout on every EAGAIN
	 * lets a continuously-writable-but-never-drained socket hold
	 * the loop forever. */
	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_sec += RC_HTTP_WRITE_DEADLINE_MS / 1000;
	deadline.tv_nsec += (RC_HTTP_WRITE_DEADLINE_MS % 1000) * 1000000L;
	if (deadline.tv_nsec >= 1000000000L) {
		deadline.tv_sec++;
		deadline.tv_nsec -= 1000000000L;
	}
	while (off < len) {
		ssize_t w = write(c->fd, data + off, len - off);

		if (w > 0) {
			off += ( size_t )w;
			continue;
		}
		if ((w < 0) && (errno == EINTR)) {
			continue;
		}
		if ((w < 0) && (errno == EAGAIN)) {
			if (rc_write_wait_writable(c, &deadline) != 0) {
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
		if (rc_write(c, out, ( size_t )n) != 0) {
			return -1;
		}
	}
}

/* ------------------------------------------------------------------ */
/* dispatch                                                            */
/* ------------------------------------------------------------------ */

static void
rc_dispatch_uniforme(rc_conn_t *c, rc_stream_t *s, int status)
{
	rc_stream_free_body(s);
	rc_send_uniforme(c, s, status);
}

/* Validate a handler response against the stream/body contract.
 * Returns 0 when submittable, else the uniform status to send
 * (the caller frees resp.body; a rejected provider is disposed
 * here, so no subscription leaks). */
/* A stream must be the only payload, and precondition answers
 * (304/412) carry no stream. Disposes a rejected provider so its
 * subscription never leaks. Returns 0 when the stream is usable. */
static int
rc_dispatch_check_stream(rc_http_response_t *resp)
{
	if (!resp->stream) {
		return 0;
	}
	if ((resp->body || (resp->body_len > 0)) ||
	        (resp->status == 304) || (resp->status == 412)) {
		rc_provider_dispose(resp->stream);
		resp->stream = NULL;
		return -1;
	}
	return 0;
}

static int
rc_dispatch_check_response(rc_conn_t *c, rc_http_response_t *resp, int rc)
{
	if ((rc != 0) || (resp->status < 100) || (resp->status > 599)) {
		return 500;
	}
	if (rc_dispatch_check_stream(resp) != 0) {
		return 500;
	}
	if (resp->body && (resp->body_len > c->max_body)) {
		/* §7 — too-big réponse → 400 (uniforme ; pas de fuite
		   d'interne) */
		return 400;
	}
	return 0;
}

static void
rc_dispatch_handler(rc_conn_t *c, rc_stream_t *s, const rc_http_request_t *req)
{
	rc_http_response_t resp;
	int rc;
	int bad;

	memset(&resp, 0, sizeof(resp));
	rc = c->handler(req, &resp, c->user);
	rc_stream_free_body(s);
	bad = rc_dispatch_check_response(c, &resp, rc);
	if (bad) {
		free(resp.body);
		rc_send_uniforme(c, s, bad);
		return;
	}

	rc_submit_response(c, s, &resp);
	free(resp.body);  /* submit copied it synchronously — router's buffer is
	                     ours now */
	/* Exactly one dispatch per stream: without this, the next
	 * read round re-dispatches the still-ready slot and submits
	 * a second response on the open stream. The slot itself
	 * stays until EOF (resp_done) or on_stream_close. */
	s->ready = 0;
}

static void
rc_dispatch_stream(rc_conn_t *c, rc_stream_t *s)
{
	rc_http_request_t req;

	memset(&req, 0, sizeof(req));
	if (rc_materialize_request(s, &req) != 0) {
		rc_dispatch_uniforme(c, s, 400);
		return;
	}
	if ((s->poison != RC_POISON_NONE) || (req.method[0] == '\0') ||
	        (req.path[0] == '\0')) {
		int status = (s->poison == RC_POISON_BODY) ? 413 : 400;

		rc_dispatch_uniforme(c, s, status);
		return;
	}
	/* Dropped pre-auth: handler sees an empty body - it re-validates
	 * and answers the uniform 401 at END_STREAM. */
	req.body = s->drop_body ? NULL : s->body; /* http-owned - no free */
	req.body_len = s->drop_body ? 0 : s->body_len;

	rc_dispatch_handler(c, s, &req);
}

static void rc_conn_teardown(rc_conn_t *c); /* defined below */

/* Only release slots whose provider has reported EOF. A response
 * larger than the flow-control window keeps its slot (and resp_copy)
 * until a WINDOW_UPDATE lets the tail out; releasing earlier would
 * free memory the session's provider still reads. */
static void
rc_release_done_slots(rc_conn_t *c)
{
	size_t i;

	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (c->streams[i].in_use && c->streams[i].ready &&
		        !c->streams[i].streaming && c->streams[i].resp_done) {
			rc_stream_release(&c->streams[i]);
		}
	}
}

/* Refuse pool-overflow streams, dispatch every ready stream, flush once.
 * Assembly slots are released only after the flush dereferences them. */
static void
rc_conn_dispatch_ready(rc_conn_t *c)
{
	size_t i;

	for (i = 0; i < c->reject_count; i++) {
		nghttp2_submit_rst_stream(c->session, NGHTTP2_FLAG_NONE,
			c->reject[i], ( uint32_t )NGHTTP2_ERR_REFUSED_STREAM);
	}
	c->reject_count = 0;

	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (c->streams[i].in_use && c->streams[i].ready) {
			rc_dispatch_stream(c, &c->streams[i]);
		}
	}
	if (rc_flush(c) != 0) {
		/* Write side dead: drop the whole connection. Slots
		 * (including a partially-sent provider) are released
		 * by the teardown, not left to a dead session. */
		rc_conn_teardown(c);
		return;
	}
	rc_release_done_slots(c);
}

/* ------------------------------------------------------------------ */
/* connection lifecycle                                                */
/* ------------------------------------------------------------------ */

static void
rc_conn_teardown(rc_conn_t *c)
{
	size_t i;

	for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
		if (c->streams[i].in_use) {
			rc_stream_release(&c->streams[i]);
		}
	}
	c->reject_count = 0;
	c->teardown = 0;
	if (c->session) {
		nghttp2_session_del(c->session);
		c->session = NULL;
	}
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
}

static int
rc_conn_read_loop(rc_conn_t *c)
{
	uint8_t buf[RC_HTTP_READ_BUF];
	size_t reads = 0;

	for ( ;; ) {
		ssize_t n;

		/* One connection gets a bounded share of this poll round;
		 * the rest is picked up next round, so a streaming peer
		 * cannot starve the other connections. */
		if (reads >= RC_HTTP_MAX_READS_PER_ROUND) {
			return 0;
		}
		reads++;
		n = read(c->fd, buf, sizeof(buf));

		if (n > 0) {
			size_t off = 0;

			while (off < ( size_t )n) {
				ssize_t processed =
				        nghttp2_session_mem_recv(c->session,
					    buf + off, ( size_t )n - off);

				if (processed <= 0) {
					return -1;
				}
				off += ( size_t )processed;
			}
			clock_gettime(CLOCK_MONOTONIC, &c->last_activity);
			rc_conn_dispatch_ready(c);
			if (c->teardown) {
				return -1;
			}
			continue;
		}
		if (n == 0) {
			return -1; /* peer gone */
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
		return;
	}
	/* alive — stay in the table for the next poll round */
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
	nghttp2_session_callbacks_set_on_begin_headers_callback(cbs,
		rc_on_begin_headers);
	nghttp2_session_callbacks_set_on_header_callback2(cbs,
		rc_on_header2);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs,
		rc_on_data_chunk);
	nghttp2_session_callbacks_set_on_frame_recv_callback(cbs,
		rc_on_frame_recv);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs,
		rc_on_stream_close);
	nghttp2_session_callbacks_set_error_callback(cbs, rc_on_error);
	nghttp2_session_callbacks_set_send_callback2(cbs, rc_dummy_send);
	if (nghttp2_session_server_new(&c->session, cbs, c) != 0) {
		nghttp2_session_callbacks_del(cbs);
		c->session = NULL;
		return -1;
	}
	nghttp2_session_callbacks_del(cbs); /* session copies members */

	/* emit the server preface (SETTINGS) immediately — the client blocks
	 * on it before sending anything. nghttp2 does not queue one on its
	 * own for a server; submit it explicitly. Advertised concurrency
	 *   matches
	 * the stream pool — overflow is refused with RST, not hoped away. */
	{
		nghttp2_settings_entry iv[1] = {
			{
				NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS,
				RC_HTTP_MAX_STREAMS
			}
		};

		if (nghttp2_submit_settings(c->session, NGHTTP2_FLAG_NONE, iv,
			    1) != 0) {
			nghttp2_session_del(c->session);
			c->session = NULL;
			return -1;
		}
	}
	return 0;
}

static int
rc_conn_accept(rc_conn_t *conns, int listen_fd, rc_budget_t *budget,
	size_t max, size_t max_body, rc_http_handler_t handler, void *user,
	rc_http_body_gate_t body_gate)
{
	struct sockaddr_storage ss;
	socklen_t sl = sizeof(ss);
	int fd;
	size_t i;

	fd = accept4(listen_fd, ( struct sockaddr * )&ss, &sl,
		    SOCK_NONBLOCK | SOCK_CLOEXEC);
	if (fd < 0) {
		if ((errno == EINTR) || (errno == EAGAIN)) {
			return 0;
		}
		return -1;
	}
	for (i = 0; i < max; i++) {
		if (conns[i].fd >= 0) {
			continue;
		}
		memset(&conns[i].streams, 0, sizeof(conns[i].streams));
		conns[i].reject_count = 0;
		conns[i].teardown = 0;
		conns[i].fd = fd;
		conns[i].handler = handler;
		conns[i].user = user;
		conns[i].body_gate = body_gate;
		conns[i].max_body = max_body;
		conns[i].budget = budget;
		clock_gettime(CLOCK_MONOTONIC, &conns[i].last_activity);

		if (rc_conn_setup_session(&conns[i]) != 0) {
			close(fd);
			conns[i].fd = -1;
			conns[i].session = NULL;
			return -1;
		}
		if (rc_flush(&conns[i]) != 0) {
			fprintf(stderr, "restconf: accept flush failed fd=%d\n",
				conns[i].fd);
			rc_conn_teardown(&conns[i]);
			return 1;
		}
		return 1;
	}
	close(fd); /* table full — drop */
	return 0;
}

/* ------------------------------------------------------------------ */
/* listen                                                              */
/* ------------------------------------------------------------------ */

static int
rc_listen_tcp_one(const struct addrinfo *res, uint16_t port)
{
	int fd = socket(res->ai_family,
		    res->ai_socktype | SOCK_CLOEXEC, res->ai_protocol);

	if (fd < 0) {
		return -1;
	}
	if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &( int ) {1},
		    sizeof(int)) < 0) {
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
	( void )port;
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

	snprintf(port_buf, sizeof(port_buf), "%u", ( unsigned int )b->port);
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

/* Remove a stale socket left by our own previous run. Refuse to
 * clobber anything that is not a socket owned by our euid. */
static int
rc_listen_unix_clear_stale(const char *path)
{
	struct stat st;

	if (access(path, F_OK) != 0) {
		return 0;
	}
	if ((stat(path, &st) != 0) || !S_ISSOCK(st.st_mode) ||
	        (st.st_uid != geteuid())) {
		return -1;
	}
	return unlink(path);
}

static int
rc_listen_unix(const char *path)
{
	struct sockaddr_un addr;
	int fd;

	{
		size_t plen = strlen(path);

		if (plen >= sizeof(addr.sun_path)) {
			return -1; /* checked before socket(): no fd to leak */
		}
	}

	if (rc_listen_unix_clear_stale(path) != 0) {
		return -1;
	}
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0) {
		return -1;
	}
	size_t plen = strlen(path);

	if (plen >= sizeof(addr.sun_path)) {
		close(fd);
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	memcpy(addr.sun_path, path, plen);
	addr.sun_path[plen] = '\0';
	if (bind(fd, ( struct sockaddr * )&addr, sizeof(addr)) < 0) {
		close(fd);
		return -1;
	}
	if (listen(fd, 16) < 0) {
		close(fd);
		unlink(path);
		return -1;
	}
	if (chmod(path, 0660) != 0) {
		/* An exposed socket with looser perms is worse than no
		 * server: fail closed. */
		close(fd);
		unlink(path);
		return -1;
	}
	return fd;
}

/* ------------------------------------------------------------------ */
/* serve                                                               */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* signals (signalfd, no handlers)                                     */
/* ------------------------------------------------------------------ */

/* Signals queued in the signalfd: shutdown requests. Everything else
 * is ignored (see rc_ignore_other_signals). */
static void
rc_signal_mask(sigset_t *mask)
{
	sigemptyset(mask);
	sigaddset(mask, SIGHUP);
	sigaddset(mask, SIGINT);
	sigaddset(mask, SIGQUIT);
	sigaddset(mask, SIGTERM);
}

/* Fatal synchronous signals keep their default action: ignoring
 * SIGSEGV/SIGABRT/... would swallow memory errors instead of
 * producing the expected abort/core. SIGKILL/SIGSTOP cannot be
 * caught at all. */
static int
rc_signal_is_fatal(int signo)
{
	static const int fatal[] = {
		SIGKILL, SIGSTOP, SIGABRT, SIGBUS, SIGFPE, SIGILL,
		SIGSEGV, SIGSYS, SIGTRAP, SIGXCPU, SIGXFSZ
#ifdef SIGEMT
		, SIGEMT
#endif
	};
	size_t i;

	for (i = 0; i < sizeof(fatal) / sizeof(fatal[0]); i++) {
		if (signo == fatal[i]) {
			return 1;
		}
	}
	return 0;
}

static void
rc_ignore_other_signals(const sigset_t *handled)
{
	struct sigaction sa;
	int signo;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = SIG_IGN;
	sigemptyset(&sa.sa_mask);
	for (signo = 1; signo < NSIG; signo++) {
		if (rc_signal_is_fatal(signo) ||
		        (sigismember(handled, signo) == 1)) {
			continue;
		}
		sigaction(signo, &sa, NULL);
	}
}

/* Block the handled signals (queued, not delivered) and ignore every
 * other catchable signal. Exported so main() can run it before any
 * thread exists: masks are per-thread, so the sysrepo worker created
 * by rc_router_new() must inherit the blocked mask — otherwise the
 * kernel delivers a shutdown signal to it (default disposition) and
 * the process dies instead of draining the signalfd. */
void
rc_http_block_signals(void)
{
	sigset_t mask;

	rc_signal_mask(&mask);
	rc_ignore_other_signals(&mask);
	( void )sigprocmask(SIG_BLOCK, &mask, NULL);
}

/* Return a non-blocking, close-on-exec signalfd for the signals
 * blocked by rc_http_block_signals(). -1 on failure. */
static int
rc_open_signalfd(void)
{
	sigset_t mask;

	rc_signal_mask(&mask);
	return signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
}

/* Drain every pending signal. Returns 1 if the loop must stop: any
 * signal the hook does not claim (or, with no hook, any signal). */
static int
rc_drain_signalfd(int fd, rc_http_signal_hook_t hook, void *user)
{
	int stop = 0;

	for ( ;; ) {
		struct signalfd_siginfo info;
		ssize_t n = read(fd, &info, sizeof(info));

		if (n < 0) {
			if (errno == EINTR) {
				continue;
			}
			return stop; /* EAGAIN: drained */
		}
		if (( size_t )n != sizeof(info)) {
			return stop;
		}
		if (!hook || (hook(( int )info.ssi_signo, user) == 0)) {
			stop = 1;
		}
	}
}

static size_t
rc_build_pfds(rc_conn_t *conns, struct pollfd *pfds, int listen_fd,
	int signal_fd, size_t *conn_offset_out)
{
	size_t npfds = 0;
	size_t i;

	pfds[npfds].fd = listen_fd;
	pfds[npfds].events = POLLIN;
	pfds[npfds].revents = 0;
	npfds++;
	if (signal_fd >= 0) {
		pfds[npfds].fd = signal_fd;
		pfds[npfds].events = POLLIN;
		pfds[npfds].revents = 0;
		npfds++;
	}
	*conn_offset_out = npfds;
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
rc_serve_iteration(rc_conn_t *conns, struct pollfd *pfds, int listen_fd,
	size_t npfds, size_t max_body, size_t conn_offset,
	rc_budget_t *budget, rc_http_handler_t handler, void *user,
	rc_http_body_gate_t body_gate)
{
	size_t i;
	size_t j;

	if (pfds[0].revents & POLLIN) {
		( void )rc_conn_accept(conns, listen_fd, budget,
			RC_HTTP_MAX_CONNS, max_body, handler, user, body_gate);
	}
	for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
		if (conns[i].fd < 0) {
			continue;
		}
		for (j = conn_offset; j < npfds; j++) {
			if ((pfds[j].fd == conns[i].fd) &&
			        (pfds[j].revents &
			        (POLLIN | POLLHUP | POLLERR))) {
				rc_conn_service(&conns[i]);
				break;
			}
		}
	}
}

/* Prefetch one chunk for one SSE stream; resume if data/EOF arrived.
 * Returns 1 when the connection should be flushed. */
static int
rc_pump_one_stream(rc_conn_t *c, rc_stream_t *s)
{
	int r;

	if (!s->in_use || !s->streaming || !s->provider ||
	        !s->provider->next || (s->chunk_off < s->chunk_len) ||
	        s->eof) {
		return 0;
	}
	free(s->chunk);
	s->chunk = NULL;
	s->chunk_len = 0;
	s->chunk_off = 0;
	r = s->provider->next(s->provider->user, &s->chunk, &s->chunk_len);
	if (r == 1) {
		s->chunk_off = 0;
		( void )nghttp2_session_resume_data(c->session, s->stream_id);
		return 1;
	}
	if (r < 0) {
		s->eof = 1;
		( void )nghttp2_session_resume_data(c->session, s->stream_id);
		return 1;
	}
	return 0;
}

/* Prefetch one chunk per open SSE stream and resume deferred ones.
 * The write deadline (rc_write) still bounds each flush attempt; a
 * stuck client tears the connection down, and the router's bounded
 * queue closes a stream cleanly before that. */
static void
rc_pump_streams(rc_conn_t *conns, size_t max)
{
	size_t ci;
	size_t i;

	for (ci = 0; ci < max; ci++) {
		rc_conn_t *c = &conns[ci];
		int changed = 0;

		if ((c->fd < 0) || !c->session) {
			continue;
		}
		for (i = 0; i < RC_HTTP_MAX_STREAMS; i++) {
			if (rc_pump_one_stream(c, &c->streams[i])) {
				changed = 1;
			}
		}
		if (changed) {
			clock_gettime(CLOCK_MONOTONIC, &c->last_activity);
			if (rc_flush(c) != 0) {
				/* Stuck/broken write side: teardown
				 * releases every provider of this
				 * connection instead of stranding
				 * them on a dead session. */
				rc_conn_teardown(c);
			}
		}
	}
}

/* Any incomplete (never END_STREAM, not streaming) stream older than
 * the timeout means a trickling peer holding headers/body open; the
 * whole connection goes — a slowloris must not pin a slot forever
 * while last_activity keeps refreshing on every dribble. */
static int
rc_stream_stale(const rc_stream_t *s, const struct timespec *now,
	size_t timeout_s)
{
	if (!s->in_use || s->ready || s->streaming) {
		return 0;
	}
	return (now->tv_sec - s->created.tv_sec) >= ( time_t )timeout_s;
}

static void
rc_sweep_idle(rc_conn_t *conns, size_t max, size_t timeout_s)
{
	struct timespec now;
	size_t i;
	size_t j;

	clock_gettime(CLOCK_MONOTONIC, &now);
	for (i = 0; i < max; i++) {
		long elapsed;
		int stale = 0;

		if (conns[i].fd < 0) {
			continue;
		}
		/* Streaming connections refresh last_activity on every
		 * pumped chunk (heartbeat included, 15 s < timeout),
		 * so an idle SSE stream is swept like any other. */
		elapsed = (now.tv_sec - conns[i].last_activity.tv_sec);
		if (elapsed >= ( long )timeout_s) {
			rc_conn_teardown(&conns[i]);
			continue;
		}
		for (j = 0; j < RC_HTTP_MAX_STREAMS; j++) {
			if (rc_stream_stale(&conns[i].streams[j], &now,
				    timeout_s)) {
				stale = 1;
				break;
			}
		}
		if (stale) {
			rc_conn_teardown(&conns[i]);
		}
	}
}

static int
rc_serve_setup(const rc_http_config_t *cfg, size_t *max_body_out,
	rc_budget_t *budget, size_t *idle_timeout_out)
{
	size_t max_body = cfg->max_body ? cfg->max_body :
	        ( size_t )RC_HTTP_MAX_BODY;

	if (max_body > ( size_t )RC_HTTP_MAX_BODY) {
		max_body = ( size_t )RC_HTTP_MAX_BODY;
	}
	*max_body_out = max_body;
	/* The global cap is a hard ceiling even when it is below the
	 * per-stream bound: a stream that alone exceeds it gets 413. */
	budget->cap = cfg->global_body_budget ? cfg->global_body_budget :
	        ( size_t )RC_HTTP_GLOBAL_BODY_BUDGET;
	budget->used = 0;
	*idle_timeout_out = (cfg->idle_timeout_s &&
	        (cfg->idle_timeout_s <= 86400)) ?
	        cfg->idle_timeout_s : RC_HTTP_IDLE_TIMEOUT_S;
	if ((cfg->bind.kind == RC_BIND_TCP) && !cfg->allow_non_loopback &&
	        !rc_http_bind_is_local(&cfg->bind)) {
		fprintf(stderr,
			"restconf: refusing non-loopback bind %s:%u — h2c "
			"must sit behind the TLS-terminating proxy; set "
			"allow-non-loopback to override\n",
			cfg->bind.host, ( unsigned int )cfg->bind.port);
		return -1;
	}
	if (cfg->bind.kind == RC_BIND_UNIX) {
		return rc_listen_unix(cfg->bind.sock_path);
	}
	return rc_listen_tcp(&cfg->bind);
}

/* One poll round: sweep idle connections, wait, drain the signalfd
 * (prompt, handler-free shutdown), then feed async subscriptions,
 * resume SSE streams and serve socket activity. Returns 1 if a
 * pending signal stops the loop, 0 to keep serving. */
static int
rc_serve_once(rc_conn_t *conns, int listen_fd, int signal_fd,
	size_t max_body, rc_budget_t *budget, size_t idle_timeout_s,
	const rc_http_config_t *cfg,
	rc_http_handler_t handler, void *user)
{
	struct pollfd pfds[RC_HTTP_MAX_CONNS + 2];
	size_t npfds;
	size_t conn_offset;
	int r;

	npfds = rc_build_pfds(conns, pfds, listen_fd, signal_fd,
		    &conn_offset);
	rc_sweep_idle(conns, RC_HTTP_MAX_CONNS, idle_timeout_s);

	r = poll(pfds, npfds, RC_HTTP_POLL_MS);
	if (r < 0) {
		return 0; /* EINTR / transient — keep serving */
	}
	if ((signal_fd >= 0) && (pfds[1].revents & POLLIN) &&
	        rc_drain_signalfd(signal_fd, cfg->signal_hook, user)) {
		return 1;
	}

	/* async feed first: drain subscriptions into stream queues,
	 * then resume deferred SSE streams */
	if (cfg->pump) {
		cfg->pump(user);
	}
	rc_pump_streams(conns, RC_HTTP_MAX_CONNS);

	rc_serve_iteration(conns, pfds, listen_fd, npfds, max_body,
		conn_offset, budget, handler, user, cfg->body_gate);
	return 0;
}

static volatile sig_atomic_t rc_stop_requested;

void
rc_http_request_stop(void)
{
	rc_stop_requested = 1;
}

/* Deregister every live connection before freeing the table:
 * sessions are deleted and SSE providers closed, not leaked. */
static void
rc_serve_teardown_all(rc_conn_t *conns)
{
	size_t i;

	for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
		if (conns[i].fd >= 0) {
			rc_conn_teardown(&conns[i]);
		}
	}
}

int
rc_http_serve(const rc_http_config_t *cfg, rc_http_handler_t handler,
	void *user)
{
	rc_conn_t *conns;
	rc_budget_t budget;
	size_t max_body;
	size_t idle_timeout_s;
	int listen_fd;
	int signal_fd;
	size_t i;

	if (!cfg || !handler) {
		return -1;
	}
	/* Block handled signals before listening so any arriving during
	 * setup is queued in the signalfd and drained on the first round,
	 * instead of killing the process before deregistration. A stale
	 * stop request from a previous serve() must not exit at once. */
	rc_stop_requested = 0;
	rc_http_block_signals();
	signal_fd = rc_open_signalfd();
	if (signal_fd < 0) {
		return -1;
	}
	listen_fd = rc_serve_setup(cfg, &max_body, &budget, &idle_timeout_s);
	if (listen_fd < 0) {
		close(signal_fd);
		return -1;
	}
	conns = calloc(RC_HTTP_MAX_CONNS, sizeof(rc_conn_t));
	if (!conns) {
		close(listen_fd);
		close(signal_fd);
		return -1;
	}
	for (i = 0; i < RC_HTTP_MAX_CONNS; i++) {
		conns[i].fd = -1;
	}

	for ( ;; ) {
		if (rc_serve_once(conns, listen_fd, signal_fd, max_body,
			    &budget, idle_timeout_s, cfg,
			    handler, user) || rc_stop_requested) {
			break;
		}
	}
	rc_serve_teardown_all(conns);
	free(conns);
	close(listen_fd);
	close(signal_fd);
	return 0;
}
