/*
 * Integration tests — the real restconf binary against the dev sysrepo
 * repo (build-ext/install/sysrepo-repo, baked into the sysrepo build):
 * a child process serves h2c on a unix socket, this process drives it
 * with a real nghttp2 client and JWTs minted in-test against the
 * test-only file keyring (test-keys), then verifies datastore effects
 * through a direct sysrepo connection.
 *
 * The plugin oven / sysrepo-plugind route from the point description
 * needs a sysrepo rebuild with ENABLE_SYSREPO_PLUGIND=ON, which
 * scripts/bootstrap.sh (and therefore CI) disables; deferred until
 * that build change lands. See doc/roadmap/archive/tests.md.
 *
 * Only built for the file-backend configuration: the production
 * keyring backend has no keys in the test environment.
 */

#define _POSIX_C_SOURCE 200809L

#include <criterion/criterion.h>
#include <errno.h>
#include <jwt.h>
#include <nghttp2/nghttp2.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sysrepo.h>
#include <sysrepo/netconf_acm.h>
#include <time.h>
#include <unistd.h>

#ifndef RESTCONF_TEST_SERVER_BIN
#define RESTCONF_TEST_SERVER_BIN ""
#endif
#ifndef RESTCONF_TEST_FILE_BACKEND
#define RESTCONF_TEST_FILE_BACKEND 0
#endif

#if RESTCONF_TEST_FILE_BACKEND

static const unsigned char TEST_KEY[32] = {
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff,
	0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
	0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff
};

static void
it_ensure_keys(void)
{
	char tmp[256];
	FILE *f;

	if ((mkdir("test-keys", 0755) != 0) && (errno != EEXIST)) {
		perror("mkdir test-keys");
	}
	if ((mkdir("test-keys/6973737565722d61", 0755) != 0) &&
	        (errno != EEXIST)) {
		perror("mkdir test-keys/hex(issuer-a)");
	}
	snprintf(tmp, sizeof(tmp),
		"test-keys/6973737565722d61/.HS256_key-1.%d.tmp", getpid());
	f = fopen(tmp, "w");
	cr_assert_not_null(f, "open key temp file");
	for (size_t i = 0; i < sizeof(TEST_KEY); i++) {
		fprintf(f, "%02x", TEST_KEY[i]);
	}
	fprintf(f, "\n");
	fclose(f);
	cr_assert_eq(rename(tmp, "test-keys/6973737565722d61/HS256_key-1"), 0,
		"rename key file");
}

static char *
it_mint_token(void)
{
	jwk_set_t *ring = jwks_create_fromkey(( const char * )TEST_KEY,
		    sizeof(TEST_KEY), JWK_KEY_TRY_HMAC);
	const jwk_item_t *item;
	jwt_builder_t *b;
	jwt_value_t issv;
	char *tok;

	if (!ring) {
		return NULL;
	}
	item = jwks_item_get(ring, 0);
	b = jwt_builder_new();
	if (!item || !b) {
		jwks_free(ring);
		if (b) {
			jwt_builder_free(b);
		}
		return NULL;
	}
	jwt_builder_setkey(b, JWT_ALG_HS256, item);
	jwt_builder_settyp(b, "at+jwt");
	{
		jwt_value_t kidv;

		jwt_set_SET_STR(&kidv, "kid", "key-1");
		kidv.replace = 1;
		jwt_builder_header_set(b, &kidv);
	}
	{
		jwt_value_t audv;

		jwt_set_SET_STR(&audv, "aud", "restconf");
		audv.replace = 1;
		jwt_builder_claim_set(b, &audv);
	}
	jwt_set_SET_STR(&issv, "iss", "issuer-a");
	issv.replace = 1;
	jwt_builder_claim_set(b, &issv);
	{
		jwt_value_t subv;

		/* Recovery user (unrestricted, RFC 8341 §3.3.3): the dev
		 * repo has no NACM rules, so any other sub is denied. */
		jwt_set_SET_STR(&subv, "sub",
			sr_nacm_get_recovery_user());
		subv.replace = 1;
		jwt_builder_claim_set(b, &subv);
	}
	jwt_builder_time_offset(b, JWT_CLAIM_EXP, 3600);
	tok = jwt_builder_generate(b);
	jwt_builder_free(b);
	jwks_free(ring);
	return tok;
}

/* ------------------------------------------------------------------ */
/* server child: fork + exec the real restconf binary                 */
/* ------------------------------------------------------------------ */

static int
it_start_server(const char *sock_path, pid_t *pid_out)
{
	char spec[320];
	pid_t pid;
	struct timespec now;
	int64_t deadline_ms;

	( void )unlink(sock_path);
	if (snprintf(spec, sizeof(spec), "unix:%s", sock_path) >=
	        ( int )sizeof(spec)) {
		return -1;
	}
	pid = fork();
	if (pid < 0) {
		return -1;
	}
	if (pid == 0) {
		/* The child is the real server, not a unit under test:
		 * drop inherited sanitizer options so a parent run with
		 * ASan/LSan suppressions (e.g. the sanitize CI gate)
		 * does not make the server abort at startup while
		 * parsing them. */
		unsetenv("ASAN_OPTIONS");
		unsetenv("LSAN_OPTIONS");
		unsetenv("UBSAN_OPTIONS");
		( void )execl(RESTCONF_TEST_SERVER_BIN, "restconf",
			"--bind", spec, ( char * )NULL);
		_exit(127);
	}
	*pid_out = pid;
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 + (now.tv_nsec / 1000000) + 30000;
	for ( ;; ) {
		struct pollfd p;
		int probe;

		/* Socket-file existence alone is not readiness: the file
		 * can be a leftover or the child may still be binding.
		 * Only a successful connect proves the accept loop is up. */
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
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 + (now.tv_nsec / 1000000)) >=
		        deadline_ms) {
			return -1;
		}
		p.fd = -1;
		p.events = 0;
		p.revents = 0;
		( void )poll(&p, 0, 20);
	}
}

static void
it_stop_server(pid_t pid, const char *sock_path)
{
	int status = 0;

	if (pid > 0) {
		( void )kill(pid, SIGKILL);
		( void )waitpid(pid, &status, 0);
	}
	( void )unlink(sock_path);
}

/* ------------------------------------------------------------------ */
/* nghttp2 client (pattern from test_http.c)                           */
/* ------------------------------------------------------------------ */

#define IT_BODY_CAP 8192

typedef struct {
	int status;         /* 0 until :status is seen */
	char body[IT_BODY_CAP];
	size_t body_len;
	int closed;         /* on_stream_close fired */
} it_client_t;

static int
it_on_header_cb(nghttp2_session *session, const nghttp2_frame *frame,
	const uint8_t *name, size_t namelen, const uint8_t *value,
	size_t valuelen, uint8_t flags, void *user_data)
{
	it_client_t *c = user_data;

	( void )session;
	( void )frame;
	( void )flags;
	if ((namelen == 7) && (memcmp(name, ":status", 7) == 0) &&
	        (valuelen < 8)) {
		char tmp[8];

		memcpy(tmp, value, valuelen);
		tmp[valuelen] = '\0';
		c->status = atoi(tmp);
	}
	return 0;
}

static int
it_on_data_cb(nghttp2_session *session, uint8_t flags, int32_t stream_id,
	const uint8_t *data, size_t len, void *user_data)
{
	it_client_t *c = user_data;

	( void )session;
	( void )flags;
	( void )stream_id;
	if ((c->body_len + len) < sizeof(c->body)) {
		memcpy(c->body + c->body_len, data, len);
		c->body_len += len;
		c->body[c->body_len] = '\0';
	}
	return 0;
}

static int
it_on_stream_close_cb(nghttp2_session *session, int32_t stream_id,
	uint32_t app_error_code, void *user_data)
{
	( void )session;
	( void )stream_id;
	( void )app_error_code;
	(( it_client_t * )user_data)->closed = 1;
	return 0;
}

typedef struct {
	const uint8_t *data;
	size_t len;
	size_t off;
} it_body_t;

static nghttp2_ssize
it_body_read(nghttp2_session *session, int32_t stream_id, uint8_t *buf,
	size_t length, uint32_t *data_flags, nghttp2_data_source *source,
	void *user_data)
{
	it_body_t *b = ( it_body_t * )source->ptr;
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

static int
it_pump(int fd, nghttp2_session *session, it_client_t *c)
{
	struct timespec now;
	int64_t deadline_ms;
	int rc = -1;

	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 + (now.tv_nsec / 1000000) + 30000;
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
				return -1;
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
					return -1;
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
	return rc;
}

/* One request over h2c; payload NULL sends no body (END_STREAM). */
static int
it_exchange(int fd, const nghttp2_nv *nva, size_t nva_len,
	const void *payload, size_t payload_len, it_client_t *c)
{
	nghttp2_session_callbacks *cbs = NULL;
	nghttp2_session *session = NULL;
	nghttp2_data_provider prd;
	it_body_t body;
	int rc = -1;

	memset(c, 0, sizeof(*c));
	if (nghttp2_session_callbacks_new(&cbs) != 0) {
		return -1;
	}
	nghttp2_session_callbacks_set_on_header_callback(cbs,
		it_on_header_cb);
	nghttp2_session_callbacks_set_on_data_chunk_recv_callback(cbs,
		it_on_data_cb);
	nghttp2_session_callbacks_set_on_stream_close_callback(cbs,
		it_on_stream_close_cb);
	if (nghttp2_session_client_new(&session, cbs, c) != 0) {
		nghttp2_session_callbacks_del(cbs);
		return -1;
	}
	nghttp2_session_callbacks_del(cbs);
	{
		/* nghttp2 1.71 sends no client SETTINGS automatically. */
		nghttp2_settings_entry iv[1] = {
			{NGHTTP2_SETTINGS_MAX_CONCURRENT_STREAMS, 100}
		};

		if (nghttp2_submit_settings(session, NGHTTP2_FLAG_NONE,
			    iv, 1) != 0) {
			goto out;
		}
	}
	if (payload) {
		body.data = ( const uint8_t * )payload;
		body.len = payload_len;
		body.off = 0;
		prd.source.ptr = &body;
		prd.read_callback = it_body_read;
	} else {
		memset(&prd, 0, sizeof(prd));
	}
	if (nghttp2_submit_request(session, NULL, nva, nva_len,
		    payload ? &prd : NULL, NULL) < 0) {
		goto out;
	}
	rc = it_pump(fd, session, c);
out:
	nghttp2_session_del(session);
	return rc;
}

static int
it_connect(const char *sock_path)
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

/* Build the pseudo-header block plus Authorization / Content-Type
 * when present. Returns the header count. */
static size_t
it_build_nva(nghttp2_nv *nva, const char *method, const char *path,
	const char *token)
{
	size_t n = 0;

	nva[n++] = ( nghttp2_nv ) {
		( uint8_t * )":method", ( uint8_t * )method,
		7, ( uint8_t )strlen(method), NGHTTP2_NV_FLAG_NONE
	};
	nva[n++] = ( nghttp2_nv ) {
		( uint8_t * )":path", ( uint8_t * )path,
		5, ( uint8_t )strlen(path), NGHTTP2_NV_FLAG_NONE
	};
	nva[n++] = ( nghttp2_nv ) {
		( uint8_t * )":scheme", ( uint8_t * )"http",
		7, 4, NGHTTP2_NV_FLAG_NONE
	};
	nva[n++] = ( nghttp2_nv ) {
		( uint8_t * )":authority", ( uint8_t * )"test",
		10, 4, NGHTTP2_NV_FLAG_NONE
	};
	if (token) {
		static char auth[1024];

		snprintf(auth, sizeof(auth), "Bearer %s", token);
		nva[n++] = ( nghttp2_nv ) {
			( uint8_t * )"authorization", ( uint8_t * )auth,
			13, ( uint8_t )strlen(auth), NGHTTP2_NV_FLAG_NONE
		};
	}
	return n;
}

static void
it_add_content_type(nghttp2_nv *nva, size_t *n)
{
	nva[*n] = ( nghttp2_nv ) {
		( uint8_t * )"content-type",
		( uint8_t * )"application/yang-data+json",
		12, 26, NGHTTP2_NV_FLAG_NONE
	};
	(*n)++;
}

/* ------------------------------------------------------------------ */
/* direct sysrepo check of a candidate leaf (datastore effect)        */
/* ------------------------------------------------------------------ */

static int
it_candidate_enable_nacm(int *value_out)
{
	sr_conn_ctx_t *conn = NULL;
	sr_session_ctx_t *sess = NULL;
	sr_val_t *val = NULL;
	int rc;

	if (sr_connect(0, &conn) != 0) {
		return -1;
	}
	if (sr_session_start(conn, SR_DS_CANDIDATE, &sess) != 0) {
		sr_disconnect(conn);
		return -1;
	}
	rc = sr_get_item(sess, "/ietf-netconf-acm:nacm/enable-nacm", 0, &val);
	if (rc == SR_ERR_OK) {
		*value_out = (val && val->data.bool_val) ? 1 : 0;
	} else if (rc == SR_ERR_NOT_FOUND) {
		/* Absent leaf = YANG default (enable-nacm defaults true). */
		*value_out = 1;
		rc = 0;
	}
	sr_free_val(val);
	sr_session_stop(sess);
	sr_disconnect(conn);
	return (rc == 0) ? 0 : -1;
}

/* One request on a fresh connection (a second nghttp2 session on the
 * same socket re-sends the client preface and hangs the server). */
static int
it_request(const char *sock_path, const char *method, const char *path,
	const char *token, const void *payload, size_t payload_len,
	it_client_t *c)
{
	nghttp2_nv nva[8];
	size_t n = it_build_nva(nva, method, path, token);
	int fd;
	int rc;

	if (payload) {
		it_add_content_type(nva, &n);
	}
	fd = it_connect(sock_path);
	if (fd < 0) {
		memset(c, 0, sizeof(*c));
		return -1;
	}
	rc = it_exchange(fd, nva, n, payload, payload_len, c);
	close(fd);
	return rc;
}

/* Poll the out-of-band candidate leaf until it reads @p expected or
 * the 30 s deadline passes (well past any SHM propagation lag; this
 * exercises write visibility, not timing). A fresh sysrepo connection can
 *   briefly
 * see the pre-write snapshot (SHM propagation lag, amplified by the
 * SIGKILLed server child), so a single read is not proof of a lost
 * write. Returns 0 when the expected value is observed. */
static int
it_candidate_wait_enable_nacm(int expected, int *value_out)
{
	struct timespec now, deadline;
	struct timespec pause = {0, 50000000L}; /* 50 ms */

	clock_gettime(CLOCK_MONOTONIC, &deadline);
	deadline.tv_sec += 30;
	for ( ;; ) {
		int value = -1;

		if ((it_candidate_enable_nacm(&value) == 0) &&
		        (value == expected)) {
			*value_out = value;
			return 0;
		}
		if ((clock_gettime(CLOCK_MONOTONIC, &now) != 0) ||
		        (now.tv_sec > deadline.tv_sec) ||
		        ((now.tv_sec == deadline.tv_sec) &&
		        (now.tv_nsec >= deadline.tv_nsec))) {
			return -1;
		}
		nanosleep(&pause, NULL);
	}
}

/* Set the candidate enable-nacm leaf directly through sysrepo, then
 * verify by reading back: an apply can return OK while a fresh
 * connection still sees the previous value briefly (SHM staleness
 * after a killed server), so retry the whole write once. */
static int
it_candidate_set_enable_nacm(int value)
{
	sr_conn_ctx_t *conn = NULL;
	sr_session_ctx_t *sess = NULL;
	int rc = -1;
	int attempt;

	for (attempt = 0; attempt < 2; attempt++) {
		int got = -1;

		if ((sr_connect(0, &conn) == 0) &&
		        (sr_session_start(conn, SR_DS_CANDIDATE, &sess) == 0)) {
			if (sr_set_item_str(sess,
				    "/ietf-netconf-acm:nacm/enable-nacm",
				    value ? "true" : "false", NULL, 0) == 0) {
				rc = sr_apply_changes(sess, 0);
			}
			sr_session_stop(sess);
		}
		if (conn) {
			sr_disconnect(conn);
			conn = NULL;
		}
		if (rc != 0) {
			break;
		}
		if ((it_candidate_enable_nacm(&got) == 0) && (got == value)) {
			return 0;
		}
	}
	return rc;
}

/* ------------------------------------------------------------------ */
/* tests                                                               */
/* ------------------------------------------------------------------ */

Test(Integration, discovery_and_unauthenticated_401)
{
	char sock_path[128];
	char *token;
	pid_t pid = -1;
	it_client_t disc;
	it_client_t unauth;
	int disc_rc;
	int unauth_rc;
	char disc_body[IT_BODY_CAP];

	it_ensure_keys();
	token = it_mint_token();
	cr_assert_not_null(token, "mint token");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	disc_rc = it_request(sock_path, "GET", "/restconf", token, NULL,
		    0, &disc);
	snprintf(disc_body, sizeof(disc_body), "%s", disc.body);
	/* No token: the body gate drops the body and the router
	 * answers 401. */
	unauth_rc = it_request(sock_path, "GET",
		    "/restconf/data/ietf-netconf-acm:nacm/enable-nacm", NULL,
		    NULL, 0, &unauth);
	it_stop_server(pid, sock_path);
	free(token);
	cr_assert_eq(disc_rc, 0, "discovery request completed");
	cr_assert_eq(disc.status, 200, "discovery status");
	cr_assert_not_null(strstr(disc_body, "data"),
		"discovery body lists data resource");
	cr_assert_eq(unauth_rc, 0, "unauthenticated request completed");
	cr_assert_eq(unauth.status, 401, "no token → 401");
}

Test(Integration, write_then_read_candidate_via_h2c)
{
	static const char payload[] =
	        "{\"ietf-netconf-acm:nacm\":{\"enable-nacm\":true}}";
	char sock_path[128];
	char *token;
	pid_t pid = -1;
	it_client_t put_c;
	it_client_t get_c;
	int put_rc;
	int get_rc;
	int put_status;
	int get_status;
	int value = -1;
	char get_body[IT_BODY_CAP];

	it_ensure_keys();
	token = it_mint_token();
	cr_assert_not_null(token, "mint token");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	put_rc = it_request(sock_path, "PUT",
		    "/restconf/ds/ietf-datastores:candidate/ietf-netconf-acm:nacm/enable-nacm",
		    token, payload, sizeof(payload) - 1, &put_c);
	put_status = put_c.status;
	get_rc = it_request(sock_path, "GET",
		    "/restconf/ds/ietf-datastores:candidate/ietf-netconf-acm:nacm/enable-nacm",
		    token, NULL, 0, &get_c);
	get_status = get_c.status;
	snprintf(get_body, sizeof(get_body), "%s", get_c.body);
	it_stop_server(pid, sock_path);
	/* Datastore effect, verified out of band through sysrepo. */
	cr_assert_eq(it_candidate_wait_enable_nacm(1, &value), 0,
		"candidate leaf persisted as true");
	/* Restore the previous state (candidate default: false). */
	cr_assert_eq(it_candidate_set_enable_nacm(0), 0,
		"candidate restore to false");
	free(token);
	cr_assert_eq(put_rc, 0, "PUT completed");
	cr_assert(put_status == 201 || put_status == 204,
		"PUT candidate accepted (got %d)", put_status);
	cr_assert_eq(get_rc, 0, "GET completed");
	cr_assert_eq(get_status, 200, "GET candidate status");
	cr_assert_not_null(strstr(get_body, "true"),
		"enable-nacm=true read back over h2c");
}

Test(Integration, write_without_token_401_and_no_effect)
{
	static const char payload[] =
	        "{\"ietf-netconf-acm:nacm\":{\"enable-nacm\":true}}";
	char sock_path[128];
	char *token;
	pid_t pid = -1;
	it_client_t c;
	int rc;
	int status;
	int before = -1;
	int after = -1;

	it_ensure_keys();
	token = it_mint_token();
	cr_assert_not_null(token, "mint token");
	/* Known starting state, independent of earlier tests. */
	cr_assert_eq(it_candidate_set_enable_nacm(0), 0,
		"candidate preset to false");
	cr_assert_eq(it_candidate_enable_nacm(&before), 0,
		"candidate state before");
	cr_assert_eq(before, 0, "preset applied");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	rc = it_request(sock_path, "PUT",
		    "/restconf/ds/ietf-datastores:candidate/ietf-netconf-acm:nacm/enable-nacm",
		    NULL, payload, sizeof(payload) - 1, &c);
	status = c.status;
	it_stop_server(pid, sock_path);
	cr_assert_eq(it_candidate_wait_enable_nacm(before, &after), 0,
		"unauthenticated write had no effect");
	free(token);
	cr_assert_eq(rc, 0, "unauthenticated PUT completed");
	cr_assert_eq(status, 401, "no token \u2192 401");
}

Test(Integration, factory_default_write_405_error_body)
{
	static const char payload[] =
	        "{\"ietf-netconf-acm:nacm\":{\"enable-nacm\":false}}";
	char sock_path[128];
	char *token;
	pid_t pid = -1;
	it_client_t c;
	int rc;
	int status;
	char body[IT_BODY_CAP];

	it_ensure_keys();
	token = it_mint_token();
	cr_assert_not_null(token, "mint token");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	rc = it_request(sock_path, "PUT",
		    "/restconf/ds/ietf-factory-default:factory-default/ietf-netconf-acm:nacm/enable-nacm",
		    token, payload, sizeof(payload) - 1, &c);
	status = c.status;
	snprintf(body, sizeof(body), "%s", c.body);
	it_stop_server(pid, sock_path);
	free(token);
	cr_assert_eq(rc, 0, "PUT completed");
	cr_assert_eq(status, 405, "factory-default write refused");
	cr_assert(body[0] != '\0', "405 has an error body");
	cr_assert_not_null(strstr(body, "operation-not-supported"),
		"operation-not-supported tag over the wire");
}

/* Clean shutdown: SIGTERM must be drained from the signalfd, the
 * serve loop exits and main returns 0 after rc_router_free()
 * deregisters from sysrepo — not a death by signal. */
Test(Integration, clean_shutdown_on_sigterm)
{
	char sock_path[128];
	pid_t pid = -1;
	int status = 0;
	struct timespec now;
	int64_t deadline_ms;
	int exited = 0;

	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	cr_assert_eq(kill(pid, SIGTERM), 0, "SIGTERM sent");
	clock_gettime(CLOCK_MONOTONIC, &now);
	deadline_ms = now.tv_sec * 1000 + (now.tv_nsec / 1000000) + 30000;
	while (!exited) {
		struct timespec pause = {0, 10000000L}; /* 10 ms */

		if (waitpid(pid, &status, WNOHANG) == pid) {
			exited = 1;
			break;
		}
		clock_gettime(CLOCK_MONOTONIC, &now);
		if ((now.tv_sec * 1000 + (now.tv_nsec / 1000000)) >=
		        deadline_ms) {
			break;
		}
		nanosleep(&pause, NULL);
	}
	if (!exited) {
		( void )kill(pid, SIGKILL);
		( void )waitpid(pid, &status, 0);
	}
	( void )unlink(sock_path);
	cr_assert(exited, "server exited on SIGTERM");
	cr_assert(WIFEXITED(status) && (WEXITSTATUS(status) == 0),
		"clean exit 0 after SIGTERM (sysrepo deregistration)");
}

Test(Integration, unauthenticated_requests_always_401)
{
	static const char payload[] = "{}";
	char sock_path[128];
	char *token;
	pid_t pid = -1;
	it_client_t c;
	int rc;

	it_ensure_keys();
	token = it_mint_token();
	cr_assert_not_null(token, "mint token");
	snprintf(sock_path, sizeof(sock_path),
		"/tmp/restconf-it-authfirst-%ld.sock", ( long )getpid());
	cr_assert_eq(it_start_server(sock_path, &pid), 0,
		"real server started");
	/* Each of these used to answer a schema/datastore oracle
	 * (400/404/405) before authentication; all must now be 401. */
	rc = it_request(sock_path, "GET",
		    "/restconf/data/ietf-netconf-acm:nacm?depth=banana",
		    NULL, NULL, 0, &c);
	cr_assert_eq(rc, 0, "bad-query GET completed");
	cr_assert_eq(c.status, 401, "bad query without token → 401, not 400");
	rc = it_request(sock_path, "GET",
		    "/restconf/data/no-such-module:thing", NULL, NULL, 0, &c);
	cr_assert_eq(rc, 0, "unknown-path GET completed");
	cr_assert_eq(c.status, 401,
		"unknown path without token → 401, not 404");
	rc = it_request(sock_path, "PUT",
		    "/restconf/ds/ietf-datastores:operational/ietf-netconf-acm:nacm/enable-nacm",
		    NULL, payload, sizeof(payload) - 1, &c);
	cr_assert_eq(rc, 0, "operational PUT completed");
	cr_assert_eq(c.status, 401,
		"read-only datastore without token → 401, not 405");
	rc = it_request(sock_path, "POST", "/restconf/operations/no-such-rpc",
		    NULL, payload, sizeof(payload) - 1, &c);
	cr_assert_eq(rc, 0, "unknown RPC completed");
	cr_assert_eq(c.status, 401, "unknown RPC without token → 401, not 404");
	rc = it_request(sock_path, "HEAD",
		    "/restconf/data/restconf-state/streams/NETCONF",
		    NULL, NULL, 0, &c);
	cr_assert_eq(rc, 0, "HEAD stream completed");
	cr_assert_eq(c.status, 401, "HEAD stream without token → 401, not 405");
	it_stop_server(pid, sock_path);
	free(token);
}

#endif /* RESTCONF_TEST_FILE_BACKEND */
