#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#include "events/ws_client.h"
#include "events/context_arg.h"
#include "events/metrics.h"
#include "common/ws.h"
#include "common/logs.h"
#include "common/url.h"
#include "common/aggregator.h"
#include "dstructures/uv_cache.h"
#include "parsers/multiparser.h"
#include "main.h"
#include "probe/probe.h"

extern aconf *ac;

/* ------------------------------------------------------------------ */
/* Per-connection state (stored in carg->data)                        */
/* ------------------------------------------------------------------ */

#define WS_CLIENT_RECONNECT_MS 10000   /* default reconnect interval  */

typedef struct ws_client_state {
	ws_conn    *conn;
	uv_timer_t *reconnect_timer;
	int         closing;   /* 1 = ws_client_del called, no reconnect */
} ws_client_state;

/* Forward declaration */
static void ws_client_connect(context_arg *carg);
static void ws_reconnect_timer_close_cb(uv_handle_t *handle);
static void ws_timeout_timer(uv_timer_t *timer);
static int ws_carg_in_aggregators(context_arg *carg);
static void ws_client_stop_reconnect(ws_client_state *st);

static void ws_stop_timeout(context_arg *carg)
{
	uv_timer_t *timer;

	if (!carg || !carg->tt_timer)
		return;

	timer = carg->tt_timer;
	carg->tt_timer = NULL;
	uv_timer_stop(timer);
	timer->data = NULL;
	alligator_timer_cache_push(timer);
}

static void ws_arm_timeout(context_arg *carg)
{
	if (!carg || !carg->timeout)
		return;

	if (!carg->tt_timer) {
		carg->tt_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
		if (!carg->tt_timer)
			return;
		carg->tt_timer->data = carg;
		uv_timer_init(carg->loop, carg->tt_timer);
	}
	uv_timer_stop(carg->tt_timer);
	uv_timer_start(carg->tt_timer, ws_timeout_timer, carg->timeout, 0);
}

static int ws_carg_in_aggregators(context_arg *carg)
{
	context_arg *found;

	if (!carg || !carg->key || !ac || !ac->aggregators)
		return 0;
	found = alligator_ht_search(ac->aggregators, aggregator_compare, carg->key,
	                            tommy_strhash_u32(0, carg->key));
	return found == carg;
}

/* ------------------------------------------------------------------ */
/* Callbacks                                                          */
/* ------------------------------------------------------------------ */

static void ws_client_stop_reconnect(ws_client_state *st)
{
	if (!st || !st->reconnect_timer)
		return;

	uv_timer_stop(st->reconnect_timer);
	if (!uv_is_closing((uv_handle_t *)st->reconnect_timer))
		uv_close((uv_handle_t *)st->reconnect_timer,
		         ws_reconnect_timer_close_cb);
	st->reconnect_timer = NULL;
}

static void ws_reconnect_timer_close_cb(uv_handle_t *handle)
{
	free(handle);
}

static void ws_client_drop_state(context_arg *carg)
{
	ws_client_state *st = carg ? carg->data : NULL;

	if (!st)
		return;
	ws_client_stop_reconnect(st);
	free(st);
	carg->data = NULL;
}

static void ws_client_finish(context_arg *carg)
{
	ws_client_state *st;

	if (!carg)
		return;

	st = carg->data;
	if (st) {
		st->closing = 1;
		ws_client_stop_reconnect(st);
		if (st->conn) {
			ws_close(st->conn);
			return;
		}
		ws_client_drop_state(carg);
	}

	ws_stop_timeout(carg);

	if (aggregator_defer_close_del()) {
		carg->remove_from_hash = 1;
		return;
	}

	if (carg->context_ttl && !ws_carg_in_aggregators(carg)) {
		carg->remove_from_hash = 1;
		return;
	}

	aggregators_ht_unlink(carg);
	carg_free(carg);
}

static void on_ws_open(ws_conn *ws)
{
	context_arg *carg = ws->userdata;
	ws_client_state *st = carg ? carg->data : NULL;

	carglog(carg, L_DEBUG,
	        "ws_client: connected to %s:%s%s\n",
	        carg->host, carg->port,
	        carg->query_url ? carg->query_url : "/");
	carg->conn_counter++;
	carg->parser_status = 1;
	probe_metric_success(carg, 1);
	ws_stop_timeout(carg);

	/* /probe oneshot: handshake is the check. Close without waiting for frames. */
	if (carg->context_ttl && st && st->conn)
		ws_close(st->conn);
}

static void on_ws_message(ws_conn *ws, const char *data, size_t len)
{
	context_arg *carg = ws->userdata;
	carg->read_counter++;
	carg->read_bytes_counter += len;

	/* Feed frame content directly into the parser pipeline */
	alligator_multiparser((char *)data, len, carg->parser_handler, NULL, carg);
}

static void reconnect_timer_cb(uv_timer_t *timer)
{
	context_arg *carg = timer->data;
	ws_client_connect(carg);
}

static void on_ws_close(ws_conn *ws)
{
	context_arg *carg = ws->userdata;
	ws_client_state *st = carg ? carg->data : NULL;

	if (carg)
		carglog(carg, L_DEBUG,
		        "ws_client: disconnected from %s:%s\n",
		        carg->host, carg->port);

	if (carg)
		carg->close_counter++;

	ws_stop_timeout(carg);

	if (carg && !carg->parser_status)
		probe_metric_success(carg, 0);

	if (carg)
		aggregator_events_metric_add(carg, carg, NULL, "ws", "aggregator", carg->host);

	if (st && st->conn) {
		ws_conn_free(st->conn);
		st->conn = NULL;
	} else
		ws_conn_free(ws);

	if (carg)
		carg->lock = 0;

	if (!st)
		return;

	if (st->closing || (carg && carg->context_ttl)) {
		ws_client_finish(carg);
		return;
	}

	/* Schedule reconnect */
	uint64_t delay = carg->period ? carg->period : WS_CLIENT_RECONNECT_MS;
	uv_timer_start(st->reconnect_timer, reconnect_timer_cb, delay, 0);
}

static void ws_timeout_timer(uv_timer_t *timer)
{
	context_arg *carg = timer->data;
	ws_client_state *st;

	uv_timer_stop(timer);
	if (carg && carg->tt_timer == timer)
		carg->tt_timer = NULL;
	timer->data = NULL;
	alligator_timer_cache_push(timer);

	if (!carg)
		return;

	st = carg->data;
	carglog(carg, L_WARN, "ws_client: timeout key=%s host=%s port=%s timeout_ms=%"u64"\n",
	        carg->key, carg->host, carg->port, carg->timeout);
	(carg->timeout_counter)++;

	if (!carg->parser_status)
		probe_metric_success(carg, 0);

	if (st && st->conn) {
		ws_close(st->conn);
		return;
	}

	carg->lock = 0;
	if (carg->context_ttl) {
		if (ws_carg_in_aggregators(carg)) {
			carg->remove_from_hash = 1;
			if (!aggregator_defer_close_del())
				smart_aggregator_del(carg);
		} else
			carg->remove_from_hash = 1;
		return;
	}

	if (st && !st->closing) {
		uint64_t delay = carg->period ? carg->period : WS_CLIENT_RECONNECT_MS;
		uv_timer_start(st->reconnect_timer, reconnect_timer_cb, delay, 0);
	}
}

/* ------------------------------------------------------------------ */
/* Connect                                                            */
/* ------------------------------------------------------------------ */

static void ws_client_connect(context_arg *carg)
{
	if (carg->lock)
		return;

	ws_client_state *st = carg->data;
	if (!st || st->closing)
		return;

	uv_timer_stop(st->reconnect_timer);

	/* Build the WebSocket path — query_url already contains the path
	   component from parse_url (e.g. "/metrics"). */
	const char *path = (carg->query_url && carg->query_url[0])
	                   ? carg->query_url : "/";

	carg->lock = 1;
	carg->connect_time = setrtime();
	carglog(carg, L_DEBUG,
	        "ws_client: connecting to %s:%s%s\n",
	        carg->host, carg->port, path);

	ws_arm_timeout(carg);

	st->conn = ws_connect(carg->loop, carg->host, carg->numport, path,
	                       on_ws_open, on_ws_message, on_ws_close, carg);
	if (!st->conn) {
		carg->lock = 0;
		ws_stop_timeout(carg);
		probe_metric_success(carg, 0);
		if (carg->context_ttl) {
			ws_client_drop_state(carg);
			carg->remove_from_hash = 1;
			return;
		}
		/* Retry after delay */
		uint64_t delay = carg->period ? carg->period : WS_CLIENT_RECONNECT_MS;
		uv_timer_start(st->reconnect_timer, reconnect_timer_cb, delay, 0);
	}
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

char *ws_client(context_arg *carg)
{
	ws_client_state *st = calloc(1, sizeof(*st));
	if (!st)
		return NULL;

	carg->loop = get_threaded_loop_t_or_default(carg->threaded_loop_name);

	st->reconnect_timer = calloc(1, sizeof(uv_timer_t));
	if (!st->reconnect_timer) {
		free(st);
		return NULL;
	}
	st->reconnect_timer->data = carg;
	uv_timer_init(carg->loop, st->reconnect_timer);

	carg->data = st;

	ws_client_connect(carg);

	return "ws";
}

void ws_client_del(context_arg *carg)
{
	ws_client_state *st;

	if (!carg)
		return;

	st = carg->data;
	if (st && st->conn) {
		st->closing = 1;
		ws_client_stop_reconnect(st);
		ws_stop_timeout(carg);
		ws_close(st->conn);
		return;
	}

	ws_client_finish(carg);
}
