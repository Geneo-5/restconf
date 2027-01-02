/*
 * Unit tests — http layer bind spec parsing (tcp:/unix:/bare → TCP).
 * Integration tests — rc_http_serve against a real nghttp2 client:
 * request headers (method/path/regular) delivered intact, oversize
 * header values rejected with the uniform 400.
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <nghttp2/nghttp2.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <criterion/criterion.h>

#include "http.h"

Test(Http, bind_tcp)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("tcp:127.0.0.1:8080", &b), 0,
		"tcp spec accepted");
	cr_assert_eq(b.kind, RC_BIND_TCP, "tcp kind");
	cr_assert_str_eq(b.host, "127.0.0.1", "host");
	cr_assert_eq(b.port, 8080, "port");
}

Test(Http, bind_bare_is_tcp)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080", &b), 0,
		"bare spec accepted");
	cr_assert_eq(b.kind, RC_BIND_TCP, "tcp kind");
	cr_assert_str_eq(b.host, "127.0.0.1", "host");
	cr_assert_eq(b.port, 8080, "port");
}

Test(Http, bind_unix)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("unix:/tmp/restconf.sock", &b), 0,
		"unix spec accepted");
	cr_assert_eq(b.kind, RC_BIND_UNIX, "unix kind");
	cr_assert_str_eq(b.sock_path, "/tmp/restconf.sock", "sock path");
}

Test(Http, bind_unix_relative_rejected)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("unix:restconf.sock", &b), -1,
		"relative unix rejected");
}

Test(Http, bind_missing_colon)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("tcp:127.0.0.1", &b), -1,
		"missing port rejected");
}

Test(Http, bind_empty_host)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind(":8080", &b), -1,
		"empty host rejected");
}

Test(Http, bind_port_range)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("127.0.0.1:0", &b), -1,
		"port 0 rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:65536", &b), -1,
		"port 65536 rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:notaport", &b), -1,
		"non-numeric port rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080:extra", &b), -1,
		"extra segment rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:65535", &b), 0,
		"port 65535 accepted");
	cr_assert_eq(b.port, 65535, "port value");
}

Test(Http, bind_bracketed_ipv6_rejected)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("[::1]:8080", &b), -1,
		"bracketed ipv6 rejected");
}

Test(Http, bind_host_too_long)
{
	rc_http_bind_t b;
	char spec[128];

	memset(spec, 'a', 64);
	spec[64] = ':';
	spec[65] = '8';
	spec[66] = '0';
	spec[67] = '8';
	spec[68] = '0';
	spec[69] = '\0';
	cr_assert_eq(rc_http_parse_bind(spec, &b), -1,
		"over-long host rejected");
}

Test(Http, bind_null)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind(NULL, &b), -1, "NULL spec rejected");
	cr_assert_eq(rc_http_parse_bind("127.0.0.1:8080", NULL), -1,
		"NULL out rejected");
}

/* ------------------------------------------------------------------ */
/* rc_http_serve integration — forked server + nghttp2 client        */
/* ------------------------------------------------------------------ */

typedef struct {
	int fd;
	int status;      /* 0 until :status is seen */
	char body[64];
	size_t body_len;
	int closed;      /* on_stream_close fired */
	size_t total;    /* bytes counted by the large/SSE data callback */
	int bad;         /* pattern mismatch seen by the large data callback */
	int rst_sent;    /* client reset the stream after first data */
	int window_sent; /* client released flow-control window */
} http_test_client_t;

static int
http_test_on_header_cb(nghttp2_session *session, const nghttp2_frame *frame,
	const uint8_t *name, size_t namelen, const uint8_t *value,
	size_t valuelen, uint8_t flags, void *user_data)
{
	http_test_client_t *c = user_data;

	( void )session;
	( void )frame;
	( void )flags;
	if ((namelen == 7) && (memcmp(name, ":status", 7) == 0)) {
		char tmp[8];

		if (valuelen < sizeof(tmp)) {
			memcpy(tmp, value, valuelen);
			tmp[valuelen] = '\0';
			c->status = atoi(tmp);
		}
	}
	return 0;
}

static int
http_test_on_data_cb(nghttp2_session *session, uint8_t flags,
	int32_t stream_id, const uint8_t *data, size_t len, void *user_data)
{
	http_test_client_t *c = user_data;

	( void )session;
	( void )flags;
	( void )stream_id;
	if (c->body_len + len < sizeof(c->body)) {
		memcpy(c->body + c->body_len, data, len);
		c->body_len += len;
		c->body[c->body_len] = '\0';
	}
	return 0;
}

static int
http_test_on_stream_close_cb(nghttp2_session *session, int32_t stream_id,
	uint32_t app_error_code, void *user_data)
{
	( void )session;
	( void )stream_id;
	( void )app_error_code;
	(( http_test_client_t * )user_data)->closed = 1;
	return 0;
}

static int
http_test_handler(const rc_http_request_t *req, rc_http_response_t *resp,
	void *user)
{
	FILE *f = fopen(( const char * )user, "w");
	size_t i;

	if (f) {
		fprintf(f, "method=%s\npath=%s\ncount=%zu\n", req->method,
			req->path, req->header_count);
		for (i = 0; i < req->header_count; i++) {
			fprintf(f, "%s=%s\n", req->headers[i].name,
				req->headers[i].value);
		}
		fclose(f);
	}
	resp->status = 200;
	resp->body = malloc(2);
	if (resp->body) {
		memcpy(resp->body, "ok", 2);
		resp->body_len = 2;
	}
	return 0;
}

/* Body gate for the gate tests: assemble only when an Authorization
 * header is present (the router's gate validates the token itself). */
static int
http_test_gate(const rc_http_request_t *req, void *user)
{
	size_t i;

	( void )user;
	for (i = 0; i < req->header_count; i++) {
		if (strcasecmp(req->headers[i].name, "authorization") == 0) {
			return 1;
		}
	}
	return 0;
}

static int
http_test_gate_handler(const rc_http_request_t *req,
	rc_http_response_t *resp, void *user)
{
	FILE *f = fopen(( const char * )user, "w");

	if (f) {
		fprintf(f, "body_len=%zu\n", req->body_len);
		if (req->body && (req->body_len > 0)) {
			fprintf(f, "body=%.*s\n", ( int )req->body_len,
				req->body);
		}
		fclose(f);
	}
	resp->status = 200;
	resp->body = malloc(2);
	if (resp->body) {
		memcpy(resp->body, "ok", 2);
		resp->body_len = 2;
	}
	return 0;
}

#define HTTP_TEST_BIG_LEN 100000 /* > 65535 default flow-control window */

static int
http_test_big_handler(const rc_http_request_t *req, rc_http_response_t *resp,
	void *user)
{
	size_t i;

	( void )req;
	( void )user;
	resp->status = 200;
	resp->body = malloc(HTTP_TEST_BIG_LEN);
	if (!resp->body) {
		return -1;
	}
	for (i = 0; i < HTTP_TEST_BIG_LEN; i++) {
		resp->body[i] = ( unsigned char )('A' + (i % 26));
	}
	resp->body_len = HTTP_TEST_BIG_LEN;
	return 0;
}

typedef struct {
	char *out_path; /* heap copy — owned by on_close */
	int served;
} http_test_sse_user_t;

static int
http_test_sse_next(void *user, unsigned char **buf, size_t *len)
{
	http_test_sse_user_t *u = ( http_test_sse_user_t * )user;

	if (!u || u->served) {
		return 0; /* defer: no more data for this test */
	}
	u->served = 1;
	*buf = ( unsigned char * )strdup("data: hello\n\n");
	if (!*buf) {
		return 0;
	}
	*len = strlen(( const char * )*buf);
	return 1;
}

static void
http_test_sse_on_close(void *user)
{
	http_test_sse_user_t *u = ( http_test_sse_user_t * )user;
	FILE *f;

	if (u) {
		f = fopen(u->out_path, "w");
		if (f) {
			fprintf(f, "closed=1\n");
			fclose(f);
		}
		free(u->out_path);
		free(u);
	}
}

static int
http_test_sse_handler(const rc_http_request_t *req, rc_http_response_t *resp,
	void *user)
{
	http_test_sse_user_t *u;
	rc_http_stream_t *provider;

	( void )req;
	u = calloc(1, sizeof(*u));
	if (!u) {
		return -1;
	}
	u->out_path = strdup(( const char * )user);
	if (!u->out_path) {
		free(u);
		return -1;
	}
	provider = malloc(sizeof(*provider));
	if (!provider) {
		free(u->out_path);
		free(u);
		return -1;
	}
	provider->user = u;
	provider->next = http_test_sse_next;
	provider->on_close = http_test_sse_on_close;
	resp->status = 200;
	resp->stream = provider;
	return 0;
}

static int
http_test_start_server_impl(const char *sock_path, const char *out_path,
	pid_t *pid_out, size_t max_body, int use_gate, int mode,
	size_t global_budget, size_t idle_timeout_s)
{
	char spec[320];
	char bind_spec[340];
	rc_http_bind_t bind;
	rc_http_config_t cfg;
	pid_t pid;
	int64_t deadline_ms;
	struct timespec now;

	( void )unlink(sock_path);
	( void )unlink(out_path);
	snprintf(spec, sizeof(spec), "unix:%s", sock_path);
	snprintf(bind_spec, sizeof(bind_spec), "%s", spec);
	if (rc_http_parse_bind(bind_spec, &bind) != 0) {
		return -1;
	}
	pid = fork();
	if (pid < 0) {
		return -1;
	}
	if (pid == 0) {
		memset(&cfg, 0, sizeof(cfg));
		cfg.bind = bind;
		cfg.max_body = max_body;
		cfg.global_body_budget = global_budget;
		cfg.idle_timeout_s = idle_timeout_s;
		if (use_gate) {
			cfg.body_gate = http_test_gate;
			( void )rc_http_serve(&cfg, http_test_gate_handler,
				( void * )out_path);
		} else if (mode == 1) {
			( void )rc_http_serve(&cfg, http_test_big_handler,
				( void * )out_path);
		} else if (mode == 2) {
			( void )rc_http_serve(&cfg, http_test_sse_handler,
				( void * )out_path);
		} else {
			( void )rc_http_serve(&cfg, http_test_handler,
				( void * )out_path);
		}
		_exit(2);
	}
	*pid_out = pid;
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 +
	        (now.tv_nsec / 1000000) + 30000;
	for ( ;; ) {
		int probe;
		struct pollfd p;

		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 +
		        (now.tv_nsec / 1000000)) >= deadline_ms) {
			break;
		}
		/* Socket-file existence is not readiness: probe with a
		 * real connect so a stale file or a not-yet-bound socket
		 * does not make the client dial a dead endpoint. */
		probe = socket(AF_UNIX, SOCK_STREAM, 0);
		if (probe >= 0) {
			struct sockaddr_un addr;

			memset(&addr, 0, sizeof(addr));
			addr.sun_family = AF_UNIX;
			if ((snprintf(addr.sun_path, sizeof(addr.sun_path),
				    "%s",
				    sock_path) <
			        ( int )sizeof(addr.sun_path)) &&
			        (connect(probe, ( struct sockaddr * )&addr,
					    sizeof(addr)) == 0)) {
				close(probe);
				return 0;
			}
			close(probe);
		}
		p.fd = -1;
		p.events = 0;
		p.revents = 0;
		( void )poll(&p, 0, 20);
	}
	return -1;
}

static int http_test_start_server_ex(const char *sock_path,
	const char *out_path, pid_t *pid_out, size_t max_body, int use_gate);

static int
http_test_start_server(const char *sock_path, const char *out_path,
	pid_t *pid_out)
{
	return http_test_start_server_ex(sock_path, out_path, pid_out, 0, 0);
}

static int
http_test_start_server_ex(const char *sock_path, const char *out_path,
	pid_t *pid_out, size_t max_body, int use_gate)
{
	return http_test_start_server_impl(sock_path, out_path, pid_out,
		    max_body, use_gate, 0, 0, 0);
}

static int
http_test_start_server_budget(const char *sock_path, const char *out_path,
	pid_t *pid_out, size_t max_body, size_t global_budget)
{
	return http_test_start_server_impl(sock_path, out_path, pid_out,
		    max_body, 0, 0, global_budget, 0);
}

static int
http_test_start_server_idle(const char *sock_path, const char *out_path,
	pid_t *pid_out, size_t idle_timeout_s)
{
	return http_test_start_server_impl(sock_path, out_path, pid_out, 0,
		    0, 0, 0, idle_timeout_s);
}

/* mode 1 = >65535-byte body handler, 2 = SSE provider handler. */
static int
http_test_start_server_mode(const char *sock_path, const char *out_path,
	pid_t *pid_out, int mode)
{
	return http_test_start_server_impl(sock_path, out_path, pid_out, 0,
		    0, mode, 0, 0);
}

static void
http_test_stop_server(pid_t pid, const char *sock_path,
	const char *out_path)
{
	int status = 0;

	if (pid > 0) {
		( void )kill(pid, SIGKILL);
		( void )waitpid(pid, &status, 0);
	}
	( void )unlink(sock_path);
	( void )unlink(out_path);
}

/* Drive one request to completion; returns 0 when the response stream
 * closed, -1 on transport failure or timeout. */
static int
http_test_exchange(int fd, const nghttp2_nv *nva, size_t nva_len,
	http_test_client_t *c)
{
	nghttp2_session_callbacks *cbs = NULL;
	nghttp2_session *session = NULL;
	struct timespec now;
	int64_t deadline_ms;
	int rc = -1;

	memset(c, 0, sizeof(*c));
	c->fd = fd;
	if (nghttp2_session_callbacks_new(&cbs) != 0) {
		return -1;
	}
	nghttp2_session_callbacks_set_on_header_callback(cbs,
		http_test_on_header_cb);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs,
		http_test_on_data_cb);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs,
		http_test_on_stream_close_cb);
	if (nghttp2_session_client_new(&session, cbs, c) != 0) {
		nghttp2_session_callbacks_del(cbs);
		return -1;
	}
	nghttp2_session_callbacks_del(cbs);
	/* nghttp2 1.71 no longer sends the client SETTINGS frame
	 * automatically — submit it explicitly, else the server
	 * rightly rejects the stream with "SETTINGS expected". */
	{
		nghttp2_settings_entry iv[1] = {
			{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100}
		};

		if (nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE,
			    iv, 1) != 0) {
			goto out;
		}
	}
	if (nghttp2_submit_request(session, NULL, nva, nva_len, NULL,
		    NULL) < 0) {
		goto out;
	}
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 +
	        (now.tv_nsec / 1000000) + 30000;
	for ( ;; ) {
		uint8_t buf[4096];
		struct pollfd p;
		ssize_t n;
		int r;

		if (c->closed) {
			rc = 0;
			break;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 +
		        (now.tv_nsec / 1000000)) >= deadline_ms) {
			break;
		}
		for ( ;; ) {
			const uint8_t *out = NULL;
			ssize_t sent = nghttp2_session_mem_send(session, &out);

			if (sent == 0) {
				break;
			}
			if (sent < 0) {
				goto out;
			}
			{
				size_t off = 0;

				while (off < ( size_t )sent) {
					ssize_t w = write(fd, out + off,
						    ( size_t )sent - off);

					if (w > 0) {
						off += ( size_t )w;
						continue;
					}
					if ((w < 0) && (errno == EINTR)) {
						continue;
					}
					goto out;
				}
			}
		}
		p.fd = fd;
		p.events = POLLIN;
		p.revents = 0;
		r = poll(&p, 1, 200);
		if (r < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;
		}
		if (r == 0) {
			continue;
		}
		n = read(fd, buf, sizeof(buf));
		if (n <= 0) {
			break;
		}
		if ((nghttp2_session_mem_recv(session, buf, ( size_t )n) < 0) &&
		        !c->closed) {
			break;
		}
	}
out:
	nghttp2_session_del(session);
	return rc;
}

typedef struct {
	const uint8_t *data;
	size_t len;
	size_t off;
} http_test_body_t;

static nghttp2_ssize
http_test_body_read(nghttp2_session *session, int32_t stream_id,
	uint8_t *buf, size_t length, uint32_t *data_flags,
	nghttp2_data_source *source, void *user_data)
{
	http_test_body_t *b = ( http_test_body_t * )source->ptr;
	size_t remaining = b->len - b->off;
	size_t n = (length < remaining) ? length : remaining;

	( void )session;
	( void )stream_id;
	( void )user_data;
	memcpy(buf, b->data + b->off, n);
	b->off += n;
	*data_flags = (b->off >= b->len) ? NGHTTP2_DATA_FLAG_EOF :
	        NGHTTP2_DATA_FLAG_NONE;
	return ( nghttp2_ssize )n;
}

/* Drive one request with a body to completion (same loop as
 * http_test_exchange, but with a data provider). */
static int
http_test_exchange_body(int fd, const nghttp2_nv *nva, size_t nva_len,
	const void *payload, size_t payload_len, http_test_client_t *c)
{
	nghttp2_session_callbacks *cbs = NULL;
	nghttp2_session *session = NULL;
	nghttp2_data_provider prd;
	http_test_body_t body;
	struct timespec now;
	int64_t deadline_ms;
	int rc = -1;

	memset(c, 0, sizeof(*c));
	c->fd = fd;
	if (nghttp2_session_callbacks_new(&cbs) != 0) {
		return -1;
	}
	nghttp2_session_callbacks_set_on_header_callback(cbs,
		http_test_on_header_cb);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs,
		http_test_on_data_cb);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs,
		http_test_on_stream_close_cb);
	if (nghttp2_session_client_new(&session, cbs, c) != 0) {
		nghttp2_session_callbacks_del(cbs);
		return -1;
	}
	nghttp2_session_callbacks_del(cbs);
	{
		nghttp2_settings_entry iv[1] = {
			{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100}
		};

		if (nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE,
			    iv, 1) != 0) {
			goto out;
		}
	}
	body.data = ( const uint8_t * )payload;
	body.len = payload_len;
	body.off = 0;
	prd.source.ptr = &body;
	prd.read_callback = http_test_body_read;
	if (nghttp2_submit_request(session, NULL, nva, nva_len, &prd,
		    NULL) < 0) {
		goto out;
	}
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 +
	        (now.tv_nsec / 1000000) + 30000;
	for ( ;; ) {
		uint8_t buf[4096];
		struct pollfd p;
		ssize_t n;
		int r;

		if (c->closed) {
			rc = 0;
			break;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 +
		        (now.tv_nsec / 1000000)) >= deadline_ms) {
			break;
		}
		for ( ;; ) {
			const uint8_t *out = NULL;
			ssize_t sent = nghttp2_session_mem_send(session,
				    &out);

			if (sent == 0) {
				break;
			}
			if (sent < 0) {
				goto out;
			}
			{
				size_t off = 0;

				while (off < ( size_t )sent) {
					ssize_t w = write(fd,
						    out + off,
						    ( size_t )sent - off);

					if (w > 0) {
						off += ( size_t )w;
						continue;
					}
					if ((w < 0) && (errno == EINTR)) {
						continue;
					}
					goto out;
				}
			}
		}
		p.fd = fd;
		p.events = POLLIN;
		p.revents = 0;
		r = poll(&p, 1, 200);
		if (r < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;
		}
		if (r == 0) {
			continue;
		}
		n = read(fd, buf, sizeof(buf));
		if (n <= 0) {
			break;
		}
		if ((nghttp2_session_mem_recv(session, buf, ( size_t )n) <
		        0) && !c->closed) {
			break;
		}
	}
out:
	nghttp2_session_del(session);
	return rc;
}

/* Counting data callback for the large/SSE tests. Every byte is
 * checked against the big handler's 'A'+(i%26) pattern at its
 * absolute offset (SSE tests ignore the bad flag). */
static int
http_test_count_data_cb(nghttp2_session *session, uint8_t flags,
	int32_t stream_id, const uint8_t *data, size_t len, void *user_data)
{
	http_test_client_t *c = user_data;
	size_t i;

	( void )session;
	( void )flags;
	( void )stream_id;
	if (c->body_len + len < sizeof(c->body)) {
		memcpy(c->body + c->body_len, data, len);
		c->body_len += len;
		c->body[c->body_len] = '\0';
	}
	for (i = 0; i < len; i++) {
		if (c->bad) {
			break;
		}
		if (data[i] != ( unsigned char )('A' + ((c->total + i) % 26))) {
			c->bad = 1;
		}
	}
	c->total += len;
	return 0;
}

/* One request driven with flow-control control: initial_window (0 =
 * default) caps the server's first send; the first received chunk
 * releases the window with a deferred WINDOW_UPDATE, or resets the
 * stream when rst_after_data is set. Returns 0 when the stream
 * closed or the reset was sent, -1 on transport failure/timeout. */
static int
http_test_run_controlled(int fd, const nghttp2_nv *nva, size_t nva_len,
	http_test_client_t *c, int initial_window, int rst_after_data)
{
	nghttp2_session_callbacks *cbs = NULL;
	nghttp2_session *session = NULL;
	nghttp2_settings_entry iv[2];
	size_t iv_len = 1;
	struct timespec now;
	int64_t deadline_ms;
	int32_t stream_id = -1;
	int rc = -1;

	memset(c, 0, sizeof(*c));
	c->fd = fd;
	if (nghttp2_session_callbacks_new(&cbs) != 0) {
		return -1;
	}
	nghttp2_session_callbacks_set_on_header_callback(cbs,
		http_test_on_header_cb);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs,
		http_test_count_data_cb);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs,
		http_test_on_stream_close_cb);
	if (nghttp2_session_client_new(&session, cbs, c) != 0) {
		nghttp2_session_callbacks_del(cbs);
		return -1;
	}
	nghttp2_session_callbacks_del(cbs);
	iv[0] = ( nghttp2_settings_entry ) {
		NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100
	};
	if (initial_window > 0) {
		iv[1] = ( nghttp2_settings_entry ) {
			NGHTTP2_SETTINGS_INITIAL_WINDOW_SIZE,
			( uint32_t )initial_window
		};
		iv_len = 2;
	}
	if (nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE, iv,
		    iv_len) != 0) {
		goto out;
	}
	stream_id = nghttp2_submit_request(session, NULL, nva, nva_len,
		    NULL, NULL);
	if (stream_id < 0) {
		goto out;
	}
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 + (now.tv_nsec / 1000000) + 30000;
	for ( ;; ) {
		uint8_t buf[4096];
		struct pollfd p;
		ssize_t n;
		int r;

		if (c->closed || c->rst_sent) {
			rc = 0;
			break;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 + (now.tv_nsec / 1000000)) >=
		        deadline_ms) {
			break;
		}
		for ( ;; ) {
			const uint8_t *out = NULL;
			ssize_t sent = nghttp2_session_mem_send(session,
				    &out);

			if (sent == 0) {
				break;
			}
			if (sent < 0) {
				goto out;
			}
			{
				size_t off = 0;

				while (off < ( size_t )sent) {
					ssize_t w = write(fd, out + off,
						    ( size_t )sent - off);

					if (w > 0) {
						off += ( size_t )w;
						continue;
					}
					if ((w < 0) && (errno == EINTR)) {
						continue;
					}
					goto out;
				}
			}
		}
		if ((c->total > 0) && !c->window_sent) {
			c->window_sent = 1;
			if (rst_after_data) {
				if (nghttp2_submit_rst_stream(session,
					    NGHTTP2_FLAG_NONE, stream_id,
					    NGHTTP2_NO_ERROR) == 0) {
					c->rst_sent = 1;
				}
			} else if (initial_window > 0) {
				( void )nghttp2_submit_window_update(
					session, NGHTTP2_FLAG_NONE,
					stream_id, 200000);
			}
		}
		p.fd = fd;
		p.events = POLLIN;
		p.revents = 0;
		r = poll(&p, 1, 200);
		if (r < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;
		}
		if (r == 0) {
			continue;
		}
		n = read(fd, buf, sizeof(buf));
		if (n <= 0) {
			break;
		}
		if ((nghttp2_session_mem_recv(session, buf, ( size_t )n) <
		        0) && !c->closed) {
			break;
		}
	}
out:
	nghttp2_session_del(session);
	return rc;
}

static int
http_test_connect(const char *sock_path)
{
	struct sockaddr_un addr;
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);

	if (fd < 0) {
		return -1;
	}
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	if (snprintf(addr.sun_path, sizeof(addr.sun_path), "%s",
		    sock_path) >= ( int )sizeof(addr.sun_path)) {
		close(fd);
		return -1;
	}
	if (connect(fd, ( struct sockaddr * )&addr, sizeof(addr)) != 0) {
		close(fd);
		return -1;
	}
	return fd;
}

Test(Http, serve_headers_preserved)
{
	char sock_path[128];
	char out_path[128];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[] = {
		{
			( uint8_t * )":method", ( uint8_t * )"GET",
			7, 3, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )":path", ( uint8_t * )"/restconf/data",
			5, 14, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )":scheme", ( uint8_t * )"http",
			7, 4, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )":authority", ( uint8_t * )"test",
			10, 4, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )"x-test-one", ( uint8_t * )"alpha",
			10, 5, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )"accept", ( uint8_t * )"application/json",
			6, 16, NGHTTP2_NV_FLAG_NONE
		},
		{
			( uint8_t * )"x-test-two", ( uint8_t * )"beta=gamma",
			10, 10, NGHTTP2_NV_FLAG_NONE
		},
	};
	FILE *f;
	char line[256];
	size_t i;
	const char *expected[] = {
		"method=GET",
		"path=/restconf/data",
		"count=3",
		"x-test-one=alpha",
		"accept=application/json",
		"x-test-two=beta=gamma",
	};

	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server(sock_path, out_path, &pid), 0,
		"server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange(fd, nva,
		    sizeof(nva) / sizeof(nva[0]), &c), 0,
		"request completed");
	close(fd);
	cr_assert_eq(c.status, 200, "handler status");
	cr_assert_str_eq(c.body, "ok", "handler body");
	f = fopen(out_path, "r");
	cr_assert_not_null(f, "handler dump written");
	for (i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
		cr_assert_not_null(fgets(line, sizeof(line), f),
			"dump line present");
		line[strcspn(line, "\n")] = '\0';
		cr_assert_str_eq(line, expected[i], "dump line %zu", i);
	}
	cr_assert_null(fgets(line, sizeof(line), f), "no extra dump lines");
	fclose(f);
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, serve_oversize_header_value_rejected)
{
	char sock_path[128];
	char out_path[128];
	char big[1025];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	memset(big, 'x', 1024);
	big[1024] = '\0';
	nva[0] = ( nghttp2_nv ) {
		( uint8_t * )":method",
		( uint8_t * )"GET", 7, 3, NGHTTP2_NV_FLAG_NONE
	};
	nva[1] = ( nghttp2_nv ) {
		( uint8_t * )":path",
		( uint8_t * )"/restconf/data", 5, 14, NGHTTP2_NV_FLAG_NONE
	};
	nva[2] = ( nghttp2_nv ) {
		( uint8_t * )":scheme",
		( uint8_t * )"http", 7, 4, NGHTTP2_NV_FLAG_NONE
	};
	nva[3] = ( nghttp2_nv ) {
		( uint8_t * )":authority",
		( uint8_t * )"test", 10, 4, NGHTTP2_NV_FLAG_NONE
	};
	nva[4] = ( nghttp2_nv ) {
		( uint8_t * )"x-big", ( uint8_t * )big,
		5, 1024, NGHTTP2_NV_FLAG_NONE
	};
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server(sock_path, out_path, &pid), 0,
		"server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange(fd, nva, 5, &c), 0,
		"request completed");
	close(fd);
	cr_assert_eq(c.status, 400, "oversize header → uniform 400");
	cr_assert_eq(access(out_path, F_OK), -1, "handler not invoked");
	http_test_stop_server(pid, sock_path, out_path);
}

/* Read the whole gate-handler dump into a buffer for exact checks. */
static void
http_test_read_dump(const char *path, char *buf, size_t cap)
{
	FILE *f = fopen(path, "r");
	size_t n;

	if (!f) {
		buf[0] = '\0';
		return;
	}
	n = fread(buf, 1, cap - 1, f);
	buf[n] = '\0';
	fclose(f);
}

static void
http_test_gate_base_nva(nghttp2_nv *nva, size_t n, int authorized)
{
	nva[0] = ( nghttp2_nv ) {
		( uint8_t * )":method",
		( uint8_t * )"POST", 7, 4, NGHTTP2_NV_FLAG_NONE
	};
	nva[1] = ( nghttp2_nv ) {
		( uint8_t * )":path",
		( uint8_t * )"/restconf/data", 5, 14, NGHTTP2_NV_FLAG_NONE
	};
	nva[2] = ( nghttp2_nv ) {
		( uint8_t * )":scheme",
		( uint8_t * )"http", 7, 4, NGHTTP2_NV_FLAG_NONE
	};
	nva[3] = ( nghttp2_nv ) {
		( uint8_t * )":authority",
		( uint8_t * )"test", 10, 4, NGHTTP2_NV_FLAG_NONE
	};
	if (authorized) {
		nva[4] = ( nghttp2_nv ) {
			( uint8_t * )"authorization",
			( uint8_t * )"Bearer x", 13, 8, NGHTTP2_NV_FLAG_NONE
		};
	}
	( void )n;
}

Test(Http, serve_gate_drops_unauthenticated_body)
{
	char sock_path[128];
	char out_path[128];
	char dump[256];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	http_test_gate_base_nva(nva, 4, 0);
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-gate-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-gate-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_ex(sock_path, out_path, &pid,
		    16, 1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange_body(fd, nva, 4, "hello-body",
		    10, &c), 0, "request completed");
	close(fd);
	cr_assert_eq(c.status, 200, "handler still answers");
	http_test_read_dump(out_path, dump, sizeof(dump));
	cr_assert_str_eq(dump, "body_len=0\n",
		"unauthenticated body dropped before the handler");
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, serve_gate_keeps_authorized_body)
{
	char sock_path[128];
	char out_path[128];
	char dump[256];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	http_test_gate_base_nva(nva, 5, 1);
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-gate-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-gate-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_ex(sock_path, out_path, &pid,
		    16, 1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange_body(fd, nva, 5, "hello-body",
		    10, &c), 0, "request completed");
	close(fd);
	cr_assert_eq(c.status, 200, "handler status");
	http_test_read_dump(out_path, dump, sizeof(dump));
	cr_assert_str_eq(dump, "body_len=10\nbody=hello-body\n",
		"authorized body assembled");
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, serve_gate_drops_oversize_pre_auth)
{
	char sock_path[128];
	char out_path[128];
	char dump[256];
	char payload[32];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	memset(payload, 'x', sizeof(payload));
	http_test_gate_base_nva(nva, 4, 0);
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-gate-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-gate-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_ex(sock_path, out_path, &pid,
		    16, 1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange_body(fd, nva, 4, payload,
		    sizeof(payload), &c), 0, "request completed");
	close(fd);
	cr_assert_eq(c.status, 200,
		"oversize pre-auth → handler, not 413 poison");
	http_test_read_dump(out_path, dump, sizeof(dump));
	cr_assert_str_eq(dump, "body_len=0\n",
		"oversize pre-auth body dropped");
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, serve_gate_oversize_authorized_413)
{
	char sock_path[128];
	char out_path[128];
	char payload[32];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	memset(payload, 'x', sizeof(payload));
	http_test_gate_base_nva(nva, 5, 1);
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-gate-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-gate-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_ex(sock_path, out_path, &pid,
		    16, 1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange_body(fd, nva, 5, payload,
		    sizeof(payload), &c), 0, "request completed");
	close(fd);
	cr_assert_eq(c.status, 413, "oversize authorized → 413");
	cr_assert_eq(access(out_path, F_OK), -1, "handler not invoked");
	http_test_stop_server(pid, sock_path, out_path);
}

static void
http_test_get_nva(nghttp2_nv *nva, const char *path)
{
	nva[0] = ( nghttp2_nv ) {
		( uint8_t * )":method", ( uint8_t * )"GET", 7, 3,
		NGHTTP2_NV_FLAG_NONE
	};
	nva[1] = ( nghttp2_nv ) {
		( uint8_t * )":path", ( uint8_t * )path, 5, strlen(path),
		NGHTTP2_NV_FLAG_NONE
	};
	nva[2] = ( nghttp2_nv ) {
		( uint8_t * )":scheme", ( uint8_t * )"http", 7, 4,
		NGHTTP2_NV_FLAG_NONE
	};
	nva[3] = ( nghttp2_nv ) {
		( uint8_t * )":authority", ( uint8_t * )"test", 10, 4,
		NGHTTP2_NV_FLAG_NONE
	};
}

/* Response larger than the default flow-control window, with the
 * client releasing the window only after the first chunk: the
 * server must keep the provider slot until EOF, not free it after
 * the first flush. */
Test(Http, serve_large_response_deferred_window_update)
{
	char sock_path[128];
	char out_path[128];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[4];

	http_test_get_nva(nva, "/restconf/data");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-large-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-large-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_mode(sock_path, out_path, &pid,
		    1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_run_controlled(fd, nva, 4, &c, 1024, 0), 0,
		"large request completed");
	close(fd);
	cr_assert_eq(c.status, 200, "handler status");
	cr_assert_eq(c.total, HTTP_TEST_BIG_LEN, "all bytes delivered");
	cr_assert_eq(c.bad, 0, "pattern intact across window release");
	cr_assert_eq(c.window_sent, 1, "window released by client");
	cr_assert_eq(c.closed, 1, "stream closed after EOF");
	http_test_stop_server(pid, sock_path, out_path);
}

/* RST_STREAM mid-response: the reset slot must be reclaimed and the
 * server must serve the next request intact. */
Test(Http, serve_rst_stream_then_next_request)
{
	char sock_path[128];
	char out_path[128];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[4];

	http_test_get_nva(nva, "/restconf/data");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-rst-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-rst-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_mode(sock_path, out_path, &pid,
		    1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_run_controlled(fd, nva, 4, &c, 1024, 1), 0,
		"reset request handled");
	cr_assert_eq(c.rst_sent, 1, "client reset after first chunk");
	close(fd);
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "second client connected");
	cr_assert_eq(http_test_run_controlled(fd, nva, 4, &c, 0, 0), 0,
		"next request completed");
	close(fd);
	cr_assert_eq(c.status, 200, "handler status after RST");
	cr_assert_eq(c.total, HTTP_TEST_BIG_LEN, "full body after RST");
	cr_assert_eq(c.bad, 0, "pattern intact after RST");
	http_test_stop_server(pid, sock_path, out_path);
}

/* SSE stream closed by the client with RST_STREAM: the provider's
 * on_close must run exactly once (observable via the dump file) and
 * the user freed by on_close, not by http again. */
Test(Http, serve_sse_close_on_rst)
{
	char sock_path[128];
	char out_path[128];
	char dump[64];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[4];
	int i;

	http_test_get_nva(nva, "/restconf/data/restconf-state/streams/NETCONF");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-sse-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-sse-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_mode(sock_path, out_path, &pid,
		    2), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_run_controlled(fd, nva, 4, &c, 0, 1), 0,
		"SSE reset handled");
	cr_assert_eq(c.rst_sent, 1, "client reset after first chunk");
	close(fd);
	for (i = 0; i < 250; i++) {
		http_test_read_dump(out_path, dump, sizeof(dump));
		if (strcmp(dump, "closed=1\n") == 0) {
			break;
		}
		{
			struct pollfd p = {-1, 0, 0};

			( void )poll(&p, 0, 20);
		}
	}
	cr_assert_str_eq(dump, "closed=1\n", "on_close ran once on RST");
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, bind_is_local)
{
	rc_http_bind_t b;

	cr_assert_eq(rc_http_parse_bind("tcp:127.0.0.1:8080", &b), 0,
		"loopback spec");
	cr_assert_eq(rc_http_bind_is_local(&b), 1, "127.0.0.1 is local");
	cr_assert_eq(rc_http_parse_bind("tcp:::1:8080", &b), -1,
		"unbracketed IPv6 rejected at parse");
	cr_assert_eq(rc_http_parse_bind("tcp:0.0.0.0:8080", &b), 0,
		"wildcard spec");
	cr_assert_eq(rc_http_bind_is_local(&b), 0, "0.0.0.0 is not local");
	cr_assert_eq(rc_http_parse_bind("tcp:8.8.8.8:8080", &b), 0,
		"public spec");
	cr_assert_eq(rc_http_bind_is_local(&b), 0, "8.8.8.8 is not local");
	cr_assert_eq(rc_http_parse_bind("unix:/tmp/rc.sock", &b), 0,
		"unix spec");
	cr_assert_eq(rc_http_bind_is_local(&b), 1, "unix socket is local");
	cr_assert_eq(rc_http_bind_is_local(NULL), 0, "NULL fails closed");
}

Test(Http, block_signals_keeps_fatal_default)
{
	pid_t pid;
	int status;

	/* Child-only: blocking SIGTERM / ignoring SIGPIPE must not
	 * leak into the test runner. Fatal synchronous signals keep
	 * their default action (no SIG_IGN). */
	pid = fork();
	cr_assert(pid >= 0, "fork");
	if (pid == 0) {
		struct sigaction sa;
		sigset_t mask;

		rc_http_block_signals();
		/* Fatal synchronous signals must not be SIG_IGN (that would
		 * swallow memory errors). SIG_DFL in a plain build; under
		 * ASan/UBSan the runtime installs its own handler, which
		 * is also acceptable — the invariant is "not ignored". */
		if ((sigaction(SIGSEGV, NULL, &sa) != 0) ||
		        (sa.sa_handler == SIG_IGN)) {
			_exit(1);
		}
		if ((sigaction(SIGABRT, NULL, &sa) != 0) ||
		        (sa.sa_handler == SIG_IGN)) {
			_exit(2);
		}
		if ((sigaction(SIGPIPE, NULL, &sa) != 0) ||
		        (sa.sa_handler != SIG_IGN)) {
			_exit(3);
		}
		if ((sigprocmask(SIG_BLOCK, NULL, &mask) != 0) ||
		        (sigismember(&mask, SIGTERM) != 1)) {
			_exit(4);
		}
		_exit(0);
	}
	cr_assert_eq(waitpid(pid, &status, 0), pid, "child reaped");
	cr_assert(WIFEXITED(status) && (WEXITSTATUS(status) == 0),
		"fatal signals default, SIGPIPE ignored, SIGTERM blocked");
}

Test(Http, serve_unix_refuses_regular_file)
{
	char sock_path[128];
	FILE *f;
	pid_t pid;
	int status;
	struct stat st;

	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-unix-%ld.sock", ( long )getpid());
	( void )unlink(sock_path);
	f = fopen(sock_path, "w");
	cr_assert_not_null(f, "plant regular file at socket path");
	( void )fwrite("not a socket", 1, 12, f);
	fclose(f);
	pid = fork();
	cr_assert(pid >= 0, "fork");
	if (pid == 0) {
		rc_http_bind_t bind;
		rc_http_config_t cfg;

		if (rc_http_parse_bind("unix:/tmp/rc.sock", &bind) == 0) {
			/* use the planted path instead */
			snprintf(bind.sock_path, sizeof(bind.sock_path),
				"%s", sock_path);
		}
		memset(&cfg, 0, sizeof(cfg));
		cfg.bind = bind;
		_exit(rc_http_serve(&cfg, http_test_handler,
			    ( void * )"/tmp/rc-dump-unused") == 0 ? 2 : 0);
	}
	cr_assert_eq(waitpid(pid, &status, 0), pid, "child reaped");
	cr_assert(WIFEXITED(status) && (WEXITSTATUS(status) == 0),
		"serve refused the pre-existing regular file");
	cr_assert_eq(stat(sock_path, &st), 0, "planted file preserved");
	cr_assert(!S_ISSOCK(st.st_mode), "regular file not clobbered");
	( void )unlink(sock_path);
}

Test(Http, serve_global_body_budget_413)
{
	char sock_path[128];
	char out_path[128];
	pid_t pid = -1;
	int fd;
	http_test_client_t c;
	nghttp2_nv nva[5];

	/* Per-stream bound 16 would allow 10 bytes; the global budget
	 * of 8 must poison the stream with 413. */
	http_test_gate_base_nva(nva, 4, 0);
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-budget-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-budget-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_budget(sock_path, out_path,
		    &pid, 16, 8), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	cr_assert_eq(http_test_exchange_body(fd, nva, 4, "hello-body",
		    10, &c), 0, "request completed");
	close(fd);
	cr_assert_eq(c.status, 413, "global budget exceeded → 413");
	http_test_stop_server(pid, sock_path, out_path);
}

Test(Http, serve_idle_connection_swept)
{
	char sock_path[128];
	char out_path[128];
	pid_t pid = -1;
	int fd;
	int dropped = 0;
	struct timespec now;
	int64_t deadline_ms;

	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-http-idle-%ld.sock", ( long )getpid());
	snprintf(out_path, sizeof(out_path),
		"/tmp/restconf-http-idle-%ld.txt", ( long )getpid());
	cr_assert_eq(http_test_start_server_idle(sock_path, out_path,
		    &pid, 1), 0, "server started");
	fd = http_test_connect(sock_path);
	cr_assert_neq(fd, -1, "client connected");
	/* Connect and send nothing: the server must sweep the idle
	 * connection within the 1 s timeout (3 s slack). */
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 + (now.tv_nsec / 1000000) + 3000;
	for ( ;; ) {
		uint8_t buf[64];
		struct pollfd p;
		ssize_t n;
		int r;

		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 +
		        (now.tv_nsec / 1000000)) >= deadline_ms) {
			break;
		}
		p.fd = fd;
		p.events = POLLIN;
		p.revents = 0;
		r = poll(&p, 1, 200);
		if ((r < 0) && (errno == EINTR)) {
			continue;
		}
		if (r == 0) {
			continue;
		}
		n = read(fd, buf, sizeof(buf));
		if (n <= 0) {
			dropped = 1;
			break;
		}
	}
	close(fd);
	cr_assert(dropped, "idle connection swept by the server");
	http_test_stop_server(pid, sock_path, out_path);
}
