#include "events/context_arg.h"
#include "amtail/type.h"
#include "events/tls.h"
#include "events/proxy.h"
#include "events/filetailer.h"
#include "dstructures/uv_cache.h"
#include "probe/probe.h"
#include "metric/filter.h"
#include "main.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include "common/file_stat.h"
#include "common/netlib.h"
#include "resolver/resolver.h"
#include "common/json_query.h"
#include "common/units.h"
#include "common/logs.h"
#include "common/auth.h"
#include "common/authorize.h"
#include "common/http_limit.h"
#include "common/http2_server.h"
#include "parsers/jmx_conf.h"
#include "external/amtail/variables.h"
#include "vrl/type.h"
#include "parsers/multiparser.h"
extern aconf *ac;
void otlp_traces_forward_oneshot_data_free(void *data);

context_arg *carg_copy(context_arg *src)
{
	size_t carg_size = sizeof(context_arg);
	context_arg *carg = malloc(carg_size);
	memcpy(carg, src, carg_size);
	carg_inherited_uv_reset(carg);
	carg->process_spawner_registered = 0;
	carg->full_body = NULL;
	carg->http2_server = NULL;
	carg->http2_out_pending = NULL;
	carg->mesg = NULL;
	carg->mesg_len = 0;
	/* Resolve name is owned by the source. Duplicate it; borrowed parser data stays shared and unflagged. */
	if (src->data_allocated && src->data) {
		carg->data = strdup((char *)src->data);
		carg->data_allocated = carg->data ? 1 : 0;
	} else {
		carg->data_allocated = 0;
	}
	if (src->rrtype_allocated && src->rrtype) {
		carg->rrtype = strdup(src->rrtype);
		carg->rrtype_allocated = carg->rrtype ? 1 : 0;
	} else {
		carg->rrtype_allocated = 0;
	}
	carg->probe_payload = NULL;
	carg->probe_payload_len = 0;
	carg->buffer = NULL;
	carg->loop = NULL;
	carg->loop_allocated = 0;
	carg->socket = NULL;
	carg->pipe = NULL;
	carg->ssl = NULL;
	carg->ssl_ctx = NULL;
	carg->rbio = NULL;
	carg->wbio = NULL;
	carg->tt_timer = NULL;
	carg->period_timer = NULL;
	carg->pg_queue = NULL;
	carg->rd = NULL;
	carg->open = NULL;
	carg->read = NULL;
	carg->dynamic_socket = NULL;
	carg->amtail_variables = NULL;
	carg->amtail_tail = NULL;
	carg->log_ch_raw = log_channel_list_dup(src->log_ch_raw, src->log_ch_raw_n);
	carg->log_ch_raw_n = src->log_ch_raw_n;
	if (!carg->log_ch_raw)
		carg->log_ch_raw_n = 0;
	carg->log_ch_raw_tail = NULL;
	carg->log_ch_out = log_channel_list_dup(src->log_ch_out, src->log_ch_out_n);
	carg->log_ch_out_n = src->log_ch_out_n;
	if (!carg->log_ch_out)
		carg->log_ch_out_n = 0;
	carg->srv_carg = NULL;
	carg->oneshot_await = NULL;
	carg->hist_buckets = NULL;
	carg->hist_sum = 0;
	carg->hist_count = 0;
	carg->entrypoint_stop_async_ready = 0;
	alligator_linebuf_init(&carg->ml_lb);
	carg->ml_lb_ready = 0;
	carg->ml_start_pattern = NULL;
	carg->ml_condition_pattern = NULL;
	if (src->ml_start_pattern)
		carg->ml_start_pattern = strdup(src->ml_start_pattern);
	if (src->ml_condition_pattern)
		carg->ml_condition_pattern = strdup(src->ml_condition_pattern);
	carg->ml_mode = src->ml_mode;
	carg->ml_enabled = src->ml_enabled;

	if (src->work_dir)
		carg->work_dir = string_string_init_dup(src->work_dir);
	else
		carg->work_dir = NULL;

	carg->amtail_touch_buf = NULL;
	carg->amtail_touch_n = 0;
	carg->amtail_touch_cap = 0;
	carg->amtail_touch_seq = 0;
	carg->amtail_last_ttl_refresh_sec = 0;
	carg->amtail_variables_prepared = 0;
	carg->amtail_binding = NULL;
	carg->supervisor_log_state = NULL;
	carg->filetailer_restart_idle_active = 0;
	carg->filetailer_pending = NULL;
	carg->filetailer_rr_after[0] = '\0';
	carg->entrypoint_read_metric_last_push_sec = 0;
	carg->http_idle_timer = NULL;
	carg->http_idle_timer_active = 0;
	carg->http_write_pending = 0;
	carg->http_request_size = 0;

	carg->net_tree_acl = patricia_tree_duplicate(src->net_tree_acl);
	carg->net6_tree_acl = patricia_tree_duplicate(src->net6_tree_acl);
	if (src->key)
		carg->key = strdup(src->key);

	if (src->cluster)
		carg->cluster = strdup(src->cluster);

	if (src->instance)
		carg->instance = strdup(src->instance);

	if (src->lang)
		carg->lang = strdup(src->lang);

	if (src->tls_ca_file)
		carg->tls_ca_file = strdup(src->tls_ca_file);

	if (src->tls_cert_file)
		carg->tls_cert_file = strdup(src->tls_cert_file);

	if (src->tls_key_file)
		carg->tls_key_file = strdup(src->tls_key_file);

	if (src->tls_server_name)
		carg->tls_server_name = strdup(src->tls_server_name);

	carg->rev.crl_file = NULL;
	carg->rev.ocsp_responder = NULL;
	carg->rev.ocsp_proxy = NULL;
	revocation_policy_copy(&carg->rev, &src->rev);

	if (src->namespace && src->namespace_allocated)
		carg->namespace = strdup(src->namespace);
	else
		carg->namespace = src->namespace;

	if (src->name)
		carg->name = strdup(src->name);

	if (src->otlp_traces)
		carg->otlp_traces = strdup(src->otlp_traces);

	if (src->url)
		carg->url = strdup(src->url);

	carg->jmx_cfg = jmx_cfg_clone(src->jmx_cfg);
	carg->jmx_cfg_bad = src->jmx_cfg_bad;
	if (src->jmx_cfg && !carg->jmx_cfg)
		carg->jmx_cfg_bad = 1;

	if (src->query_url)
		carg->query_url = strdup(src->query_url);

	if (src->stdin_s) {
		carg->stdin_s = strdup(src->stdin_s);
		carg->stdin_l = src->stdin_l;
	}

	if (src->auth_header)
		carg->auth_header = strdup(src->auth_header);

	if (src->threaded_loop_name)
		carg->threaded_loop_name = strdup(src->threaded_loop_name);

	if (src->checksum)
		carg->checksum = strdup(src->checksum);
	if (src->file_match)
		carg->file_match = strdup(src->file_match);
	else
		carg->file_match = NULL;
	if (src->script)
		carg->script = strdup(src->script);

	if (src->bind_address)
		carg->bind_address = strdup(src->bind_address);
	carg->bind_port = src->bind_port;
	if (src->probe_payload) {
		carg->probe_payload = strdup(src->probe_payload);
		carg->probe_payload_len = src->probe_payload_len;
	}

	carg->proxy = proxy_settings_copy(src->proxy);
	carg->proxy_phase = PROXY_PHASE_NONE;
	carg->proxy_hs_len = 0;
	carg->proxy_udp_associate = 0;
	carg->proxy_udp_control = 0;
	memset(&carg->proxy_udp_relay, 0, sizeof(carg->proxy_udp_relay));

	if (src->pquery_size && src->pquery) {
		carg->pquery_size = src->pquery_size;
		carg->pquery = calloc(1, sizeof(char*) * carg->pquery_size);
		for (uint8_t i = 0; i < carg->pquery_size; ++i)
			carg->pquery[i] = strdup(src->pquery[i]);
	}

	carg->auth_bearer = http_auth_copy(src->auth_bearer);
	carg->auth_basic = http_auth_copy(src->auth_basic);
	carg->auth_other = http_auth_copy(src->auth_other);

	if (src->authorize_secret)
		carg->authorize_secret = strdup(src->authorize_secret);
	if (src->authorize_cookie_name)
		carg->authorize_cookie_name = strdup(src->authorize_cookie_name);
	if (src->authorize_header_name)
		carg->authorize_header_name = strdup(src->authorize_header_name);
	carg->authorize_binds = NULL;
	carg->authorize_bind_count = 0;
	if (src->authorize_bind_count && src->authorize_binds)
	{
		carg->authorize_binds = authorize_binds_dup(src->authorize_binds, src->authorize_bind_count);
		if (carg->authorize_binds)
			carg->authorize_bind_count = src->authorize_bind_count;
		else
		{
			carg->authorize_config_error = 1;
			carglog(carg, L_ERROR, "authorize: bind copy failed; requests will be denied\n");
		}
	}
	else if (src->authorize_bind_count)
	{
		carg->authorize_config_error = 1;
		carglog(carg, L_ERROR, "authorize: bind list missing; requests will be denied\n");
	}

	if (src->env)
		carg->env = env_struct_duplicate(src->env);

	if (src->labels)
		carg->labels = labels_dup(src->labels);

	if (src->metricstransform)
		carg->metricstransform = json_incref(src->metricstransform);

	carg->metric_filter = NULL;
	carg->metric_filter_rules = NULL;
	if (src->metric_filter)
	{
		carg->metric_filter = json_incref(src->metric_filter);
		carg->metric_filter_rules = metric_filter_dup(src->metric_filter_rules);
	}

	carg->metric_name_transform_compiled = NULL;
	if (src->metric_name_transform_pattern)
		carg->metric_name_transform_pattern = strdup(src->metric_name_transform_pattern);
	else
		carg->metric_name_transform_pattern = NULL;
	if (src->metric_name_transform_replacement)
		carg->metric_name_transform_replacement = strdup(src->metric_name_transform_replacement);
	else
		carg->metric_name_transform_replacement = NULL;

	if (src->mm)
		carg->mm = mapping_copy(src->mm);

	/* Listener threads share one bucket table. The memcpy above copied the pointer. */
	http_limit_incref(carg->http_limit);

	return carg;
}

void env_struct_free(void *funcarg, void* arg)
{
	env_struct *es = arg;
	(void)funcarg;
	free(es->k);
	free(es->v);
	free(es);
}

struct env_collect_ctx {
	env_struct **buf;
	size_t n;
	size_t cap;
};

static void env_collect_ptr(void *funcarg, void *arg)
{
	struct env_collect_ctx *ctx = funcarg;
	if (ctx->n >= ctx->cap) {
		size_t ncap = ctx->cap ? ctx->cap * 2 : 8;
		env_struct **nb = realloc(ctx->buf, ncap * sizeof(*nb));
		if (!nb)
			return;
		ctx->buf = nb;
		ctx->cap = ncap;
	}
	ctx->buf[ctx->n++] = arg;
}

void carg_inherited_uv_reset(context_arg *carg)
{
	if (!carg)
		return;

	memset(&carg->client, 0, sizeof(carg->client));
	memset(&carg->server, 0, sizeof(carg->server));
	memset(&carg->pclient, 0, sizeof(carg->pclient));
	memset(&carg->connect, 0, sizeof(carg->connect));
	memset(&carg->udp_client, 0, sizeof(carg->udp_client));
	memset(&carg->udp_server, 0, sizeof(carg->udp_server));
	memset(&carg->resolver_timer, 0, sizeof(carg->resolver_timer));
	memset(&carg->t_timeout, 0, sizeof(carg->t_timeout));
	memset(&carg->t_towrite, 0, sizeof(carg->t_towrite));
	memset(&carg->t_seq_timer, 0, sizeof(carg->t_seq_timer));
	memset(&carg->poll_socket, 0, sizeof(carg->poll_socket));
	carg->icmp_uv_pending = 0;
	carg->icmp_finish_pending = 0;
	carg->icmp_poll_dup_fd = -1;
	carg->fd = -1;
	carg->http_idle_timer = NULL;
	carg->http_idle_timer_active = 0;
	carg->tt_timer = NULL;
	carg->period_timer = NULL;
	/* Resolver ownership/accounting is per-carg and must not be inherited. */
	carg->resolver_udp_pending = NULL;
	carg->resolver_udp_shared = 0;
	carg->resolver_udp_send_active = 0;
	carg->resolver_rd_owned = 0;
	carg->resolver_ephemeral = 0;
	carg->resolver_ephemeral_freeing = 0;
	carg->resolver_ephemeral_closes = 0;
	carg->resolver_ephemeral_wait_send = 0;
	carg->dns_usable = 0;
	carg->dns_status_reported = 0;
}

static void carg_timer_detach_and_close(uv_timer_t **ptimer)
{
	uv_timer_t *timer = (ptimer && *ptimer) ? *ptimer : NULL;
	if (!timer)
		return;

	*ptimer = NULL;
	/* Idempotent: alligator_timer_cache_push no-ops if already closing. */
	alligator_timer_cache_push(timer);
}

void carg_uv_detach_timers(context_arg *carg)
{
	if (!carg)
		return;

	carg_timer_detach_and_close(&carg->tt_timer);
	carg_timer_detach_and_close(&carg->period_timer);

	/* Embedded timers live inside context_arg. Only stop here; uv_close + drain
	 * before free is carg_close_embedded_uv_handles() (shutdown paths). */
	if (carg->resolver_timer.loop && !uv_is_closing((uv_handle_t *)&carg->resolver_timer)) {
		uv_timer_stop(&carg->resolver_timer);
		carg->resolver_timer.data = NULL;
	}
	/* If already closing, leave data so resolver_timer_handle_closed can still
	 * drain ephemeral note_closed (nulling here stuck probes in the ht). */

	if (carg->http_idle_timer) {
		carg_timer_detach_and_close(&carg->http_idle_timer);
		carg->http_idle_timer_active = 0;
	}

	if (carg->filetailer_restart_idle_active &&
	    carg->filetailer_restart_idle.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->filetailer_restart_idle)) {
		uv_idle_stop(&carg->filetailer_restart_idle);
		carg->filetailer_restart_idle_active = 0;
	}
}

static void carg_embedded_timer_closed(uv_handle_t *handle)
{
	/* Non-resolver embedded timers: inert after close so a later stop/close
	 * does not touch a fully closed handle (libuv abort). */
	if (handle)
		memset(handle, 0, sizeof(uv_timer_t));
}

static void carg_embedded_poll_closed(uv_handle_t *handle)
{
	if (handle)
		memset(handle, 0, sizeof(uv_poll_t));
}

static void carg_close_embedded_timer(uv_timer_t *timer)
{
	if (!timer || !timer->loop || uv_is_closing((uv_handle_t *)timer))
		return;
	uv_timer_stop(timer);
	timer->data = NULL;
	uv_close((uv_handle_t *)timer, carg_embedded_timer_closed);
}

void carg_close_embedded_uv_handles(context_arg *carg)
{
	if (!carg)
		return;

	carg_uv_detach_timers(carg);

	/* resolver_timer uses the ephemeral-aware close_cb so a release that
	 * sees timer_live==2 can wait on note_closed instead of sticking. */
	if (carg->resolver_timer.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->resolver_timer)) {
		uv_timer_stop(&carg->resolver_timer);
		if (carg->resolver_ephemeral_freeing)
			carg->resolver_timer.data = carg;
		else
			carg->resolver_timer.data = NULL;
		uv_close((uv_handle_t *)&carg->resolver_timer, resolver_timer_handle_closed);
	}
	carg_close_embedded_timer(&carg->t_timeout);
	carg_close_embedded_timer(&carg->t_towrite);
	carg_close_embedded_timer(&carg->t_seq_timer);

	/* ICMP (and unixgram) client poll lives inside context_arg; close before
	 * carg_free so the loop does not touch freed memory. */
	if (carg->poll_socket.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->poll_socket)) {
		uv_poll_stop(&carg->poll_socket);
		carg->poll_socket.data = NULL;
		uv_close((uv_handle_t *)&carg->poll_socket, carg_embedded_poll_closed);
	}

	if (carg->filetailer_restart_idle.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->filetailer_restart_idle)) {
		uv_idle_stop(&carg->filetailer_restart_idle);
		uv_close((uv_handle_t *)&carg->filetailer_restart_idle, NULL);
		carg->filetailer_restart_idle_active = 0;
	}

	if (carg->notify &&
	    carg->fs_handle.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->fs_handle)) {
		uv_fs_event_stop(&carg->fs_handle);
		uv_close((uv_handle_t *)&carg->fs_handle, NULL);
	}
}

void carg_free(context_arg *carg)
{
	if (!carg)
		return;

	carg_uv_detach_timers(carg);

	/* Drop any shared-UDP pending node first: bind teardown walks nodes and
	 * dereferences their carg back-pointer, so it must not outlive us. */
	resolver_udp_pending_del(NULL, carg);

	/* Tear down mtail state before freeing namespace/labels/filter/transform
	 * fields: series and lifecycle metric cleanup still needs them. */
	amtail_carg_cleanup(carg);

	char mesg_preview[160];

	carglog(carg, L_DEBUG, "FREE context argument %p with hostname '%s', key '%s'(%p), with mesg '%s'\n",
		carg, carg->host, carg->key, carg->key,
		log_printable_preview(mesg_preview, sizeof(mesg_preview), carg->mesg, carg->mesg_len));

	if (carg->mesg)
		free(carg->mesg);

	if (carg->rrtype_allocated) {
		free(carg->rrtype);
		carg->rrtype = NULL;
		carg->rrtype_allocated = 0;
	}

	if (carg->data_allocated) {
		if (carg->data) {
			if (carg->parser_name && !strcmp(carg->parser_name, "otlp_traces_forward"))
				otlp_traces_forward_oneshot_data_free(carg->data);
			free(carg->data);
		}
		carg->data = NULL;
		carg->data_allocated = 0;
	}

	if (carg->probe_payload) {
		free(carg->probe_payload);
		carg->probe_payload = NULL;
		carg->probe_payload_len = 0;
	}

	if (carg->key)
		free(carg->key);

	if (carg->buffer)
		free(carg->buffer);

	if (carg->remote)
        	free(carg->remote);

	if (carg->local)
        	free(carg->local);

	if (carg->query_url)
		free(carg->query_url);

	if (carg->url)
		free(carg->url);

	if (carg->name)
		free(carg->name);

	if (carg->otlp_traces)
		free(carg->otlp_traces);

	if (carg->lang)
		free(carg->lang);

	if (carg->checksum)
		free(carg->checksum);
	if (carg->file_match)
		free(carg->file_match);
	if (carg->script)
		free(carg->script);

	if (carg->exec_script)
		free(carg->exec_script);

	if (carg->full_body)
		string_free(carg->full_body);

	if (carg->http2_send_body) {
		free(carg->http2_send_body);
		carg->http2_send_body = NULL;
		carg->http2_send_body_len = 0;
		carg->http2_send_body_off = 0;
	}
	if (carg->http2_server) {
		http2_server_free(carg);
	}
	if (carg->http2_out_pending) {
		string_free(carg->http2_out_pending);
		carg->http2_out_pending = NULL;
	}

	if (carg->args)
	{
		char **args = carg->args;
		for(uint64_t i = 0; args[i]; ++i) {
			free(args[i]);
		}
		free(carg->args);
		carg->args = NULL;
	}

	if (carg->work_dir)
		string_free(carg->work_dir);


	if (carg->local_addr)
	{
		free(carg->local_addr);
		carg->local_addr = NULL;
	}

	if (carg->bind_address) {
		free(carg->bind_address);
		carg->bind_address = NULL;
	}

	if (carg->hist_buckets)
		free(carg->hist_buckets);

	if (carg->amtail_tail)
		string_free(carg->amtail_tail);

	vrl_stream_free(carg);
	supervisor_carg_cleanup(carg);

	if (carg->ml_lb_ready)
		alligator_linebuf_free(&carg->ml_lb);
	free(carg->ml_start_pattern);
	free(carg->ml_condition_pattern);

	if (carg->log_ch_raw_tail)
		string_free(carg->log_ch_raw_tail);
	free(carg->log_ch_raw);
	carg->log_ch_raw = NULL;
	carg->log_ch_raw_n = 0;
	free(carg->log_ch_out);
	carg->log_ch_out = NULL;
	carg->log_ch_out_n = 0;

	carg->remote_addr.sin_addr.s_addr = 0;
	carg->remote_addr.sin_port = 0;
	carg->remote_addr.sin_family = 0;
	memset(&carg->ping_addr, 0, sizeof(carg->ping_addr));
	carg->ping_addr_len = 0;
	carg->ping_ipv6 = 0;

	if (carg->cluster)
		free(carg->cluster);

	if (carg->instance)
		free(carg->instance);

	if (carg->pquery) {
		for (uint8_t i = 0; i < carg->pquery_size; ++i)
			free(carg->pquery[i]);
		free(carg->pquery);
		carg->pquery_size = 0;
	}

	if (carg->tls_ca_file)
		free(carg->tls_ca_file);

	if (carg->tls_key_file)
		free(carg->tls_key_file);

	if (carg->tls_cert_file)
		free(carg->tls_cert_file);

	if (carg->tls_server_name)
		free(carg->tls_server_name);

	revocation_policy_free(&carg->rev);

	if (carg->tls)
		tls_client_cleanup(carg, 1);

	if (carg->stdin_s)
		free(carg->stdin_s);

	if (carg->namespace && carg->namespace_allocated) {
		free(carg->namespace);
		carg->namespace_allocated = 0;
	}

	if (carg->auth_header)
		free(carg->auth_header);

	free(carg->authorize_secret);
	free(carg->authorize_cookie_name);
	free(carg->authorize_header_name);
	authorize_binds_free(carg->authorize_binds, carg->authorize_bind_count);
	carg->authorize_secret = NULL;
	carg->authorize_cookie_name = NULL;
	carg->authorize_header_name = NULL;
	carg->authorize_binds = NULL;
	carg->authorize_bind_count = 0;
	http_limit_decref(carg->http_limit);
	carg->http_limit = NULL;

	if (carg->threaded_loop_name)
		free(carg->threaded_loop_name);

	proxy_settings_free(carg->proxy);
	carg->proxy = NULL;

	if (carg->q_request_time)
		free_percentile_buffer(carg->q_request_time);
	if (carg->q_read_time)
		free_percentile_buffer(carg->q_read_time);
	if (carg->q_connect_time)
		free_percentile_buffer(carg->q_connect_time);


	if (carg->env)
	{
		/* One write lock for collect + unlink + tommy teardown: avoids blocking in
		 * rdlock while another thread has queued a wrlock (glibc writer-preference),
		 * and avoids per-node wrlock re-entry from the same thread. */
		struct env_collect_ctx ctx = { NULL, 0, 0 };
		alligator_ht *eh = carg->env;
		pthread_rwlock_wrlock(&eh->rwlock);
		tommy_hashdyn_foreach_arg(eh->ht, env_collect_ptr, &ctx);
		for (size_t i = 0; i < ctx.n; ++i) {
			tommy_hashdyn_remove_existing(eh->ht, &(ctx.buf[i]->node));
			free(ctx.buf[i]->k);
			free(ctx.buf[i]->v);
			free(ctx.buf[i]);
		}
		free(ctx.buf);
		tommy_hashdyn_done(eh->ht);
		pthread_rwlock_unlock(&eh->rwlock);
		pthread_rwlock_destroy(&eh->rwlock);
		free(eh->ht);
		free(eh);
		carg->env = NULL;
	}

	if (carg->jmx_cfg) {
		jmx_cfg_free(carg->jmx_cfg);
		carg->jmx_cfg = NULL;
	}

	if (carg->metricstransform)
	{
		json_decref(carg->metricstransform);
		carg->metricstransform = NULL;
	}

	if (carg->metric_filter)
	{
		json_decref(carg->metric_filter);
		carg->metric_filter = NULL;
	}
	if (carg->metric_filter_rules)
	{
		metric_filter_free(carg->metric_filter_rules);
		carg->metric_filter_rules = NULL;
	}

	if (carg->metric_name_transform_pattern)
	{
		free(carg->metric_name_transform_pattern);
		carg->metric_name_transform_pattern = NULL;
	}
	if (carg->metric_name_transform_replacement)
	{
		free(carg->metric_name_transform_replacement);
		carg->metric_name_transform_replacement = NULL;
	}
	if (carg->metric_name_transform_compiled)
	{
		pcre2_local_code_free(carg->metric_name_transform_compiled);
		carg->metric_name_transform_compiled = NULL;
	}

	if (carg->loop_allocated) {
		uv_loop_close(carg->loop);
		free(carg->loop);
	}

	//if (carg->threads) {
	//	uv_thread_detach(carg->thread); //uncomment after update libuv to 1.50.0
	//}

	alligator_ht_forfree(carg->auth_basic, http_auth_foreach_free);
	alligator_ht_forfree(carg->auth_bearer, http_auth_foreach_free);
	alligator_ht_forfree(carg->auth_other, http_auth_foreach_free);
	filetailer_pending_free(carg);

	patricia_free(carg->net_tree_acl);
	patricia_free(carg->net6_tree_acl);
	labels_hash_free(carg->labels);
	// TODO: free carg->socket
	mapping_free_recurse(carg->mm);

	free(carg);
}

void aconf_mesg_set(context_arg *carg, char *mesg, size_t mesg_len)
{
	if (!mesg_len && mesg)
		mesg_len = strlen(mesg);

	/* buffer->base aliases mesg. Free the wrapper, then the previous message
	 * once, when this call replaces it. Callers that already freed either
	 * pointer must NULL it first. */
	if (carg->buffer) {
		free(carg->buffer);
		carg->buffer = NULL;
	}
	if (carg->mesg && carg->mesg != mesg) {
		free(carg->mesg);
		carg->mesg = NULL;
	}

	carg->buffer = malloc(sizeof(uv_buf_t));
	carg->mesg = mesg; // old scheme
	carg->mesg_len = mesg_len; // old scheme
	carg->request_buffer = uv_buf_init(mesg, mesg_len); // new scheme
	carg->buffer->base = carg->mesg; // old scheme
	carg->buffer->len = carg->mesg_len; // old scheme

	if (mesg)
		carg->write = 1;
	else
		carg->write = 0;

}

int env_struct_compare(const void* arg, const void* obj)
{
        char *s1 = (char*)arg;
        char *s2 = ((env_struct*)obj)->k;
        return strcmp(s1, s2);
}

void env_struct_push_alloc(alligator_ht* hash, char *k, char *v)
{
	if (!hash || !k || !v)
		return;

	uint32_t key_hash = tommy_strhash_u32(0, k);
	env_struct *es = alligator_ht_search(hash, env_struct_compare, k, key_hash);
	if (!es)
	{
		es = calloc(1, sizeof(*es));
		es->k = strdup(k);
		es->v = strdup(v);
		alligator_ht_insert(hash, &(es->node), es, key_hash);
	} else {
		glog(L_ERROR, "duplicate header key %s: %u\n", k, key_hash);
	}
}

alligator_ht *env_struct_parser(json_t *root)
{
	json_t *json_env = json_object_get(root, "env");
	if (!json_env || json_typeof(json_env) != JSON_OBJECT)
		return NULL;

	const char *env_name;
	json_t *env_jkey;
	alligator_ht *env = alligator_ht_init(NULL);

	json_object_foreach(json_env, env_name, env_jkey)
	{
		char *env_key = (char*)json_string_value(env_jkey);
		env_struct_push_alloc(env, (char*)env_name, env_key);
	}
	return env;
}

void env_struct_duplicate_foreach(void *funcarg, void* arg)
{
	env_struct *es = arg;
	alligator_ht *hash = funcarg;
	env_struct_push_alloc(hash, es->k, es->v);
}

alligator_ht* env_struct_duplicate(alligator_ht *src)
{
	if (!src)
		return src;

	alligator_ht *dst = alligator_ht_init(NULL);
	alligator_ht_foreach_arg(src, env_struct_duplicate_foreach, dst);
	return dst;
}

void env_struct_dump_foreach(void *funcarg, void* arg)
{
	env_struct *es = arg;
	json_t *env = funcarg;
	json_t *value = json_string(es->v);

	json_array_object_insert(env, es->k, value);
}

json_t* env_struct_dump(alligator_ht *src)
{
	if (!src)
		return NULL;

	json_t *env = json_object();
	alligator_ht_foreach_arg(src, env_struct_dump_foreach, env);
	return env;
}

void env_free(alligator_ht *env)
{
	alligator_ht_foreach_arg(env, env_struct_free, env);
	alligator_ht_done(env);
	free(env);
}

void parse_add_label(context_arg *carg, json_t *root) {
	json_t *json_add_label = json_object_get(root, "add_label");
	if (!json_add_label || !json_is_object(json_add_label))
		return;

	const char *name;
	json_t *jkey;
	json_object_foreach(json_add_label, name, jkey)
	{
		char *key = (char*)json_string_value(jkey);

		if (!carg->labels)
		{
			carg->labels = alligator_ht_init(NULL);
		}

		labels_hash_insert_nocache(carg->labels, (char*)name, key);
	}
	if (carg->labels && carg->host[0])
		probe_labels_subst_target(carg->labels, carg->host);
}

void parse_metricstransform(context_arg *carg, json_t *root)
{
	if (!carg || !root)
		return;

	json_t *json_metricstransform = json_object_get(root, "metricstransform");
	json_t *parsed = NULL;
	if (json_metricstransform && (json_is_object(json_metricstransform) || json_is_array(json_metricstransform)))
		parsed = json_incref(json_metricstransform);
	else if (json_metricstransform && json_is_string(json_metricstransform))
	{
		const char *mtx_str = json_string_value(json_metricstransform);
		json_error_t error;
		json_t *mtx_obj = mtx_str ? json_loads(mtx_str, 0, &error) : NULL;
		if (mtx_obj && (json_is_object(mtx_obj) || json_is_array(mtx_obj)))
			parsed = mtx_obj;
		else
		{
			if (mtx_obj)
				json_decref(mtx_obj);
			carglog(carg, L_WARN, "context '%s': metricstransform string parse failed: %s\n",
				carg->key ? carg->key : "unknown",
				error.text[0] ? error.text : "unknown");
		}
	}
	else if (json_metricstransform)
	{
		carglog(carg, L_WARN, "context '%s': metricstransform exists but has unsupported type=%d\n",
			carg->key ? carg->key : "unknown",
			json_typeof(json_metricstransform));
	}

	if (!parsed)
		return;
	if (carg->metricstransform)
		json_decref(carg->metricstransform);
	carg->metricstransform = parsed;
}

void parse_metric_name_transform(context_arg *carg, json_t *root)
{
	if (!carg || !root)
		return;

	json_t *jp = json_object_get(root, "metric_name_transform_pattern");
	if (jp && json_is_string(jp))
	{
		const char *pattern = json_string_value(jp);
		if (carg->metric_name_transform_pattern)
			free(carg->metric_name_transform_pattern);
		carg->metric_name_transform_pattern = pattern ? strdup(pattern) : NULL;
		if (carg->metric_name_transform_compiled)
		{
			pcre2_local_code_free(carg->metric_name_transform_compiled);
			carg->metric_name_transform_compiled = NULL;
		}
	}

	json_t *jr = json_object_get(root, "metric_name_transform_replacement");
	if (jr && json_is_string(jr))
	{
		const char *replacement = json_string_value(jr);
		if (carg->metric_name_transform_replacement)
			free(carg->metric_name_transform_replacement);
		carg->metric_name_transform_replacement = replacement ? strdup(replacement) : NULL;
	}
}

int carg_linebuf_ensure(context_arg *carg)
{
	if (!carg)
		return -1;
	if (carg->ml_lb_ready)
		return 0;
	alligator_linebuf_init(&carg->ml_lb);
	carg->ml_lb_ready = 1;
	if (!carg->ml_enabled)
		return 0;
	char *err = NULL;
	if (alligator_linebuf_enable_ml(&carg->ml_lb, carg->ml_start_pattern,
					carg->ml_condition_pattern, carg->ml_mode, &err) != 0) {
		carglog(carg, L_ERROR, "multiline init failed: %s\n", err ? err : "unknown");
		free(err);
		return -1;
	}
	carglog(carg, L_INFO, "multiline assembler ready (mode=%s)\n",
		alligator_ml_mode_to_str(carg->ml_mode));
	return 0;
}

int carg_set_socket_addr(struct sockaddr_in **addr, char *address, uint16_t port)
{
	if (!addr)
		return 0;

	if (!*addr)
	{
		*addr = calloc(1, sizeof(**addr));
		if (!*addr)
			return 0;
	}

	const char *bind_address = address ? address : "0.0.0.0";
	uv_ip4_addr(bind_address, port, *addr);
	return 1;
}

context_arg* context_arg_json_fill(json_t *root, host_aggregator_info *hi, void *handler, char *parser_name, char *mesg, size_t mesg_len, void *data, void *expect_function, uint8_t headers_pass, uv_loop_t *loop, alligator_ht *env, uint64_t follow_redirects, char *stdin_s, size_t stdin_l)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	carg->ttl = -1;
	carg->fd = -1;
	carg->icmp_poll_dup_fd = -1;
	carglog(carg, L_DEBUG, "allocated context argument with hostname '%s'\n", carg->host);

	aconf_mesg_set(carg, mesg, mesg_len);

	carg->headers_pass = headers_pass;
	carg->url = strdup(hi->url);
	if (hi->user)
		strlcpy(carg->user, hi->user, 1024);
	if (hi->pass)
		strlcpy(carg->password, hi->pass, 1024);
	strlcpy(carg->host, hi->host, HOSTHEADER_SIZE); // new scheme
	strlcpy(carg->port, hi->port, 6);
	carg->numport = strtoull(hi->port, NULL, 10);
	if (carg->timeout < 1)
		carg->timeout = 5000;
	carg->proto = hi->proto;
	carg->transport = hi->transport;
	carg->is_http_query = 0;
	carg->follow_redirects = follow_redirects;
	carg->tls = hi->tls;
	carg->transport_string = hi->transport_string;
	carg->stdin_s = stdin_s;
	carg->stdin_l = stdin_l;
	carg->loop = loop;
	if (hi->query)
		carg->query_url = strdup(hi->query);
	else
		carg->query_url = strdup("");
	carg->parser_handler = handler;
	carg->parser_name = parser_name;
	carg->jmx_cfg = NULL;
	carg->jmx_cfg_bad = 0;
	if (parser_name && !strcmp(parser_name, "jmx")) {
		char jmx_err[160];
		jmx_err[0] = 0;
		carg->jmx_cfg = jmx_cfg_from_json(root, jmx_err, sizeof(jmx_err));
		if (!carg->jmx_cfg) {
			carg->jmx_cfg_bad = 1;
			carglog(carg, L_ERROR, "jmx config: %s\n", jmx_err[0] ? jmx_err : "invalid jmx configuration");
		}
	}
	//*(carg->buffer) = uv_buf_init(carg->mesg, carg->mesg_len);
	carg->buflen = 1;
	carg->expect_function = expect_function;
	carg->data = data;
	carg->data_allocated = 0;
	//carg->tt_timer = malloc(sizeof(uv_timer_t));
	carg->write = 2;
	carg->curr_ttl = -1;
	carg->buffer_request_size = 1553500;
	carg->buffer_response_size = 1553500;
	carg->full_body = string_init(carg->buffer_request_size);

	json_t *json_buffer_request_size = json_object_get(root, "buffer_request_size");
	if (json_buffer_request_size) {
		int64_t v = json_integer_value(json_buffer_request_size);
		if (v > 0) {
			carg->buffer_request_size = (uint64_t)v;
			if (carg->full_body)
				string_free(carg->full_body);
			carg->full_body = string_init(carg->buffer_request_size);
		}
	}

	json_t *json_buffer_response_size = json_object_get(root, "buffer_response_size");
	if (json_buffer_response_size) {
		int64_t v = json_integer_value(json_buffer_response_size);
		if (v > 0)
			carg->buffer_response_size = (uint64_t)v;
	}

	if (hi->proto == APROTO_HTTPS || hi->proto == APROTO_TLS)
		carg->tls = 1;
	else
		carg->tls = 0;

	json_t *json_key = json_object_get(root, "key");
	char *str_key = (char*)json_string_value(json_key);
	if (str_key)
		carg->key = strdup(str_key);

	json_t *json_name = json_object_get(root, "name");
	char *str_name = (char*)json_string_value(json_name);
	if (str_name)
		carg->name = strdup(str_name);

	json_t *json_mtail = json_object_get(root, "mtail");
	char *str_mtail = (char*)json_string_value(json_mtail);
	if (str_mtail && !carg->name)
		carg->name = strdup(str_mtail);

	json_t *json_otlp_traces = json_object_get(root, "otlp_traces");
	char *str_otlp_traces = (char*)json_string_value(json_otlp_traces);
	if (str_otlp_traces)
		carg->otlp_traces = strdup(str_otlp_traces);

	json_t *json_lang = json_object_get(root, "lang");
	char *str_lang = (char*)json_string_value(json_lang);
	if (str_lang)
		carg->lang = strdup(str_lang);

	json_t *json_cert = json_object_get(root, "tls_certificate");
	char *str_cert = (char*)json_string_value(json_cert);
	if (str_cert)
		carg->tls_cert_file = strdup(str_cert);

	json_t *json_tls_server_name = json_object_get(root, "tls_server_name");
	char *tls_server_name = (char*)json_string_value(json_tls_server_name);
	if (tls_server_name)
		carg->tls_server_name = strdup(tls_server_name);

	json_t *json_tls_key = json_object_get(root, "tls_key");
	char *str_tls_key = (char*)json_string_value(json_tls_key);
	if (str_tls_key)
		carg->tls_key_file = strdup(str_tls_key);

	json_t *json_ca = json_object_get(root, "tls_ca");
	char *str_ca = (char*)json_string_value(json_ca);
	/* Same emptiness test as action tls_ca: "" is unset, a path still loads. */
	if (str_ca && str_ca[0])
		carg->tls_ca_file = strdup(str_ca);

	json_t *json_tls_verify = json_object_get(root, "tls_verify");
	if (json_tls_verify)
	{
		carg->tls_verify_defined = 1;
		carg->tls_verify = config_json_is_on(json_tls_verify) ? 1 : 0;
	}

	json_t *json_tls_verify_client = json_object_get(root, "tls_verify_client");
	if (json_tls_verify_client)
		carg->tls_verify_client = (uint8_t)config_json_verify_client(json_tls_verify_client);

	revocation_policy_init(&carg->rev);
	revocation_policy_parse_json(&carg->rev, root, 1);

	json_t *json_timeout = json_object_get(root, "timeout");
	if (json_timeout) {
		int64_t v = 0;
		int t = json_typeof(json_timeout);
		if (t == JSON_STRING)
			v = get_ms_from_human_range(json_string_value(json_timeout), json_string_length(json_timeout));
		else if (t == JSON_REAL)
			v = (int64_t)json_real_value(json_timeout);
		else
			v = json_integer_value(json_timeout);
		carg->timeout = v;
	}

	json_t *json_ttl = json_object_get(root, "ttl");
	if (json_ttl) {
		if (json_typeof(json_ttl) == JSON_STRING)
			carg->ttl = get_sec_from_human_range(json_string_value(json_ttl), json_string_length(json_ttl));
		else
			carg->ttl = json_integer_value(json_ttl);
	}

	json_t *json_mtail_full_export = json_object_get(root, "mtail_full_export_interval");
	if (json_mtail_full_export) {
		int64_t v = 0;
		if (json_typeof(json_mtail_full_export) == JSON_STRING)
			v = get_sec_from_human_range(json_string_value(json_mtail_full_export), json_string_length(json_mtail_full_export));
		else if (json_typeof(json_mtail_full_export) == JSON_REAL)
			v = (int64_t)json_real_value(json_mtail_full_export);
		else
			v = json_integer_value(json_mtail_full_export);
		if (v > 0 && v <= 86400000)
			carg->amtail_full_export_ttl_interval_sec = (uint32_t)v;
	}

	json_t *json_read_metric_iv = json_object_get(root, "read_metric_interval");
	if (json_read_metric_iv) {
		int64_t v = 0;
		if (json_typeof(json_read_metric_iv) == JSON_STRING)
			v = get_sec_from_human_range(json_string_value(json_read_metric_iv), json_string_length(json_read_metric_iv));
		else if (json_typeof(json_read_metric_iv) == JSON_REAL)
			v = (int64_t)json_real_value(json_read_metric_iv);
		else
			v = json_integer_value(json_read_metric_iv);
		if (v > 0 && v <= 86400000)
			carg->read_metric_interval_sec = (uint32_t)v;
	}

	json_t *json_file_stat = json_object_get(root, "file_stat");
	carg->file_stat = json_boolean_value(json_file_stat);
	char *flstt = (char*)json_string_value(json_file_stat);
	if (flstt && !strcmp(flstt, "true"))
		carg->file_stat = 1;

	json_t *json_checksum = json_object_get(root, "checksum");
	if (json_checksum)
		carg->checksum = strdup((char*)json_string_value(json_checksum));

	/* Basename glob for file:// directory crawl (alias: match / glob). */
	json_t *json_file_match = json_object_get(root, "match");
	if (!json_file_match)
		json_file_match = json_object_get(root, "glob");
	if (json_file_match && json_typeof(json_file_match) == JSON_STRING) {
		const char *fm = json_string_value(json_file_match);
		if (fm && *fm)
			carg->file_match = strdup(fm);
	}

	json_t *json_script = json_object_get(root, "script");
	if (json_script) {
		char *script = (char*)json_string_value(json_script);
		if (script)
			carg->script = strdup(script);
	}

	json_t *json_calc_lines = json_object_get(root, "calc_lines");
	carg->calc_lines = json_boolean_value(json_calc_lines);
	char *clc = (char*)json_string_value(json_calc_lines);
	if (clc && !strcmp(clc, "true"))
		carg->calc_lines = 1;


	json_t *json_notify = json_object_get(root, "notify");
	char *ntf = (char*)json_string_value(json_notify);
	if (ntf) {
		if (!strcmp(ntf, "true"))
			carg->notify = 1;
		else if (!strcmp(ntf, "only"))
			carg->notify = 2;
	 }

	carg->pingloop = 1;
	json_t *json_pingloop = json_object_get(root, "pingloop");
	int64_t int_pingloop = json_integer_value(json_pingloop);
	if (json_pingloop)
		carg->pingloop = int_pingloop;
	{
		json_t *jloop = json_object_get(root, "loop");
		if (jloop) {
			if (json_is_string(jloop))
				carg->pingloop = strtoull(json_string_value(jloop), NULL, 10);
			else
				carg->pingloop = (uint64_t)json_integer_value(jloop);
		}
		json_t *jpct = json_object_get(root, "percent");
		if (jpct) {
			if (json_is_string(jpct))
				carg->pingpercent_success = strtod(json_string_value(jpct), NULL);
			else if (json_typeof(jpct) == JSON_REAL)
				carg->pingpercent_success = json_real_value(jpct);
			else
				carg->pingpercent_success = (double)json_integer_value(jpct);
		}
		json_t *jpayload = json_object_get(root, "payload");
		if (jpayload && json_is_string(jpayload)) {
			const char *s = json_string_value(jpayload);
			if (s && *s) {
				carg->probe_payload = strdup(s);
				carg->probe_payload_len = strlen(s);
				if (!carg->mesg_len) {
					char *p = strdup(s);
					carg->mesg = p;
					carg->mesg_len = carg->probe_payload_len;
					carg->request_buffer = uv_buf_init(p, carg->mesg_len);
					if (carg->buffer) {
						carg->buffer->base = p;
						carg->buffer->len = carg->mesg_len;
					}
					carg->write = 1;
				}
			}
		}
	}

	{
		json_t *jsize = json_object_get(root, "payload_size");
		if (!jsize)
			jsize = json_object_get(root, "size");
		if (jsize) {
			if (json_is_string(jsize))
				carg->icmp_payload_size = (uint32_t)strtoul(json_string_value(jsize), NULL, 10);
			else
				carg->icmp_payload_size = (uint32_t)json_integer_value(jsize);
		}
		json_t *jttl = json_object_get(root, "ttl");
		if (jttl)
			carg->icmp_ttl = (int)json_integer_value(jttl);
		json_t *jtos = json_object_get(root, "tos");
		if (jtos)
			carg->icmp_tos = (int)json_integer_value(jtos);
		json_t *jintv = json_object_get(root, "interval");
		if (jintv) {
			if (json_is_string(jintv))
				carg->icmp_interval_ms = (uint64_t)get_ms_from_human_range(json_string_value(jintv), json_string_length(jintv));
			else
				carg->icmp_interval_ms = (uint64_t)json_integer_value(jintv);
			if (carg->icmp_interval_ms)
				carg->icmp_continuous = 1;
		}
		if (config_json_is_on(json_object_get(root, "negative_test")))
			carg->negative_test = 1;
	}

	json_t *json_state = json_object_get(root, "state");
	char *state = (char*)json_string_value(json_state);
	if (state)
	{
		if (!strcmp(state, "begin"))
			carg->state = FILESTAT_STATE_BEGIN;
		else if (!strcmp(state, "save"))
			carg->state = FILESTAT_STATE_SAVE;
		else if (!strcmp(state, "stream")) {
			carg->state = FILESTAT_STATE_STREAM;
        }
		if (!strcmp(state, "forget"))
			carg->state = FILESTAT_STATE_FORGET;
	}

	json_t *json_log_level = json_object_get(root, "log_level");
	if (json_log_level && json_typeof(json_log_level) == JSON_STRING) {
		int parsed;
		if (log_level_parse(json_string_value(json_log_level), json_string_length(json_log_level), &parsed))
			carg_set_log_level(carg, parsed);
		else
			glog(L_ERROR, "context: unknown log_level '%s', keeping inherit\n",
				json_string_value(json_log_level));
	} else if (json_log_level) {
		carg_set_log_level(carg, (int)json_integer_value(json_log_level));
	}

	/* Vector-compatible multiline on aggregate (shared by mtail/grok/vrl). */
	{
		json_t *jstart = json_object_get(root, "start_pattern");
		json_t *jcond = json_object_get(root, "condition_pattern");
		json_t *jmode = json_object_get(root, "multiline_mode");
		json_t *jml = json_object_get(root, "multiline");
		const char *start = NULL;
		const char *cond = NULL;
		const char *mode_s = NULL;
		alligator_ml_mode mode = ALLIGATOR_ML_CONTINUE_THROUGH;

		if (json_is_object(jml)) {
			json_t *js = json_object_get(jml, "start_pattern");
			json_t *jc = json_object_get(jml, "condition_pattern");
			json_t *jm = json_object_get(jml, "mode");
			json_t *jp = json_object_get(jml, "pattern");
			if (json_is_string(js))
				start = json_string_value(js);
			if (json_is_string(jc))
				cond = json_string_value(jc);
			if (json_is_string(jm))
				mode_s = json_string_value(jm);
			/* Legacy single-pattern form: pattern + mode → start=condition=pattern. */
			if ((!start || !cond) && json_is_string(jp)) {
				const char *pat = json_string_value(jp);
				if (!mode_s)
					mode_s = "halt_before";
				start = pat;
				cond = pat;
			}
		}
		if (json_is_string(jstart))
			start = json_string_value(jstart);
		if (json_is_string(jcond))
			cond = json_string_value(jcond);
		if (json_is_string(jmode))
			mode_s = json_string_value(jmode);

		if (start && *start && cond && *cond) {
			if (mode_s && alligator_ml_mode_from_str(mode_s, &mode) != 0) {
				carglog(carg, L_ERROR,
					"multiline: unknown multiline_mode '%s' "
					"(continue_through|continue_past|halt_before|halt_with)\n",
					mode_s);
			} else {
				if (!mode_s)
					mode = ALLIGATOR_ML_CONTINUE_THROUGH;
				carg->ml_start_pattern = strdup(start);
				carg->ml_condition_pattern = strdup(cond);
				carg->ml_mode = mode;
				carg->ml_enabled = 1;
				carglog(carg, L_INFO,
					"multiline enabled: start='%s' condition='%s' mode=%s\n",
					start, cond, alligator_ml_mode_to_str(mode));
			}
		}
	}

	json_t *json_log_channel = json_object_get(root, "log_channel");
	if (json_log_channel && json_typeof(json_log_channel) == JSON_STRING)
		carg->log_ch = log_channel_get(json_string_value(json_log_channel));

	carg_bind_log_channel_raw(carg, json_object_get(root, "log_channel_raw"));
	carg_bind_log_channel_out(carg, json_object_get(root, "log_channel_out"));

	parse_add_label(carg, root);
	parse_metricstransform(carg, root);
	parse_metric_name_transform(carg, root);
	parse_metric_filter(carg, root);

	json_t *json_stdin = json_object_get(root, "stdin");
	if (json_stdin)
	{
		carg->stdin_s = strdup(json_string_value(json_stdin));
		carg->stdin_l = json_string_length(json_stdin);
	}

	// duplicate env
	carg->env = env_struct_duplicate(env);

	json_t *json_cluster = json_object_get(root, "cluster");
	if (json_cluster)
	{
		carg->cluster = strdup(json_string_value(json_cluster));
		carg->cluster_size = json_string_length(json_cluster);
	}

	json_t *json_instance = json_object_get(root, "instance");
	if (json_instance)
	{
		carg->instance = strdup(json_string_value(json_instance));
	}

	json_t *json_pquery = json_object_get(root, "pquery");
	if (json_pquery)
	{
		carg->pquery_size = json_array_size(json_pquery);
		if (carg->pquery_size) {
			carg->pquery = calloc(1, sizeof(char*) * carg->pquery_size);
			for (uint8_t i = 0; i < carg->pquery_size; ++i) {
				json_t *pquery_obj = json_array_get(json_pquery, i);
				carg->pquery[i] = strdup(json_string_value(pquery_obj));
			}
		}
	}

	json_t *json_threaded_loop_name = json_object_get(root, "threaded_loop_name");
	if (json_threaded_loop_name)
	{
		carg->threaded_loop_name = strdup(json_string_value(json_threaded_loop_name));
	}

	json_t *json_namespace = json_object_get(root, "namespace");
	if (json_namespace)
	{
		carg->namespace = strdup(json_string_value(json_namespace));
        carg->namespace_allocated = 1;
        insert_namespace(carg->namespace, 0, UINT64_MAX);
	}

	json_t *json_period = json_object_get(root, "period");
	if (json_period)
	{
		carg->period = get_ms_from_human_range(json_string_value(json_period), json_string_length(json_period));
	}

	json_t *json_bind_address = json_object_get(root, "bind_address"); // format: 0.0.0.0:1234, [::]:1234, :1234, 0.0.0.0
	if (json_bind_address)
	{
		char *bind_address = (char*)json_string_value(json_bind_address);
		if (bind_address) {
			carglog(carg, L_DEBUG, "bind address %s\n", bind_address);
			char *colon = strchr(bind_address, ':');
			if (colon)
			{
				carg->bind_port = strtoull(colon + 1, NULL, 10);
				if (colon - bind_address > 0)
				{
					carg->bind_address = strndup(bind_address, (size_t)(colon - bind_address));
				}
			}
			else
			{
				carg->bind_address = strdup(bind_address);
				carg->bind_port = 0;
			}
		} else {
			carg->bind_port = json_integer_value(json_bind_address);
		}
	}

	json_t *json_proxy = json_object_get(root, "proxy");
	if (json_proxy && json_typeof(json_proxy) == JSON_STRING) {
		const char *purl = json_string_value(json_proxy);
		if (purl && !strncmp(purl, "https://", 8)) {
			carglog(carg, L_ERROR, "proxy: TLS to proxy (https://) is not supported for '%s'\n",
				carg->key ? carg->key : carg->host);
		} else if (purl && *purl) {
			carg->proxy = proxy_parse_url(purl);
			if (!carg->proxy)
				carglog(carg, L_ERROR, "proxy: cannot parse '%s'\n", purl);
			else if (!proxy_ok_for_transport(carg->proxy, carg->transport)) {
				carglog(carg, L_ERROR, "proxy: HTTP proxy is not supported for UDP (use socks5://) key %s\n",
					carg->key ? carg->key : "?");
				proxy_settings_free(carg->proxy);
				carg->proxy = NULL;
			} else {
				http_request_apply_proxy(carg);
			}
		}
	}

	json_t *json_nocollect = json_object_get(root, "no_collect");
	if (json_nocollect)
	{
        if (json_typeof(json_nocollect) == JSON_TRUE)
		    carg->no_collect = 1;
        else if (json_typeof(json_nocollect) == JSON_STRING) {
            const char *str_nocollect = json_string_value(json_nocollect);
            if (!strcmp(str_nocollect, "true"))
		        carg->no_collect = 1;
        }
	}

	json_t *json_resolve = json_object_get(root, "resolve");
	if (json_resolve)
	{
		char *buf = calloc(1, 1024);
		json_t *json_rrtype = json_object_get(root, "type");
		char *rrtype;
		const char *rrtype_src = "any";
		if (json_rrtype && json_string_value(json_rrtype))
			rrtype_src = json_string_value(json_rrtype);
		rrtype = strdup(rrtype_src);
		if (!rrtype) {
			free(buf);
			carg_free(carg);
			return NULL;
		}

		carg->resolver = 1;
		//resolver_carg_set_transport(carg);

		carg->key = malloc(255);
		carg->data = strdup(json_string_value(json_resolve));
		carg->data_allocated = carg->data ? 1 : 0;
		snprintf(carg->key, 254, "%s://%s/%s:%s:%s", carg->transport_string, carg->host, (char*)carg->data, "IN", rrtype);

		uint16_t transaction_id;
		uint64_t buflen = dns_init_strtype(carg->data, buf, rrtype, &transaction_id);
		carg->rrtype = rrtype;
		carg->rrtype_allocated = (rrtype && rrtype != rrtype_src) ? 1 : 0;
		carg->rrclass = 1;
		if (buflen <= 0) {
			free(buf);
		} else {
			carg->packets_id = transaction_id;
			aconf_mesg_set(carg, buf, buflen);
		}
	}

	carg->q_request_time = init_percentile_buffer(percentile_init_3n(99, 95, 90), 3);
	carg->q_read_time = init_percentile_buffer(percentile_init_3n(99, 95, 90), 3);
	carg->q_connect_time = init_percentile_buffer(percentile_init_3n(99, 95, 90), 3);

	return carg;
}

void carglog(context_arg *carg, int priority, const char *format, ...)
{
	int level = carg_effective_log_level(carg);
	log_channel *ch = log_channel_for_context(carg);
	if (level < priority)
		return;
	va_list args;
	va_start(args, format);
	wrlog(ch, carg, level, priority, format, args);
	va_end(args);
}

void carg_bind_log_channel_raw(context_arg *carg, json_t *node)
{
	log_channel **list = NULL;
	size_t n;

	if (!carg)
		return;
	free(carg->log_ch_raw);
	carg->log_ch_raw = NULL;
	carg->log_ch_raw_n = 0;
	if (!node)
		return;
	n = log_channel_list_resolve(node, &list, "log_channel_raw");
	carg->log_ch_raw = list;
	carg->log_ch_raw_n = n;
}

void carg_bind_log_channel_out(context_arg *carg, json_t *node)
{
	log_channel **list = NULL;
	size_t n;

	if (!carg)
		return;
	free(carg->log_ch_out);
	carg->log_ch_out = NULL;
	carg->log_ch_out_n = 0;
	if (!node)
		return;
	n = log_channel_list_resolve(node, &list, "log_channel_out");
	carg->log_ch_out = list;
	carg->log_ch_out_n = n;
}

void carg_accept_dup_log_channels(context_arg *client, context_arg *listener)
{
	if (!client || !listener)
		return;
	client->log_ch_raw = log_channel_list_dup(listener->log_ch_raw, listener->log_ch_raw_n);
	client->log_ch_raw_n = listener->log_ch_raw_n;
	if (!client->log_ch_raw)
		client->log_ch_raw_n = 0;
	client->log_ch_raw_tail = NULL;
	client->log_ch_out = log_channel_list_dup(listener->log_ch_out, listener->log_ch_out_n);
	client->log_ch_out_n = listener->log_ch_out_n;
	if (!client->log_ch_out)
		client->log_ch_out_n = 0;
}

void carg_accept_free_log_channels(context_arg *carg)
{
	if (!carg)
		return;
	if (carg->log_ch_raw_tail) {
		string_free(carg->log_ch_raw_tail);
		carg->log_ch_raw_tail = NULL;
	}
	free(carg->log_ch_raw);
	carg->log_ch_raw = NULL;
	carg->log_ch_raw_n = 0;
	free(carg->log_ch_out);
	carg->log_ch_out = NULL;
	carg->log_ch_out_n = 0;
}

void carglog_raw(context_arg *carg, const char *data, size_t len)
{
	size_t tail_len;
	size_t total;
	const char *buf;
	char *heap = NULL;
	size_t start;
	size_t i;
	size_t j;
	size_t line_len;

	if (!carg || !carg->log_ch_raw_n || !carg->log_ch_raw || !data || !len)
		return;
	if (!context_allows_raw_log(carg))
		return;

	tail_len = carg->log_ch_raw_tail ? carg->log_ch_raw_tail->l : 0;
	total = tail_len + len;

	if (tail_len) {
		heap = malloc(total ? total : 1);
		if (!heap)
			return;
		memcpy(heap, carg->log_ch_raw_tail->s, tail_len);
		memcpy(heap + tail_len, data, len);
		buf = heap;
		string_free(carg->log_ch_raw_tail);
		carg->log_ch_raw_tail = NULL;
	} else {
		buf = data;
	}

	start = 0;
	for (i = 0; i < total; ++i) {
		if (buf[i] != '\n')
			continue;

		line_len = i - start;
		if (line_len && buf[start + line_len - 1] == '\r')
			--line_len;
		if (line_len) {
			for (j = 0; j < carg->log_ch_raw_n; ++j)
				log_channel_write_raw_kind(carg->log_ch_raw[j], carg, buf + start, line_len, "raw");
		}
		start = i + 1;
	}

	if (start < total)
		carg->log_ch_raw_tail = string_init_alloc((char *)(buf + start), total - start);

	free(heap);
}

void carg_emit_log(context_arg *carg, const char *data, size_t len)
{
	size_t i;

	if (!carg || !carg->log_ch_out_n || !carg->log_ch_out || !data || !len)
		return;
	for (i = 0; i < carg->log_ch_out_n; ++i)
		log_channel_write_raw_kind(carg->log_ch_out[i], carg, data, len, "out");
}

void carg_emit_log_document(context_arg *carg, json_t *doc)
{
	size_t i;

	if (!carg || !carg->log_ch_out_n || !carg->log_ch_out || !doc)
		return;
	for (i = 0; i < carg->log_ch_out_n; ++i)
		log_channel_write_document_kind(carg->log_ch_out[i], carg, doc, "out");
}

void carg_or_glog(context_arg *carg, int priority, const char *format, ...)
{
	va_list args;

	va_start(args, format);
	if (!carg) {
		wrlog(NULL, NULL, ac->log_level, priority, format, args);
		va_end(args);
		return;
	}

	int level = carg_effective_log_level(carg);
	log_channel *ch = log_channel_for_context(carg);
	if (level < priority) {
		va_end(args);
		return;
	}
	wrlog(ch, carg, level, priority, format, args);
	va_end(args);
}
