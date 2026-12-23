#include "context_arg.h"
#include "events/uv_alloc.h"
#include "events/debug.h"
#include "events/fragmentation.h"
#include "main.h"
#include "parsers/http_proto.h"
#include "dstructures/uv_cache.h"
#include "events/metrics.h"
#include "cluster/later.h"
#include "resolver/resolver.h"
#include "x509/type.h"
#include "common/selector.h"
#include "parsers/multiparser.h"
#include "parsers/jmx.h"
#include "common/units.h"
#include "common/logs.h"
#include "events/tls.h"
#include "events/proxy.h"
#include "common/rtime.h"
#include "common/revocation.h"
#include "common/stop.h"
#include "probe/probe.h"
#include "probe/grpc.h"
#include "common/http2_grpc.h"
#include "common/url.h"
#include <errno.h>
#include <limits.h>
#include <sys/stat.h>
extern aconf* ac;

#define carglog_elapsed_ms(carg, when) getrtime_elapsed_ms((carg)->connect_time, (when))
#define carglog_elapsed_sec(carg, when) getrtime_sec_float((when), (carg)->connect_time)

void tcp_connected(uv_connect_t* req, int status);
void tcp_client_close(uv_handle_t *handle);
void tcp_client_shutdown(uv_shutdown_t *req, int status);
void tcp_timeout_timer(uv_timer_t *timer);
void tls_client_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
void tls_client_alloc(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf);
void tcp_client_written(uv_write_t *req, int status);
void tls_client_written(uv_write_t *req, int status);
void tcp_client_fail_session(context_arg *carg);
int do_client_tls_handshake(context_arg *carg);
static void tcp_client_begin_shutdown(context_arg *carg, uv_stream_t *stream);

static int probe_emit_tcp_success(context_arg *carg)
{
	if (!carg)
		return 0;
	if (probe_grpc_is(carg))
		return 0;
	if (carg->parser_handler != blackbox_null)
		return 0;
	if (carg->proto == APROTO_HTTP || carg->proto == APROTO_HTTPS)
		return 0;
	if (probe_qr_active(carg))
		return 0;
	return 1;
}

static void probe_qr_write(context_arg *carg, const char *data, size_t len)
{
	if (!carg || !data || !len)
		return;
	if (carg->tls && carg->tls_handshake_done) {
		tls_write(carg, carg->connect.handle ? carg->connect.handle : (uv_stream_t *)&carg->client,
			(char *)data, (uint64_t)len, tls_client_written);
		return;
	}
	uv_buf_t buf = uv_buf_init((char *)data, len);
	memset(&carg->write_req, 0, sizeof(carg->write_req));
	carg->write_req.data = carg;
	carg->write_time = setrtime();
	(void)uv_write(&carg->write_req, (uv_stream_t *)&carg->client, &buf, 1, tcp_client_written);
	carg->write_bytes_counter += len;
	(carg->write_counter)++;
}

static void probe_qr_starttls(context_arg *carg)
{
	const char *sni;

	if (!carg)
		return;
	carg->tls = 1;
	if (carg->ssl)
		return;
	sni = carg->tls_server_name ? carg->tls_server_name : carg->host;
	if (!tls_context_init(carg, SSLMODE_CLIENT, carg->tls_verify, carg->tls_ca_file, carg->tls_cert_file, carg->tls_key_file, sni, carg->rev.crl_file)) {
		probe_metric_success(carg, 0);
		tcp_client_fail_session(carg);
		return;
	}
	uv_read_stop((uv_stream_t *)&carg->client);
	carg->tls_read_time = setrtime();
	uv_read_start((uv_stream_t *)&carg->client, tls_client_alloc, tls_client_read);
	do_client_tls_handshake(carg);
}

static int probe_qr_maybe_done(context_arg *carg)
{
	if (!carg || !carg->probe_qr_done)
		return 0;
	tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
	return 1;
}

/* Notify oneshot/parser when the TCP session ends with no HTTP body
 * (connect refused, idle timeout, etc.). Without this, handlers like
 * vrl_http never run and VRL waits the full await deadline.
 *
 * Permanent scrapes must not take this path: many parsers (e.g.
 * aerospike_status) mutate the body in place and assume a real info
 * packet. Feeding them a string literal "" writes into .rodata.
 * Only oneshots (context_ttl) need the empty completion. */
static void tcp_client_notify_handler_empty(context_arg *carg)
{
	char empty[1];

	if (!carg || carg->parsed || !carg->parser_handler)
		return;
	if (!carg->context_ttl)
		return;
	carg->parsed = 1;
	carg->last_http_code = 0;
	empty[0] = 0;
	{
		void (*handler)(char *, size_t, context_arg *) = carg->parser_handler;
		handler(empty, 0, carg);
	}
}

void tcp_client_fail_session(context_arg *carg)
{
	if (!carg)
		return;
	tcp_client_notify_handler_empty(carg);
	tcp_client_close((uv_handle_t *)&carg->client);
}

static int tcp_client_is_jmx(const context_arg *carg)
{
	return carg && carg->parser_name && !strcmp(carg->parser_name, "jmx");
}

typedef struct jmx_write_req {
	uv_write_t req;
	uv_buf_t buf;
	context_arg *carg;
} jmx_write_req;

static void tcp_client_jmx_written(uv_write_t *req, int status)
{
	jmx_write_req *wr = req ? req->data : NULL;
	context_arg *carg;

	if (!wr)
		return;
	carg = wr->carg;
	if (status && carg)
		carglog(carg, L_ERROR, "tcp client: jmx write failed key=%s host=%s port=%s error=%s\n",
			carg->key, carg->host, carg->port, uv_strerror(status));
	free(wr->buf.base);
	free(wr);
}

static int jmx_queue_write(context_arg *carg, uv_stream_t *stream, char *copy, size_t len)
{
	jmx_write_req *wr;

	if (!carg || !stream || !copy || !len || len > UINT_MAX) {
		free(copy);
		return 0;
	}
	wr = calloc(1, sizeof(*wr));
	if (!wr) {
		free(copy);
		return 0;
	}
	wr->carg = carg;
	wr->buf = uv_buf_init(copy, (unsigned int)len);
	wr->req.data = wr;
	carg->write_time = setrtime();
	if (uv_write(&wr->req, stream, &wr->buf, 1, tcp_client_jmx_written)) {
		free(copy);
		free(wr);
		return 0;
	}
	carg->write_bytes_counter += len;
	(carg->write_counter)++;
	return 1;
}

static int jmx_tls_write(context_arg *carg, const void *data, size_t len)
{
	uv_stream_t *stream;
	size_t total = 0;
	size_t pending;
	size_t tls_bytes = 0;
	char *cipher;

	if (!carg || !carg->ssl || !data || !len)
		return 0;
	stream = carg->connect.handle ? carg->connect.handle : (uv_stream_t *)&carg->client;
	while (total < len) {
		size_t written = 0;
		int rc = SSL_write_ex(carg->ssl, (const char *)data + total, len - total, &written);
		if (rc == 1) {
			total += written;
			continue;
		}
		tls_io_check_shutdown_need(carg, SSL_get_error(carg->ssl, rc), (int)written);
		break;
	}
	if (total != len)
		return 0;
	pending = (size_t)BIO_ctrl_pending(carg->wbio);
	if (!pending)
		return 0;
	cipher = calloc(1, pending);
	if (!cipher)
		return 0;
	if (BIO_read_ex(carg->wbio, cipher, pending, &tls_bytes) != 1 || !tls_bytes) {
		free(cipher);
		return 0;
	}
	return jmx_queue_write(carg, stream, cipher, tls_bytes);
}

int tcp_client_write(context_arg *carg, const void *data, size_t len)
{
	char *copy;

	if (!carg || !data || !len)
		return 0;
	if (carg->tls && carg->tls_handshake_done)
		return jmx_tls_write(carg, data, len);
	copy = malloc(len);
	if (!copy)
		return 0;
	memcpy(copy, data, len);
	return jmx_queue_write(carg, (uv_stream_t *)&carg->client, copy, len);
}

static const char *jmx_close_reason(const context_arg *carg)
{
	if (carg && carg->tls && !carg->tls_handshake_done)
		return "jmx TLS handshake failed";
	return "jmx connection closed";
}

static void tcp_client_after_handler(context_arg *carg, uv_stream_t *stream)
{
	if (tcp_client_is_jmx(carg) && jmx_client_hold(carg)) {
		carg->parsed = 0;
		if (carg->tt_timer && carg->timeout) {
			uv_timer_stop(carg->tt_timer);
			uv_timer_start(carg->tt_timer, tcp_timeout_timer, carg->timeout, 0);
		}
		return;
	}
	tcp_client_begin_shutdown(carg, stream);
}
void tcp_client_repeat_period(uv_timer_t *timer);
void unix_client_repeat_period(uv_timer_t *timer);

static void tcp_client_timing_reset(context_arg *carg)
{
	carg->connect_time_finish = (r_time){0, 0};
	carg->write_time = (r_time){0, 0};
	carg->write_time_finish = (r_time){0, 0};
	carg->read_time = (r_time){0, 0};
	carg->read_time_finish = (r_time){0, 0};
	carg->exec_time = (r_time){0, 0};
	carg->exec_time_finish = (r_time){0, 0};
	carg->tls_connect_time_finish = (r_time){0, 0};
	carg->tls_write_time = (r_time){0, 0};
	carg->tls_write_time_finish = (r_time){0, 0};
	carg->tls_read_time = (r_time){0, 0};
	carg->tls_read_time_finish = (r_time){0, 0};
	carg->shutdown_time = (r_time){0, 0};
	carg->shutdown_time_finish = (r_time){0, 0};
	carg->close_time = (r_time){0, 0};
	carg->close_time_finish = (r_time){0, 0};
}

static void tcp_client_begin_shutdown(context_arg *carg, uv_stream_t *stream)
{
	uv_shutdown_t *req = (uv_shutdown_t *)malloc(sizeof(uv_shutdown_t));
	if (!req)
	{
		tcp_client_close((uv_handle_t *)stream);
		return;
	}
	req->data = carg;
	carg->shutdown_time = setrtime();
	if (uv_shutdown(req, stream, tcp_client_shutdown))
	{
		free(req);
		tcp_client_close((uv_handle_t *)stream);
	}
}

void tcp_client_closed(uv_handle_t *handle)
{
	context_arg* carg = handle->data;
	carg->close_time_finish = setrtime();
	carglog(carg, L_DEBUG, "tcp client: closed key=%s host=%s port=%s tls=%d ttl=%"d64" elapsed_ms=%"PRIu64" elapsed_s=%lf\n", carg->key, carg->host, carg->port, carg->tls, carg->context_ttl, carglog_elapsed_ms(carg, carg->close_time_finish), carglog_elapsed_sec(carg, carg->close_time_finish));
	(carg->close_counter)++;


	aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);

	if (carg->tls)
	{
		tls_client_cleanup(carg, 1);
	}
	carg->lock = 0;
	string_null(carg->full_body);

	if (tcp_client_is_jmx(carg))
		jmx_client_closed(carg);

	if (carg->write_buffer.base)
	{
		free(carg->write_buffer.base);
		carg->write_buffer.base = 0;
	}

	if (carg->context_ttl)
	{
		r_time time = setrtime();
		if (time.sec >= carg->context_ttl)
		{
			carg->remove_from_hash = 1;
			/* aggregators_free snapshots carg pointers; do not free here. */
			if (!aggregator_defer_close_del())
				smart_aggregator_del(carg);
		}
	}
	else {
		/* One-shot period timers stop after firing; set_repeat alone does not
		 * restart them. Schedule the next connect explicitly after close. */
		if (carg->period && carg->period_timer) {
			uv_timer_stop(carg->period_timer);
			if (carg->transport == APROTO_UNIX)
				uv_timer_start(carg->period_timer, unix_client_repeat_period, carg->period, 0);
			else
				uv_timer_start(carg->period_timer, tcp_client_repeat_period, carg->period, 0);
		}
	}
}


void tcp_client_close(uv_handle_t *handle)
{
	context_arg* carg = handle->data;
	carg->close_time = setrtime();
	carglog(carg, L_DEBUG, "tcp client: closing key=%s host=%s port=%s tls=%d\n", carg->key, carg->host, carg->port, carg->tls);

	/* Stop+close+recycle now. Only nulling timer->data left the timer armed so
	 * tcp_timeout_timer could alligator_timer_cache_push (uv_close) while
	 * carg_uv_detach_timers still held carg->tt_timer and uv_close'd again. */
	if (carg->tt_timer) {
		uv_timer_t *timer = carg->tt_timer;
		carg->tt_timer = NULL;
		alligator_timer_cache_push(timer);
	}

	if (!uv_is_closing((uv_handle_t*)&carg->client))
	{
		carg->close_time = setrtime();
		if (carg->tls && carg->ssl)
		{
			int ret = SSL_get_shutdown(carg->ssl);
			if (!ret)
			{
			    do_tls_shutdown(carg, carg->ssl);
			}
			uv_close((uv_handle_t*)&carg->client, tcp_client_closed);
		}
		else
		{
			uv_close((uv_handle_t*)&carg->client, tcp_client_closed);
		}
	}
}

void tcp_client_shutdown(uv_shutdown_t* req, int status)
{
	context_arg* carg = req->data;
	carg->shutdown_time_finish = setrtime();
	carglog(carg, L_DEBUG, "tcp client: shut down key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
	(carg->shutdown_counter)++;

	tcp_client_close((uv_handle_t *)&carg->client);
	free(req);
}

void tcp_client_read_data(uv_stream_t* stream, ssize_t nread, char *base)
{
	context_arg* carg = (context_arg*)stream->data;

	carg->read_time_finish = setrtime();
	carglog(carg, L_DEBUG, "tcp client: read key=%s host=%s port=%s tls=%d nread=%zd\n", carg->key, carg->host, carg->port, carg->tls, nread);
	
	(carg->read_counter)++;

	if (nread > 0)
	{
		if (probe_qr_active(carg)) {
			int rc = probe_qr_on_read(carg, base, (size_t)nread, probe_qr_write, probe_qr_starttls);
			if (rc > 0)
				tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			else if (rc < 0) {
				carg->probe_regex_fail = 1;
				probe_metric_success(carg, 0);
				tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			}
			return;
		}
		uint64_t chunksize = 0;
		int64_t chunk_ret = -2;
		if (base)
			base[nread] = 0;
		carglog(carg, L_TRACE, "tcp client: read_chunk key=%s nread=%zd\n", carg->key, nread);
		carg->read_bytes_counter += nread;
		if (base)
		{
			if (!carg->full_body->l)
			{
				/* Prior-knowledge HTTP/2 — skip HTTP/1.x probe (avoids noisy TRACE). */
				int skip_http1 = carg->parser_name
					&& (!strcmp(carg->parser_name, "otlp_grpc_response_catch")
						|| !strcmp(carg->parser_name, "grpc_health_probe")
						|| !strcmp(carg->parser_name, "ldap")
						|| !strcmp(carg->parser_name, "jmx"));
				http_reply_data* hr_data = skip_http1 ? NULL : http_reply_parser(base, nread);
				if (hr_data)
				{
					http_hrdata_metrics(carg, hr_data);
					carg->last_http_code = hr_data->http_code;
					http_follow_redirect(carg, hr_data);
					string_string_cat(carg->full_body, hr_data->clear_http);

					carg->is_http_query = 1;
					carg->chunked_expect = hr_data->chunked_expect;
					carg->headers_size = hr_data->headers_size;
					carg->body = carg->chunked_ptr = carg->full_body->s + hr_data->body_offset; //
					size_t body_size = carg->full_body->l - hr_data->body_offset; //
					carg->expect_body_length = hr_data->content_length;

					if (carg->chunked_expect)
					{
						memset(&carg->chunked_dec, 0, sizeof(carg->chunked_dec));
						chunk_ret = chunk_calc(carg, carg->body, body_size, 0, &chunksize);
						carg->body[chunksize + 1] = 0;
						string_break(carg->full_body, 0, carg->full_body->l - (body_size - chunksize));
					}

					if (carg->http_stream_body && carg->http_stream_body_cb && carg->full_body->l > hr_data->body_offset)
					{
						size_t stream_len = carg->full_body->l - hr_data->body_offset;
						carg->http_stream_body_cb(carg, carg->full_body->s + hr_data->body_offset, stream_len);
						carg->http_stream_offset = carg->full_body->l;
						http_reply_data_free(hr_data);
						return;
					}

					http_reply_data_free(hr_data);
				}
				else
				{
					string_cat(carg->full_body, base, nread);
				}
			}
			else if (carg->chunked_expect) // maybe chunked_expect?
			{
				chunk_ret = chunk_calc(carg, base, nread, 1, &chunksize);
			}
			else
			{
				string_cat(carg->full_body, base, nread);
			}

			if (carg->http_stream_body && carg->http_stream_body_cb && carg->full_body->l > carg->http_stream_offset)
			{
				size_t feed_len = carg->full_body->l - carg->http_stream_offset;
				carg->http_stream_body_cb(carg, carg->full_body->s + carg->http_stream_offset, feed_len);
				carg->http_stream_offset = carg->full_body->l;
			}

			if (carg->http_stream_body)
				return;

			int8_t rc = tcp_check_full(carg, carg->full_body->s, carg->full_body->l, chunk_ret);
			if (rc)
			{
				alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
				tcp_client_after_handler(carg, (uv_stream_t *)&carg->client);
			}
		}
	}

	else if (nread == 0)
		return;

	else if(nread == UV_EOF)
	{
		if (carg->http_stream_body)
		{
			if (carg->http_stream_close_cb)
				carg->http_stream_close_cb(carg);
			tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			return;
		}

		if (tcp_client_is_jmx(carg) && carg->data_lock) {
			jmx_client_abort(carg, jmx_close_reason(carg));
			tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			return;
		}

		if (carg->full_body && carg->full_body->l && !carg->parsed)
			alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
		else if (probe_grpc_is(carg) && !carg->parsed)
			probe_grpc_fail_unavailable(carg);

		tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
	}
	else if (nread == UV_ECONNRESET || nread == UV_ECONNABORTED)
	{
		if (probe_grpc_is(carg) && !carg->parsed)
			probe_grpc_fail_unavailable(carg);
		tcp_client_close((uv_handle_t *)&carg->client);
	}
	else if (nread == UV_ENOBUFS)
	{
		if (probe_grpc_is(carg) && !carg->parsed)
			probe_grpc_fail_unavailable(carg);
		tcp_client_close((uv_handle_t *)&carg->client);
	}
}

void tcp_client_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
	tcp_client_read_data(stream, nread, buf ? buf->base : NULL);
}

void tcp_client_written(uv_write_t *req, int status)
{
	context_arg *carg = req->data;
	carg->write_time_finish = setrtime();
	if (status)
		carglog(carg, L_ERROR, "tcp client: plain write failed key=%s host=%s port=%s error=%s\n", carg->key, carg->host, carg->port, uv_strerror(status));
}

void tls_client_written(uv_write_t* req, int status) {
	context_arg *carg = req->data;
	r_time now = setrtime();
	if (req == &carg->write_tls)
	{
		carg->tls_write_time_finish = now;
		(carg->tls_write_counter)++;
		carg->tls_write_bytes_counter += carg->write_buffer.len;
	}
	if (status) {
		carglog(carg, L_ERROR, "tcp client: write failed key=%s host=%s port=%s tls=%d status=%d error=%s\n", carg->key, carg->host, carg->port, carg->tls, status, uv_strerror(status));
	} else {
		carglog(carg, L_DEBUG, "tcp client: wrote key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
	}
	free(carg->write_buffer.base);
	carg->write_buffer.len = 0;
	carg->write_buffer.base = 0;
}

int do_client_tls_handshake(context_arg *carg) {
	int handshake_done_now = 0;
	if (!carg || !carg->ssl) {
		carglog(carg, L_ERROR, "skip tls handshake: ssl context is not initialized\n");
		return -1;
	}
	if (!carg->tls_handshake_done) {
		int hs_ret = SSL_do_handshake(carg->ssl);
			if (hs_ret == 1) {
			carglog(carg, L_DEBUG, "tcp client: TLS handshake complete key=%s host=%s port=%s\n", carg->key, carg->host, carg->port);
			carg->tls_handshake_done = 1;
			if (carg->tls_alpn_h2) {
				const unsigned char *alpn = NULL;
				unsigned int alpn_len = 0;
				SSL_get0_alpn_selected(carg->ssl, &alpn, &alpn_len);
				if (alpn_len == 2 && alpn && alpn[0] == 'h' && alpn[1] == '2')
					carglog(carg, L_DEBUG, "tcp client: ALPN negotiated h2 key=%s\n", carg->key);
				else
					carglog(carg, L_WARN, "tcp client: ALPN h2 not negotiated (selected=%.*s) key=%s; gRPC/HTTP2 export may fail\n",
						alpn_len && alpn ? (int)alpn_len : 0, alpn_len && alpn ? (const char *)alpn : "", carg->key);
			}
			if (!carg->tls_connect_time_finish.sec && !carg->tls_connect_time_finish.nsec)
				carg->tls_connect_time_finish = setrtime();
			handshake_done_now = 1;
			if (probe_emit_tcp_success(carg))
				probe_metric_success(carg, 1);
			if (probe_qr_active(carg)) {
				probe_qr_on_tls_ready(carg, probe_qr_write, probe_qr_starttls);
				probe_qr_maybe_done(carg);
			}
			X509 *cert = SSL_get_peer_certificate(carg->ssl);
			if (cert) {
				const char *verify_host = carg->tls_server_name ? carg->tls_server_name : carg->host;
				int allow_fetch = carg->rev.fetch == REV_FETCH_INLINE;
				uint64_t gen = 0;
				if (allow_fetch && carg->rev.ocsp_enabled) {
					gen = ++carg->rev_gen;
					uv_read_stop((uv_stream_t *)&carg->client);
					if (carg->tt_timer)
						uv_timer_stop(carg->tt_timer);
				}
				if (revocation_peer_check(carg, cert, allow_fetch) < 0) {
					X509_free(cert);
					return -1;
				}
				if (allow_fetch && carg->rev.ocsp_enabled) {
					if (carg->rev_gen != gen) {
						X509_free(cert);
						return -1;
					}
					if (carg->tt_timer && carg->timeout)
						uv_timer_start(carg->tt_timer, tcp_timeout_timer, carg->timeout, 0);
					uv_read_start((uv_stream_t *)&carg->client, tls_client_alloc, tls_client_read);
				}
				x509_parse_cert(carg, cert, carg->host, carg->host, carg->tls_ca_file, verify_host, &carg->rev);
				X509_free(cert);
			}
		}
		else if (hs_ret < 1) {
			int err = SSL_get_error(carg->ssl, hs_ret);
			if (err == SSL_ERROR_WANT_READ) {
			} else if (err == SSL_ERROR_WANT_WRITE) {
			} else {
				char *err = openssl_get_error_string();
				carglog(carg, L_ERROR, "tcp client: TLS handshake failed key=%s host=%s port=%s error=%s\n", carg->key, carg->host, carg->port, err);
				free(err);
				if (probe_emit_tcp_success(carg))
					probe_metric_success(carg, 0);
				if (probe_grpc_is(carg))
					probe_grpc_fail_unavailable(carg);
				if (tcp_client_is_jmx(carg) && carg->data_lock)
					jmx_client_abort(carg, "jmx TLS handshake failed");

				return -1;
			}
		}

		flush_tls_write(carg, (uv_stream_t *)&carg->client);
	}
	return handshake_done_now ? 1 : 0;
}


void tls_client_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf)
{
	context_arg* carg = stream->data;
	carg->tls_read_time_finish = setrtime();
	carglog(carg, L_DEBUG, "tcp client: TLS read key=%s host=%s port=%s nread=%zd\n", carg->key, carg->host, carg->port, nread);
	(carg->tls_read_counter)++;

	if (nread <= 0)
	{
		tcp_client_read(stream, nread, 0);
		return;
	}

	carg->tls_read_bytes_counter += nread;

	BIO_write(carg->rbio, buf->base, nread);
	int handshaked = do_client_tls_handshake(carg);
	if (handshaked > 0) {
		if (!probe_qr_active(carg)) {
			tls_write(carg, carg->connect.handle, carg->request_buffer.base, carg->request_buffer.len, tls_client_written);
			carglog(carg, L_DEBUG, "tcp client: TLS handshake done, request sent key=%s host=%s port=%s nread=%zd\n", carg->key, carg->host, carg->port, nread);
		}
	} else if (!handshaked) {
		string *buffer = string_new();
		int read_size = 0;
		while ( 1 ) {
			char read_buffer[EVENT_BUFFER] = { 0 };
			read_size = SSL_read(carg->ssl, read_buffer, EVENT_BUFFER - 1);
			if (read_size <= 0) {
				break;
			}
			string_cat(buffer, read_buffer, read_size);
		}
		if (buffer->l > 0) {
			tcp_client_read_data(stream, buffer->l, buffer->s);
		}
		else {
			int err = SSL_get_error(carg->ssl, read_size);
			int need_shutdown = tls_io_check_shutdown_need(carg, err, read_size);
			if (need_shutdown == 1) {
				do_tls_shutdown(carg, carg->ssl);
				tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			} else if (need_shutdown == -1) {
				tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
			}
		}
		string_free(buffer);
	}
	else {
		tcp_client_begin_shutdown(carg, (uv_stream_t *)&carg->client);
	}
}

void tls_client_alloc(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf)
{
	context_arg* carg = (context_arg*)handle->data;
	carg->user_read_buf.base = 0;
	carg->user_read_buf.len = 0;
	tcp_alloc(handle, suggested_size, &carg->user_read_buf);
	buf->base = carg->ssl_read_buffer;
	buf->len = sizeof(carg->ssl_read_buffer);
}

void tcp_client_start_app(context_arg *carg)
{
	if (!carg)
		return;

	if (carg->proxy_phase == PROXY_PHASE_DONE) {
		uint64_t ok = 1;
		alligator_session_connect_ok_set(carg, ok);
		if (probe_emit_tcp_success(carg) && !carg->tls)
			probe_metric_success(carg, 1);
	}

	memset(&carg->write_req, 0, sizeof(carg->write_req));
	carg->write_req.data = carg;

	if (carg->tls) {
		if (!carg->ssl) {
			const char *sni = carg->tls_server_name ? carg->tls_server_name : carg->host;
			if (!tls_context_init(carg, SSLMODE_CLIENT, carg->tls_verify, carg->tls_ca_file, carg->tls_cert_file, carg->tls_key_file, sni, carg->rev.crl_file)) {
				if (probe_emit_tcp_success(carg) || probe_qr_active(carg))
					probe_metric_success(carg, 0);
				if (probe_grpc_is(carg))
					probe_grpc_fail_unavailable(carg);
				tcp_client_fail_session(carg);
				return;
			}
		}
		carg->tls_read_time = setrtime();
		uv_read_start((uv_stream_t *)&carg->client, tls_client_alloc, tls_client_read);
		do_client_tls_handshake(carg);
		if (probe_qr_active(carg) && !carg->tls_handshake_done)
			return;
		if (probe_qr_active(carg)) {
			probe_qr_on_connect(carg, probe_qr_write, probe_qr_starttls);
			probe_qr_maybe_done(carg);
			return;
		}
		return;
	}

	uv_read_start((uv_stream_t *)&carg->client, tcp_alloc, tcp_client_read);
	if (probe_qr_on_connect(carg, probe_qr_write, probe_qr_starttls)) {
		probe_qr_maybe_done(carg);
		return;
	}
	carglog(carg, L_TRACE, "tcp client: write request key=%s bytes=%"PRIu64"\n",
		carg->key ? carg->key : "?", carg->request_buffer.len);
	carg->write_time = setrtime();
	(void)uv_write(&carg->write_req, (uv_stream_t *)&carg->client, &carg->request_buffer, 1, tcp_client_written);
	carglog(carg, L_DEBUG, "tcp client: wrote key=%s parser=%s host=%s port=%s tls=%d bytes=%"PRIu64"\n", carg->key, carg->parser_name, carg->host, carg->port, carg->tls, carg->request_buffer.len);
	carg->write_bytes_counter += carg->request_buffer.len;
	(carg->write_counter)++;
}

void tls_connected(uv_connect_t* req, int status)
{
	context_arg* carg = (context_arg*)req->data;
	(carg->conn_counter)++;

	uint64_t ok = 1;
	if (status < 0) {
		ok = 0;
		alligator_session_connect_ok_set(carg, ok);
		if (!docker_endpoint_note_connect_fail(carg, status))
			carglog(carg, L_ERROR, "tcp client: TLS connect failed key=%s host=%s error=%s\n",
				carg->key ? carg->key : "?", carg->host, uv_strerror(status));
		if (probe_emit_tcp_success(carg))
			probe_metric_success(carg, 0);
		if (probe_grpc_is(carg))
			probe_grpc_fail_unavailable(carg);
		if (tcp_client_is_jmx(carg))
			jmx_client_connect_failed(carg);
		else
			tcp_client_notify_handler_empty(carg);
		tcp_client_close((uv_handle_t *)&carg->client);
		return;
	}

	alligator_session_connect_ok_set(carg, ok);

	carg->connect_time_finish = setrtime();
	carg->read_time = setrtime();
	docker_endpoint_note_connect_ok(carg);
	carglog(carg, L_DEBUG, "tcp client: TLS connected key=%s host=%s port=%s status=%d\n", carg->key, carg->host, carg->port, status);

	tcp_client_start_app(carg);
}

void tcp_connected(uv_connect_t* req, int status)
{
	context_arg* carg = (context_arg*)req->data;
	(carg->conn_counter)++;

	uint64_t ok = 1;
	if (status < 0)
	{
		ok = 0;
		alligator_session_connect_ok_set(carg, ok);
		if (!docker_endpoint_note_connect_fail(carg, status))
			carglog(carg, L_ERROR, "tcp client: connect failed key=%s host=%s port=%s error=%s\n",
				carg->key ? carg->key : "?", carg->host, carg->port, uv_strerror(status));
		if (probe_emit_tcp_success(carg))
			probe_metric_success(carg, 0);
		if (probe_grpc_is(carg))
			probe_grpc_fail_unavailable(carg);
		if (tcp_client_is_jmx(carg))
			jmx_client_connect_failed(carg);
		else
			tcp_client_notify_handler_empty(carg);
		tcp_client_close((uv_handle_t *)&carg->client);
		return;
	}

	carg->connect_time_finish = setrtime();
	carg->read_time = setrtime();
	carglog(carg, L_DEBUG, "tcp client: connected key=%s parser=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->parser_name, carg->host, carg->port, carg->tls, status);

	if (proxy_needs_tunnel(carg)) {
		proxy_handshake_start(carg);
		return;
	}

	alligator_session_connect_ok_set(carg, ok);
	docker_endpoint_note_connect_ok(carg);
	if (probe_emit_tcp_success(carg) && !carg->tls)
		probe_metric_success(carg, 1);
	tcp_client_start_app(carg);
}

void tcp_timeout_timer(uv_timer_t *timer)
{
	uv_timer_stop(timer);

	context_arg *carg = timer->data;

	/* The timer fired and is being recycled into the shared timer cache.
	 * Clear the owning carg's reference first, otherwise later teardown
	 * (carg_uv_detach_timers) would stop/close/recycle this very handle a
	 * second time, corrupting the loop timer heap and handing the same
	 * timer out of the cache twice. */
	if (carg && carg->tt_timer == timer)
		carg->tt_timer = NULL;

	alligator_timer_cache_push(timer);

	if (!carg)
	{
		return;
	}

	if (!docker_endpoint_note_timeout(carg))
		carglog(carg, L_WARN, "tcp client: timeout key=%s host=%s port=%s tls=%d timeout_ms=%"u64"\n", carg->key, carg->host, carg->port, carg->tls, carg->timeout);
	(carg->timeout_counter)++;

	if (tcp_client_is_jmx(carg) && carg->data_lock) {
		jmx_client_abort(carg, "jmx timeout");
	} else if (!carg->parsed) {
		if (probe_qr_active(carg)) {
			carg->probe_regex_fail = 1;
			probe_metric_success(carg, 0);
		} else if (carg->full_body && carg->full_body->l)
			alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
		else {
			if (probe_grpc_is(carg))
				probe_grpc_fail_unavailable(carg);
			tcp_client_notify_handler_empty(carg);
		}
	}
	tcp_client_close((uv_handle_t *)&carg->client);

	if ((carg->proto == APROTO_HTTP) || (carg->proto == APROTO_HTTPS)) {
		if (!carg->parsed)
			probe_metric_success(carg, 0);
		http_null_metrics(carg);
	} else if (probe_emit_tcp_success(carg) &&
		   ((carg->tls && !carg->tls_handshake_done) ||
		    (!carg->connect_time_finish.sec && !carg->connect_time_finish.nsec))) {
		probe_metric_success(carg, 0);
	}
}

void tcp_client_connect(void *arg)
{
	context_arg *carg = arg;
	carg->count = 0;

	if (carg->lock)
		return;
	if (cluster_come_later(carg))
		return;
	if (tcp_client_is_jmx(carg) && !jmx_client_prepare_connect(carg))
		return;
	/* Oneshot already kicked getaddrinfo; wait for success/fail callback. */
	if (carg->context_ttl && carg->dns_awaiting)
		return;

	/* A reused carg (periodic aggregate, OTLP export) must not append the next
	 * HTTP/2 response onto the previous body or skip SETTINGS ACK. */
	carg->http2_settings_ack_sent = 0;
	carg->http2_settings_apply_valid = 0;
	carg->http2_settings_apply_off = 0;
	carg->http2_flow_stall_logged = 0;
	carg->http2_feed_offset = 0;
	carg->http2_recv_window_inited = 0;
	carg->http2_conn_recv_window = 0;
	carg->http2_stream_recv_window = 0;
	/* New TCP connection starts at RFC defaults. Do not wipe a flow_attach
	 * debit: pending DATA already subtracted the bytes in the preface. */
	if (!carg->http2_send_body) {
		carg->http2_conn_send_window = H2_DEFAULT_WINDOW_SIZE;
		carg->http2_stream_send_window = H2_DEFAULT_WINDOW_SIZE;
		carg->http2_peer_init_window = H2_DEFAULT_WINDOW_SIZE;
		carg->http2_peer_max_frame = H2_DEFAULT_MAX_FRAME_SIZE;
	} else if (!carg->http2_peer_init_window) {
		carg->http2_peer_init_window = H2_DEFAULT_WINDOW_SIZE;
	}
	if (carg->full_body)
		string_null(carg->full_body);

	carg->loop = get_threaded_loop_t_or_default(carg->threaded_loop_name);

	proxy_handshake_reset(carg);

	/* Resolve before locking / allocating handles. A DNS miss must leave the
	 * carg unlocked so the crawl (or VRL HTTP poll) can retry once the A
	 * record lands — same pattern as udp_client_connect. Previously lock=1
	 * was set first, so oneshots to unresolved hostnames never connected. */
	{
		char *dns_host = carg->host;
		uint16_t conn_port = carg->numport;
		if (carg->proxy) {
			dns_host = carg->proxy->host;
			conn_port = carg->proxy->numport;
		}
		string *data = aggregator_get_addr(carg, dns_host, DNS_TYPE_A, DNS_CLASS_IN);
		if (!data) {
			if (carg->context_ttl)
				carg->dns_awaiting = 1;
			return;
		}
		carg->dns_awaiting = 0;

		if (carg->period && !carg->close_counter) {
			carg->period_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
			carg->period_timer->data = carg;
			uv_timer_init(carg->loop, carg->period_timer);
			uv_timer_start(carg->period_timer, tcp_client_repeat_period, carg->period, 0);
		}


		carg->lock = 1;
		carg->parsed = 0;
		carg->parser_status = 0;
		carg->last_http_code = 0;
		carg->curr_ttl = carg->ttl;

		carg->tt_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
		carg->tt_timer->data = carg;
		uv_timer_init(carg->loop, carg->tt_timer);
		uv_timer_start(carg->tt_timer, tcp_timeout_timer, carg->timeout, 0);

		memset(&carg->connect, 0, sizeof(carg->connect));
		carg->connect.data = carg;

		memset(&carg->client, 0, sizeof(carg->client));
		carg->client.data = carg;
		uv_tcp_init(carg->loop, &carg->client);
		int tunnel = proxy_needs_tunnel(carg);
		if (carg->tls && !tunnel)
		{
			const char *sni = carg->tls_server_name ? carg->tls_server_name : carg->host;
			if (!tls_context_init(carg, SSLMODE_CLIENT, carg->tls_verify, carg->tls_ca_file, carg->tls_cert_file, carg->tls_key_file, sni, carg->rev.crl_file)) {
				carg->lock = 0;
				if (probe_grpc_is(carg))
					probe_grpc_fail_unavailable(carg);
				if (tcp_client_is_jmx(carg))
					jmx_client_abort(carg, "jmx tls init failed");
				return;
			}
		}

		int addr_ret = carg_set_socket_addr(&carg->local_addr, carg->bind_address, carg->bind_port);
		if (addr_ret) {
			int bind_ret = uv_tcp_bind(&carg->client, (const struct sockaddr *)carg->local_addr, 0);
			if (bind_ret) {
				carglog(carg, L_FATAL, "Bind tcp socket '%s:%d' error %s\n", carg->bind_address ? carg->bind_address : "0.0.0.0", carg->bind_port, uv_strerror(bind_ret));
				carg->lock = 0;
				return;
			}
		}

		uv_ip4_addr(data->s, conn_port, &carg->remote_addr);

		tcp_client_timing_reset(carg);
		carg->connect_time = setrtime();
		carglog(carg, L_DEBUG, "tcp client: connecting key=%s host=%s port=%s tls=%d timeout_ms=%"u64"%s%s\n", carg->key, carg->host, carg->port, carg->tls, carg->timeout, carg->proxy ? " proxy=" : "", carg->proxy ? carg->proxy->host : "");
		if (carg->tls && !tunnel)
		{
			carg->tls_connect_time = setrtime();
			uv_tcp_connect(&carg->connect, &carg->client, (struct sockaddr *)&carg->remote_addr, tls_connected);
		}
		else
			uv_tcp_connect(&carg->connect, &carg->client, (struct sockaddr *)&carg->remote_addr, tcp_connected);
	}
}

void for_tcp_client_connect(void *arg)
{
	context_arg *carg = arg;
	if (!carg || carg->remove_from_hash)
		return;

	if (carg->context_ttl) {
		if (carg->lock || carg->close_counter)
			return;
		tcp_client_connect(arg);
		return;
	}

	if (carg->period && carg->close_counter)
		return;

	tcp_client_connect(arg);
}

void tcp_client_repeat_period(uv_timer_t *timer)
{
	context_arg *carg = timer->data;
	if (!carg->period)
		return;

	tcp_client_connect((void*)carg);
}

int docker_endpoint_down(int status)
{
	switch (status) {
	case UV_ECONNREFUSED:
	case UV_ETIMEDOUT:
	case UV_EHOSTUNREACH:
	case UV_ENETUNREACH:
	case UV_EHOSTDOWN:
	case UV_ENETDOWN:
	case UV_ENONET:
	case UV_ECONNRESET:
	case UV_ECONNABORTED:
	case UV_ENOENT:
	case UV_EAI_AGAIN:
	case UV_EAI_FAIL:
	case UV_EAI_NODATA:
	case UV_EAI_NONAME:
		return 1;
	default:
		return 0;
	}
}

int docker_endpoint_note_connect_fail(context_arg *carg, int status)
{
	if (!carg || !carg->docker_sock_probe || !docker_endpoint_down(status))
		return 0;
	if (carg->docker_sock_state != DOCKER_SOCK_ABSENT)
		carglog(carg, L_INFO, "tcp client: docker endpoint absent key=%s host=%s port=%s error=%s\n",
			carg->key ? carg->key : "?", carg->host, carg->port, uv_strerror(status));
	carg->docker_sock_state = DOCKER_SOCK_ABSENT;
	return 1;
}

void docker_endpoint_note_connect_ok(context_arg *carg)
{
	if (!carg || !carg->docker_sock_probe)
		return;
	if (carg->docker_sock_state == DOCKER_SOCK_ABSENT)
		carglog(carg, L_INFO, "tcp client: docker endpoint present key=%s host=%s port=%s\n",
			carg->key ? carg->key : "?", carg->host, carg->port);
	carg->docker_sock_state = DOCKER_SOCK_PRESENT;
}

int docker_endpoint_note_timeout(context_arg *carg)
{
	if (!carg || !carg->docker_sock_probe)
		return 0;
	/* A timeout after the TCP handshake is a slow daemon, not a missing one. */
	if (carg->connect_time_finish.sec || carg->connect_time_finish.nsec)
		return 0;
	if (carg->docker_sock_state != DOCKER_SOCK_ABSENT)
		carglog(carg, L_INFO, "tcp client: docker endpoint absent, connect timeout key=%s host=%s port=%s\n",
			carg->key ? carg->key : "?", carg->host, carg->port);
	carg->docker_sock_state = DOCKER_SOCK_ABSENT;
	alligator_session_connect_ok_set(carg, 0);
	return 1;
}

int unix_client_docker_sock_probe(context_arg *carg)
{
	struct stat st;

	if (!carg || !carg->docker_sock_probe)
		return 1;

	/* The file existing is not recovery. A leftover socket (dockerd killed,
	   nothing accepting) would otherwise flip ABSENT→PRESENT here and
	   PRESENT→ABSENT on the refused connect, two info lines every cycle.
	   PRESENT is set only after connect succeeds. */
	if (stat(carg->host, &st) == 0)
		return 1;
	if (errno == ENOENT) {
		if (carg->docker_sock_state != DOCKER_SOCK_ABSENT)
			carglog(carg, L_INFO, "unix client: docker socket absent, skipping connect key=%s path=%s\n",
				carg->key ? carg->key : "?", carg->host);
		carg->docker_sock_state = DOCKER_SOCK_ABSENT;
		alligator_session_connect_ok_set(carg, 0);
		return 0;
	}
	return 1;
}

void unix_client_connect(void *arg)
{
	context_arg *carg = arg;
	carg->count = 0;

	if (carg->lock)
		return;
	if (cluster_come_later(carg))
		return;

	if (carg->proxy)
		carglog(carg, L_WARN, "unix client ignores proxy key %s path %s\n", carg->key ? carg->key : "?", carg->host);

	/* Before lock and the period timer: an absent socket must not stick the
	   carg, or the next crawl would return at the lock check. */
	if (!unix_client_docker_sock_probe(carg))
		return;

	if (carg->period && !carg->close_counter) {
		carg->period_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
		carg->period_timer->data = carg;
		uv_timer_init(carg->loop, carg->period_timer);
		uv_timer_start(carg->period_timer, unix_client_repeat_period, carg->period, 0);
	}

	carg->lock = 1;
	carg->parsed = 0;
	carg->parser_status = 0;
	carg->last_http_code = 0;
	carg->curr_ttl = carg->ttl;

	carg->tt_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
	carg->tt_timer->data = carg;
	uv_timer_init(carg->loop, carg->tt_timer);
	uv_timer_start(carg->tt_timer, tcp_timeout_timer, carg->timeout, 0);

	memset(&carg->connect, 0, sizeof(carg->connect));
	carg->connect.data = carg;

	memset(&carg->client, 0, sizeof(carg->client));
	carg->client.data = carg;

	uv_pipe_init(carg->loop, (uv_pipe_t*)&carg->client, 0); 
	carg->connect.data = carg;
	carg->client.data = carg;
	if (carg->tls)
	{
		const char *sni = carg->tls_server_name ? carg->tls_server_name : carg->host;
		if (!tls_context_init(carg, SSLMODE_CLIENT, carg->tls_verify, carg->tls_ca_file, carg->tls_cert_file, carg->tls_key_file, sni, carg->rev.crl_file)) {
			carg->lock = 0;
			if (probe_grpc_is(carg))
				probe_grpc_fail_unavailable(carg);
			return;
		}
	}

	tcp_client_timing_reset(carg);
	carg->connect_time = setrtime();
	carglog(carg, L_DEBUG, "unix client: connecting key=%s path=%s timeout_ms=%"u64"\n", carg->key, carg->host, carg->timeout);
	if (carg->tls)
	{
		carg->tls_connect_time = setrtime();
		uv_pipe_connect(&carg->connect, (uv_pipe_t *)&carg->client, carg->host, tls_connected);
	}
	else
		uv_pipe_connect(&carg->connect, (uv_pipe_t *)&carg->client, carg->host, tcp_connected);
}

void for_unix_client_connect(void *arg)
{
	context_arg *carg = arg;
	if (!carg || carg->remove_from_hash)
		return;

	if (carg->context_ttl) {
		if (carg->lock || carg->close_counter)
			return;
		unix_client_connect(arg);
		return;
	}

	if (carg->period && carg->close_counter)
		return;

	unix_client_connect(arg);
}

void unix_client_repeat_period(uv_timer_t *timer)
{
	context_arg *carg = timer->data;
	if (!carg->period)
		return;

	unix_client_connect((void*)carg);
}

static void tcp_client_crawl(uv_timer_t* handle) {
	(void)handle;
	alligator_ht_foreach(ac->aggregator, for_tcp_client_connect);
	alligator_ht_foreach(ac->uggregator, for_unix_client_connect);
}

char* tcp_client(void *arg)
{
	if (!arg)
		return NULL;

	context_arg *carg = arg;

	alligator_ht_insert(ac->aggregator, &(carg->node), carg, tommy_strhash_u32(0, carg->key));
	/* Oneshots connect immediately via aggregator_oneshot_start(); prefetching
	 * DNS here would fire a second probe when connect also calls get_addr. */
	if (!carg->context_ttl)
		aggregator_get_addr(carg, carg->host, DNS_TYPE_A, DNS_CLASS_IN);
	return "tcp";
}

char* unix_tcp_client(context_arg* carg)
{
	if (!carg)
		return NULL;

	alligator_ht_insert(ac->uggregator, &(carg->node), carg, tommy_strhash_u32(0, carg->key));
	return "unix";
}

void tcp_client_del(context_arg *carg)
{
	if (!carg)
		return;

	if (carg->lock)
	{
		/* Connection is still active: schedule TTL expiry and close it.
		 * The hash removal and carg_free are deferred to the reentrant
		 * unlocked path below (invoked from tcp_client_closed once the
		 * handle is closed). Removing the nodes here as well would unlink
		 * them a second time and corrupt the tommy hash lists. */
		r_time time = setrtime();
		carg->context_ttl = time.sec;
		tcp_client_close((uv_handle_t *)&carg->client);
		return;
	}

	carg->lock = 1;

	if (carg->remove_from_hash)
		alligator_ht_remove_existing(ac->aggregators, &(carg->context_node));

	alligator_ht_remove_existing(ac->aggregator, &(carg->node));
	carg_free(carg);
}

void unix_tcp_client_del(context_arg *carg)
{
	if (!carg)
		return;

	if (carg->lock)
	{
		/* Connection is still active: schedule TTL expiry and close it.
		 * The hash removal and carg_free are deferred to the reentrant
		 * unlocked path below (invoked from tcp_client_closed once the
		 * handle is closed). Removing the nodes here as well would unlink
		 * them a second time and corrupt the tommy hash lists. */
		r_time time = setrtime();
		carg->context_ttl = time.sec;
		tcp_client_close((uv_handle_t *)&carg->client);
		return;
	}

	carg->lock = 1;

	if (carg->remove_from_hash)
		alligator_ht_remove_existing(ac->aggregators, &(carg->context_node));

	alligator_ht_remove_existing(ac->uggregator, &(carg->node));
	carg_free(carg);
}

void tcp_client_handler()
{
	uv_loop_t *loop = ac->loop;

	uv_timer_init(loop, &ac->tcp_client_timer);
	uv_timer_start(&ac->tcp_client_timer, tcp_client_crawl, ac->aggregator_startup, ac->aggregator_repeat);
}
