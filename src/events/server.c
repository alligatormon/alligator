#include <stdlib.h>
#include <uv.h>
#include "context_arg.h"
#include "events/debug.h"
#include "events/uv_alloc.h"
#include "common/entrypoint.h"
#include "parsers/http_proto.h"
#include "parsers/multiparser.h"
#include "events/metrics.h"
#include "events/access.h"
#include "common/logs.h"
#include "events/tls.h"
#include "common/rtime.h"
#include "common/revocation.h"
#include "common/http_entrypoint.h"
#include "common/http2_server.h"
#include "common/http2_grpc.h"
#include "common/authorize.h"
#include "common/auth.h"
#include "main.h"
extern aconf *ac;

void tls_server_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
void tls_server_alloc(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf);
static void tcp_server_http_idle_cb(uv_timer_t *handle);
static void tcp_server_http_idle_arm(context_arg *carg);
static void tcp_server_http_idle_stop(context_arg *carg);
static void tcp_server_deferred_release_closed(uv_handle_t *handle);
static void tcp_server_deferred_release(uv_timer_t *timer);
static void tcp_server_release_client(context_arg *carg);
static void tcp_server_write_complete(context_arg *carg, int status);
static int tcp_server_try_dispatch(context_arg *carg);
static int tcp_server_try_dispatch_grpc(context_arg *carg);
static int tcp_server_grpc_write(context_arg *carg, string *out);
static void tcp_server_begin_shutdown(context_arg *carg);
void tcp_server_written(uv_write_t *req, int status);
void tls_server_written(uv_write_t *req, int status);
void tcp_server_shutdown_client(uv_shutdown_t *req, int status);

#define carglog_elapsed_ms(carg, when) getrtime_elapsed_ms((carg)->connect_time, (when))
#define carglog_elapsed_sec(carg, when) getrtime_sec_float((when), (carg)->connect_time)

static int tcp_server_send_response(context_arg *carg, string *str)
{
	context_arg *srv_carg = carg->srv_carg;
	char *write_body;
	int write_allocated = 0;
	int ret = 0;
	int transferred = 0;

	write_body = http_entrypoint_prepare_response(carg, str->s, str->l, &write_allocated);
	carg->write_req.data = carg;
	if (uv_is_writable((uv_stream_t*)&carg->client))
	{
		srv_carg->write_bytes_counter += str->l;
		carg->write_time = setrtime();
		carg->http_write_pending = 1;
		tcp_server_http_idle_stop(carg);
		{
			size_t wlen = write_allocated ? strlen(write_body) : str->l;

			/* Plaintext stays in response_buffer until the write callback.
			 * tls_write only queues ciphertext. Non-zero means that
			 * callback will not run, so free the plaintext here. */
			carg->response_buffer = uv_buf_init(write_body, wlen);
			if (!carg->tls)
				ret = uv_write(&carg->write_req, (uv_stream_t*)&carg->client, (const struct uv_buf_t *)&carg->response_buffer, 1, tcp_server_written);
			else
				ret = tls_write(carg, (uv_stream_t*)&carg->client, write_body, wlen, tls_server_written);
			if (ret)
			{
				free(carg->response_buffer.base);
				carg->response_buffer = uv_buf_init(NULL, 0);
				carg->http_write_pending = 0;
				/* rewrite is a separate malloc; original stays for string_free.
				 * otherwise response_buffer was str->s and is already freed. */
				if (!write_allocated)
					str->s = NULL;
			}
			else
				transferred = 1;
		}
	}
	else
	{
		if (write_allocated)
			free(write_body);
		carg->http_write_pending = 0;
	}

	carg->buffer_response_size = str->m;
	/* Only detach str->s when ownership moved to response_buffer. */
	if (transferred && !write_allocated)
		str->s = NULL;
	string_free(str);
	return ret;
}

static int tcp_server_grpc_write(context_arg *carg, string *out)
{
	context_arg *srv_carg;
	char *body;
	size_t len;
	int ret;

	if (!carg || !out) {
		if (out)
			string_free(out);
		return -1;
	}
	if (!out->l) {
		string_free(out);
		return 0;
	}
	if (carg->http_write_pending) {
		if (!carg->http2_out_pending)
			carg->http2_out_pending = out;
		else {
			string_cat(carg->http2_out_pending, out->s, out->l);
			string_free(out);
		}
		return 0;
	}

	srv_carg = carg->srv_carg;
	body = out->s;
	len = out->l;
	out->s = NULL;
	string_free(out);

	carg->write_req.data = carg;
	carg->http_write_pending = 1;
	carg->response_buffer = uv_buf_init(body, (unsigned int)len);
	if (srv_carg)
		srv_carg->write_bytes_counter += len;
	if (!carg->tls)
		ret = uv_write(&carg->write_req, (uv_stream_t *)&carg->client, &carg->response_buffer, 1, tcp_server_written);
	else
		ret = tls_write(carg, (uv_stream_t *)&carg->client, body, len, tls_server_written);
	if (ret) {
		free(body);
		carg->response_buffer = uv_buf_init(NULL, 0);
		carg->http_write_pending = 0;
		return -1;
	}
	return 0;
}

static int tcp_server_try_dispatch_grpc(context_arg *carg)
{
	string *out;
	int rc;

	if (!carg->full_body)
		carg->full_body = string_init(carg->buffer_request_size ? carg->buffer_request_size : 4096);
	if (!carg->full_body || !carg->full_body->l)
		return 0;

	carg->body_read = 1;
	out = string_init(512);
	if (!out)
		return 0;
	rc = http2_server_feed(carg, out);
	if (out->l)
		tcp_server_grpc_write(carg, out);
	else
		string_free(out);
	carg->http2_idle_ping = 0;
	tcp_server_http_idle_arm(carg);
	if (rc < 0 && !carg->http_write_pending)
		tcp_server_begin_shutdown(carg);
	return 1;
}

static int tcp_server_try_dispatch(context_arg *carg)
{
	http_reply_data *hrdata;
	size_t msg_size;
	char *pastr;
	size_t paslen;
	string *str;

	if (carg->http_write_pending || uv_is_closing((uv_handle_t*)&carg->client))
		return 0;

	if (carg->handler_otlp_grpc)
		return tcp_server_try_dispatch_grpc(carg);

	if (!carg->full_body || !carg->full_body->l)
		return 0;

	pastr = carg->full_body->s;
	paslen = carg->full_body->l;

	hrdata = http_proto_get_request_data(pastr, paslen, carg->auth_header);
	if (!hrdata)
		return 0;

	if (!http_entrypoint_request_complete(pastr, paslen, hrdata, &msg_size))
	{
		http_reply_data_free(hrdata);
		return 0;
	}

	carg->expect_body_length = msg_size;
	carg->body_read = 1;
	carg->http_request_size = msg_size;
	http_entrypoint_negotiate(carg, hrdata);

	str = string_init(carg->buffer_response_size ? carg->buffer_response_size : 1024);
	if (carg->parser_handler && http_auth_deny_response(carg, hrdata, str))
	{
		http_reply_data_free(hrdata);
		if (tcp_server_send_response(carg, str))
		{
			carg->http_write_pending = 0;
			return 0;
		}
		http_entrypoint_consume_request(carg);
		http_entrypoint_reset_request_state(carg);
		return 1;
	}
	if (http_entrypoint_custom_handler_options(carg, hrdata, pastr, msg_size, str))
	{
		http_reply_data_free(hrdata);
		if (tcp_server_send_response(carg, str))
		{
			carg->http_write_pending = 0;
			return 0;
		}
		http_entrypoint_consume_request(carg);
		http_entrypoint_reset_request_state(carg);
		return 1;
	}
	http_reply_data_free(hrdata);

	/* Parse only this request. paslen may include the next pipelined HTTP
	 * message; feeding it as the body attaches foreign lines to this URI's
	 * pushgateway grouping labels. */
	alligator_multiparser(pastr, msg_size, carg->parser_handler, str, carg);

	if (!str->l)
	{
		string_free(str);
		http_entrypoint_reset_request_state(carg);
		return 0;
	}

	if (tcp_server_send_response(carg, str))
	{
		carg->http_write_pending = 0;
		return 0;
	}

	if (carg->http_close_after_response)
	{
		http_entrypoint_consume_request(carg);
		http_entrypoint_reset_request_state(carg);
	}

	return 1;
}

static void tcp_server_release_client(context_arg *carg)
{
	context_arg *srv_carg = carg->srv_carg;

	carglog(carg, L_DEBUG, "tcp server: closed client key=%s host=%s port=%s tls=%d\n", carg->key, carg->host, carg->port, carg->tls);
	(srv_carg->close_counter)++;
	carg->close_time_finish = setrtime();

	if (carg->parser_handler && !carg->parser_status)
		carg->parser_status = 1;

	aggregator_events_metric_add(srv_carg, carg, NULL, "tcp", "entrypoint", srv_carg->key);

	/* Raw TCP (StatsD/Graphite/etc.): body_read stays 0 because try_dispatch
	 * only runs for HTTP. Default prometheus entrypoints keep parser_handler
	 * NULL; multiparser then falls through to http_parser/plain_parser.
	 * Do not require parser_handler here — that silently dropped push metrics
	 * on 3.2.0. Still skip when entrypoint auth is configured so raw TCP
	 * cannot bypass HTTP auth. */
	if (!carg->body_read && carg->full_body && !carg->handler_otlp_grpc)
	{
		if (http_entrypoint_auth_configured(carg))
			carglog(carg, L_DEBUG, "tcp server: skip raw parser on close (auth configured) key=%s\n", carg->key);
		else
			alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
	}

	http2_server_free(carg);
	if (carg->http2_out_pending) {
		string_free(carg->http2_out_pending);
		carg->http2_out_pending = NULL;
	}

	if (carg->tls)
		tls_client_cleanup(carg, 0);

	if (carg->full_body)
	{
		carg->buffer_request_size = carg->full_body->m;
		string_free(carg->full_body);
	}

	carg_uv_detach_timers(carg);
	carg_accept_free_log_channels(carg);
	free(carg);
}

static void tcp_server_deferred_release(uv_timer_t *timer)
{
	/* Closing-handle callbacks run after pending callbacks. */
	uv_close((uv_handle_t *)timer, tcp_server_deferred_release_closed);
}

static void tcp_server_deferred_release_closed(uv_handle_t *handle)
{
	context_arg *carg = handle ? handle->data : NULL;

	free(handle);
	if (carg)
		tcp_server_release_client(carg);
}

void tcp_server_closed_client(uv_handle_t* handle)
{
	context_arg *carg = handle->data;

	if (!carg)
		return;

	/* Detach before libuv finishes closing the embedded uv_tcp_t; free later. */
	handle->data = NULL;
	tcp_server_http_idle_stop(carg);

	if (!carg->loop)
	{
		tcp_server_release_client(carg);
		return;
	}

	{
		uv_timer_t *defer = malloc(sizeof(*defer));

		if (!defer)
		{
			tcp_server_release_client(carg);
			return;
		}

		uv_timer_init(carg->loop, defer);
		defer->data = carg;
		uv_timer_start(defer, tcp_server_deferred_release, 0, 0);
	}
}


void tcp_server_close_client(context_arg* carg)
{
	carglog(carg, L_DEBUG, "tcp server: closing client key=%s host=%s port=%s tls=%d\n", carg->key, carg->host, carg->port, carg->tls);

	if (uv_is_closing((uv_handle_t*)&carg->client) == 0)
	{
		carg->close_time = setrtime();
		if (carg->tls)
		{
			if (carg->tls_handshake_done) {
				int ret = SSL_get_shutdown(carg->ssl);
				if (!ret)
				{
					do_tls_shutdown(carg, carg->ssl);
				}
			}
			uv_close((uv_handle_t*)&carg->client, tcp_server_closed_client);
		}
		else
		{
			uv_close((uv_handle_t*)&carg->client, tcp_server_closed_client);
		}
	}
}


static void tcp_server_begin_shutdown(context_arg *carg)
{
	if (!carg || uv_is_closing((uv_handle_t *)&carg->client))
		return;
	if (carg->shutdown_time.sec || carg->shutdown_time.nsec)
		return;
	if (carg->handler_otlp_grpc && !carg->http_write_pending) {
		string *goaway = string_init(32);
		if (goaway) {
			http2_server_goaway(carg, goaway);
			tcp_server_grpc_write(carg, goaway);
		}
	}

	carg->shutdown_req.data = carg;
	carg->shutdown_time = setrtime();
	if (uv_shutdown(&carg->shutdown_req, (uv_stream_t *)&carg->client, tcp_server_shutdown_client))
		tcp_server_close_client(carg);
}

void tcp_server_shutdown_client(uv_shutdown_t* req, int status)
{
	context_arg* carg = (context_arg*)req->data;
	context_arg *srv_carg = carg->srv_carg;
	carglog(carg, L_DEBUG, "tcp server: shut down client key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
	(srv_carg->shutdown_counter)++;
	carg->shutdown_time_finish = setrtime();

	tcp_server_close_client(carg);
	if (req != &carg->shutdown_req)
		free(req);
}



static void tcp_server_http_idle_cb(uv_timer_t *handle)
{
	context_arg *carg = handle->data;

	if (!carg)
		return;

	if (carg->handler_otlp_grpc) {
		if (!carg->http2_idle_ping && !carg->http_write_pending) {
			string *ping = string_init(32);
			carg->http2_idle_ping = 1;
			if (ping) {
				uint8_t payload[8] = { 'a', 'l', 'l', 'i', 'g', 'a', 't', 'r' };
				h2_append_frame(ping, H2_FRAME_PING, 0, 0, payload, sizeof(payload));
				tcp_server_grpc_write(carg, ping);
			}
			tcp_server_http_idle_arm(carg);
			return;
		}
	}
	carglog(carg, L_DEBUG, "tcp server: http idle timeout, closing client key=%s\n", carg->key);
	tcp_server_close_client(carg);
}

static void tcp_server_http_idle_arm(context_arg *carg)
{
	const context_arg *policy;
	uint32_t sec;

	if (!carg || !carg->srv_carg)
		return;

	policy = carg->srv_carg;
	if (!carg->handler_otlp_grpc && (!policy->http_keepalive || carg->http_close_after_response))
		return;

	sec = policy->http_idle_timeout_sec;
	if (!sec)
		sec = HTTP_ENTRYPOINT_IDLE_TIMEOUT_DEFAULT_SEC;

	if (!carg->http_idle_timer)
	{
		carg->http_idle_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
		if (!carg->http_idle_timer)
			return;
		uv_timer_init(carg->loop, carg->http_idle_timer);
		carg->http_idle_timer->data = carg;
		carg->http_idle_timer_active = 1;
	}

	uv_timer_start(carg->http_idle_timer, tcp_server_http_idle_cb, (uint64_t)sec * 1000, 0);
}

static void tcp_server_http_idle_stop(context_arg *carg)
{
	if (carg && carg->http_idle_timer_active && carg->http_idle_timer)
		uv_timer_stop(carg->http_idle_timer);
}

/* Returns 1 when another pipelined HTTP request may be dispatched. */
static int tcp_server_nongrpc_http_post_write(context_arg *carg, int status)
{
	if (!carg || !carg->response_buffer.base || strncmp(carg->response_buffer.base, "HTTP", 4))
		return 0;
	if (http_entrypoint_should_shutdown(carg, status))
	{
		carglog(carg, L_DEBUG, "tcp server: shutting down http client key=%s host=%s port=%s tls=%d\n", carg->key, carg->host, carg->port, carg->tls);
		tcp_server_begin_shutdown(carg);
		return 0;
	}
	http_entrypoint_consume_request(carg);
	http_entrypoint_reset_request_state(carg);
	tcp_server_http_idle_arm(carg);
	return 1;
}

static void tcp_server_write_complete(context_arg *carg, int status)
{
	if (!carg)
		return;

	carg->http_write_pending = 0;

	if (!carg->handler_otlp_grpc)
		return;

	if (carg->http2_out_pending && carg->http2_out_pending->l)
	{
		string *pending = carg->http2_out_pending;
		carg->http2_out_pending = NULL;
		tcp_server_grpc_write(carg, pending);
	}
	else if (!carg->http_write_pending)
		tcp_server_try_dispatch(carg);
	(void)status;
}

void tcp_server_written(uv_write_t* req, int status)
{
	context_arg *carg = req->data;
	context_arg *srv_carg = carg->srv_carg;
	carglog(carg, L_DEBUG, "tcp server: wrote key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
	(srv_carg->write_counter)++;
	carg->write_time_finish = setrtime();

	if (carg->handler_otlp_grpc)
	{
		if (carg->response_buffer.base)
		{
			carglog(carg, L_DEBUG, "tcp server: wrote and freeing key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
			free(carg->response_buffer.base);
			carg->response_buffer = uv_buf_init(NULL, 0);
		}
		tcp_server_write_complete(carg, status);
		return;
	}

	carg->http_write_pending = 0;
	{
		int dispatch = tcp_server_nongrpc_http_post_write(carg, status);

		if (carg->response_buffer.base)
		{
			carglog(carg, L_DEBUG, "tcp server: wrote and freeing key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
			free(carg->response_buffer.base);
			carg->response_buffer = uv_buf_init(NULL, 0);
		}
		if (dispatch)
			tcp_server_try_dispatch(carg);
	}
}


void tls_server_written(uv_write_t* req, int status) {
	context_arg *carg = req->data;
	if (status)
		carglog(carg, L_ERROR, "tcp server: write failed key=%s host=%s port=%s tls=%d status=%d error=%s\n", carg->key, carg->host, carg->port, carg->tls, status, uv_strerror(status));
	else
		carglog(carg, L_DEBUG, "tcp server: wrote key=%s host=%s port=%s tls=%d status=%d\n", carg->key, carg->host, carg->port, carg->tls, status);
	if (carg->handler_otlp_grpc)
	{
		if (carg->write_buffer.base)
		{
			free(carg->write_buffer.base);
			carg->write_buffer.len = 0;
			carg->write_buffer.base = 0;
		}
		if (carg->response_buffer.base)
		{
			free(carg->response_buffer.base);
			carg->response_buffer = uv_buf_init(NULL, 0);
		}
		tcp_server_write_complete(carg, status);
		return;
	}
	carg->http_write_pending = 0;
	{
		int dispatch = tcp_server_nongrpc_http_post_write(carg, status);

		free(carg->write_buffer.base);
		carg->write_buffer.len = 0;
		carg->write_buffer.base = 0;
		if (carg->response_buffer.base)
		{
			free(carg->response_buffer.base);
			carg->response_buffer = uv_buf_init(NULL, 0);
		}
		if (dispatch)
			tcp_server_try_dispatch(carg);
	}
}

void server_tcp_create_tls_client(context_arg *carg) {
	carg->ssl = SSL_new(carg->ssl_ctx);
	SSL_set_accept_state(carg->ssl);
	carg->rbio = BIO_new(BIO_s_mem());
	carg->wbio = BIO_new(BIO_s_mem());
	SSL_set_bio(carg->ssl, carg->rbio, carg->wbio);
}

int do_tls_handshake_server(context_arg *carg) {
	if (!carg->tls_handshake_done) {
		int hs_ret = SSL_accept(carg->ssl);

		if (hs_ret == 1) {
			carg->tls_handshake_done = 1;
			if (carg->handler_otlp_grpc) {
				const unsigned char *alpn = NULL;
				unsigned int alpn_len = 0;
				SSL_get0_alpn_selected(carg->ssl, &alpn, &alpn_len);
				if (!(alpn_len == 2 && alpn && alpn[0] == 'h' && alpn[1] == '2')) {
					carglog(carg, L_ERROR, "tcp server: otlp_grpc requires ALPN h2 key=%s\n", carg->key);
					return -1;
				}
			}

			X509 *cert = SSL_get_peer_certificate(carg->ssl);
			if (cert) {
				/* Server/mTLS peer: chain/CA only, no hostname match. */
				int allow_fetch = carg->rev.fetch == REV_FETCH_INLINE;
				uint64_t gen = 0;
				if (allow_fetch && carg->rev.ocsp_enabled) {
					gen = ++carg->rev_gen;
					uv_read_stop((uv_stream_t *)&carg->client);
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
					uv_read_start((uv_stream_t *)&carg->client, tls_server_alloc, tls_server_read);
				}
				x509_parse_cert(carg, cert, carg->host, carg->host, carg->tls_ca_file, NULL, &carg->rev);
				X509_free(cert);
			}

			return 1;
		}
		else if (hs_ret < 1) {
			int err = SSL_get_error(carg->ssl, hs_ret);
			if (err == SSL_ERROR_WANT_READ) {
				flush_tls_write(carg, (uv_stream_t *)&carg->client);
			} else if (err == SSL_ERROR_WANT_WRITE) {
				flush_tls_write(carg, (uv_stream_t *)&carg->client);
			} else {
				char *err = openssl_get_error_string();
				carglog(carg, L_ERROR, "tcp server: TLS handshake failed key=%s host=%s port=%s error=%s\n", carg->key, carg->host, carg->port, err);
				free(err);

				return -1;
			}
			return 0;
		}
	}

	return 0;
}

void tcp_server_read_data(uv_stream_t* stream, ssize_t nread, char *base)
{
	context_arg* carg = (context_arg*)stream->data;
	context_arg *srv_carg = carg->srv_carg;
	carglog(carg, L_DEBUG, "tcp server: read key=%s host=%s port=%s tls=%d nread=%zd eof=%d reset=%d aborted=%d\n", carg->key, carg->host, carg->port, carg->tls, nread, (nread == UV_EOF), (nread == UV_ECONNRESET), (nread == UV_ECONNABORTED));
	(srv_carg->read_counter)++;
	carg->read_time_finish = setrtime();
	if (!carg->no_metric)
		entrypoint_read_metrics_throttled_push(srv_carg, carg, "tcp", 1, srv_carg->key);

	if (nread == 0)
		return;
	else if (nread == UV_EOF)
	{
		tcp_server_begin_shutdown(carg);
		return;
	}
	else if (nread == UV_ECONNRESET || nread == UV_ECONNABORTED)
	{
		tcp_server_close_client(carg);
		return;
	}

	if (nread < 0)
		return;

	if (!carg->full_body)
		carg->full_body = string_init(carg->buffer_request_size ? carg->buffer_request_size : 1024);

	if (base && nread > 0)
	{
		size_t new_len = carg->full_body->l + (size_t)nread;

		if (carg->handler_otlp_grpc && http2_server_grpc_full_body_overlimit(carg, new_len))
		{
			carglog(carg, L_DEBUG, "tcp server: otlp_grpc recv cap exceeded key=%s host=%s port=%s tls=%d pending_write=%d body=%zu\n",
				carg->key, carg->host, carg->port, carg->tls, carg->http_write_pending, new_len);
			tcp_server_close_client(carg);
			return;
		}
		srv_carg->read_bytes_counter += nread;
		string_cat(carg->full_body, base, nread);
	}

	tcp_server_try_dispatch(carg);
}

void tcp_server_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
	tcp_server_read_data(stream, nread, buf ? buf->base : NULL);
}

void tls_server_read(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf)
{
	context_arg* carg = stream->data;
	context_arg *srv_carg = carg->srv_carg;
	carglog(carg, L_DEBUG, "tcp server: TLS read key=%s host=%s port=%s nread=%zd closing=%d handshake_done=%d\n", carg->key, carg->host, carg->port, nread, uv_is_closing((uv_handle_t*)&carg->client), carg->tls_handshake_done);
	(srv_carg->tls_read_counter)++;
	carg->tls_read_time_finish = setrtime();

	if (nread <= 0)
	{
		tcp_server_read(stream, nread, 0);
		return;
	}

	carg->tls_read_bytes_counter += nread;

	BIO_write(carg->rbio, buf->base, nread);
	int handshaked = do_tls_handshake_server(carg);
	if (handshaked >= 0) {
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
			tcp_server_read_data(stream, buffer->l, buffer->s);
		}
		else {
			int err = SSL_get_error(carg->ssl, read_size);
			int need_shutdown = tls_io_check_shutdown_need(carg, err, read_size);
			if (need_shutdown == 1) {
				do_tls_shutdown(carg, carg->ssl);
				tcp_server_begin_shutdown(carg);
			} else if (need_shutdown == -1) {
				tcp_server_begin_shutdown(carg);
			}
		}
		string_free(buffer);
	}
	else {
		tcp_server_begin_shutdown(carg);
	}
}

void tls_server_alloc(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf)
{
	context_arg* carg = handle->data;
	carg->user_read_buf.base = 0;
	carg->user_read_buf.len = 0;
	tcp_alloc(handle, suggested_size, &carg->user_read_buf);
	buf->base = carg->ssl_read_buffer;
	buf->len = sizeof(carg->ssl_read_buffer);
}

void tcp_server_connected(uv_stream_t* stream, int status) 
{
	context_arg* srv_carg = stream->data;

	if (status != 0)
		return;

	context_arg *carg = malloc(sizeof(*carg));
	memcpy(carg, srv_carg, sizeof(context_arg));
	carg_inherited_uv_reset(carg);
	/* Own independent sink arrays; do not share listener heap with clients. */
	carg_accept_dup_log_channels(carg, srv_carg);
	carglog(carg, L_DEBUG, "tcp server: accepted client key=%s host=%s port=%s tls=%d\n", carg->key, carg->host, carg->port, carg->tls);
	(srv_carg->conn_counter)++;

	uv_tcp_init(carg->loop, &carg->client);

	carg->srv_carg = srv_carg;
	carg->client.data = carg;
	carg->curr_ttl = carg->ttl;
	carg->http2_server = NULL;
	carg->http2_out_pending = NULL;
	carg->full_body = NULL;

	if (uv_tcp_nodelay(&carg->client, 1)) {
		tcp_server_close_client(carg);
		return;
	}

	if (uv_accept(stream, (uv_stream_t*)&carg->client)) {
		tcp_server_close_client(carg);
		return;
	}

	if (!check_ip_port((uv_tcp_t*)&carg->client, carg))
	{
		access_log_denied_tcp((uv_tcp_t *)&carg->client, srv_carg);
		tcp_server_close_client(carg);
		return;
	}

	authorize_peer_capture(carg);

	carg->read_time = setrtime();
	carg->shutdown_time = (r_time){0, 0};
	carg->shutdown_time_finish = (r_time){0, 0};
	carg->close_time = (r_time){0, 0};
	carg->close_time_finish = (r_time){0, 0};
	carg->http_write_pending = 0;
	carg->http_close_after_response = 1;
	http_entrypoint_reset_request_state(carg);
	if (carg->tls)
	{
		carg->tls_read_time = setrtime();
		server_tcp_create_tls_client(carg);
		//do_tls_handshake_server(carg);

		if (uv_read_start((uv_stream_t*)&carg->client, tls_server_alloc, tls_server_read)) {
			tcp_server_close_client(carg);
			return;
		}
	}
	else
	{
		if (uv_read_start((uv_stream_t*)&carg->client, tcp_alloc, tcp_server_read)) {
			tcp_server_close_client(carg);
			return;
		}
	}
}

static void tcp_entrypoint_server_closed(uv_handle_t *handle)
{
	context_arg *carg = handle->data;
	if (carg && carg->threads && carg->loop)
		uv_stop(carg->loop);
}

static void tcp_entrypoint_stop_async_cb(uv_async_t *handle)
{
	context_arg *carg = handle->data;
	if (!carg || uv_is_closing((uv_handle_t *)&carg->server))
		return;
	uv_close((uv_handle_t *)&carg->server, tcp_entrypoint_server_closed);
}

/* Close the listening socket and drain the close so caller may carg_free safely.
 * Must not UV_RUN_DEFAULT: loop is often the shared main loop. */
static void tcp_server_setup_fail_closed(uv_handle_t *handle)
{
	context_arg *carg = handle ? handle->data : NULL;
	if (carg)
		carg->running = -2;
}

static void tcp_server_setup_abort(context_arg *srv_carg)
{
	unsigned i;

	if (!srv_carg || !srv_carg->loop)
		return;
	if (!srv_carg->server.loop || uv_is_closing((uv_handle_t *)&srv_carg->server)) {
		srv_carg->running = -1;
		return;
	}
	/* Ensure close cb can signal via carg->running (not a stack flag: abandon
	 * would UAF if uv_close completed after return). */
	srv_carg->server.data = srv_carg;
	srv_carg->running = -1;
	uv_close((uv_handle_t *)&srv_carg->server, tcp_server_setup_fail_closed);
	/* Bounded: UV_RUN_ONCE can block forever while entrypoint_stop_async is
	 * still live on the threaded loop. Close cbs run under UV_RUN_NOWAIT. */
	for (i = 0; i < 64 && srv_carg->running != -2; ++i)
		uv_run(srv_carg->loop, UV_RUN_NOWAIT);
	if (srv_carg->running != -2)
		carglog(srv_carg, L_ERROR, "tcp server: setup abort close incomplete for '%s:%d'\n",
			srv_carg->host, srv_carg->numport);
	srv_carg->running = -1;
}

static int tcp_server_setup(context_arg *srv_carg, uv_loop_t *loop)
{
	struct sockaddr_in addr;
	int rc;

	srv_carg->loop = loop;
	/* Do not clear loop_allocated: tcp_server_run owns a malloc'd loop. */

	/* Fail before uv_tcp_init: otherwise carg_free leaves an active handle in
	 * the loop and later uv_run / uv_timer_init corrupt the freed context_arg. */
	if (srv_carg->tls) {
		rc = tls_context_init(srv_carg, SSLMODE_SERVER, srv_carg->tls_verify, srv_carg->tls_ca_file,
				      srv_carg->tls_cert_file, srv_carg->tls_key_file, NULL, srv_carg->rev.crl_file);
		if (!rc) {
			srv_carg->running = -1;
			return 0;
		}
	}

	if (uv_ip4_addr(srv_carg->host, srv_carg->numport, &addr)) {
		carglog(srv_carg, L_FATAL, "tcp server: invalid address '%s:%d'\n", srv_carg->host, srv_carg->numport);
		srv_carg->running = -1;
		return 0;
	}

	rc = uv_tcp_init_ex(srv_carg->loop, &srv_carg->server, AF_INET);
	if (rc) {
		carglog(srv_carg, L_FATAL, "tcp server: uv_tcp_init_ex '%s:%d' failed: %s\n",
			srv_carg->host, srv_carg->numport, uv_strerror(rc));
		srv_carg->running = -1;
		return 0;
	}
	srv_carg->server.data = srv_carg;

	{
		uv_os_fd_t fd;
		int on = 1;

		uv_fileno((uv_handle_t *)&srv_carg->server, &fd);
		setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on));
	}

	if ((rc = uv_tcp_bind(&srv_carg->server, (const struct sockaddr *)&addr, 0))) {
		carglog(srv_carg, L_FATAL, "tcp server: bind '%s:%d' failed: %s\n",
			srv_carg->host, srv_carg->numport, uv_strerror(rc));
		tcp_server_setup_abort(srv_carg);
		return 0;
	}

	if ((rc = uv_tcp_nodelay(&srv_carg->server, 1))) {
		carglog(srv_carg, L_FATAL, "tcp server: nodelay '%s:%d' failed: %s\n",
			srv_carg->host, srv_carg->numport, uv_strerror(rc));
		tcp_server_setup_abort(srv_carg);
		return 0;
	}

	if ((rc = uv_listen((uv_stream_t *)&srv_carg->server, 1024, tcp_server_connected))) {
		carglog(srv_carg, L_FATAL, "tcp server: listen '%s:%d' failed: %s\n",
			srv_carg->host, srv_carg->numport, uv_strerror(rc));
		tcp_server_setup_abort(srv_carg);
		return 0;
	}

	srv_carg->running = 1;
	return 1;
}

void tcp_server_run(void *passarg) {
	context_arg *srv_carg = passarg;
	unsigned i;

	srv_carg->loop = malloc(sizeof *srv_carg->loop);
	srv_carg->loop_allocated = 1;
	uv_loop_init(srv_carg->loop);
	uv_async_init(srv_carg->loop, &srv_carg->entrypoint_stop_async, tcp_entrypoint_stop_async_cb);
	srv_carg->entrypoint_stop_async.data = srv_carg;
	srv_carg->entrypoint_stop_async_ready = 1;

	if (!tcp_server_setup(srv_carg, srv_carg->loop))
		goto done;

	/* Insert only after listen succeeds so setup-fail carg_free is not a UAF
	 * against ac->entrypoints (init used to insert before the thread ran). */
	alligator_ht_insert(ac->entrypoints, &(srv_carg->context_node), srv_carg, tommy_strhash_u32(0, srv_carg->key));

	uv_run(srv_carg->loop, UV_RUN_DEFAULT);

done:
	if (srv_carg->entrypoint_stop_async_ready && !uv_is_closing((uv_handle_t *)&srv_carg->entrypoint_stop_async))
		uv_close((uv_handle_t *)&srv_carg->entrypoint_stop_async, NULL);
	for (i = 0; i < 64; ++i) {
		if (!uv_loop_alive(srv_carg->loop))
			break;
		uv_run(srv_carg->loop, UV_RUN_NOWAIT);
	}
	carg_free(srv_carg);
}

int tcp_server_init(uv_loop_t *loop, const char* ip, int port, uint8_t tls, context_arg *import_carg)
{
	for (uint64_t i = 0; i < import_carg->threads; ++i) {
		context_arg* srv_carg = NULL;
		if (import_carg) {
			srv_carg = carg_copy(import_carg);
		} else {
			srv_carg = calloc(1, sizeof(context_arg));
		}

		srv_carg->numport = port;
		strlcpy(srv_carg->host, ip, HOSTHEADER_SIZE);

		srv_carg->tls = tls;

		entrypoint_carg_replace_key(srv_carg, "tcp:%" PRIu64 ":%s:%u", i, srv_carg->host, port);
		carglog(srv_carg, L_INFO, "tcp server: listening host=%s port=%d tls=%d\n", srv_carg->host, port, tls);

		/* entrypoints insert happens in tcp_server_run after setup succeeds */
		uv_thread_create(&srv_carg->thread, tcp_server_run, srv_carg);
	}
	if (!import_carg->threads) {
		context_arg* srv_carg = NULL;
		if (import_carg) {
			srv_carg = carg_copy(import_carg);
		} else {
			srv_carg = calloc(1, sizeof(context_arg));
		}

		srv_carg->numport = port;
		strlcpy(srv_carg->host, ip, HOSTHEADER_SIZE);

		srv_carg->tls = tls;

		entrypoint_carg_replace_key(srv_carg, "tcp:0:%s:%u", srv_carg->host, port);
		carglog(srv_carg, L_INFO, "tcp server: listening host=%s port=%d tls=%d\n", srv_carg->host, port, tls);

		if (tcp_server_setup(srv_carg, loop))
			alligator_ht_insert(ac->entrypoints, &(srv_carg->context_node), srv_carg, tommy_strhash_u32(0, srv_carg->key));
		else
			carg_free(srv_carg);
	}
	return 1;
}

static void tcp_entrypoint_server_closed_default(uv_handle_t *handle)
{
	context_arg *carg = handle->data;
	carg_free(carg);
}

void tcp_server_stop(const char* ip, int port)
{
	context_arg **matches = NULL;
	size_t n = entrypoint_collect_transport("tcp", ip, (uint16_t)port, &matches);
	size_t i;

	for (i = 0; i < n; ++i) {
		context_arg *carg = matches[i];
		if (!carg)
			continue;
		alligator_ht_remove_existing(ac->entrypoints, &(carg->context_node));
		if (carg->threads && carg->entrypoint_stop_async_ready)
			uv_async_send(&carg->entrypoint_stop_async);
		else if (!uv_is_closing((uv_handle_t *)&carg->server))
			uv_close((uv_handle_t *)&carg->server, tcp_entrypoint_server_closed_default);
	}

	free(matches);
}

//int main()
//{
//	context_arg* carg = tcp_server_init(uv_default_loop(), "0.0.0.0", 444, 1);
//	uv_run(uv_default_loop(), UV_RUN_DEFAULT);
//}
