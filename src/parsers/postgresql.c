#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include <libpq-fe.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>
#include <string.h>
#include <query/type.h>
#include "common/validator.h"
#include "common/logs.h"
#include "metric/metric_types.h"
#include "dstructures/queue.h"
#include "dstructures/uv_cache.h"
#include "events/context_arg.h"
#include "events/metrics.h"
#include "common/rtime.h"
#include <main.h>

char *mask_password(const char *url);


#define PG_TYPE_PG 0
#define PG_TYPE_PGBOUNCER 1
#define PG_TYPE_ODYSSEY 2
#define PG_TYPE_PGPOOL 3

typedef struct pg_data {
	PGconn *conn;
	int type;
	int poll_dup_fd;
	uv_timer_t *session_timer;
} pg_data;

typedef struct pg_stale_poll {
	int dup_fd;
} pg_stale_poll;

void pg_poll_event(uv_poll_t* handle, int status, int events);
void run_close(context_arg *carg);
static void postgresql_error_metric_msg(context_arg *carg, const char *errmsg);
void postgresql_connect_ok(context_arg *carg, uint64_t ok);

static pg_data *pg_data_new(int type)
{
	pg_data *data = calloc(1, sizeof(*data));
	if (!data)
		return NULL;
	data->type = type;
	data->poll_dup_fd = -1;
	return data;
}

/* Stop and recycle the one-shot scrape timer. Safe if already stopped/null. */
static void postgresql_session_timer_stop(pg_data *data)
{
	uv_timer_t *timer;

	if (!data || !data->session_timer)
		return;

	timer = data->session_timer;
	data->session_timer = NULL;
	timer->data = NULL;
	uv_timer_stop(timer);
	alligator_timer_cache_push(timer);
}

static void postgresql_session_timeout(uv_timer_t *timer)
{
	context_arg *carg;
	pg_data *data;

	if (!timer)
		return;

	carg = timer->data;
	uv_timer_stop(timer);

	if (carg) {
		data = carg->data;
		if (data && data->session_timer == timer)
			data->session_timer = NULL;
	} else {
		data = NULL;
	}

	timer->data = NULL;
	alligator_timer_cache_push(timer);

	if (!carg)
		return;

	carglog(carg, L_WARN, "postgresql: timeout key=%s host=%s timeout_ms=%"u64"\n",
		carg->key, carg->host[0] ? carg->host : "-", carg->timeout);
	carg->timeout_counter++;
	carg->parser_status = 0;
	postgresql_error_metric_msg(carg, "timeout expired");

	if (data && data->conn && PQstatus(data->conn) != CONNECTION_OK)
		postgresql_connect_ok(carg, 0);

	run_close(carg);
}

static int postgresql_session_timer_arm(context_arg *carg)
{
	pg_data *data;
	uv_timer_t *timer;
	uint64_t timeout_ms;

	if (!carg || !carg->loop)
		return 0;

	data = carg->data;
	if (!data)
		return 0;

	postgresql_session_timer_stop(data);

	timeout_ms = carg->timeout;
	if (timeout_ms < 1)
		timeout_ms = 5000;

	timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
	if (!timer)
		return 0;

	timer->data = carg;
	uv_timer_init(carg->loop, timer);
	data->session_timer = timer;
	uv_timer_start(timer, postgresql_session_timeout, timeout_ms, 0);
	carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"session timer armed\", \"timeout_ms\": %"u64"}\n",
		carg->fd, carg->key, timeout_ms);
	return 1;
}

/*
 * libuv 1.44.2 uv_poll_init() watches the given fd as-is (no internal dup).
 * PQconnectPoll() may close() that socket and open another while retrying
 * addresses (A+AAAA, connect fail). close() of an fd still in epoll makes the
 * next uv__io_poll() epoll_ctl() fail with EBADF/ENOENT and abort().
 * Poll a dup so libpq can replace its fd; rebind when the file description changes.
 */
static int postgresql_fds_are_same(int a, int b)
{
	struct stat sa, sb;

	if (a < 0 || b < 0)
		return 0;
	if (fstat(a, &sa) || fstat(b, &sb))
		return 0;
	return sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
}

static void on_stale_poll_closed(uv_handle_t *handle)
{
	pg_stale_poll *stale = handle->data;

	if (stale) {
		if (stale->dup_fd >= 0)
			close(stale->dup_fd);
		free(stale);
	}
	free(handle);
}

int postgresql_poll_abandon(context_arg *carg)
{
	pg_data *data;
	uv_poll_t *old;
	pg_stale_poll *stale;

	if (!carg || !carg->dynamic_socket)
		return 1;

	old = carg->dynamic_socket;
	/* Closing handle still owns carg cleanup via on_handle_closed; do not
	 * clear dynamic_socket or pretend abandon succeeded (would allow a new
	 * poll_bind while the old close callback is pending). */
	if (uv_is_closing((uv_handle_t *)old))
		return 0;

	stale = calloc(1, sizeof(*stale));
	if (!stale)
		return 0;

	data = carg->data;
	stale->dup_fd = (data && data->poll_dup_fd >= 0) ? data->poll_dup_fd : -1;
	if (data)
		data->poll_dup_fd = -1;

	carg->dynamic_socket = NULL;
	old->data = stale;
	uv_poll_stop(old);
	uv_close((uv_handle_t *)old, on_stale_poll_closed);
	return 1;
}

static int postgresql_poll_bind(context_arg *carg)
{
	pg_data *data;
	int pq_fd;
	int dup_fd;
	int err;
	uv_poll_t *handle;

	if (!carg || !carg->loop)
		return 0;

	data = carg->data;
	if (!data || !data->conn)
		return 0;

	if (carg->dynamic_socket && uv_is_closing((uv_handle_t *)carg->dynamic_socket))
		return 0;

	pq_fd = PQsocket(data->conn);
	if (pq_fd < 0)
		return 0;

	if (carg->dynamic_socket && data->poll_dup_fd >= 0 && carg->fd == pq_fd
	    && postgresql_fds_are_same(data->poll_dup_fd, pq_fd)) {
		return 1;
	}

	if (carg->dynamic_socket) {
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"rebind poll fd\", \"pq_fd\": %d, \"old_dup\": %d}\n",
			pq_fd, carg->key, pq_fd, data->poll_dup_fd);
		if (!postgresql_poll_abandon(carg))
			return 0;
	}

	dup_fd = dup(pq_fd);
	if (dup_fd < 0) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"dup PQsocket failed\", \"message\": \"%s\"}\n",
			pq_fd, carg->key, strerror(errno));
		return 0;
	}

	handle = calloc(1, sizeof(*handle));
	if (!handle) {
		close(dup_fd);
		return 0;
	}

	err = uv_poll_init(carg->loop, handle, dup_fd);
	if (err) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"uv_poll_init failed\", \"message\": \"%s\"}\n",
			pq_fd, carg->key, uv_strerror(err));
		close(dup_fd);
		free(handle);
		return 0;
	}

	handle->data = carg;
	carg->dynamic_socket = handle;
	carg->fd = pq_fd;
	data->poll_dup_fd = dup_fd;
	carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"initiated dynamic socket\", \"dup_fd\": %d}\n",
		carg->fd, carg->key, dup_fd);
	return 1;
}

static int postgresql_poll_start_events(context_arg *carg, int uv_events)
{
	int err;

	if (!postgresql_poll_bind(carg))
		return 0;
	if (!carg->dynamic_socket || uv_is_closing((uv_handle_t *)carg->dynamic_socket))
		return 0;

	err = uv_poll_start(carg->dynamic_socket, uv_events, pg_poll_event);
	if (err) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"uv_poll_start failed\", \"message\": \"%s\"}\n",
			carg->fd, carg->key, uv_strerror(err));
		return 0;
	}
	return 1;
}


postgresql_query_ctx* postgresql_query_ctx_init(context_arg *carg, char *query, void callback(PGresult*, query_node*, context_arg*, char*), char *database_class, query_node *qn) {
	postgresql_query_ctx *pqctx = calloc(1, sizeof(*pqctx));
	pqctx->callback = callback;
	pqctx->query = query;
	pqctx->qn = qn;
	pqctx->database_class = database_class;
	return pqctx;
}


void postgresql_query_init(PGconn *conn, char *query, query_node *qn, context_arg *carg, void callback(PGresult*, query_node*, context_arg*, char*), char *database_class)
{
	if (!carg->pg_queue)
		carg->pg_queue = queue_init();
	postgresql_query_ctx *pqctx = postgresql_query_ctx_init(carg, query, callback, database_class, qn);
	carglog(carg, L_DEBUG, "postgresql: query_init key=%s query_len=%zu\n",
		carg->key, query ? strlen(query) : 0);

	queue_push(carg->pg_queue, pqctx);

}

/* strcasestr is not ISO C99; match PQerrorMessage case-insensitively. */
static const char *pg_strcasestr(const char *haystack, const char *needle)
{
	size_t i, j;
	size_t hlen, nlen;

	if (!haystack || !needle)
		return NULL;
	hlen = strlen(haystack);
	nlen = strlen(needle);
	if (!nlen)
		return haystack;
	for (i = 0; i + nlen <= hlen; i++)
	{
		for (j = 0; j < nlen; j++)
		{
			if (tolower((unsigned char)haystack[i + j]) != tolower((unsigned char)needle[j]))
				break;
		}
		if (j == nlen)
			return haystack + i;
	}
	return NULL;
}

static int pg_err_has(const char *errmsg, const char *needle)
{
	return pg_strcasestr(errmsg, needle) != NULL;
}

static int pg_err_has_any(const char *errmsg, const char *const *needles)
{
	size_t i;

	for (i = 0; needles[i]; i++)
	{
		if (pg_err_has(errmsg, needles[i]))
			return 1;
	}
	return 0;
}

const char *postgresql_error_reason(const char *errmsg)
{
	static const char *all_backends_down[] = {
		"all backend nodes are down",
		"pgpool is not accepting any new connections",
		NULL
	};
	static const char *backend_connect_failed[] = {
		"failed to connect to remote server",
		"unable to connect to backend",
		"failed to create a backend",
		NULL
	};
	static const char *backend_login_failed[] = {
		"server login failed",
		"server login has been failing",
		NULL
	};
	static const char *backend_connect_failed_generic[] = {
		"connect failed",
		"cannot connect",
		"server DNS lookup failed",
		NULL
	};
	static const char *hba_rejected[] = {
		"no pg_hba.conf entry",
		"pg_hba.conf rejects",
		"no pool_hba.conf entry",
		"host based authentication rejected",
		"host rejected",
		"login rejected",
		"unix socket login rejected",
		NULL
	};
	static const char *auth_failed[] = {
		"password authentication failed",
		"SASL authentication failed",
		"authentication failed",
		"certificate authentication failed",
		"ldap authentication failed",
		"PAM authentication failed",
		"empty password",
		"no password supplied",
		"incorrect user",
		NULL
	};
	static const char *pool_size_reached[] = {
		"too many active clients for user",
		"pool_size for",
		NULL
	};
	static const char *too_many_connections[] = {
		"too many client tcp connections",
		"too many tcp connections",
		"client connections exceeded",
		"no more connections allowed",
		"sorry, too many clients already",
		"too many connections",
		"remaining connection slots are reserved",
		NULL
	};
	static const char *idle_in_transaction_timeout[] = {
		"idle in transaction",
		"idle-in-transaction",
		"idle_in_transaction",
		NULL
	};
	static const char *idle_timeout[] = {
		"idle timeout",
		"client_idle_timeout",
		"client_idle_limit",
		"idle session timeout",
		NULL
	};
	static const char *timeout[] = {
		"timeout expired",
		"timed out",
		"query_wait_timeout",
		"query_timeout",
		"client_login_timeout",
		"connect timeout",
		"canceling authentication due to timeout",
		"authentication timeout",
		NULL
	};
	static const char *ssl_required[] = {
		"SSL is required",
		"SSL required",
		"TLS connection required",
		"server does not support SSL, but SSL was required",
		NULL
	};
	static const char *ssl_error[] = {
		"TLS startup failed",
		"server refused SSL",
		"certificate verify failed",
		"SSL",
		NULL
	};
	static const char *shutdown[] = {
		"pooler is shutting down",
		"Odyssey is gracefully shutting down",
		"server shutting down",
		NULL
	};
	static const char *system_not_ready[] = {
		"the database system is starting up",
		"not accepting connections",
		"shutting down",
		"in recovery mode",
		NULL
	};
	static const char *protocol_error[] = {
		"unsupported frontend protocol",
		"invalid startup packet",
		"unexpected message type",
		"old V2 protocol",
		NULL
	};
	static const char *host_not_found[] = {
		"could not translate host name",
		"Name or service not known",
		NULL
	};
	static const char *connection_reset[] = {
		"Connection reset",
		"Broken pipe",
		NULL
	};
	static const char *network_unreachable[] = {
		"No route to host",
		"Network is unreachable",
		NULL
	};
	static const char *server_closed[] = {
		"server closed the connection unexpectedly",
		"SSL SYSCALL error: EOF",
		NULL
	};
	static const char *cannot_reach_server[] = {
		"connection to server",
		"could not connect",
		"connection to server on socket",
		NULL
	};

	if (!errmsg || !*errmsg)
		return "unknown";

	if (pg_err_has(errmsg, "route for") && pg_err_has(errmsg, "is not found"))
		return "route_not_found";
	if (pg_err_has(errmsg, "client routing failed"))
		return "routing_failed";
	if (pg_err_has(errmsg, "can't find suitable host for tsa"))
		return "tsa_host_not_found";
	if (pg_err_has_any(errmsg, all_backends_down))
		return "all_backends_down";
	if (pg_err_has(errmsg, "failed to get remote server connection"))
		return "backend_attach_failed";
	if (pg_err_has_any(errmsg, backend_connect_failed))
		return "backend_connect_failed";
	if (pg_err_has_any(errmsg, backend_login_failed))
		return "backend_login_failed";
	if (pg_err_has_any(errmsg, backend_connect_failed_generic))
		return "backend_connect_failed";
	if (pg_err_has_any(errmsg, hba_rejected))
		return "hba_rejected";
	if (pg_err_has_any(errmsg, auth_failed))
		return "auth_failed";
	if (pg_err_has(errmsg, "user blocked"))
		return "user_blocked";
	if (pg_err_has_any(errmsg, pool_size_reached))
		return "pool_size_reached";
	if (pg_err_has_any(errmsg, too_many_connections))
		return "too_many_connections";
	if (pg_err_has_any(errmsg, idle_in_transaction_timeout))
		return "idle_in_transaction_timeout";
	if (pg_err_has_any(errmsg, idle_timeout))
		return "idle_timeout";
	if (pg_err_has_any(errmsg, timeout))
		return "timeout";
	if (pg_err_has(errmsg, "no such database") ||
	    (pg_err_has(errmsg, "database") && pg_err_has(errmsg, "does not exist")))
		return "database_missing";
	if (pg_err_has(errmsg, "database") && pg_err_has(errmsg, "is disabled"))
		return "database_disabled";
	if (pg_err_has(errmsg, "no such user") ||
	    (pg_err_has(errmsg, "role") && pg_err_has(errmsg, "does not exist")))
		return "role_missing";
	if (pg_err_has(errmsg, "not permitted to log in"))
		return "role_cannot_login";
	if (pg_err_has(errmsg, "permission denied"))
		return "permission_denied";
	if (pg_err_has_any(errmsg, ssl_required))
		return "ssl_required";
	if (pg_err_has_any(errmsg, server_closed))
		return "server_closed";
	if (pg_err_has_any(errmsg, ssl_error))
		return "ssl_error";
	if (pg_err_has_any(errmsg, shutdown))
		return "shutdown";
	if (pg_err_has_any(errmsg, system_not_ready))
		return "system_not_ready";
	if (pg_err_has(errmsg, "soft out of memory"))
		return "soft_oom";
	if (pg_err_has(errmsg, "replication lag"))
		return "replication_lag_rejected";
	if (pg_err_has_any(errmsg, protocol_error))
		return "protocol_error";
	if (pg_err_has_any(errmsg, host_not_found))
		return "host_not_found";
	if (pg_err_has(errmsg, "Connection refused"))
		return "connection_refused";
	if (pg_err_has_any(errmsg, connection_reset))
		return "connection_reset";
	if (pg_err_has_any(errmsg, network_unreachable))
		return "network_unreachable";
	if (pg_err_has_any(errmsg, cannot_reach_server))
		return "cannot_reach_server";
	/* Odyssey/PgBouncer admin console rejected SHOW/SET (unknown command). */
	if (pg_err_has(errmsg, "console command error"))
		return "console_command_error";
	return "other";
}

static void postgresql_error_metric_msg(context_arg *carg, const char *errmsg)
{
	const char *reason;
	const char *carg_name;
	uint64_t one = 1;

	namespace_metric_family_set(NULL, carg, "postgresql_errors_total", METRIC_TYPE_COUNTER,
		"Total PostgreSQL scrape errors by classified reason.");

	reason = postgresql_error_reason(errmsg);
	if (carg && carg->name && carg->name[0])
		carg_name = carg->name;
	else if (carg && carg->parser_name && carg->parser_name[0])
		carg_name = carg->parser_name;
	else
		carg_name = "unknown";
	/* Accumulate: metric_add would overwrite each scrape with 1. */
	metric_update_labels2("postgresql_errors_total", &one, DATATYPE_UINT, carg,
		"name", (char *)carg_name, "reason", (char *)reason);
}

void postgresql_error_metric(PGconn *conn, context_arg *carg)
{
	const char *errmsg = (conn && PQerrorMessage(conn)) ? PQerrorMessage(conn) : NULL;

	postgresql_error_metric_msg(carg, errmsg);
}

void postgresql_connect_ok(context_arg *carg, uint64_t ok)
{
	namespace_metric_family_set(NULL, carg, "alligator_session_connect_ok", METRIC_TYPE_GAUGE, "1 if the last backend connection attempt succeeded, 0 otherwise.");
	namespace_metric_family_set(NULL, carg, "alligator_session_connects_total", METRIC_TYPE_COUNTER, "Total connection attempts by key/proto/type/host.");

	alligator_session_connects_inc(carg);
	alligator_session_connect_ok_set(carg, ok);
	carg->connect_time_finish = setrtime();
	if (!ok)
		alligator_parser_ok_set(carg, 0, "tcp", carg->host);
}

static int postgresql_socket_avail(PGconn *conn)
{
	int avail = 0;
	int fd = conn ? PQsocket(conn) : -1;

	if (fd >= 0)
		(void)ioctl(fd, FIONREAD, &avail);
	if (avail < 0)
		return 0;
	return avail;
}

/* Free a data_lock child that never got a closable uv_poll session.
 * carg->key aliases the parent key and must not be freed. */
static void postgresql_free_failed_data_lock_child(context_arg *carg)
{
	if (!carg || !carg->data_lock)
		return;

	postgresql_session_timer_stop(carg->data);
	queue_free(carg->pg_queue, free);
	carg->pg_queue = NULL;
	free(carg->url);
	carg->url = NULL;
	free(carg->ns);
	carg->ns = NULL;
	free(carg->name);
	carg->name = NULL;
	free(carg->data);
	carg->data = NULL;
	free(carg);
}

/* Parent was unlinked (remove_from_hash) but kept alive for outstanding children. */
static void postgresql_try_free_parent(context_arg *parent)
{
	if (!parent || !parent->remove_from_hash || parent->data_lock)
		return;
	if (parent->lock || parent->dynamic_socket)
		return;

	postgresql_session_timer_stop(parent->data);
	queue_free(parent->pg_queue, free);
	parent->pg_queue = NULL;
	free(parent->data);
	parent->data = NULL;
	carg_free(parent);
}

void on_handle_closed(uv_handle_t* handle) {
    context_arg *carg = handle->data;
	pg_data *data;

	if (!carg) {
		free(handle);
		return;
	}

	data = carg->data;
	carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"closed socket\"}\n",
		carg->fd, carg->key, data ? (void *)data->conn : NULL);

	postgresql_session_timer_stop(data);

	if (data && data->poll_dup_fd >= 0) {
		close(data->poll_dup_fd);
		data->poll_dup_fd = -1;
	}

    if (data && data->conn) {
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"pqfinish\"}\n", carg->fd, carg->key);
		PQfinish(data->conn);
		data->conn = NULL;
    }

	if (carg->parental_carg) {
		context_arg *parent = carg->parental_carg;

		if (parent->lock)
			--parent->lock;
		/* Drop aliases before parent may be freed (key/labels/threaded_loop_name). */
		carg->parental_carg = NULL;
		carg->key = NULL;
		carg->labels = NULL;
		carg->threaded_loop_name = NULL;
		postgresql_try_free_parent(parent);
	}

	queue_free(carg->pg_queue, free);
	carg->pg_queue = NULL;
	carg->dynamic_socket = NULL;

	if (carg->remove_from_hash && !carg->data_lock) {
		if (carg->lock) {
			/* Children still hold parental_carg; free when lock hits 0. */
			free(handle);
			return;
		}
		free(carg->data);
		carg->data = NULL;
		carg_free(carg);
		free(handle);
		return;
	}

    if (carg->data_lock) {
        free(carg->url);
        free(carg->ns);
        free(carg->name);
		free(carg->data);
        free(carg);
    }

    free(handle);
}

static void run_close_internal(void *arg) {
	context_arg *carg = arg;

	if (!carg || !carg->dynamic_socket)
		return;

	/* Stop scrape timer before tearing down poll to avoid racing the timeout cb. */
	postgresql_session_timer_stop(carg->data);

	if (uv_is_closing((uv_handle_t*)carg->dynamic_socket)) {
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"run close\", \"function\": \"%s\"}\n", carg->fd, carg->key, "already closing");
		return;
	}

	uv_poll_stop(carg->dynamic_socket);
	alligator_parser_ok_set(carg, carg->parser_status, "tcp", carg->host);
	carg->close_time = setrtime();
	aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);
	uv_close((uv_handle_t*)carg->dynamic_socket, on_handle_closed);
}

void run_close(context_arg *carg) {
	if (!carg || !carg->dynamic_socket)
		return;

	if (threaded_loop_is_worker(carg->loop)) {
		if (threaded_loop_queue_work(carg->loop, run_close_internal, carg) == 0)
			return;
	}

	run_close_internal(carg);
}

int postgresql_run(void* arg);

void postgresql_write(PGresult* r, query_node *qn, context_arg *carg, char *database_class)
{

	carglog(carg, L_DEBUG, "pg status %d/%d\n", PQresultStatus(r), PGRES_TUPLES_OK);
	carglog(carg, L_DEBUG, "pg tuples %d, field %d\n", PQntuples(r), PQnfields(r));


	uint64_t i;
	uint64_t j;

	for (i=0; i<PQntuples(r); ++i)
	{
		alligator_ht *hash = alligator_ht_init(NULL);

		for (j=0; j<PQnfields(r); ++j)
		{
			char *colname = PQfname(r, j);
			if (PQftype(r, j) == 16) // BOOLOID
			{
				char *res = PQgetvalue(r, i, j);
				query_field *qf = query_field_get(qn->qf_hash, colname);
				if (qf)
				{
					carglog(carg, L_TRACE, "\tcolname: '%s', value '%s'\n", colname, res);
					if (res && res[0] == 't')
						qf->i = 1;
					else
						qf->i = 0;

					qf->type = DATATYPE_INT;
				}
				else
				{
					carglog(carg, L_TRACE, "\tfield '%s': '%s'\n", colname, res);
					labels_hash_insert_nocache(hash, colname, res);
				}
			}
			else if (PQftype(r, j) == 700 || PQftype(r, j) == 701) // FLOAT4OID FLOAT8OID
			{
				char *res = PQgetvalue(r, i, j);
				query_field *qf = query_field_get(qn->qf_hash, colname);
				if (qf)
				{
					carglog(carg, L_TRACE, "\tcolname: '%s', value '%s'\n", colname, res);
					qf->d = strtod(res, NULL);

					qf->type = DATATYPE_DOUBLE;
				}
				else
				{
					carglog(carg, L_TRACE, "\tfield '%s': '%s'\n", colname, res);
					labels_hash_insert_nocache(hash, colname, res);
				}
			}
			else
			{
				char *res = PQgetvalue(r, i, j);
				uint64_t res_len = PQgetlength(r, i, j);

				query_field *qf = query_field_get(qn->qf_hash, colname);
				if (qf)
				{
					carglog(carg, L_TRACE, "\tcolname: '%s', value '%s'\n", colname, res);
					qf->i = strtoll(res, NULL, 10);
					qf->type = DATATYPE_INT;
				}
				else
				{
					carglog(carg, L_TRACE, "\tfield '%s': '%s'\n", colname, res);
					metric_label_value_validator_normalizer(res, res_len);
					labels_hash_insert_nocache(hash, colname, res);
				}
			}
		}
		if (carg->ns)
			labels_hash_insert_nocache(hash, "dbname", carg->ns);
		qn->labels = hash;
		qn->carg = carg;
		query_set_values(qn);
		labels_hash_free(hash);
		qn->labels = NULL;
	}
}



void postgresql_query_run(context_arg *carg);


void update_poll_state(context_arg *carg) {
	pg_data *data;
	PostgresPollingStatusType poll_status;
	int spins = 0;
	int uv_events = 0;

	if (!carg)
		return;

	data = carg->data;
	if (!data || !data->conn)
		return;

	do {
		poll_status = PQconnectPoll(data->conn);
	} while (poll_status == PGRES_POLLING_ACTIVE && ++spins < 64);

	/* Socket may have been replaced inside PQconnectPoll; rebind before epoll_ctl. */
	if (poll_status != PGRES_POLLING_FAILED && poll_status != PGRES_POLLING_OK) {
		if (!postgresql_poll_bind(carg)) {
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update_poll_state rebind failed\"}\n", carg->fd, carg->key);
			postgresql_connect_ok(carg, 0);
			postgresql_error_metric(data->conn, carg);
			run_close(carg);
			return;
		}
	}

	switch (poll_status) {
		case PGRES_POLLING_ACTIVE:
			carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update_poll_state\", \"set\": \"active\"}\n", carg->fd, carg->key);
			uv_events = UV_WRITABLE;
			break;

		case PGRES_POLLING_READING:
			uv_events = UV_READABLE;
			carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update_poll_state\", \"set\": \"reading\"}\n", carg->fd, carg->key);
			break;

		case PGRES_POLLING_WRITING:
			uv_events = UV_WRITABLE;
			carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update_poll_state\", \"set\": \"writing\"}\n", carg->fd, carg->key);
			break;

		case PGRES_POLLING_OK:
			PQsetnonblocking(data->conn, 1);
			carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update_poll_state\", \"set\": \"connection ok\"}\n", carg->fd, carg->key);
			postgresql_connect_ok(carg, 1);
			carg->parser_status = 1;
			if (!postgresql_poll_bind(carg)) {
				run_close(carg);
				return;
			}
			postgresql_query_run(carg);
			return;

		case PGRES_POLLING_FAILED:
			carg->parser_status = 0;
			postgresql_connect_ok(carg, 0);
			postgresql_error_metric(data->conn, carg);
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"update poll state PGRES_POLLING_FAILED\", \"function\": \"%s\"}\n", carg->fd, carg->key, PQerrorMessage(data->conn));
			run_close(carg);
			return;
	}

	if (!uv_events)
		return;
	if (!postgresql_poll_start_events(carg, uv_events))
		run_close(carg);
}

void pg_poll_event(uv_poll_t* handle, int status, int events) {
	context_arg *carg = (context_arg*)handle->data;
	pg_data *data;

	(void)events;

	if (!carg || uv_is_closing((uv_handle_t*)handle))
		return;
	if (carg->dynamic_socket != handle)
		return;

	data = carg->data;
	if (!data || !data->conn) {
		run_close(carg);
		return;
	}

	if (status < 0) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event status\", \"message\": \"%s\"}\n",
			carg->fd, carg->key, uv_strerror(status));
	}

	if (PQstatus(data->conn) != CONNECTION_OK) {
		update_poll_state(carg);
		return;
	}

	{
		int avail = postgresql_socket_avail(data->conn);
		if (!PQconsumeInput(data->conn)) {
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event PQconsumeInput error\", \"function\": \"%s\"}\n", carg->fd, carg->key, PQerrorMessage(data->conn));
			postgresql_error_metric(data->conn, carg);
			run_close(carg);
			return;
		}
		alligator_session_account_read(carg, avail);
	}

    while (!PQisBusy(data->conn)) {
        PGresult *res = PQgetResult(data->conn);

		if (res == NULL) {
            postgresql_query_ctx *finished_ctx = queue_pop(carg->pg_queue);
            if (finished_ctx) free(finished_ctx);

            if (!queue_empty(carg->pg_queue)) {
				carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"pg_poll_event\", \"set\": \"connection ok\"}\n", carg->fd, carg->key);
                postgresql_query_run(carg);
            } else {

                if (!uv_is_closing((uv_handle_t*)handle)) {
					carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event ALL QUERIES DONE\", \"function\": \"%s\"}\n", carg->fd, carg->key, "");
					run_close(carg);
                }
            }
            return;
        }

        ExecStatusType res_status = PQresultStatus(res);
        if (res_status == PGRES_TUPLES_OK || res_status == PGRES_COMMAND_OK) {
            postgresql_query_ctx *pqctx = queue_front(carg->pg_queue);
            if (pqctx && pqctx->callback) {
                pqctx->callback(res, pqctx->qn, carg, pqctx->database_class);
            } else {
				carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event NO CALLBACK\", \"function\": \"%s\"}\n", carg->fd, carg->key, "");
				PQclear(res);
				run_close(carg);
				return;
			}
        } else if (res_status == PGRES_FATAL_ERROR) {
			const char *errmsg = PQresultErrorMessage(res);
			const char *reason = postgresql_error_reason(errmsg);
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event PGRES_FATAL_ERROR\", \"function\": \"%s\"}\n", carg->fd, carg->key, errmsg ? errmsg : "");
			postgresql_error_metric_msg(carg, errmsg);
			PQclear(res);
			/* Unsupported pooler SHOW/SET leaves the admin connection usable.
			 * Do not queue_pop here: same contract as TUPLES_OK / COMMAND_OK —
			 * the query_ctx stays at the front until PQgetResult returns NULL
			 * (libpq end-of-command terminator for this query), which always
			 * follows a FATAL ErrorResponse. The NULL branch below pops once
			 * and starts the next queued query (or run_close). Popping early
			 * would double-pop the next ctx when that NULL arrives. */
			if (reason && !strcmp(reason, "console_command_error"))
				continue;
			run_close(carg);
			return;
        }
		else {
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll event unexpected PGresult status\", \"status\": %d}\n", carg->fd, carg->key, res_status);
		}
		PQclear(res);
    }
}

context_arg *postgresql_create_dbcarg_from_carg(context_arg *carg, char *cargname, char *url, char *ns) {
	context_arg *db_carg = calloc(1, sizeof(*db_carg));
	db_carg->ttl = db_carg->curr_ttl = carg->ttl;
	db_carg->timeout = carg->timeout;

	db_carg->parental_carg = carg;
	db_carg->data = NULL;
	db_carg->url = strdup(url);
	db_carg->key = carg->key;
	db_carg->name = strdup(cargname);
	db_carg->ns = strdup(ns);
	db_carg->log_level = carg->log_level;
	db_carg->log_level_defined = carg->log_level_defined;
	db_carg->log_ch = carg->log_ch;
	db_carg->data_lock = 1;
	db_carg->pg_queue = NULL;
	db_carg->labels = carg->labels;
	db_carg->threaded_loop_name = carg->threaded_loop_name;
	db_carg->loop = carg->loop;
	return db_carg;
}

static void postgresql_build_db_url(char *dst, size_t dst_len, const char *base_url, const char *db_name)
{
	const char *slash = NULL;

	if (!dst || !dst_len)
		return;
	dst[0] = '\0';

	if (!base_url || !db_name)
		return;

	slash = strrchr(base_url, '/');
	if (!slash)
	{
		snprintf(dst, dst_len, "%s/%s", base_url, db_name);
		return;
	}

	snprintf(dst, dst_len, "%.*s/%s", (int)(slash - base_url), base_url, db_name);
}

void postgresql_received_databases(PGresult* res, query_node *qn, context_arg *carg, char *database_class)
{
	pg_data *data = carg->data;
	PGconn *conn = data->conn;

	carglog(carg, L_DEBUG, "pg status %d/%d\n", PQresultStatus(res), PGRES_TUPLES_OK);
	carglog(carg, L_DEBUG, "pg tuples %d, field %d\n", PQntuples(res), PQnfields(res));


	if (PQresultStatus(res) != PGRES_TUPLES_OK)
	{
		carglog(carg, L_ERROR, "command get databases failed: %s\n", PQerrorMessage(conn));
		postgresql_error_metric(conn, carg);
	}
	else
	{
		uint64_t i;

		/* Bump carg->lock as each child starts so an early on_handle_closed
		 * cannot miss a decrement (assigning lock=children only at the end
		 * races with uv_close callbacks). */
		if (!carg->name)
		{
			carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"postgresql_received_databases: carg->name is NULL, skip\"}\n", carg->fd, carg->key);
			return;
		}
		uint64_t cargnamelen = strlen(carg->name);
		uint64_t urlnamelen = strlen(carg->url);
		for (i=0; i<PQntuples(res); ++i)
		{


			int wildcard = 0;
			char namefind[cargnamelen + 3];
			snprintf(namefind, cargnamelen + 3, "%s/*", carg->name);
			if (query_get(namefind))
				wildcard = 1;


			carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"finding wildcard queries\", \"name\": \"%s\", \"result\": \"%d\"}\n", carg->fd, carg->key, namefind, wildcard);



			int column_number = PQfnumber(res, "datname");
			if (column_number != -1) {
				char *resp = PQgetvalue(res, i, column_number);
				uint64_t url_len = urlnamelen + PQgetlength(res, i, column_number) + 3;
				char db_carg_url[url_len];
				char db_carg_ns[url_len];
				postgresql_build_db_url(db_carg_url, url_len, carg->url, resp);
				strlcpy(db_carg_ns, resp, url_len);

				uint64_t resultnamelen = cargnamelen + strlen(resp) + 2;
				char dbcargname[resultnamelen];

				snprintf(dbcargname, resultnamelen - 1, "%s/*", carg->name);
				if (wildcard)
				{
					query_ds *qds_wild = query_get(namefind);
					if (query_ds_except_db(qds_wild, resp))
					{
						carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"skip excepted database\", \"database\": \"%s\"}\n", carg->fd, carg->key, resp);
						continue;
					}
					context_arg *db_carg = postgresql_create_dbcarg_from_carg(carg, dbcargname, db_carg_url, db_carg_ns);
					carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"run wildcard queries\", \"database\": \"%s\"}\n", carg->fd, carg->key, resp);

					if (postgresql_run(db_carg))
						++carg->lock;
				}
				else {
					snprintf(dbcargname, resultnamelen, "%s/%s", carg->name, resp);
					if (query_get(dbcargname)) {
						context_arg *db_carg = postgresql_create_dbcarg_from_carg(carg, dbcargname, db_carg_url, db_carg_ns);
						carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"exec queries database\", \"database\": \"%s\"}\n", carg->fd, carg->key, db_carg->name);
						if (postgresql_run(db_carg))
							++carg->lock;
					}
					else {
						carglog(carg, L_WARN, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"database not found in queries\", \"database\": \"%s\"}\n", carg->fd, carg->key, dbcargname);
						continue;
					}
				}
			}
			else {
				carglog(carg, L_ERROR, "column 'datname' not found in result\n");
			}
		}
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"stat amount of children\", \"amount\": %"u64"}\n", carg->fd, carg->key, (uint64_t)carg->lock);

	}
}


void postgresql_get_databases(PGconn *conn, context_arg *carg)
{
	postgresql_query_init(conn, "SELECT datname FROM pg_catalog.pg_database", NULL, carg, postgresql_received_databases, "database");
}


void postgresql_query_run(context_arg *carg)
{
    if (!carg->dynamic_socket || uv_is_closing((uv_handle_t*)carg->dynamic_socket))
		return;

    postgresql_query_ctx *pqctx = queue_front(carg->pg_queue);
    if (!pqctx)
		return;

	pg_data *data = carg->data;

    if (PQsendQuery(data->conn, pqctx->query)) {
		if (pqctx->query)
			alligator_session_account_write(carg, strlen(pqctx->query));
		if (!postgresql_poll_start_events(carg, UV_READABLE)) {
			run_close(carg);
			return;
		}
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"postgresql query sent\"}\n", carg->fd, carg->key);
    } else {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"PQsendQuery error\", \"message\": \"%s\"}\n", carg->fd, carg->key, PQerrorMessage(data->conn));
		postgresql_error_metric(data->conn, carg);
		run_close(carg);
    }
}

void postgresql_queries_foreach(void *funcarg, void* arg)
{
	context_arg *carg = (context_arg*)funcarg;
    carglog(carg, L_DEBUG, "postgresql_queries_foreach\n");
	pg_data *data = carg->data;

	query_node *qn = arg;
	if (query_except_match(qn, carg->ns))
	{
		carglog(carg, L_DEBUG, "skip query datasource '%s', make '%s': except database '%s'\n", qn->datasource, qn->make, carg->ns ? carg->ns : "");
		return;
	}
	carglog(carg, L_DEBUG, "+-+-+-+-+-+-+-+\ninit query datasource '%s', make '%s': '%s'\n", qn->datasource, qn->make, qn->expr);
	postgresql_query_init(data->conn, qn->expr, qn, carg, postgresql_write, "database");
}

int postgresql_set_params(PGconn *conn, context_arg *carg)
{
	int socket_fd;
	int sec;
	int msec;
	struct timeval timeout;
	int setopt_result_1;
	int setopt_result_2;

	PQsetnonblocking(conn, 1);

	socket_fd = PQsocket(conn);
	if (socket_fd < 0) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"invalid socket descriptor\", \"message\": \"%s\"}\n", carg->fd, carg->key, PQerrorMessage(conn));
		postgresql_error_metric(conn, carg);
		return 0;
	}

	carg->fd = socket_fd;
	sec = carg->timeout / 1000;
	msec = carg->timeout % 1000;
	timeout.tv_sec = sec;
	timeout.tv_usec = msec * 1000;

	setopt_result_1 = setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, (char*)&timeout, sizeof(timeout));
	setopt_result_2 = setsockopt(socket_fd, SOL_SOCKET, SO_SNDTIMEO, (char*)&timeout, sizeof(timeout));
	if (setopt_result_1 < 0 || setopt_result_2 < 0)
		carglog(carg, L_ERROR, "libpq failed to set timeout\n");

	if (!postgresql_poll_bind(carg)) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"poll bind failed\", \"message\": \"%s\"}\n", carg->fd, carg->key, PQerrorMessage(conn));
		postgresql_error_metric(conn, carg);
		return 0;
	}
	return 1;
}


void pgbouncer_callback(PGresult* r, query_node *arg, context_arg *carg, char *database_class)
{
	char pooler_name[20];

	pg_data *data = carg->data;
	if (data->type == PG_TYPE_PGBOUNCER)
		strlcpy(pooler_name, "pgbouncer", 20);
	else if (data->type == PG_TYPE_ODYSSEY)
		strlcpy(pooler_name, "odyssey", 20);
	else if (data->type == PG_TYPE_PGPOOL)
		strlcpy(pooler_name, "pgpool", 20);

	char *prefix = (char*)arg;
	carglog(carg, L_DEBUG, "pg status %d/%d\n", PQresultStatus(r), PGRES_TUPLES_OK);
	carglog(carg, L_DEBUG, "pg tuples %d, field %d\n", PQntuples(r), PQnfields(r));

	uint64_t i;
	uint64_t j;

	for (i=0; i<PQntuples(r); ++i)
	{
		char metric_name[255];
		char dbname[255];
		char user[255];
		char name[255];
		char pool_mode[255];
		char host[255];
		char port[255];
		char state[255];
		char type[255];
		char addr[255];
		char local_addr[255];
		char local_port[255];
		char tls[255];
		*metric_name = 0;
		*dbname = 0;
		*user = 0;
		*name = 0;
		*pool_mode = 0;
		*host = 0;
		*port = 0;
		*state = 0;
		*type = 0;
		*addr = 0;
		*local_addr = 0;
		*local_port = 0;
		*tls = 0;

		for (j=0; j<PQnfields(r); ++j)
		{
			char *colname = PQfname(r, j);
			//printf("colname: '%s', type: %d\n", colname, PQftype(r, j));
			if (PQftype(r, j) == 700 || PQftype(r, j) == 701) // FLOAT4OID FLOAT8OID
			{
				char *res = PQgetvalue(r, i, j);
				double val = strtod(res, NULL);

				if (prefix)
					snprintf(metric_name, 254, "%s_%s_%s", pooler_name, prefix, colname);
				else
					snprintf(metric_name, 254, "%s_%s", pooler_name, colname);
				namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "PgBouncer/Odyssey/Pgpool metric exported from SHOW output.");

				alligator_ht *hash = alligator_ht_init(NULL);
				if (*dbname)
					labels_hash_insert_nocache(hash, database_class, dbname);
				if (*user)
					labels_hash_insert_nocache(hash, "user", user);
				if (*name)
					labels_hash_insert_nocache(hash, "name", name);
				if (*pool_mode)
					labels_hash_insert_nocache(hash, "pool_mode", pool_mode);
				if (*host)
					labels_hash_insert_nocache(hash, "host", host);
				if (*port)
					labels_hash_insert_nocache(hash, "port", port);
				if (*state)
					labels_hash_insert_nocache(hash, "state", state);
				if (*type)
					labels_hash_insert_nocache(hash, "type", type);
				if (*addr)
					labels_hash_insert_nocache(hash, "addr", addr);
				if (*local_addr)
					labels_hash_insert_nocache(hash, "local_addr", local_addr);
				if (*local_addr)
					labels_hash_insert_nocache(hash, "local_port", local_port);
				if (*tls)
					labels_hash_insert_nocache(hash, "tls", tls);

				metric_add(metric_name, hash, &val, DATATYPE_DOUBLE, carg);
			}
			else if (PQftype(r, j) == 25) // string
			{
				char *res = PQgetvalue(r, i, j);
				if (!strcmp(colname, "database"))
					strlcpy(dbname, res, 255);
				else if (!strcmp(colname, "user"))
					strlcpy(user, res, 255);
				else if (!strcmp(colname, "name"))
					strlcpy(name, res, 255);
				else if (!strcmp(colname, "list"))
					strlcpy(name, res, 255);
				else if (!strcmp(colname, "host"))
					strlcpy(host, res, 255);
				else if (!strcmp(colname, "pool_mode"))
					strlcpy(pool_mode, res, 255);
				else if (!strcmp(colname, "port"))
					strlcpy(port, res, 255);
				else if (!strcmp(colname, "state"))
					strlcpy(state, res, 255);
				else if (!strcmp(colname, "type"))
					strlcpy(type, res, 255);
				else if (!strcmp(colname, "addr"))
					strlcpy(addr, res, 255);
				else if (!strcmp(colname, "local_addr"))
					strlcpy(local_addr, res, 255);
				else if (!strcmp(colname, "local_port"))
					strlcpy(local_port, res, 255);
				else if (!strcmp(colname, "tls"))
					strlcpy(tls, res, 255);
				else if (!strcmp(colname, "force_user"))
					strlcpy(user, res, 255);
			}
			else
			{
				char *res = PQgetvalue(r, i, j);
				int64_t val = strtoll(res, NULL, 10);

				if (prefix)
					snprintf(metric_name, 254, "%s_%s_%s", pooler_name, prefix, colname);
				else
					snprintf(metric_name, 254, "%s_%s", pooler_name, colname);


				if (!strcmp(colname, "wait") || !strcmp(colname, "maxwait")) { }
				else if (!strcmp(colname, "wait_us") || !strcmp(colname, "maxwait_us"))
				{
					alligator_ht *hash = alligator_ht_init(NULL);
					const char *seconds_col = !strcmp(colname, "wait_us") ? "wait_seconds" : "maxwait_seconds";
					double wait_seconds;
					if (*dbname)
						labels_hash_insert_nocache(hash, database_class, dbname);
					if (*user)
						labels_hash_insert_nocache(hash, "user", user);
					if (*name)
						labels_hash_insert_nocache(hash, "name", name);
					if (*pool_mode)
						labels_hash_insert_nocache(hash, "pool_mode", pool_mode);
					if (*host)
						labels_hash_insert_nocache(hash, "host", host);
					if (*port)
						labels_hash_insert_nocache(hash, "port", port);
					if (*state)
						labels_hash_insert_nocache(hash, "state", state);
					if (*type)
						labels_hash_insert_nocache(hash, "type", type);
					if (*addr)
						labels_hash_insert_nocache(hash, "addr", addr);
					if (*local_addr)
						labels_hash_insert_nocache(hash, "local_addr", local_addr);
					if (*local_addr)
						labels_hash_insert_nocache(hash, "local_port", local_port);
					if (*tls)
						labels_hash_insert_nocache(hash, "tls", tls);

					if (prefix)
						snprintf(metric_name, 254, "%s_%s_%s", pooler_name, prefix, seconds_col);
					else
						snprintf(metric_name, 254, "%s_%s", pooler_name, seconds_col);
					wait_seconds = (double)val / 1e6;
					namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "PgBouncer/Odyssey/Pgpool wait time metric in seconds.");
					metric_add(metric_name, hash, &wait_seconds, DATATYPE_DOUBLE, carg);
				}
				else
				{
					alligator_ht *hash = alligator_ht_init(NULL);
					if (*dbname)
						labels_hash_insert_nocache(hash, database_class, dbname);
					if (*user)
						labels_hash_insert_nocache(hash, "user", user);
					if (*name)
						labels_hash_insert_nocache(hash, "name", name);
					if (*pool_mode)
						labels_hash_insert_nocache(hash, "pool_mode", pool_mode);
					if (*host)
						labels_hash_insert_nocache(hash, "host", host);
					if (*port)
						labels_hash_insert_nocache(hash, "port", port);
					if (*state)
						labels_hash_insert_nocache(hash, "state", state);
					if (*type)
						labels_hash_insert_nocache(hash, "type", type);
					if (*addr)
						labels_hash_insert_nocache(hash, "addr", addr);
					if (*local_addr)
						labels_hash_insert_nocache(hash, "local_addr", local_addr);
					if (*local_addr)
						labels_hash_insert_nocache(hash, "local_port", local_port);
					if (*tls)
						labels_hash_insert_nocache(hash, "tls", tls);

					//query_0.99 | transaction_0.99
					if (!strncmp(colname, "query_0", 7))
					{
						labels_hash_insert_nocache(hash, "percentile", metric_name+19);
						metric_name[18] = 0;
						namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "PgBouncer/Odyssey query latency percentile.");
					}
					else if (!strncmp(colname, "transaction_0", 13))
					{
						labels_hash_insert_nocache(hash, "percentile", metric_name+25);
						metric_name[24] = 0;
						namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "PgBouncer/Odyssey transaction latency percentile.");
					}
					else
					{
						namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "PgBouncer/Odyssey/Pgpool metric exported from SHOW output.");
					}
					metric_add(metric_name, hash, &val, DATATYPE_INT, carg);
				}
			}
		}
	}
}

void pgbouncer_queries(context_arg *carg)
{
	pg_data *data = carg->data;
	PGconn *conn = data->conn;
	postgresql_query_init(conn, "SHOW STATS", NULL, carg, pgbouncer_callback, "database_server");
	postgresql_query_init(conn, "SHOW POOLS", (query_node *)"pool", carg, pgbouncer_callback, "database_server");
	postgresql_query_init(conn, "SHOW DATABASES", NULL, carg, pgbouncer_callback, "database_client");
	postgresql_query_init(conn, "SHOW LISTS", (query_node *)"lists", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW MEM", (query_node *)"mem", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW CLIENTS", (query_node *)"client", carg, pgbouncer_callback, "database_client");
	postgresql_query_init(conn, "SHOW SERVERS", (query_node *)"server", carg, pgbouncer_callback, "database_server");
}

void odyssey_queries(context_arg *carg)
{
	pg_data *data = carg->data;
	PGconn *conn = data->conn;
	/* Odyssey console has no SHOW MEM (PgBouncer-only); use HOST_UTILIZATION
	 * for cpu/mem percentages instead (yandex/odyssey sources/console.c). */
	postgresql_query_init(conn, "SHOW STATS", NULL, carg, pgbouncer_callback, "database_server");
	postgresql_query_init(conn, "SHOW POOLS_EXTENDED", (query_node *)"pool", carg, pgbouncer_callback, "database_server");
	postgresql_query_init(conn, "SHOW DATABASES", NULL, carg, pgbouncer_callback, "database_client");
	postgresql_query_init(conn, "SHOW LISTS", (query_node *)"lists", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW HOST_UTILIZATION", (query_node *)"host", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW CLIENTS", (query_node *)"client", carg, pgbouncer_callback, "database_client");
	postgresql_query_init(conn, "SHOW SERVERS", (query_node *)"server", carg, pgbouncer_callback, "database_server");
}

void pgpool_queries(context_arg *carg)
{
	pg_data *data = carg->data;
	PGconn *conn = data->conn;
	postgresql_query_init(conn, "SHOW POOL_NODES", (query_node *)"node", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW POOL_PROCESSES", (query_node *)"process", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW POOL_POOLS", (query_node *)"pool", carg, pgbouncer_callback, "database");
	postgresql_query_init(conn, "SHOW POOL_CACHE", (query_node *)"cache", carg, pgbouncer_callback, "database");
}

int postgresql_run(void* arg)
{
	context_arg *carg = arg;

	if (!carg)
		return 0;

	if (carg->dynamic_socket) {
		carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"skip run\", \"reason\": \"dynamic socket exists\"}\n", carg->fd, carg->key);
		return 1;
	}

    if (carg->lock) {
		carglog(carg, L_WARN, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"carg locked!\"}\n", carg->fd, carg->key);
		return 0;
	}

	/* Parent lock is the live child count (bumped as siblings start). Do not
	 * treat lock>0 as failure or every child after the first is aborted.
	 * Reject only when the parent was unlinked and is awaiting final free. */
	if (carg->parental_carg && carg->parental_carg->remove_from_hash) {
		carglog(carg, L_WARN, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"parent removed, skip child\"}\n", carg->fd, carg->key);
		postgresql_free_failed_data_lock_child(carg);
		return 0;
	}

	if (!carg->loop)
		carg->loop = ac->loop;

	pg_data *data = carg->data;
	if (!data) {
		carg->data = data = pg_data_new(PG_TYPE_PG);
		if (!data) {
			carglog(carg, L_ERROR, "postgresql: alloc failed key=%s host=%s error=pg_data_new\n",
				carg->key ? carg->key : "?", carg->host);
			if (carg->data_lock)
				postgresql_free_failed_data_lock_child(carg);
			return 0;
		}
	} else if (data->poll_dup_fd == 0 && !carg->dynamic_socket)
		data->poll_dup_fd = -1;


	PGconn *conn = PQconnectStart(carg->url);
	carg->connect_time = setrtime();
	{
		char *safe_url = mask_password(carg->url);
		carglog(carg, L_DEBUG, "postgresql: connect start key=%s host=%s url=%s\n",
			carg->key ? carg->key : "?", carg->host, safe_url ? safe_url : "-");
		free(safe_url);
	}

	if (!conn) {
		carglog(carg, L_ERROR, "postgresql: connect failed key=%s host=%s error=PQconnectStart returned NULL\n",
			carg->key ? carg->key : "?", carg->host);
		postgresql_connect_ok(carg, 0);
		postgresql_error_metric(NULL, carg);
		aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);
		if (carg->data_lock)
			postgresql_free_failed_data_lock_child(carg);
		return 0;
	}

	data->conn = conn;
	if (!postgresql_set_params(conn, carg))
	{
		carglog(carg, L_ERROR, "Pq set params failed: '%d' error: %s\n", PQstatus(conn), PQerrorMessage(conn));
		postgresql_connect_ok(carg, 0);
		postgresql_error_metric(conn, carg);
		if (carg->dynamic_socket) {
			run_close(carg);
			return 1;
		}
		PQfinish(conn);
		data->conn = NULL;
		aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);
		if (carg->data_lock)
			postgresql_free_failed_data_lock_child(carg);
		return 0;
	}

	/* Whole-scrape deadline (connect poll + queries). Socket SO_*TIMEO alone
	 * does not abort hung nonblocking libpq + uv_poll sessions. */
	if (!postgresql_session_timer_arm(carg)) {
		carglog(carg, L_ERROR, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"session timer arm failed\"}\n", carg->fd, carg->key);
		postgresql_connect_ok(carg, 0);
		if (carg->dynamic_socket) {
			run_close(carg);
			return 1;
		}
		PQfinish(conn);
		data->conn = NULL;
		aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);
		if (carg->data_lock)
			postgresql_free_failed_data_lock_child(carg);
		return 0;
	}

	carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"created socket\"}\n", carg->fd, carg->key);
	if (data->type == PG_TYPE_PG)
	{
		if (carg->name)
		{
			query_ds *qds = query_get(carg->name);
			carglog(carg, L_DEBUG, "found queries for datasource: %s\n", carg->name);
			if (qds)
			{
				alligator_ht_foreach_arg(qds->hash, postgresql_queries_foreach, carg);
			}
		}

		if (!carg->data_lock)
			postgresql_get_databases(conn, carg);
	}

	if (data->type == PG_TYPE_PGBOUNCER)
	{
		pgbouncer_queries(carg);
	}
	else if (data->type == PG_TYPE_ODYSSEY)
	{
		odyssey_queries(carg);
	}
	else if (data->type == PG_TYPE_PGPOOL)
	{
		pgpool_queries(carg);
	}

	carglog(carg, L_DEBUG, "{\"fd\": %d, \"conn\": \"%s\", \"action\": \"uv_poll_start\"}\n", carg->fd, carg->key);
	if (!postgresql_poll_start_events(carg, UV_WRITABLE))
		run_close(carg);
	return 1;
}

static void postgresql_run_by_key(void *arg)
{
	char *queued_key = arg;
	uint32_t hash = 0;
	context_arg *lookup = NULL;

	if (!queued_key)
		return;

	hash = tommy_strhash_u32(0, queued_key);
	lookup = alligator_ht_search(ac->pg_aggregator, aggregator_compare, queued_key, hash);
	free(queued_key);
	if (lookup)
		postgresql_run(lookup);
}

static void postgresql_timer_item(void *carg_p)
{
	context_arg *carg = carg_p;
	char *queued_key = NULL;

	if (!carg || !carg->key)
		return;

	queued_key = strdup(carg->key);
	if (!queued_key)
		return;

	if (threaded_loop_is_worker(carg->loop)) {
		if (threaded_loop_queue_work(carg->loop, postgresql_run_by_key, queued_key) != 0) {
			glog(L_ERROR, "{\"action\": \"postgresql timer\", \"err\": \"threaded_loop_queue_work failed\", \"key\": \"%s\"}\n", queued_key);
			free(queued_key);
		}
		return;
	}

	postgresql_run_by_key(queued_key);
}

void postgresql_timer(uv_timer_t* handle) {
	(void)handle;
	glog(L_DEBUG, "{\"action\": \"run timer\", \"count\": %zu}\n", alligator_ht_count(ac->pg_aggregator));
	alligator_ht_foreach(ac->pg_aggregator, postgresql_timer_item);
}

void postgresql_client_handler()
{
	uv_timer_init(ac->loop, &ac->pg_timer);
	uv_timer_start(&ac->pg_timer, postgresql_timer, ac->aggregator_startup, ac->aggregator_repeat);
}

char* postgresql_client(context_arg* carg)
{
	if (!carg)
		return NULL;

	if (!carg->key && *carg->host)
		carg->key = strdup(carg->host);

	{
		pg_data *shared = carg->data;
		pg_data *own = pg_data_new(shared ? shared->type : PG_TYPE_PG);
		if (own)
			carg->data = own;
	}

	alligator_ht_insert(ac->pg_aggregator, &(carg->node), carg, tommy_strhash_u32(0, carg->key));
	if (carg->threaded_loop_name) {
		threaded_loop *thl = get_threaded_loop(carg->threaded_loop_name);
		if (thl) {
			uv_loop_t *L = threaded_loop_pin_loop(thl, carg->key);
			carg->loop = L ? L : ac->loop;
		} else {
			carg->loop = ac->loop;
		}
	} else {
		carg->loop = ac->loop;
	}
	return "postgresql";
}

void postgresql_client_del(context_arg* carg)
{
	if (!carg)
		return;

	aggregators_ht_unlink(carg);
	alligator_ht_remove_existing(ac->pg_aggregator, &(carg->node));
	carg->remove_from_hash = 1;
	if (carg->dynamic_socket) {
		run_close(carg);
		return;
	}
	postgresql_session_timer_stop(carg->data);
	if (carg->lock) {
		/* Children still hold parental_carg / shared key; free when lock hits 0. */
		return;
	}
	free(carg->data);
	carg->data = NULL;
	carg_free(carg);
}

void pg_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));
	pg_data *data = pg_data_new(PG_TYPE_PG);

	actx->key = strdup("postgresql");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->data = data;

	actx->handler[0].name = NULL;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = NULL;
	strlcpy(actx->handler[0].key,"postgresql", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}

void pgbouncer_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));
	pg_data *data = pg_data_new(PG_TYPE_PGBOUNCER);

	actx->key = strdup("pgbouncer");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->data = data;

	actx->handler[0].name = NULL;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = NULL;
	strlcpy(actx->handler[0].key,"pgbouncer", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}

void odyssey_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));
	pg_data *data = pg_data_new(PG_TYPE_ODYSSEY);

	actx->key = strdup("odyssey");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->data = data;

	actx->handler[0].name = NULL;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = NULL;
	strlcpy(actx->handler[0].key,"odyssey", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}

void pgpool_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));
	pg_data *data = pg_data_new(PG_TYPE_PGPOOL);

	actx->key = strdup("pgpool");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->data = data;

	actx->handler[0].name = NULL;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = NULL;
	strlcpy(actx->handler[0].key,"pgpool", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
