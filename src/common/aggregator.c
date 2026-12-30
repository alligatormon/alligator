#include <uv.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <inttypes.h>
#include "common/url.h"
#include "events/context_arg.h"
#include "events/client.h"
#include "main.h"
#include "common/entrypoint.h"
#include "parsers/multiparser.h"
#include "parsers/elasticsearch.h"
#include "parsers/postgresql.h"
#include "events/filetailer.h"
#include "events/udp.h"
#include "events/client.h"
#include "events/process.h"
#include "events/icmp.h"
#include "events/ws_client.h"
#include "events/kafka_consumer.h"
#include "parsers/kafka.h"
#include "parsers/jmx.h"
#include "events/kmsg.h"
#include "dynconf/sd.h"
#include "resolver/resolver.h"
#include "scheduler/type.h"
#include "common/logs.h"
#include "common/logs.h"
#include "common/url.h"
#include "dstructures/ht.h"
#include "events/client.h"
#include "events/filetailer.h"
#include "events/icmp.h"
#include "events/process.h"
#include "events/udp.h"
#include "main.h"
#include "parsers/postgresql.h"
#include "parsers/multiparser.h"
#include "metric/labels.h"
#include "events/future.h"
#include "events/proxy.h"
#include "common/stop.h"

extern aconf *ac;

char* icmp_client(context_arg *carg);

typedef struct duplicate_name_check_ctx {
	const char *name;
	int found;
} duplicate_name_check_ctx;

static void duplicate_name_check_foreach(void *funcarg, void *arg)
{
	duplicate_name_check_ctx *ctx = funcarg;
	context_arg *existing = arg;

	if (ctx->found || !ctx->name || !existing || !existing->name)
		return;
	if (!strcmp(existing->name, ctx->name))
		ctx->found = 1;
}

static int aggregator_name_must_be_unique(context_arg *carg)
{
	if (!carg || !carg->name)
		return 0;
	/* Oneshots (e.g. GET /probe) share the module name across targets; uniqueness
	 * is enforced by key (probe:<module>:...). Permanent aggregates still need
	 * unique datasource names. */
	if (carg->context_ttl)
		return 0;
	if (carg->parser_name && (!strcmp(carg->parser_name, "mtail") || !strcmp(carg->parser_name, "vrl")))
		return 0;
	return 1;
}

int smart_aggregator_default_key(char *key, const char *transport_string, const char *parser_name, const char *host, const char *port, const char *query)
{
	if (!transport_string)
		transport_string = "";
	if (!parser_name)
		parser_name = "";
	if (!host)
		host = "";
	if (!port)
		port = "";
	if (!query)
		query = "";
	return snprintf(key, 254, "%s:%s:%s:%s%s%s", transport_string, parser_name, host, port, *query == '/' ? "" : "/", query);
}

void smart_aggregator_key_normalize(char *key)
{
	for (uint64_t i = 0; key[i]; ++i)
	{
		if (iscntrl(key[i]))
			key[i] = '_';
		else if ((key[i] == '}') || (key[i] == '{') || (key[i] == '~') || (key[i] == '\'') || (key[i] == '"'))
			key[i] = '_';
	}
}

int smart_aggregator(context_arg *carg)
{
	char *type = NULL;

	char key[512];
	if (!carg->key)
	{
		carg->key = malloc(512);
		smart_aggregator_default_key(carg->key, carg->transport_string, carg->parser_name, carg->host, carg->port, carg->query_url);
	}

	strlcpy(key, carg->key, 512);

	carglog(carg, L_DEBUG, "aggregator: register key=%s transport=%d\n", key, carg->transport);

	if (aggregator_name_must_be_unique(carg)) {
		duplicate_name_check_ctx nctx = { .name = carg->name, .found = 0 };
		alligator_ht_foreach_arg(ac->aggregators, duplicate_name_check_foreach, &nctx);
		if (nctx.found) {
			carglog(carg, L_ERROR,
				"smart_aggregator config error: duplicate datasource name '%s' (parser='%s', host='%s', key='%s'). "
				"Datasource names must be unique; this aggregate entry is ignored.\n",
				carg->name,
				carg->parser_name ? carg->parser_name : "unknown",
				carg->host[0] ? carg->host : "unknown",
				key);
			return 0; // err, need for carg_free
		}
	}

	context_arg *existing = alligator_ht_search(ac->aggregators, aggregator_compare, key, tommy_strhash_u32(0, key));
	if (existing)
	{
		/* Permanent aggregators (context_ttl == 0) must not be replaced by oneshots.
		 * Cluster oplog sync used to recreate permanent clients every reload; that
		 * ignored in-flight lock and leaked TCP connections (CLOSE_WAIT). */
		if (!existing->context_ttl && carg->context_ttl) {
			carglog(carg, L_INFO,
				"smart_aggregator: skip oneshot replace of permanent key '%s'\n", key);
			return 0; // err, need for carg_free
		}
		if (existing->context_ttl || carg->context_ttl) {
			if (existing->lock || existing->process_release_scheduled || existing->process_finalize_pending) {
				carglog(carg, L_INFO,
					"smart_aggregator: skip oneshot replace of in-flight key '%s'\n", key);
				return 0; // err, need for carg_free
			}
			existing->remove_from_hash = 1;
			smart_aggregator_del(existing);
		}
		else {
			carglog(carg, L_ERROR,
				"smart_aggregator config error: duplicate datasource key '%s' (parser='%s', host='%s', name='%s'). "
				"Datasource names/keys must be unique; this aggregate entry is ignored.\n",
				key,
				carg->parser_name ? carg->parser_name : "unknown",
				carg->host[0] ? carg->host : "unknown",
				carg->name ? carg->name : "unknown");
			return 0; // err, need for carg_free
		}
	}

	if (carg->resolver)
	{
		type = "resolver";
		context_arg *new_carg = aggregator_push_addr_strtype(carg, carg->data, carg->rrtype, carg->rrclass);
		if (!new_carg)
		{
			return 0;
		}
		carg_free(carg);
		carg = new_carg;
	}
	else if (carg->transport == APROTO_UNIXGRAM)
		type = unixgram_client(carg);
	else if (carg->transport == APROTO_UNIX)
		type = unix_tcp_client(carg);
	else if (carg->transport == APROTO_TCP)
		type = tcp_client(carg);
	else if (carg->transport == APROTO_TLS)
		type = tcp_client(carg);
	else if (carg->transport == APROTO_UDP)
		type = udp_client(carg);
	else if (carg->transport == APROTO_ICMP)
		type = icmp_client(carg);
	else if (carg->transport == APROTO_PROCESS)
		type = process_client(carg);
	else if (carg->transport == APROTO_FILE)
		type = filetailer_handler(carg);
	else if (carg->transport == APROTO_KMSG)
		type = kmsg_handler(carg);
	else if (carg->transport == APROTO_PG)
		type = postgresql_client(carg);
	else if (carg->transport == APROTO_MY)
		type = mysql_client(carg);
	else if (carg->transport == APROTO_CASSANDR)
		type = cassandra_client(carg);
	else if (carg->transport == APROTO_WS || carg->transport == APROTO_WSS)
		type = ws_client(carg);
	else if (carg->transport == APROTO_KAFKA)
		type = kafka_consumer_handler(carg);

	if (type && !carg->key)
	{
		carg->key = strdup(key);
	}

	if (carg->key)
	{
		alligator_ht_insert(ac->aggregators, &(carg->context_node), carg, tommy_strhash_u32(0, carg->key));
	}

	smart_aggregator_key_normalize(carg->key);

	return 1; // OK
}

typedef struct oneshot_retry_ctx {
	const char *host;
	context_arg **list;
	size_t n;
	size_t cap;
} oneshot_retry_ctx;

void aggregator_oneshot_start(context_arg *carg)
{
	if (!carg || carg->lock)
		return;
	if (carg->process_release_scheduled || carg->process_finalize_pending)
		return;

	if (carg->remove_from_hash) {
		switch (carg->transport) {
		case APROTO_ICMP:
		case APROTO_WS:
		case APROTO_WSS:
			if (!aggregator_defer_close_del())
				smart_aggregator_del(carg);
			break;
		default:
			break;
		}
		return;
	}

	switch (carg->transport) {
		case APROTO_TCP:
		case APROTO_TLS:
			tcp_client_connect(carg);
			break;
		case APROTO_UNIX:
			unix_client_connect(carg);
			break;
		case APROTO_UNIXGRAM:
			unixgram_client_connect(carg);
			break;
		case APROTO_UDP:
			udp_client_connect(carg);
			break;
		case APROTO_PROCESS:
			on_process_spawn(carg);
			break;
		case APROTO_FILE:
			filetailer_directory_file_crawl(carg);
			break;
		case APROTO_PG:
			postgresql_run(carg);
			break;
		case APROTO_MY:
			mysql_run(carg);
			break;
		case APROTO_CASSANDR:
			cassandra_run(carg);
			break;
		case APROTO_ICMP:
			/* icmp_client() already started getaddrinfo; icmp_resolved
			 * calls icmp_start once the address is known. */
			break;
		case APROTO_WS:
		case APROTO_WSS:
			/* ws_client() connects during smart_aggregator insert. */
			break;
		default:
			break;
	}
}

static void aggregator_oneshot_retry_collect(void *funcarg, void *arg)
{
	oneshot_retry_ctx *ctx = funcarg;
	context_arg *carg = arg;

	if (!ctx || !ctx->host || !carg || !carg->host[0])
		return;
	if (carg->lock || carg->remove_from_hash)
		return;
	if (strcasecmp(carg->host, ctx->host))
		return;
	if (carg->transport != APROTO_TCP && carg->transport != APROTO_TLS &&
	    carg->transport != APROTO_UDP)
		return;

	if (ctx->n == ctx->cap) {
		size_t ncap = ctx->cap ? ctx->cap * 2 : 8;
		context_arg **nl = realloc(ctx->list, ncap * sizeof(*nl));
		if (!nl)
			return;
		ctx->list = nl;
		ctx->cap = ncap;
	}
	ctx->list[ctx->n++] = carg;
}

void aggregator_oneshot_retry_host(const char *host)
{
	oneshot_retry_ctx ctx = { .host = host };
	size_t i;

	if (!host || !host[0] || !ac || !ac->aggregators)
		return;

	alligator_ht_foreach_arg(ac->aggregators, aggregator_oneshot_retry_collect, &ctx);
	for (i = 0; i < ctx.n; ++i) {
		ctx.list[i]->dns_awaiting = 0;
		aggregator_oneshot_start(ctx.list[i]);
	}
	free(ctx.list);
}

void aggregator_oneshot_abandon_host(const char *host)
{
	oneshot_retry_ctx ctx = { .host = host };
	size_t i;

	if (!host || !host[0] || !ac || !ac->aggregators)
		return;

	/* Drop unlocked oneshots waiting on a hostname that failed to resolve.
	 * Leaving them in the hash re-fired getaddrinfo on every crawl (~10s) and
	 * retained I/O buffers until the next scheduler replace. Never touch
	 * permanent aggregators (context_ttl == 0). */
	alligator_ht_foreach_arg(ac->aggregators, aggregator_oneshot_retry_collect, &ctx);
	for (i = 0; i < ctx.n; ++i) {
		context_arg *carg = ctx.list[i];
		if (!carg->context_ttl)
			continue;
		carglog(carg, L_INFO, "oneshot abandon after DNS failure key=%s host=%s\n",
			carg->key ? carg->key : "?", host);
		carg->remove_from_hash = 1;
		carg->dns_awaiting = 0;
		smart_aggregator_del(carg);
	}
	free(ctx.list);
}

static int g_aggregators_freeing;

int aggregator_defer_close_del(void)
{
	return alligator_stop_requested() || g_aggregators_freeing;
}

void aggregators_ht_unlink(context_arg *carg)
{
	if (!carg || !ac || !ac->aggregators)
		return;
	alligator_ht_remove_existing(ac->aggregators, &(carg->context_node));
}

void smart_aggregator_del(context_arg *carg)
{
	if (carg->parser_name && !strcmp(carg->parser_name, "jmx") && !carg->lock)
		jmx_client_release(carg);
	if (carg->resolver)
		resolver_del(carg);
	else if (carg->transport == APROTO_UNIXGRAM)
		unixgram_client_del(carg);
	else if (carg->transport == APROTO_UNIX)
		unix_tcp_client_del(carg);
	else if (carg->transport == APROTO_TCP)
		tcp_client_del(carg);
	else if (carg->transport == APROTO_TLS)
		tcp_client_del(carg);
	else if (carg->transport == APROTO_UDP)
		udp_client_del(carg);
	else if (carg->transport == APROTO_ICMP)
		icmp_client_del(carg);
	else if (carg->transport == APROTO_PROCESS)
		process_client_del(carg);
	else if (carg->transport == APROTO_FILE)
		filetailer_handler_del(carg);
	else if (carg->transport == APROTO_KMSG)
		kmsg_handler_del(carg);
	else if (carg->transport == APROTO_PG)
		postgresql_client_del(carg);
	else if (carg->transport == APROTO_MY)
		mysql_client_del(carg);
	else if (carg->transport == APROTO_CASSANDR)
		cassandra_client_del(carg);
	else if (carg->transport == APROTO_WS || carg->transport == APROTO_WSS)
		ws_client_del(carg);
	else if (carg->transport == APROTO_KAFKA) {
		/* Broker scrape uses handler key "kafka"; topic consumers use grok/mtail/… */
		if (carg->parser_name && !strcmp(carg->parser_name, "kafka"))
			kafka_client_del(carg);
		else
			kafka_consumer_handler_del(carg);
	}
}

void smart_aggregator_del_key(char *key)
{
	context_arg *carg = alligator_ht_search(ac->aggregators, aggregator_compare, key, tommy_strhash_u32(0, key));
	if (carg)
	{
		carg->remove_from_hash = 1;
		smart_aggregator_del(carg);
	}
}

void smart_aggregator_del_key_gen(char *transport_string, char *parser_name, char *host, char *port, char *query)
{
	char key[512];
	smart_aggregator_default_key(key, transport_string, parser_name, host, port, query);
	/* Match smart_aggregator / kafka_aggregator: key is normalized after build. */
	smart_aggregator_key_normalize(key);
	smart_aggregator_del_key(key);
}

void try_again(context_arg *carg, char *mesg, size_t mesg_len, void *handler, char *parser_name, void *validator, char *override_key, void *data)
{
	host_aggregator_info *hi = parse_url(carg->url, strlen(carg->url));
	context_arg *new = context_arg_json_fill(NULL, hi, handler, parser_name, mesg, mesg_len, data, validator, 0, ac->loop, carg->env, carg->follow_redirects, carg->stdin_s, carg->stdin_l);

	new->key = override_key;
	if (!new->key)
	{
		new->key = malloc(255);
		smart_aggregator_default_key(new->key, new->transport_string, new->parser_name, new->host, new->port, new->query_url);
	}

	smart_aggregator_key_normalize(new->key);

	r_time time = setrtime();
	new->context_ttl = time.sec;
	new->log_level = carg->log_level;
	new->log_level_defined = carg->log_level_defined;
	new->log_ch = carg->log_ch;
	free(new->log_ch_raw);
	new->log_ch_raw = log_channel_list_dup(carg->log_ch_raw, carg->log_ch_raw_n);
	new->log_ch_raw_n = carg->log_ch_raw_n;
	if (!new->log_ch_raw)
		new->log_ch_raw_n = 0;
	free(new->log_ch_out);
	new->log_ch_out = log_channel_list_dup(carg->log_ch_out, carg->log_ch_out_n);
	new->log_ch_out_n = carg->log_ch_out_n;
	if (!new->log_ch_out)
		new->log_ch_out_n = 0;
	if (carg->timeout)
		new->timeout = carg->timeout;

	new->labels = labels_dup(carg->labels);
	aggregator_oneshot_apply_tls(new, carg);

	{
		char mesg_preview[160];
		carglog(carg, L_TRACE, "try_again allocated context argument %p with hostname '%s' with mesg '%s'\n",
			carg, carg->host,
			log_printable_preview(mesg_preview, sizeof(mesg_preview), carg->mesg, carg->mesg_len));
	}

	url_free(hi);

	if (!smart_aggregator(new))
		carg_free(new);
	else
		aggregator_oneshot_start(new);
}

void aggregator_oneshot_apply_tls(context_arg *dst, context_arg *src)
{
	if (!dst || !src)
		return;
	/* Client cert, key, and CA. SNI stays the URL host: copying tls_server_name
	   would pin follow-up requests (OpenStack catalog) to the parent name. */
	if (src->tls_cert_file && !dst->tls_cert_file)
		dst->tls_cert_file = strdup(src->tls_cert_file);
	if (src->tls_key_file && !dst->tls_key_file)
		dst->tls_key_file = strdup(src->tls_key_file);
	if (src->tls_ca_file && !dst->tls_ca_file)
		dst->tls_ca_file = strdup(src->tls_ca_file);
	if (src->tls_verify_defined)
	{
		dst->tls_verify = src->tls_verify;
		dst->tls_verify_defined = 1;
	}
	if (src->tls_alpn_h2)
		dst->tls_alpn_h2 = 1;
	/* HTTP/2 send flow-control pending body: transfer ownership from the hint. */
	if (src->http2_send_body && !dst->http2_send_body) {
		dst->http2_send_body = src->http2_send_body;
		src->http2_send_body = NULL;
		dst->http2_send_body_len = src->http2_send_body_len;
		dst->http2_send_body_off = src->http2_send_body_off;
		dst->http2_conn_send_window = src->http2_conn_send_window;
		dst->http2_stream_send_window = src->http2_stream_send_window;
		dst->http2_peer_max_frame = src->http2_peer_max_frame;
		dst->http2_peer_init_window = src->http2_peer_init_window;
		dst->http2_conn_recv_window = src->http2_conn_recv_window;
		dst->http2_stream_recv_window = src->http2_stream_recv_window;
		src->http2_send_body_len = 0;
		src->http2_send_body_off = 0;
	}
}

context_arg *aggregator_oneshot(context_arg *carg, char *url, size_t url_len, char *mesg, size_t mesg_len, void *handler, char *parser_name, void *validator, char *override_key, uint64_t follow_redirects, void *data, char *s_stdin, size_t l_stdin, string* work_dir, alligator_ht *env)
{
	host_aggregator_info *hi = parse_url(url, url_len);

	alligator_ht *passenv = NULL;
	uint8_t passenv_local = 0;

	if (env)
	{
		if (carg && carg->env)
		{
			passenv = env_struct_duplicate(carg->env);
			alligator_ht_foreach_arg(env, env_struct_duplicate_foreach, passenv);
			passenv_local = 1;
		}
		else
			passenv = env;
	}
	else if (carg && carg->env)
		passenv = carg->env;

	context_arg *new = context_arg_json_fill(NULL, hi, handler, parser_name, mesg, mesg_len, data, validator, 0, ac->loop, passenv, follow_redirects, s_stdin, l_stdin);

	if (passenv_local && passenv)
	{
		alligator_ht_foreach_arg(passenv, env_struct_free, passenv);
		alligator_ht_done(passenv);
		free(passenv);
	}

	if (carg && carg->name)
		new->name = strdup(carg->name);
	new->key = override_key;
	if (!new->key)
	{
		new->key = malloc(255);
		smart_aggregator_default_key(new->key, new->transport_string, new->parser_name, new->host, new->port, new->query_url);
	}

	smart_aggregator_key_normalize(new->key);

	r_time time = setrtime();
	new->context_ttl = time.sec;

	if (carg && carg->log_level_defined) {
		new->log_level = carg->log_level;
		new->log_level_defined = 1;
	} else {
		/* Inherit process level (including when carg is NULL or undefined). */
		new->log_level = 0;
		new->log_level_defined = 0;
	}
	new->log_ch = carg ? carg->log_ch : NULL;
	free(new->log_ch_raw);
	new->log_ch_raw = carg ? log_channel_list_dup(carg->log_ch_raw, carg->log_ch_raw_n) : NULL;
	new->log_ch_raw_n = carg ? carg->log_ch_raw_n : 0;
	if (!new->log_ch_raw)
		new->log_ch_raw_n = 0;
	free(new->log_ch_out);
	new->log_ch_out = carg ? log_channel_list_dup(carg->log_ch_out, carg->log_ch_out_n) : NULL;
	new->log_ch_out_n = carg ? carg->log_ch_out_n : 0;
	if (!new->log_ch_out)
		new->log_ch_out_n = 0;
	new->ttl = (carg && carg->ttl) ? carg->ttl : ac->ttl;
	new->work_dir = work_dir;
	if (carg && carg->timeout)
		new->timeout = carg->timeout;
	if (carg && carg->labels && !new->labels)
		new->labels = labels_dup(carg->labels);
	if (carg && carg->oneshot_await)
		new->oneshot_await = carg->oneshot_await;
	aggregator_oneshot_apply_tls(new, carg);
	if (new && carg && carg->proxy && !new->proxy) {
		new->proxy = proxy_settings_copy(carg->proxy);
		if (new->proxy)
			http_request_apply_proxy(new);
	}

	{
		char mesg_preview[160];
		carg_or_glog(carg, L_TRACE, "aggregator_oneshot allocated context argument %p with hostname '%s' with mesg '%s'\n",
			new, new->host,
			log_printable_preview(mesg_preview, sizeof(mesg_preview), new->mesg, new->mesg_len));
	}

	url_free(hi);

	if (!smart_aggregator(new))
	{
		carg_free(new);
		return NULL;
	}

	aggregator_oneshot_start(new);
	return new;
}

typedef struct aggregator_await_wait {
	uva_future_t fut;
	aggregator_await_res_t *out;
	void (*user_handler)(char *, size_t, context_arg *);
	int abandoned;
	int completed;
} aggregator_await_wait;

void aggregator_await_res_free(aggregator_await_res_t *r)
{
	if (!r)
		return;
	free(r->body);
	r->body = NULL;
	r->body_len = 0;
	r->http_code = 0;
	r->status = 0;
}

static void aggregator_oneshot_await_handler(char *body, size_t size, context_arg *carg)
{
	aggregator_await_wait *w;
	aggregator_await_res_t *out;

	if (!carg)
		return;
	w = carg->oneshot_await;
	carg->oneshot_await = NULL;
	if (!w)
		return;
	if (w->abandoned) {
		free(w);
		return;
	}

	out = w->out;
	if (out) {
		out->http_code = (int)carg->last_http_code;
		if (body && size) {
			out->body = malloc(size + 1);
			if (out->body) {
				memcpy(out->body, body, size);
				out->body[size] = 0;
				out->body_len = size;
			}
		}
		if (carg->timeout_counter)
			out->status = UV_ETIMEDOUT;
		else if ((!size || !body) && !carg->last_http_code)
			out->status = UV_ECONNREFUSED;
		else
			out->status = 0;
	}

	if (w->user_handler)
		w->user_handler(body, size, carg);

	w->completed = 1;
	uva_future_complete(&w->fut, out ? out->status : 0);
}

int aggregator_oneshot_await(context_arg *carg, char *url, size_t url_len, char *mesg, size_t mesg_len, void *handler, char *parser_name, void *validator, char *override_key, uint64_t follow_redirects, void *data, char *s_stdin, size_t l_stdin, string *work_dir, alligator_ht *env, aggregator_await_res_t *out)
{
	static uint64_t await_seq;
	aggregator_await_wait *w;
	context_arg *shot;
	char *key = override_key;
	uv_loop_t *loop;
	uint64_t timeout_ms;
	int status;

	if (out)
		memset(out, 0, sizeof(*out));

	if (!ac || !url)
		return UV_EINVAL;

	loop = ac->loop ? ac->loop : uv_default_loop();
	if (!loop)
		return UV_EINVAL;

	if (!key) {
		key = malloc(320);
		if (!key)
			return UV_ENOMEM;
		snprintf(key, 320, "oneshot_await:%" PRIu64 ":%s", ++await_seq,
			parser_name ? parser_name : "raw");
	}

	w = calloc(1, sizeof(*w));
	if (!w) {
		if (!override_key)
			free(key);
		return UV_ENOMEM;
	}
	uva_future_init(&w->fut, loop);
	w->out = out;
	w->user_handler = handler;

	/* Attach before aggregator_oneshot_start so a synchronous empty-failure
	 * notify still completes the future. Restore the caller's pointer. */
	if (carg)
		carg->oneshot_await = w;

	shot = aggregator_oneshot(carg, url, url_len, mesg, mesg_len,
		aggregator_oneshot_await_handler,
		parser_name ? parser_name : "oneshot_await",
		validator, key, follow_redirects, data, s_stdin, l_stdin, work_dir, env);
	if (carg)
		carg->oneshot_await = NULL;
	if (!shot) {
		free(w);
		if (out)
			out->status = UV_ENOENT;
		return UV_ENOENT;
	}

	if (!shot->oneshot_await && !w->completed)
		shot->oneshot_await = w;
	timeout_ms = shot->timeout ? shot->timeout : 5000;
	status = uva_await_timeout(&w->fut, timeout_ms);
	if (w->completed) {
		free(w);
		if (status == 0)
			return out ? out->status : 0;
		if (out)
			out->status = status;
		return status;
	}

	/* Timed out or idle loop before the oneshot handler ran. The handler
	 * (or empty-failure notify) still owns w and will free it. */
	w->abandoned = 1;
	w->out = NULL;
	if (out)
		out->status = status;
	return status;
}

int actx_compare(const void* arg, const void* obj)
{
        char *s1 = (char*)arg;
        char *s2 = ((aggregate_context*)obj)->key;
        return strcmp(s1, s2);
}

void aggregate_ctx_init()
{
	/* ts_initialize() allocates an empty table so tests can parser_push()
	 * before main reaches here. Drop that table. A later ts_initialize()
	 * allocates only when aggregate_ctx is NULL, so it will not replace
	 * this one. A table that already holds parsers is left in place. */
	if (ac->aggregate_ctx && !alligator_ht_count(ac->aggregate_ctx)) {
		alligator_ht_done(ac->aggregate_ctx);
		free(ac->aggregate_ctx);
		ac->aggregate_ctx = NULL;
	}
	if (ac->aggregate_ctx)
		return;

	ac->aggregate_ctx = calloc(1, sizeof(alligator_ht));
	alligator_ht_init(ac->aggregate_ctx);

	redis_parser_push();
	redis_parser_ping_push();
	elasticsearch_parser_push();
	gearmand_parser_push();
	beanstalkd_parser_push();
	eventstore_parser_push();
	clickhouse_parser_push();
	flower_parser_push();
	gdnsd_parser_push();
	hadoop_parser_push();
	sd_etcd_parser_push();
	sd_consul_configuration_parser_push();
	sd_consul_discovery_parser_push();
	nginx_upstream_check_parser_push();
	nginx_parser_push();
	fail2ban_parser_push();
	chrony_parser_push();
	frr_parser_push();
	postfix_parser_push();
	json_parser_push();
	json_query_push();
	consul_parser_push();
	prometheus_metrics_parser_push();
	sentinel_parser_push();
	opentsdb_parser_push();
	varnish_parser_push();
	rabbitmq_parser_push();
	uwsgi_parser_push();
	php_fpm_parser_push();
	haproxy_parser_push();
	memcached_parser_push();
	aerospike_parser_push();
	monit_parser_push();
	unbound_parser_push();
	syslog_ng_parser_push();
	zookeeper_parser_push();
	ntp_parser_push();
	ipmi_parser_push();
	snmp_parser_push();
	pg_parser_push();
	pgbouncer_parser_push();
	odyssey_parser_push();
	pgpool_parser_push();
	patroni_parser_push();
	mysql_parser_push();
	sphinxsearch_parser_push();
	proxysql_parser_push();
	http_parser_push();
	tcp_parser_push();
	tftp_parser_push();
	blackbox_parser_push();
	squid_parser_push();
	process_parser_push();
	riak_parser_push();
	nats_parser_push();
	lighttpd_parser_push();
	httpd_parser_push();
	nsd_parser_push();
	powerdns_parser_push();
	openvpn_parser_push();
	openclaw_parser_push();
	opennebula_parser_push();
	supervisor_parser_push();
	openstack_parser_push();
	dummy_parser_push();
	named_parser_push();
	dnsmasq_parser_push();
	dnsmasq_dhcp_parser_push();
	freeradius_parser_push();
	ldap_parser_push();
	kubernetes_ingress_parser_push();
	kubernetes_endpoint_parser_push();
	kubernetes_operator_parser_push();
	kubeconfig_parser_push();
	couchdb_parser_push();
	couchbase_parser_push();
	druid_parser_push();
	druid_worker_parser_push();
	druid_historical_parser_push();
	druid_broker_parser_push();
	mogilefs_parser_push();
	moosefs_parser_push();
	mongodb_parser_push();
	kafka_parser_push();
	jmx_parser_push();
	keepalived_parser_push();
	dns_parser_push();
	influxdb_parser_push();
	lang_parser_push();
	nvidia_smi_parser_push();
	cassandra_parser_push();
	grok_parser_push();
	wazuh_parser_push();
	amtail_parser_push();
	vrl_parser_push();
	log_parser_push();
}

int aggregator_compare(const void* arg, const void* obj)
{
	char *s1 = (char*)arg;
	char *s2 = ((context_arg*)obj)->key;
	/* Be defensive against corrupted/stale hash entries. */
	if (!s1 || !s2)
		return 1;
	if ((uintptr_t)s1 < 4096 || (uintptr_t)s2 < 4096)
		return 1;
	return strcmp(s1, s2);
}

void aggregate_free_foreach(void *funcarg, void* arg)
{
	aggregate_context *actx = arg;

	if (actx->handler)
		free(actx->handler);
	if (actx->key)
		free(actx->key);
	if (actx->data)
		free(actx->data);
	free(actx);
}

void aggregate_ctx_free()
{
	alligator_ht_foreach_arg(ac->aggregate_ctx, aggregate_free_foreach, NULL);
	alligator_ht_done(ac->aggregate_ctx);
	free(ac->aggregate_ctx);
}

typedef struct aggregators_collect_ctx {
	context_arg **list;
	size_t n;
	size_t cap;
} aggregators_collect_ctx;

static void aggregators_collect_cb(void *funcarg, void *arg)
{
	aggregators_collect_ctx *ctx = funcarg;
	context_arg *carg = arg;

	if (!carg)
		return;

	if (ctx->n >= ctx->cap) {
		size_t ncap = ctx->cap ? ctx->cap * 2 : 8;
		context_arg **nb = realloc(ctx->list, ncap * sizeof(*nb));
		if (!nb)
			return;
		ctx->list = nb;
		ctx->cap = ncap;
	}
	ctx->list[ctx->n++] = carg;
}

static void aggregators_drain(uv_loop_t *loop)
{
	unsigned i;

	if (!loop)
		return;
	/* Close callbacks (and nested timer recycles) can take more than a few
	 * NOWAIT turns when many aggregators shut down together. */
	for (i = 0; i < 512; ++i) {
		if (!uv_run(loop, UV_RUN_NOWAIT))
			break;
	}
}

void aggregators_free()
{
	aggregators_collect_ctx ctx = { NULL, 0, 0 };
	char **keys = NULL;
	size_t i;

	if (!ac || !ac->aggregators)
		return;

	g_aggregators_freeing = 1;
	alligator_ht_foreach_arg(ac->aggregators, aggregators_collect_cb, &ctx);

	keys = calloc(ctx.n ? ctx.n : 1, sizeof(*keys));
	if (!keys && ctx.n) {
		free(ctx.list);
		g_aggregators_freeing = 0;
		return;
	}

	/* Close embedded UV handles first and drain so carg_free does not leave
	 * dangling handles on the loop for a later nested uv_run (entrypoints). */
	for (i = 0; i < ctx.n; ++i) {
		context_arg *carg = ctx.list[i];
		if (!carg)
			continue;
		carg->remove_from_hash = 1;
		if (carg->key)
			keys[i] = strdup(carg->key);
		carg_close_embedded_uv_handles(carg);
		if (carg->lock) {
			r_time time = setrtime();
			carg->context_ttl = time.sec;
		}
	}
	aggregators_drain(ac->loop);

	for (i = 0; i < ctx.n; ++i) {
		context_arg *carg = ctx.list[i];
		if (!carg)
			continue;
		/* Do not memset embedded uv_timer_t here: a still-closing handle
		 * would leave libuv writing into zeroed/freed memory on the next
		 * drain. Handles were closed above; carg_free tears the block down. */
		smart_aggregator_del(carg);
	}
	aggregators_drain(ac->loop);

	/* Close callbacks under alligator_stop_requested() defer carg_free so this
	 * snapshot stays valid. Free anything still linked in aggregators.
	 * Search only by copied keys: *_del must unlink context_node before
	 * carg_free, otherwise this walk hits a tommy_node inside a freed block
	 * (SIGSEGV in tommy_hashdyn_remove_existing / alligator_ht_search). */
	for (i = 0; i < ctx.n; ++i) {
		context_arg *carg;
		uint32_t hash;

		if (!keys[i])
			continue;
		hash = tommy_strhash_u32(0, keys[i]);
		carg = alligator_ht_search(ac->aggregators, aggregator_compare, keys[i], hash);
		if (carg) {
			carg->lock = 0;
			carg->process_release_scheduled = 0;
			carg->process_finalize_pending = 0;
			carg->remove_from_hash = 1;
			smart_aggregator_del(carg);
		}
		free(keys[i]);
	}
	aggregators_drain(ac->loop);

	free(keys);
	free(ctx.list);
	g_aggregators_freeing = 0;
}

void entrypoint_free_foreach(void *funcarg, void* arg)
{
	(void)funcarg;
	(void)arg;
}

void entrypoints_free()
{
	entrypoint_shutdown_all();
}
