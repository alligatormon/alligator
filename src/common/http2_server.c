#include "common/http2_server.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common/authorize.h"
#include "common/gzip.h"
#include "common/http_limit.h"
#include "common/http2_grpc.h"
#include "common/logs.h"
#include "metric/labels.h"
#include "metric/metric_types.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "parsers/otlp_grpc.h"

#define H2_ERR_PROTOCOL 0x1
#define H2_ERR_FLOW 0x3
#define H2_ERR_FRAME_SIZE 0x6
#define H2_ERR_COMPRESSION 0x9
#define H2_MAX_HEADER_BLOCK 65536u

typedef struct h2_stream {
	uint32_t id;
	uint8_t open;
	uint8_t headers_done;
	uint8_t end_stream;
	uint8_t hdr_oversize;
	int64_t recv_window;
	char method[16];
	char path[256];
	char content_type[80];
	char grpc_encoding[32];
	char authorization[H2_HDR_VALUE_MAX + 1];
	char cookie[512];
	char authorize_header[H2_HDR_VALUE_MAX + 1];
	string *policy_headers;
	string *data;
} h2_stream;

typedef struct h2_server_conn {
	uint8_t preface_ok;
	uint8_t settings_sent;
	uint8_t closing;
	uint32_t last_stream;
	uint32_t peer_max_frame;
	int64_t conn_recv_window;
	int64_t conn_recv_consumed;
	hpack_dtable dtable;
	h2_stream streams[H2_SERVER_MAX_STREAMS];
	string *hdr_block;
	uint32_t hdr_sid;
	uint8_t hdr_end_stream;
	uint8_t hdr_active;
} h2_server_conn;

static void h2_metric(context_arg *carg, const char *name)
{
	alligator_ht *lbl;
	uint64_t one = 1;

	if (!carg || !name)
		return;
	lbl = alligator_ht_init(NULL);
	namespace_metric_family_set(NULL, carg, name, METRIC_TYPE_COUNTER, NULL);
	metric_update((char *)name, lbl, &one, DATATYPE_UINT, carg);
}

static h2_server_conn *h2_conn(context_arg *carg)
{
	h2_server_conn *c;

	if (!carg)
		return NULL;
	if (carg->http2_server)
		return carg->http2_server;
	c = calloc(1, sizeof(*c));
	if (!c)
		return NULL;
	c->peer_max_frame = H2_DEFAULT_MAX_FRAME_SIZE;
	c->conn_recv_window = H2_SERVER_INIT_WINDOW;
	carg->http2_server = c;
	h2_metric(carg, "alligator_otlp_grpc_connections_total");
	return c;
}

static h2_stream *h2_stream_get(h2_server_conn *c, uint32_t id, int create)
{
	size_t i;
	h2_stream *free_slot = NULL;

	for (i = 0; i < H2_SERVER_MAX_STREAMS; i++) {
		if (c->streams[i].open && c->streams[i].id == id)
			return &c->streams[i];
		if (!c->streams[i].open && !free_slot)
			free_slot = &c->streams[i];
	}
	if (!create || !free_slot)
		return NULL;
	memset(free_slot, 0, sizeof(*free_slot));
	free_slot->id = id;
	free_slot->open = 1;
	free_slot->recv_window = H2_SERVER_INIT_WINDOW;
	free_slot->data = string_init(256);
	return free_slot;
}

static void h2_stream_close(h2_stream *st)
{
	if (!st)
		return;
	if (st->data)
		string_free(st->data);
	if (st->policy_headers)
		string_free(st->policy_headers);
	memset(st, 0, sizeof(*st));
}

static void h2_send_settings(string *out)
{
	uint8_t payload[18];
	uint32_t conn_extra;

	/* MAX_CONCURRENT_STREAMS, INITIAL_WINDOW_SIZE, MAX_FRAME_SIZE */
	payload[0] = 0; payload[1] = 3;
	h2_put_u32(payload + 2, H2_SERVER_MAX_STREAMS);
	payload[6] = 0; payload[7] = 4;
	h2_put_u32(payload + 8, H2_SERVER_INIT_WINDOW);
	payload[12] = 0; payload[13] = 5;
	h2_put_u32(payload + 14, H2_DEFAULT_MAX_FRAME_SIZE);
	h2_append_frame(out, H2_FRAME_SETTINGS, 0, 0, payload, sizeof(payload));

	conn_extra = H2_SERVER_INIT_WINDOW - H2_DEFAULT_WINDOW_SIZE;
	h2_put_u32(payload, conn_extra);
	h2_append_frame(out, H2_FRAME_WINDOW_UPDATE, 0, 0, payload, 4);
}

static void h2_send_goaway(string *out, uint32_t last, uint32_t err)
{
	uint8_t payload[8];

	h2_put_u32(payload, last);
	h2_put_u32(payload + 4, err);
	h2_append_frame(out, H2_FRAME_GOAWAY, 0, 0, payload, sizeof(payload));
}

typedef struct h2_hdr_ctx {
	h2_stream *st;
	context_arg *carg;
} h2_hdr_ctx;

static int h2_name_eq(const char *name, size_t nlen, const char *want)
{
	size_t i;
	size_t wlen;

	if (!name || !want)
		return 0;
	wlen = strlen(want);
	if (nlen != wlen)
		return 0;
	for (i = 0; i < nlen; i++) {
		unsigned char a = (unsigned char)name[i];
		unsigned char b = (unsigned char)want[i];
		if (a >= 'A' && a <= 'Z')
			a = (unsigned char)(a - 'A' + 'a');
		if (b >= 'A' && b <= 'Z')
			b = (unsigned char)(b - 'A' + 'a');
		if (a != b)
			return 0;
	}
	return 1;
}

static int h2_meta_value_safe(const char *value, size_t vlen)
{
	size_t i;

	for (i = 0; i < vlen; i++) {
		char c = value[i];

		if (c == '\r' || c == '\n' || c == '\0')
			return 0;
	}
	return 1;
}

static int h2_policy_header_wanted(context_arg *carg, const char *name, size_t nlen)
{
	uint8_t i;

	if (!carg || !name || !nlen)
		return 0;
	for (i = 0; carg->authorize_binds && i < carg->authorize_bind_count; i++) {
		authorize_bind *b = &carg->authorize_binds[i];

		if (b->kind == AUTHORIZE_BIND_HEADER && b->name && h2_name_eq(name, nlen, b->name))
			return 1;
	}
	{
		char tmp[129];

		if (nlen >= sizeof(tmp))
			return 0;
		memcpy(tmp, name, nlen);
		tmp[nlen] = '\0';
		return http_limit_policy_header_needed(carg, tmp);
	}
}

static void h2_policy_header_capture(h2_stream *st, context_arg *carg, const char *name, size_t nlen,
	const char *value, size_t vlen)
{
	char line[H2_HDR_VALUE_MAX + 160];
	int n;

	if (!st || !name || !value || !h2_meta_value_safe(value, vlen))
		return;
	if (!h2_policy_header_wanted(carg, name, nlen))
		return;
	if (vlen > H2_HDR_VALUE_MAX) {
		st->hdr_oversize = 1;
		return;
	}
	n = snprintf(line, sizeof(line), "%.*s: %.*s\r\n", (int)nlen, name, (int)vlen, value);
	if (n <= 0 || (size_t)n >= sizeof(line))
		return;
	if (!st->policy_headers)
		st->policy_headers = string_init(256);
	if (st->policy_headers)
		string_cat(st->policy_headers, line, (size_t)n);
}

static void h2_hdr_cb(void *arg, const char *name, size_t nlen, const char *value, size_t vlen)
{
	h2_hdr_ctx *ctx = arg;
	h2_stream *st;
	const char *auth_name;

	if (!ctx || !ctx->st || !name)
		return;
	st = ctx->st;
	auth_name = (ctx->carg && ctx->carg->authorize_header_name && ctx->carg->authorize_header_name[0])
		? ctx->carg->authorize_header_name : "x-alligator-auth";
	h2_policy_header_capture(st, ctx->carg, name, nlen, value, vlen);
	if (h2_name_eq(name, nlen, ":method") && vlen < sizeof(st->method)) {
		memcpy(st->method, value, vlen);
		st->method[vlen] = '\0';
	} else if (h2_name_eq(name, nlen, ":path") && vlen < sizeof(st->path)) {
		memcpy(st->path, value, vlen);
		st->path[vlen] = '\0';
	} else if (h2_name_eq(name, nlen, "content-type") && vlen < sizeof(st->content_type)) {
		memcpy(st->content_type, value, vlen);
		st->content_type[vlen] = '\0';
	} else if (h2_name_eq(name, nlen, "grpc-encoding") && vlen < sizeof(st->grpc_encoding)) {
		memcpy(st->grpc_encoding, value, vlen);
		st->grpc_encoding[vlen] = '\0';
	} else if (h2_name_eq(name, nlen, "authorization")) {
		if (vlen > H2_HDR_VALUE_MAX || !h2_meta_value_safe(value, vlen))
			st->hdr_oversize = 1;
		else {
			memcpy(st->authorization, value, vlen);
			st->authorization[vlen] = '\0';
		}
	} else if (h2_name_eq(name, nlen, "cookie")) {
		if (vlen >= sizeof(st->cookie) || !h2_meta_value_safe(value, vlen))
			st->hdr_oversize = 1;
		else {
			memcpy(st->cookie, value, vlen);
			st->cookie[vlen] = '\0';
		}
	} else if (h2_name_eq(name, nlen, auth_name)) {
		if (vlen > H2_HDR_VALUE_MAX || !h2_meta_value_safe(value, vlen))
			st->hdr_oversize = 1;
		else {
			memcpy(st->authorize_header, value, vlen);
			st->authorize_header[vlen] = '\0';
		}
	}
}

static void h2_respond(context_arg *carg, h2_stream *st, string *out)
{
	otlp_grpc_call call;
	int grpc_status = 0;
	char status_msg[128];
	string *resp = NULL;

	status_msg[0] = '\0';
	string *hdrs;
	string *framed;
	char status_buf[16];
	const char *msg;
	size_t msg_len;

	memset(&call, 0, sizeof(call));
	if (st->hdr_oversize) {
		grpc_status = GRPC_STATUS_INVALID_ARGUMENT;
		snprintf(status_msg, sizeof(status_msg), "metadata");
	} else {
		call.method = st->method;
		call.path = st->path;
		call.content_type = st->content_type;
		call.grpc_encoding = st->grpc_encoding;
		call.authorization = st->authorization;
		call.cookie = st->cookie;
		call.authorize_header = st->authorize_header;
		if (st->policy_headers && st->policy_headers->l) {
			call.policy_headers = st->policy_headers->s;
			call.policy_headers_size = st->policy_headers->l;
		}

		msg = NULL;
		msg_len = 0;
		if (st->data && st->data->l) {
			int compressed = 0;
			if (!otlp_grpc_frame_split(st->data->s, st->data->l, &compressed, &msg, &msg_len) ||
			    msg_len + 5 != st->data->l) {
				grpc_status = GRPC_STATUS_INVALID_ARGUMENT;
				snprintf(status_msg, sizeof(status_msg), "frame");
				msg = NULL;
				msg_len = 0;
			} else {
				call.compressed = compressed;
				call.body = msg;
				call.body_len = msg_len;
				otlp_grpc_export(carg, &call, &grpc_status, status_msg, sizeof(status_msg), &resp);
			}
		} else {
			otlp_grpc_export(carg, &call, &grpc_status, status_msg, sizeof(status_msg), &resp);
		}
	}

	hdrs = string_init(256);
	hpack_indexed(hdrs, 8); /* :status 200 */
	hpack_literal_new_name(hdrs, "content-type", 12, "application/grpc", 16);
	hpack_literal_new_name(hdrs, "grpc-accept-encoding", 20, "gzip", 4);
	h2_append_frame(out, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS, st->id, hdrs->s, hdrs->l);
	string_free(hdrs);

	if (grpc_status == GRPC_STATUS_OK) {
		framed = otlp_grpc_frame_wrap(resp ? resp->s : NULL, resp ? resp->l : 0);
		if (framed) {
			h2_append_frame(out, H2_FRAME_DATA, 0, st->id, framed->s, framed->l);
			string_free(framed);
		}
	}
	if (resp)
		string_free(resp);

	hdrs = string_init(128);
	snprintf(status_buf, sizeof(status_buf), "%d", grpc_status);
	hpack_literal_new_name(hdrs, "grpc-status", 11, status_buf, strlen(status_buf));
	if (status_msg[0] && grpc_status != GRPC_STATUS_OK)
		hpack_literal_new_name(hdrs, "grpc-message", 12, status_msg, strlen(status_msg));
	h2_append_frame(out, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS | H2_FLAG_END_STREAM, st->id, hdrs->s, hdrs->l);
	string_free(hdrs);
	h2_metric(carg, "alligator_otlp_grpc_streams_total");
}

static int h2_apply_headers(context_arg *carg, h2_server_conn *c, uint32_t sid, string *out)
{
	h2_stream *st = h2_stream_get(c, sid, 0);
	h2_hdr_ctx ctx;

	if (!st || !c->hdr_block)
		return -1;
	ctx.st = st;
	ctx.carg = carg;
	if (!hpack_decode_block((const uint8_t *)c->hdr_block->s, c->hdr_block->l, h2_hdr_cb, &ctx, &c->dtable))
		return -1;
	st->headers_done = 1;
	if (c->hdr_end_stream)
		st->end_stream = 1;
	if (st->end_stream) {
		h2_respond(carg, st, out);
		h2_stream_close(st);
	}
	return 0;
}

static int h2_fail(h2_server_conn *c, string *out, uint32_t err)
{
	h2_send_goaway(out, c->last_stream, err);
	c->closing = 1;
	return -1;
}

size_t http2_server_grpc_full_body_limit(const context_arg *carg)
{
	size_t max_buf;

	max_buf = (carg && carg->grpc_max_recv)
		? (size_t)carg->grpc_max_recv + 65536u
		: (GZIP_MAX_COMPRESSED_DEFAULT + 65536u);
	return max_buf + H2_CLIENT_PREFACE_LEN;
}

int http2_server_grpc_full_body_overlimit(const context_arg *carg, size_t len)
{
	return len > http2_server_grpc_full_body_limit(carg);
}

int http2_server_feed(context_arg *carg, string *out)
{
	h2_server_conn *c;
	const uint8_t *p;
	size_t len;
	size_t off = 0;

	if (!carg || !out || !carg->full_body)
		return 0;
	c = h2_conn(carg);
	if (!c)
		return -1;
	if (c->closing)
		return -1;

	if (http2_server_grpc_full_body_overlimit(carg, carg->full_body->l))
		return h2_fail(c, out, H2_ERR_FRAME_SIZE);

	p = (const uint8_t *)carg->full_body->s;
	len = carg->full_body->l;

	if (!c->preface_ok) {
		if (len < H2_CLIENT_PREFACE_LEN)
			return 0;
		if (memcmp(p, H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN) != 0)
			return h2_fail(c, out, H2_ERR_PROTOCOL);
		c->preface_ok = 1;
		off = H2_CLIENT_PREFACE_LEN;
		if (!c->settings_sent) {
			h2_send_settings(out);
			c->settings_sent = 1;
		}
	}

	while (off + 9 <= len) {
		uint32_t flen = h2_get_u24(p + off);
		uint8_t type = p[off + 3];
		uint8_t flags = p[off + 4];
		uint32_t sid = h2_get_u32(p + off + 5) & 0x7fffffffu;
		const uint8_t *payload;
		size_t frame_total;

		if (flen > H2_DEFAULT_MAX_FRAME_SIZE)
			return h2_fail(c, out, H2_ERR_FRAME_SIZE);
		frame_total = 9 + flen;
		if (off + frame_total > len)
			break;
		payload = p + off + 9;

		/* A header block is HEADERS followed only by CONTINUATION. */
		if (c->hdr_active && type != H2_FRAME_CONTINUATION)
			return h2_fail(c, out, H2_ERR_PROTOCOL);

		if (type == H2_FRAME_SETTINGS) {
			if (sid != 0 || (flen % 6) != 0)
				return h2_fail(c, out, H2_ERR_PROTOCOL);
			if (!(flags & H2_FLAG_ACK)) {
				uint32_t i;
				for (i = 0; i + 6 <= flen; i += 6) {
					uint16_t id = (uint16_t)((payload[i] << 8) | payload[i + 1]);
					uint32_t val = h2_get_u32(payload + i + 2);
					if (id == 5 && val >= 16384 && val <= 16777215)
						c->peer_max_frame = val;
				}
				h2_append_frame(out, H2_FRAME_SETTINGS, H2_FLAG_ACK, 0, NULL, 0);
			}
		} else if (type == H2_FRAME_PING) {
			if (sid != 0 || flen != 8)
				return h2_fail(c, out, H2_ERR_FRAME_SIZE);
			if (!(flags & H2_FLAG_ACK))
				h2_append_frame(out, H2_FRAME_PING, H2_FLAG_ACK, 0, payload, 8);
		} else if (type == H2_FRAME_WINDOW_UPDATE) {
			/* Peer grants us send credit. Responses are small; ignore. */
			if (flen != 4)
				return h2_fail(c, out, H2_ERR_FRAME_SIZE);
		} else if (type == H2_FRAME_RST_STREAM) {
			h2_stream *st;
			if (sid == 0 || flen != 4)
				return h2_fail(c, out, H2_ERR_PROTOCOL);
			st = h2_stream_get(c, sid, 0);
			if (st)
				h2_stream_close(st);
		} else if (type == H2_FRAME_GOAWAY) {
			c->closing = 1;
			off += frame_total;
			break;
		} else if (type == H2_FRAME_HEADERS || type == H2_FRAME_CONTINUATION) {
			const uint8_t *block = payload;
			uint32_t blen = flen;
			h2_stream *st;

			if (type == H2_FRAME_HEADERS) {
				int trailers = 0;

				if (sid == 0 || (sid & 1) == 0)
					return h2_fail(c, out, H2_ERR_PROTOCOL);
				st = h2_stream_get(c, sid, 0);
				if (st && st->headers_done) {
					/* Request trailers reuse the stream id and must close it. */
					if (!(flags & H2_FLAG_END_STREAM))
						return h2_fail(c, out, H2_ERR_PROTOCOL);
					trailers = 1;
				} else if (sid <= c->last_stream) {
					return h2_fail(c, out, H2_ERR_PROTOCOL);
				}
				if (flags & H2_FLAG_PADDED) {
					uint8_t pad;
					if (blen < 1)
						return h2_fail(c, out, H2_ERR_PROTOCOL);
					pad = block[0];
					block++;
					blen--;
					if (pad > blen)
						return h2_fail(c, out, H2_ERR_PROTOCOL);
					blen -= pad;
				}
				if (flags & H2_FLAG_PRIORITY) {
					if (blen < 5)
						return h2_fail(c, out, H2_ERR_PROTOCOL);
					block += 5;
					blen -= 5;
				}
				if (!trailers) {
					st = h2_stream_get(c, sid, 1);
					if (!st) {
						uint8_t rst[4];
						h2_put_u32(rst, 0x7); /* REFUSED_STREAM */
						h2_append_frame(out, H2_FRAME_RST_STREAM, 0, sid, rst, 4);
						h2_metric(carg, "alligator_otlp_grpc_drops_total");
						off += frame_total;
						continue;
					}
					c->last_stream = sid;
				}
				if (c->hdr_block)
					string_free(c->hdr_block);
				c->hdr_block = string_init(blen + 1);
				c->hdr_sid = sid;
				c->hdr_end_stream = (flags & H2_FLAG_END_STREAM) ? 1 : 0;
				c->hdr_active = 1;
			} else {
				if (!c->hdr_active || sid != c->hdr_sid)
					return h2_fail(c, out, H2_ERR_PROTOCOL);
			}
			if (!c->hdr_block || c->hdr_block->l + blen > H2_MAX_HEADER_BLOCK)
				return h2_fail(c, out, H2_ERR_COMPRESSION);
			if (blen)
				string_cat(c->hdr_block, (char *)block, blen);
			if (flags & H2_FLAG_END_HEADERS) {
				if (h2_apply_headers(carg, c, sid, out) != 0)
					return h2_fail(c, out, H2_ERR_COMPRESSION);
				string_free(c->hdr_block);
				c->hdr_block = NULL;
				c->hdr_active = 0;
			}
		} else if (type == H2_FRAME_DATA) {
			h2_stream *st;
			const uint8_t *data = payload;
			uint32_t dlen = flen;
			size_t max_recv = carg->grpc_max_recv ? carg->grpc_max_recv : GZIP_MAX_COMPRESSED_DEFAULT;

			if (sid == 0)
				return h2_fail(c, out, H2_ERR_PROTOCOL);
			st = h2_stream_get(c, sid, 0);
			if (!st || !st->headers_done)
				return h2_fail(c, out, H2_ERR_PROTOCOL);
			if (flags & H2_FLAG_PADDED) {
				uint8_t pad;
				if (dlen < 1)
					return h2_fail(c, out, H2_ERR_PROTOCOL);
				pad = data[0];
				data++;
				dlen--;
				if (pad > dlen)
					return h2_fail(c, out, H2_ERR_PROTOCOL);
				dlen -= pad;
			}
			if ((int64_t)flen > c->conn_recv_window || (int64_t)flen > st->recv_window)
				return h2_fail(c, out, H2_ERR_FLOW);
			c->conn_recv_window -= flen;
			st->recv_window -= flen;
			c->conn_recv_consumed += flen;
			if (st->data->l + dlen > max_recv + 5) {
				h2_metric(carg, "alligator_otlp_grpc_drops_total");
				return h2_fail(c, out, H2_ERR_FRAME_SIZE);
			}
			if (dlen)
				string_cat(st->data, (char *)data, dlen);
			if (c->conn_recv_consumed >= H2_SERVER_INIT_WINDOW / 2) {
				uint8_t wu[4];
				h2_put_u32(wu, (uint32_t)c->conn_recv_consumed);
				h2_append_frame(out, H2_FRAME_WINDOW_UPDATE, 0, 0, wu, 4);
				c->conn_recv_window += c->conn_recv_consumed;
				c->conn_recv_consumed = 0;
			}
			if (st->recv_window < (int64_t)(H2_SERVER_INIT_WINDOW / 2)) {
				uint8_t wu[4];
				uint32_t inc = (uint32_t)(H2_SERVER_INIT_WINDOW - st->recv_window);
				h2_put_u32(wu, inc);
				h2_append_frame(out, H2_FRAME_WINDOW_UPDATE, 0, sid, wu, 4);
				st->recv_window += inc;
			}
			if (flags & H2_FLAG_END_STREAM) {
				st->end_stream = 1;
				h2_respond(carg, st, out);
				h2_stream_close(st);
			}
		} else if (type == H2_FRAME_PRIORITY) {
			if (flen != 5)
				return h2_fail(c, out, H2_ERR_FRAME_SIZE);
		} else if (type == H2_FRAME_PUSH_PROMISE) {
			return h2_fail(c, out, H2_ERR_PROTOCOL);
		}

		off += frame_total;
	}

	if (off) {
		size_t remain = len - off;
		if (remain)
			memmove(carg->full_body->s, carg->full_body->s + off, remain);
		carg->full_body->l = remain;
		if (carg->full_body->s)
			carg->full_body->s[remain] = '\0';
	}
	return c->closing ? -1 : 0;
}

void http2_server_goaway(context_arg *carg, string *out)
{
	h2_server_conn *c = carg ? carg->http2_server : NULL;

	if (!out)
		return;
	h2_send_goaway(out, c ? c->last_stream : 0, 0);
	if (c)
		c->closing = 1;
}

void http2_server_free(context_arg *carg)
{
	h2_server_conn *c;
	size_t i;

	if (!carg || !carg->http2_server)
		return;
	c = carg->http2_server;
	for (i = 0; i < H2_SERVER_MAX_STREAMS; i++)
		h2_stream_close(&c->streams[i]);
	if (c->hdr_block)
		string_free(c->hdr_block);
	free(c);
	carg->http2_server = NULL;
}
