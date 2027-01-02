///
/// http — h2c listener behind the nghttp2 boundary (thread 1 of the 2-thread
/// model). Speaks HTTP/2 Cleartext only; TLS is terminated by the reverse
/// proxy in front of this process — never here.
///
/// The rest of the server sees plain structs and a function pointer — never
/// nghttp2_*. Remplaçable par h2o/quiche/maison sans toucher au routage.
///
/// Lifecycle: rc_http_serve() blocks (it IS the accept loop). Handler runs
/// synchronously inside it — a slow handler stalls all connections, which is
/// the accepted price of the 2-thread model.
///

#ifndef RESTCONF_HTTP_H
#define RESTCONF_HTTP_H

#include <stddef.h>
#include <stdint.h>

#define RC_HTTP_MAX_HEADERS 64
#define RC_HTTP_MAX_RESP_HEADERS 32
#define RC_HTTP_MAX_BODY (1024 * 1024)
/* Default process-wide cap on assembled request bodies (all connections
 * and streams combined): per-stream bounds alone allow
 * RC_HTTP_MAX_CONNS * RC_HTTP_MAX_STREAMS * max_body. */
#define RC_HTTP_GLOBAL_BODY_BUDGET (4 * RC_HTTP_MAX_BODY)
#define RC_HTTP_PATH_MAX 2048
#define RC_HTTP_METHOD_MAX 16
#define RC_HTTP_NAME_MAX 128
#define RC_HTTP_VALUE_MAX 1024

typedef enum {
	RC_BIND_TCP,
	RC_BIND_UNIX
} rc_bind_kind_t;

typedef struct {
	rc_bind_kind_t kind;
	/* RC_BIND_TCP */
	char host[64];
	uint16_t port;
	/* RC_BIND_UNIX */
	char sock_path[256];
} rc_http_bind_t;

typedef struct {
	char name[RC_HTTP_NAME_MAX];
	char value[RC_HTTP_VALUE_MAX];
} rc_http_header_t;

typedef struct {
	char method[RC_HTTP_METHOD_MAX];
	char path[RC_HTTP_PATH_MAX];
	size_t header_count;
	rc_http_header_t headers[RC_HTTP_MAX_HEADERS];
	unsigned char *body; /* http-owned; valid only during the handler call;
	                        router must not free */
	size_t body_len;
} rc_http_request_t;

/// Long-lived (SSE) response provider. next() fills *buf (malloc'd;
/// http takes ownership and frees it after flush) and *len, returns 1
/// when a chunk is ready, 0 when nothing is available yet (the stream
/// defers), -1 when the stream is finished (EOF). next() must be
/// side-effect-free when it returns 0. on_close (optional) runs
/// exactly once when the stream closes for any reason (EOF, RST_STREAM,
/// flush failure, connection teardown, serve exit) and takes
/// ownership of user: it must free it. When on_close is NULL, http
/// frees user itself. The provider itself is router-malloc'd; http
/// owns it after submit and frees the struct (never user twice).
typedef struct rc_http_stream {
	void *user;

	int (*next)(void *user, unsigned char **buf, size_t *len);
	void (*on_close)(void *user);
} rc_http_stream_t;

typedef struct {
	int status;        /* e.g. 200, 404, 501 */
	size_t header_count;
	rc_http_header_t headers[RC_HTTP_MAX_RESP_HEADERS];
	unsigned char *body; /* router-malloc'd; http copies it synchronously
	                        at submit time and frees the router buffer
	                        immediately after submit (before any flush);
	                        router must not free */
	size_t body_len;
	rc_http_stream_t *stream; /* long-lived response (SSE); mutually
	                             exclusive with body — http owns it after
	                             submit and frees it on stream close */
} rc_http_response_t;

typedef int (*rc_http_handler_t)(const rc_http_request_t *req,
	rc_http_response_t *resp, void *user);

/// Pre-body gate — called once, on the first DATA chunk, with the
/// materialised headers/pseudo-headers (body still empty). Returns 1
/// to assemble the body, 0 to drop every body byte as it arrives (no
/// assembly, no max_body check). NULL = assemble always. Dispatch is
/// unaffected: the handler still runs at END_STREAM (with an empty
/// body when dropped) and remains authoritative.
typedef int (*rc_http_body_gate_t)(const rc_http_request_t *req,
	void *user);

/// Optional signal hook (user = handler user): called from the serve
/// loop, once per pending signal drained from the signalfd (never from
/// signal-handler context). Return 1 to keep serving (signal handled,
/// e.g. a future SIGHUP config reload), 0 to stop the loop. NULL =
/// every handled signal (SIGHUP, SIGINT, SIGQUIT, SIGTERM) stops it.
typedef int (*rc_http_signal_hook_t)(int signo, void *user);

typedef struct {
	rc_http_bind_t bind;
	size_t max_body;   /* per-stream request body bound; 0 → RC_HTTP_MAX_BODY */
	size_t global_body_budget; /* process-wide assembled-body cap;
				    0 → RC_HTTP_GLOBAL_BODY_BUDGET */
	size_t idle_timeout_s;     /* idle connection / incomplete stream
				    sweep; 0 → RC_HTTP_IDLE_TIMEOUT_S */
	int allow_non_loopback;    /* 0 → TCP binds resolving outside the
				    loopback range are refused (h2c must sit
				    behind the TLS-terminating proxy) */

/// Optional per-iteration hook (user = handler user): lets the
/// router drain async events (sysrepo subscriptions) and feed
/// open streams before they are resumed. NULL = no hook.
	void (*pump)(void *user);

/// Optional pre-body gate (user = handler user): see
/// rc_http_body_gate_t. NULL = assemble every body.
	rc_http_body_gate_t body_gate;

/// Optional signal hook (user = handler user): see
/// rc_http_signal_hook_t. NULL = any handled signal stops the loop.
	rc_http_signal_hook_t signal_hook;
} rc_http_config_t;

/// Parse a bind spec: "tcp:host:port" | "unix:/path" | "host:port" (→ TCP).
/// Returns 0 on success, -1 on a malformed spec.
int rc_http_parse_bind(const char *spec, rc_http_bind_t *out);

/// Is the bind local only? Unix sockets always are; a TCP bind is local
/// only when every address its host resolves to is a loopback address.
/// Unresolvable hosts fail closed (not local). NULL → 0.
int rc_http_bind_is_local(const rc_http_bind_t *bind);

/// Block SIGHUP/SIGINT/SIGQUIT/SIGTERM (queued, not delivered) and
/// ignore every other catchable signal (SIGPIPE included). Call this
/// before creating any thread (e.g. before rc_router_new): signal
/// masks are per-thread, so a worker spawned later must inherit the
/// blocked mask or the kernel will deliver a shutdown signal to it
/// with the default disposition and kill the process. rc_http_serve()
/// re-applies it defensively and then folds the signals into a
/// non-blocking signalfd. Idempotent.
void rc_http_block_signals(void);

/// Blocking accept loop. Returns 0 on clean exit (handled signal
/// drained from the signalfd, or rc_http_request_stop()), -1 on setup
/// failure. cfg->max_body bounds the request body; 0 selects the
/// default. On entry it blocks SIGHUP/SIGINT/SIGQUIT/SIGTERM (queued
/// in a non-blocking, close-on-exec signalfd folded into the poll set,
/// so shutdown is prompt and no signal handler runs) and ignores every
/// other catchable signal (SIGPIPE included). All file descriptors
/// created here are close-on-exec.
int rc_http_serve(const rc_http_config_t *cfg, rc_http_handler_t handler,
	void *user);

/// Ask a running rc_http_serve() to exit at the next poll round.
/// In-process fallback only (signal-driven shutdown goes through the
/// signalfd and cfg->signal_hook).
void rc_http_request_stop(void);

#endif
