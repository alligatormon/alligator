#include "parsers/otlp_grpc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <uv.h>

#include "common/auth.h"
#include "common/authorize.h"
#include "common/gzip.h"
#include "common/http_limit.h"
#include "common/http2_grpc.h"
#include "common/logs.h"
#include "common/protobuf_wire.h"
#include "metric/labels.h"
#include "metric/metric_types.h"
#include "metric/namespace.h"

void http_get_auth_data(http_reply_data *hr_data, char *auth_header);
#include "parsers/http_proto.h"
#include "parsers/otlp.h"
#include "parsers/otlp_traces.h"
#include "main.h"

static void otlp_grpc_metric(context_arg *carg, const char *name, const char *l1, const char *v1,
	const char *l2, const char *v2)
{
	alligator_ht *lbl;
	uint64_t one = 1;

	if (!carg || !name)
		return;
	lbl = alligator_ht_init(NULL);
	if (l1 && v1)
		labels_hash_insert_nocache(lbl, (char *)l1, (char *)v1);
	if (l2 && v2)
		labels_hash_insert_nocache(lbl, (char *)l2, (char *)v2);
	namespace_metric_family_set(NULL, carg, name, METRIC_TYPE_COUNTER, NULL);
	metric_update((char *)name, lbl, &one, DATATYPE_UINT, carg);
}

static int content_type_ok(const char *ct)
{
	if (!ct || !ct[0])
		return 0;
	if (!strncasecmp(ct, "application/grpc", 16)) {
		char c = ct[16];
		if (c == '\0' || c == '+' || c == ';')
			return 1;
	}
	return 0;
}

static void set_status(int *grpc_status, char *status_msg, size_t n, int code, const char *msg)
{
	if (grpc_status)
		*grpc_status = code;
	if (status_msg && n) {
		if (msg)
			snprintf(status_msg, n, "%s", msg);
		else
			status_msg[0] = '\0';
	}
}

static string *partial_success_response(uint64_t rejected)
{
	string *inner;
	string *out;

	if (!rejected)
		return string_init(1);
	inner = string_init(32);
	out = string_init(40);
	if (!inner || !out) {
		if (inner)
			string_free(inner);
		if (out)
			string_free(out);
		return NULL;
	}
	pbwire_write_tag(inner, 1, 0);
	pbwire_write_varint(inner, rejected);
	pbwire_write_field_lenmsg(out, 1, inner);
	string_free(inner);
	return out;
}

static int otlp_grpc_hdr_append(char *dst, size_t dstsz, size_t *off, const char *line, size_t line_len)
{
	if (!dst || !off || !line)
		return 0;
	if (*off + line_len >= dstsz)
		return 0;
	memcpy(dst + *off, line, line_len);
	*off += line_len;
	dst[*off] = '\0';
	return 1;
}

static int otlp_grpc_build_http_headers(context_arg *carg, const otlp_grpc_call *call, char *headers, size_t headers_sz,
	size_t *out_len)
{
	const char *auth_hdr_name;
	int n;
	size_t off = 0;

	if (!headers || !out_len)
		return 0;
	auth_hdr_name = (carg && carg->authorize_header_name && carg->authorize_header_name[0])
		? carg->authorize_header_name : "X-Alligator-Auth";
	n = snprintf(headers, headers_sz,
		"Authorization: %s\r\nCookie: %s\r\n%s: %s\r\n",
		(call && call->authorization) ? call->authorization : "",
		(call && call->cookie) ? call->cookie : "",
		auth_hdr_name,
		(call && call->authorize_header) ? call->authorize_header : "");
	if (n < 0 || (size_t)n >= headers_sz)
		return 0;
	off = (size_t)n;
	if (call && call->policy_headers && call->policy_headers_size)
	{
		if (!otlp_grpc_hdr_append(headers, headers_sz, &off, call->policy_headers, call->policy_headers_size))
			return 0;
	}
	*out_len = off;
	return 1;
}

static const char *otlp_grpc_http_limit_path(const char *grpc_path)
{
	if (!grpc_path)
		return NULL;
	if (!strcmp(grpc_path, OTLP_GRPC_METRICS_PATH))
		return "/v1/metrics";
	if (!strcmp(grpc_path, OTLP_GRPC_LOGS_PATH))
		return "/v1/logs";
	if (!strcmp(grpc_path, OTLP_GRPC_TRACES_PATH))
		return "/v1/traces";
	return NULL;
}

static int auth_check(context_arg *carg, const otlp_grpc_call *call, int *deny_unauth)
{
	http_reply_data hd;
	char headers[8192 + (H2_HDR_VALUE_MAX + 64) * 3];
	size_t hdr_len = 0;
	int8_t rc;

	if (deny_unauth)
		*deny_unauth = 0;
	if (!http_entrypoint_auth_configured(carg))
		return 1;

	if (!otlp_grpc_build_http_headers(carg, call, headers, sizeof(headers), &hdr_len))
		return 0;
	memset(&hd, 0, sizeof(hd));
	hd.headers = headers;
	hd.headers_size = hdr_len;
	hd.method = HTTP_METHOD_POST;
	hd.uri = (char *)(call->path ? call->path : "/");
	http_get_auth_data(&hd, carg->auth_header ? carg->auth_header : "Authorization");
	rc = http_check_auth(carg, &hd);
	if (hd.auth_basic)
		free(hd.auth_basic);
	if (hd.auth_bearer)
		free(hd.auth_bearer);
	if (hd.auth_other)
		free(hd.auth_other);
	if (hd.authorize_cookie)
		free(hd.authorize_cookie);
	if (hd.authorize_header)
		free(hd.authorize_header);
	if (rc >= 1)
		return 1;
	if (deny_unauth)
		*deny_unauth = (rc < 0);
	return 0;
}

static int limit_check(context_arg *carg, const otlp_grpc_call *call)
{
	http_reply_data hd;
	char headers[8192 + (H2_HDR_VALUE_MAX + 64) * 3];
	size_t hdr_len = 0;
	const char *alt;

	if (!carg || !carg->http_limit)
		return 1;
	if (!otlp_grpc_build_http_headers(carg, call, headers, sizeof(headers), &hdr_len))
		return 0;
	memset(&hd, 0, sizeof(hd));
	hd.method = HTTP_METHOD_POST;
	hd.uri = (char *)(call->path ? call->path : "/");
	hd.headers = headers;
	hd.headers_size = hdr_len;
	alt = otlp_grpc_http_limit_path(call->path);
	return http_limit_check_paths(carg, &hd, alt, uv_hrtime(), NULL);
}

void otlp_grpc_export(context_arg *carg, const otlp_grpc_call *call, int *grpc_status,
	char *status_msg, size_t status_msg_size, string **resp)
{
	const char *signal = "unknown";
	const char *payload;
	size_t payload_len;
	char *inflated = NULL;
	uint64_t ok = 0;
	uint64_t bad = 0;
	int parsed = 0;
	int unauth = 0;
	size_t max_recv;
	size_t max_inflate;
	context_arg *mc;

	if (resp)
		*resp = NULL;
	set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_OK, NULL);

	mc = carg ? carg : (ac ? ac->system_carg : NULL);
	if (!mc || !call) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_UNAVAILABLE, "no context");
		return;
	}

	max_recv = (carg && carg->grpc_max_recv) ? carg->grpc_max_recv : GZIP_MAX_COMPRESSED_DEFAULT;
	max_inflate = (carg && carg->grpc_max_inflate) ? carg->grpc_max_inflate : GZIP_MAX_INFLATED_DEFAULT;

	if (!call->method || strcasecmp(call->method, "POST")) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_INVALID_ARGUMENT, "POST required");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "3");
		return;
	}
	if (!call->path ||
	    (strcmp(call->path, OTLP_GRPC_METRICS_PATH) &&
	     strcmp(call->path, OTLP_GRPC_LOGS_PATH) &&
	     strcmp(call->path, OTLP_GRPC_TRACES_PATH))) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_UNIMPLEMENTED, "unknown method");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "12");
		return;
	}
	if (!strcmp(call->path, OTLP_GRPC_METRICS_PATH))
		signal = "metrics";
	else if (!strcmp(call->path, OTLP_GRPC_LOGS_PATH))
		signal = "logs";
	else
		signal = "traces";

	if (!content_type_ok(call->content_type)) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_INVALID_ARGUMENT, "content-type");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "3");
		return;
	}

	if (carg && carg->http_limit_config_error) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_FAILED_PRECONDITION, "limit config");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "9");
		return;
	}

	if (!auth_check(carg, call, &unauth)) {
		set_status(grpc_status, status_msg, status_msg_size,
			unauth ? GRPC_STATUS_UNAUTHENTICATED : GRPC_STATUS_PERMISSION_DENIED, "auth");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_auth_failures_total", "signal", signal, NULL, NULL);
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status",
			unauth ? "16" : "7");
		return;
	}
	if (!limit_check(carg, call)) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_RESOURCE_EXHAUSTED, "rate limited");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "8");
		return;
	}

	if (call->body_len > max_recv) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_RESOURCE_EXHAUSTED, "message too large");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "8");
		return;
	}

	payload = call->body;
	payload_len = call->body_len;
	if (call->compressed) {
		if (!call->grpc_encoding || !call->grpc_encoding[0] || strcasecmp(call->grpc_encoding, "gzip")) {
			set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_UNIMPLEMENTED, "grpc-encoding");
			otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "12");
			return;
		}
		if (gzip_inflate_alloc(call->body, call->body_len, max_recv, max_inflate, &inflated, &payload_len) != 0) {
			set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_INVALID_ARGUMENT, "gzip");
			otlp_grpc_metric(mc, "alligator_otlp_grpc_gzip_total", "result", "fail", NULL, NULL);
			otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "3");
			return;
		}
		payload = inflated;
		otlp_grpc_metric(mc, "alligator_otlp_grpc_gzip_total", "result", "ok", NULL, NULL);
	} else if (call->grpc_encoding && call->grpc_encoding[0] &&
		   strcasecmp(call->grpc_encoding, "identity") &&
		   strcasecmp(call->grpc_encoding, "gzip")) {
		/* Uncompressed payload may still advertise an encoding we do not implement. */
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_UNIMPLEMENTED, "grpc-encoding");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "12");
		return;
	}

	if (!payload_len)
		parsed = 1;
	else if (!payload)
		parsed = 0;
	else if (!strcmp(signal, "metrics"))
		parsed = otlp_ingest_resource_metrics_protobuf(payload, payload_len, mc, &ok, &bad);
	else if (!strcmp(signal, "logs"))
		parsed = otlp_ingest_resource_logs_protobuf(payload, payload_len, mc, &ok, &bad);
	else
		parsed = otlp_traces_ingest_protobuf_rpc(payload, payload_len, mc, &ok, &bad);

	free(inflated);

	if (parsed <= 0) {
		set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_INVALID_ARGUMENT, "protobuf");
		otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "3");
		return;
	}

	if (resp)
		*resp = partial_success_response(bad);
	set_status(grpc_status, status_msg, status_msg_size, GRPC_STATUS_OK, NULL);
	otlp_grpc_metric(mc, "alligator_otlp_grpc_requests_total", "signal", signal, "status", "0");
	otlp_grpc_metric(mc, "alligator_otlp_grpc_items_total", "signal", signal, "result", "ok");
	(void)ok;
}
