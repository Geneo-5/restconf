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

static int
http_test_start_server_ex(const char *sock_path, const char *out_path,
	pid_t *pid_out, size_t max_body, int use_gate)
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
		if (use_gate) {
			cfg.body_gate = http_test_gate;
			( void )rc_http_serve(&cfg, http_test_gate_handler,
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

static int
http_test_start_server(const char *sock_path, const char *out_path,
	pid_t *pid_out)
{
	return http_test_start_server_ex(sock_path, out_path, pid_out, 0, 0);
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
