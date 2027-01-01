#include <ctype.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <jansson.h>
#include "parsers/otlp_traces.h"
#include "common/selector.h"
#include "common/protobuf_wire.h"
#include "common/http.h"
#include "common/url.h"
#include "common/logs.h"
#include "common/units.h"
#include "common/validator.h"
#include "common/gzip.h"
#include "common/aggregator.h"
#include "common/revocation.h"
#include "common/json_query.h"
#include "metric/namespace.h"
#include "metric/labels.h"
#include "metric/metric_types.h"
#include "events/context_arg.h"
#include "vrl/type.h"
#include "main.h"

#define OTLP_TRACES_KEY_MAX 256
#define OTLP_TRACES_VAL_MAX 1024
#define OTLP_TRACES_MAX_SPANS 10000
#define OTLP_TRACES_MAX_ATTRS 128
#define OTLP_TRACES_MAX_EVENTS 128
#define OTLP_TRACES_FORWARD_MAX 64
#define OTLP_TRACES_HIST_BUCKETS 11

static const double otlp_traces_hist_le[OTLP_TRACES_HIST_BUCKETS] = {
	0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1.0, 2.5, 5.0, 10.0
};

static const char *otlp_traces_default_labels[] = {
	"service.name", "span.name", "span.kind", "status.code"
};

static const char *otlp_traces_denied_labels[] = {
	"trace_id", "span_id", "parent_span_id", "trace.id", "span.id",
	"db.statement", "url.full", "url.query", "http.url", "http.target",
	"user.id", "enduser.id", "user_id"
};

static volatile uint64_t otlp_traces_forward_inflight;
static volatile uint64_t otlp_traces_forward_seq;
static otlp_traces_node otlp_traces_builtin;
static int otlp_traces_builtin_ready;

typedef struct otlp_traces_forward_ctx {
	uint8_t finished;
} otlp_traces_forward_ctx;

uint64_t otlp_traces_forward_inflight_get(void)
{
	return __atomic_load_n(&otlp_traces_forward_inflight, __ATOMIC_RELAXED);
}

uint64_t otlp_traces_forward_seq_get(void)
{
	return __atomic_load_n(&otlp_traces_forward_seq, __ATOMIC_RELAXED);
}

static void otlp_traces_forward_inflight_dec(void)
{
	if (otlp_traces_forward_inflight)
		__atomic_fetch_sub(&otlp_traces_forward_inflight, 1, __ATOMIC_RELAXED);
}

static void otlp_traces_sanitize_metric_name(char *name, size_t bufsz)
{
	size_t len;

	if (!name || !bufsz)
		return;
	len = strnlen(name, bufsz - 1);
	if (!len)
		return;
	if (metric_name_validator_promstatsd(name, len))
		metric_name_normalizer(name, len);
}

typedef struct otlp_span_attr {
	char key[OTLP_TRACES_KEY_MAX];
	char val[OTLP_TRACES_VAL_MAX];
} otlp_span_attr;

typedef struct otlp_span_event {
	char name[OTLP_TRACES_VAL_MAX];
	uint64_t time_nano;
	otlp_span_attr *attrs;
	size_t attrs_n;
} otlp_span_event;

typedef struct otlp_span {
	char trace_id[65];
	char span_id[33];
	char parent_span_id[33];
	char name[OTLP_TRACES_VAL_MAX];
	char kind[16];
	char status_code[16];
	char status_message[OTLP_TRACES_VAL_MAX];
	char service[OTLP_TRACES_VAL_MAX];
	uint64_t start_nano;
	uint64_t end_nano;
	double duration_s;
	int is_error;
	otlp_span_attr *attrs;
	size_t attrs_n;
	otlp_span_event *events;
	size_t events_n;
	alligator_ht *resource_lbl;
} otlp_span;

static char *otlp_traces_strcasestr(const char *haystack, const char *needle)
{
	size_t i, j, hlen, nlen;

	if (!haystack || !needle)
		return NULL;
	hlen = strlen(haystack);
	nlen = strlen(needle);
	if (!nlen)
		return (char *)haystack;
	for (i = 0; i + nlen <= hlen; i++)
	{
		for (j = 0; j < nlen; j++)
		{
			if (tolower((unsigned char)haystack[i + j]) != tolower((unsigned char)needle[j]))
				break;
		}
		if (j == nlen)
			return (char *)(haystack + i);
	}
	return NULL;
}

static void otlp_traces_sanitize_key(char *k)
{
	size_t i;

	if (!k)
		return;
	for (i = 0; k[i]; i++)
	{
		unsigned char c = (unsigned char)k[i];
		if (isalpha(c) || isdigit(c) || c == '_' || c == ':' || c == '.' || c == '-')
			continue;
		k[i] = '_';
	}
}

static void otlp_traces_bytes_to_hex(const uint8_t *p, size_t len, char *buf, size_t bufsz)
{
	static const char *hex = "0123456789abcdef";
	size_t i;

	if (!buf || !bufsz)
		return;
	buf[0] = '\0';
	if (!p || !len || bufsz < len * 2 + 1)
		return;
	for (i = 0; i < len; i++)
	{
		buf[i * 2] = hex[(p[i] >> 4) & 0xf];
		buf[i * 2 + 1] = hex[p[i] & 0xf];
	}
	buf[len * 2] = '\0';
}

static void otlp_traces_nanos_to_rfc3339(uint64_t nanos, char *buf, size_t bufsz)
{
	time_t sec = (time_t)(nanos / 1000000000ULL);
	unsigned ms = (unsigned)((nanos % 1000000000ULL) / 1000000ULL);
	struct tm tm_now;

	if (!buf || !bufsz)
		return;
#if defined(_WIN32)
	gmtime_s(&tm_now, &sec);
#else
	gmtime_r(&sec, &tm_now);
#endif
	snprintf(buf, bufsz, "%04d-%02d-%02dT%02d:%02d:%02d.%03uZ",
		tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
		tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec, ms);
}

static int otlp_traces_json_nanos(json_t *j, uint64_t *out)
{
	if (!j || !out)
		return 0;
	if (json_is_integer(j))
	{
		*out = (uint64_t)json_integer_value(j);
		return 1;
	}
	if (json_is_string(j))
	{
		const char *s = json_string_value(j);
		char *end = NULL;
		unsigned long long v;

		if (!s || !*s)
			return 0;
		v = strtoull(s, &end, 10);
		if (end == s)
			return 0;
		*out = (uint64_t)v;
		return 1;
	}
	if (json_is_real(j))
	{
		double d = json_real_value(j);
		if (d < 0)
			return 0;
		*out = (uint64_t)d;
		return 1;
	}
	return 0;
}

static int otlp_traces_anyvalue_to_buf(json_t *wrap, char *buf, size_t bufsz)
{
	json_t *v;

	if (!wrap || !buf || !bufsz)
		return 0;
	if (json_is_string(wrap))
	{
		strlcpy(buf, json_string_value(wrap), bufsz);
		return 1;
	}
	if (!json_is_object(wrap))
		return 0;
	v = json_object_get(wrap, "stringValue");
	if (v && json_is_string(v))
	{
		strlcpy(buf, json_string_value(v), bufsz);
		return 1;
	}
	v = json_object_get(wrap, "boolValue");
	if (v && json_is_boolean(v))
	{
		snprintf(buf, bufsz, "%s", json_is_true(v) ? "true" : "false");
		return 1;
	}
	v = json_object_get(wrap, "intValue");
	if (v && json_is_integer(v))
	{
		snprintf(buf, bufsz, "%" JSON_INTEGER_FORMAT, json_integer_value(v));
		return 1;
	}
	if (v && json_is_string(v))
	{
		strlcpy(buf, json_string_value(v), bufsz);
		return 1;
	}
	v = json_object_get(wrap, "doubleValue");
	if (v && (json_is_real(v) || json_is_integer(v)))
	{
		snprintf(buf, bufsz, "%.17g", json_is_real(v) ? json_real_value(v) : (double)json_integer_value(v));
		return 1;
	}
	return 0;
}

static int otlp_traces_pb_anyvalue_to_buf(const uint8_t *p, size_t len, char *buf, size_t bufsz)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;

	while (cur < end)
	{
		uint64_t tagv, v;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			if (sl >= bufsz)
				sl = bufsz - 1;
			memcpy(buf, s, sl);
			buf[sl] = '\0';
			return 1;
		}
		if (tag == 2 && wire == 0)
		{
			if (!pbwire_read_varint(&cur, end, &v))
				return 0;
			snprintf(buf, bufsz, "%s", v ? "true" : "false");
			return 1;
		}
		if (tag == 3 && wire == 0)
		{
			if (!pbwire_read_varint(&cur, end, &v))
				return 0;
			snprintf(buf, bufsz, "%" d64, (int64_t)v);
			return 1;
		}
		if (tag == 4 && wire == 1)
		{
			uint64_t u;
			double d;
			if (!pbwire_read_fixed64(&cur, end, &u))
				return 0;
			memcpy(&d, &u, sizeof(d));
			snprintf(buf, bufsz, "%.17g", d);
			return 1;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return 0;
	}
	return 0;
}

static const char *otlp_traces_kind_name(int kind)
{
	switch (kind)
	{
	case 1: return "internal";
	case 2: return "server";
	case 3: return "client";
	case 4: return "producer";
	case 5: return "consumer";
	default: return "unspecified";
	}
}

static const char *otlp_traces_status_name(int code)
{
	switch (code)
	{
	case 1: return "OK";
	case 2: return "ERROR";
	default: return "UNSET";
	}
}

static int otlp_traces_parse_kind(json_t *j)
{
	const char *s;

	if (!j)
		return 0;
	if (json_is_integer(j))
		return (int)json_integer_value(j);
	if (!json_is_string(j))
		return 0;
	s = json_string_value(j);
	if (!s)
		return 0;
	if (!strcasecmp(s, "SPAN_KIND_INTERNAL") || !strcasecmp(s, "internal") || !strcmp(s, "1"))
		return 1;
	if (!strcasecmp(s, "SPAN_KIND_SERVER") || !strcasecmp(s, "server") || !strcmp(s, "2"))
		return 2;
	if (!strcasecmp(s, "SPAN_KIND_CLIENT") || !strcasecmp(s, "client") || !strcmp(s, "3"))
		return 3;
	if (!strcasecmp(s, "SPAN_KIND_PRODUCER") || !strcasecmp(s, "producer") || !strcmp(s, "4"))
		return 4;
	if (!strcasecmp(s, "SPAN_KIND_CONSUMER") || !strcasecmp(s, "consumer") || !strcmp(s, "5"))
		return 5;
	return atoi(s);
}

static int otlp_traces_parse_status(json_t *j)
{
	const char *s;

	if (!j)
		return 0;
	if (json_is_integer(j))
		return (int)json_integer_value(j);
	if (!json_is_string(j))
		return 0;
	s = json_string_value(j);
	if (!s)
		return 0;
	if (!strcasecmp(s, "STATUS_CODE_OK") || !strcasecmp(s, "OK") || !strcmp(s, "1"))
		return 1;
	if (!strcasecmp(s, "STATUS_CODE_ERROR") || !strcasecmp(s, "ERROR") || !strcmp(s, "2"))
		return 2;
	return atoi(s);
}

static int otlp_traces_list_has(char **list, size_t n, const char *want)
{
	size_t i;

	if (!want)
		return 0;
	for (i = 0; i < n; i++)
	{
		if (list[i] && !strcasecmp(list[i], want))
			return 1;
	}
	return 0;
}

static int otlp_traces_attr_excluded(otlp_traces_node *cfg, const char *key)
{
	if (!cfg || !key)
		return 0;
	return otlp_traces_list_has(cfg->exclude_attr, cfg->exclude_attr_n, key);
}

static int otlp_traces_label_denied(const char *key)
{
	size_t i;

	if (!key)
		return 1;
	for (i = 0; i < sizeof(otlp_traces_denied_labels) / sizeof(otlp_traces_denied_labels[0]); i++)
	{
		if (!strcasecmp(key, otlp_traces_denied_labels[i]))
			return 1;
	}
	return 0;
}

static int otlp_traces_label_allowed(otlp_traces_node *cfg, const char *key)
{
	size_t i, n;
	char **list;

	if (!key || otlp_traces_label_denied(key))
		return 0;
	if (cfg && cfg->label_n)
	{
		list = cfg->label;
		n = cfg->label_n;
	}
	else
	{
		n = sizeof(otlp_traces_default_labels) / sizeof(otlp_traces_default_labels[0]);
		for (i = 0; i < n; i++)
		{
			if (!strcmp(key, otlp_traces_default_labels[i]))
				return 1;
		}
		return 0;
	}
	for (i = 0; i < n; i++)
	{
		if (list[i] && !strcmp(list[i], key))
			return 1;
	}
	return 0;
}

static int otlp_traces_kind_ok(otlp_traces_node *cfg, const char *kind)
{
	if (!cfg || !kind)
		return 0;
	if (otlp_traces_list_has(cfg->exclude_kind, cfg->exclude_kind_n, kind))
		return 0;
	if (cfg->include_kind_n && !otlp_traces_list_has(cfg->include_kind, cfg->include_kind_n, kind))
		return 0;
	return 1;
}

static int otlp_traces_service_ok(char **inc, size_t inc_n, char **exc, size_t exc_n, const char *svc)
{
	if (svc && otlp_traces_list_has(exc, exc_n, svc))
		return 0;
	if (inc_n && (!svc || !otlp_traces_list_has(inc, inc_n, svc)))
		return 0;
	return 1;
}

static void otlp_traces_metric_inc(context_arg *carg, const char *name, const char *lname, const char *lval)
{
	uint64_t one = 1;
	alligator_ht *lbl;
	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);

	if (!mc || !name || !lname || !lval)
		return;
	namespace_metric_family_set(NULL, mc, name, METRIC_TYPE_COUNTER, NULL);
	lbl = alligator_ht_init(NULL);
	if (!lbl)
		return;
	labels_hash_insert_nocache(lbl, (char *)lname, (char *)lval);
	metric_update((char *)name, lbl, &one, DATATYPE_UINT, mc);
}

static void otlp_traces_forward_ctx_finish(otlp_traces_forward_ctx *fwd, uint16_t code, int record_metric)
{
	if (!fwd)
		return;
	if (__atomic_exchange_n(&fwd->finished, 1, __ATOMIC_ACQ_REL))
		return;
	otlp_traces_forward_inflight_dec();
	if (!record_metric)
		return;
	if (code >= 200 && code <= 299)
		otlp_traces_metric_inc(NULL, "alligator_otlp_traces_forward_total", "result", "ok");
	else
		otlp_traces_metric_inc(NULL, "alligator_otlp_traces_forward_total", "result", "fail");
}

void otlp_traces_forward_oneshot_data_free(void *data)
{
	otlp_traces_forward_ctx_finish((otlp_traces_forward_ctx *)data, 0, 1);
}

static void otlp_traces_metric_add(context_arg *carg, const char *name, const char *lname, const char *lval, uint64_t n)
{
	alligator_ht *lbl;
	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);

	if (!mc || !name || !lname || !lval || !n)
		return;
	namespace_metric_family_set(NULL, mc, name, METRIC_TYPE_COUNTER, NULL);
	lbl = alligator_ht_init(NULL);
	if (!lbl)
		return;
	labels_hash_insert_nocache(lbl, (char *)lname, (char *)lval);
	metric_update((char *)name, lbl, &n, DATATYPE_UINT, mc);
}

static void otlp_span_free(otlp_span *sp)
{
	size_t i;

	if (!sp)
		return;
	free(sp->attrs);
	if (sp->events)
	{
		for (i = 0; i < sp->events_n; i++)
			free(sp->events[i].attrs);
		free(sp->events);
	}
	memset(sp, 0, sizeof(*sp));
}

static int otlp_span_add_attr(otlp_span_attr **attrs, size_t *n, const char *key, const char *val)
{
	otlp_span_attr *grown;

	if (!attrs || !n || !key || !val)
		return 0;
	if (*n >= OTLP_TRACES_MAX_ATTRS)
		return 1;
	grown = realloc(*attrs, (*n + 1) * sizeof(**attrs));
	if (!grown)
		return 0;
	*attrs = grown;
	strlcpy((*attrs)[*n].key, key, sizeof((*attrs)[*n].key));
	otlp_traces_sanitize_key((*attrs)[*n].key);
	strlcpy((*attrs)[*n].val, val, sizeof((*attrs)[*n].val));
	(*n)++;
	return 1;
}

static const char *otlp_span_attr_get(otlp_span *sp, const char *key)
{
	size_t i;

	if (!sp || !key)
		return NULL;
	for (i = 0; i < sp->attrs_n; i++)
	{
		if (!strcmp(sp->attrs[i].key, key))
			return sp->attrs[i].val;
	}
	return NULL;
}

static void otlp_span_finish(otlp_span *sp)
{
	uint64_t dur;

	if (!sp)
		return;
	if (!sp->kind[0])
		strlcpy(sp->kind, "unspecified", sizeof(sp->kind));
	if (!sp->status_code[0])
		strlcpy(sp->status_code, "UNSET", sizeof(sp->status_code));
	if (sp->end_nano >= sp->start_nano)
		dur = sp->end_nano - sp->start_nano;
	else
		dur = 0;
	sp->duration_s = (double)dur / 1000000000.0;
	if (!strcmp(sp->status_code, "ERROR"))
		sp->is_error = 1;
	else
	{
		const char *http = otlp_span_attr_get(sp, "http.response.status_code");
		if (!http)
			http = otlp_span_attr_get(sp, "http.status_code");
		if (http && atoi(http) >= 500)
			sp->is_error = 1;
	}
}

static int otlp_traces_json_id(json_t *j, char *buf, size_t bufsz)
{
	const char *s;

	if (!buf || !bufsz)
		return 0;
	buf[0] = '\0';
	if (!j || !json_is_string(j))
		return 0;
	s = json_string_value(j);
	if (!s)
		return 0;
	strlcpy(buf, s, bufsz);
	return buf[0] != '\0';
}

static void otlp_traces_json_attrs(json_t *attrs, otlp_span_attr **dst, size_t *n)
{
	size_t i, sz;

	if (!attrs || !json_is_array(attrs) || !dst || !n)
		return;
	sz = json_array_size(attrs);
	for (i = 0; i < sz; i++)
	{
		json_t *kv = json_array_get(attrs, i);
		json_t *jkey, *jwrap;
		const char *ks;
		char vbuf[OTLP_TRACES_VAL_MAX];

		if (!json_is_object(kv))
			continue;
		jkey = json_object_get(kv, "key");
		ks = json_is_string(jkey) ? json_string_value(jkey) : NULL;
		if (!ks)
			continue;
		jwrap = json_object_get(kv, "value");
		if (!otlp_traces_anyvalue_to_buf(jwrap, vbuf, sizeof(vbuf)))
			continue;
		if (!otlp_span_add_attr(dst, n, ks, vbuf))
			break;
	}
}

static int otlp_traces_parse_span_json(json_t *js, alligator_ht *resource_lbl, const char *service, otlp_span *sp)
{
	json_t *j, *st, *events;
	size_t i, n;

	if (!js || !json_is_object(js) || !sp)
		return 0;
	memset(sp, 0, sizeof(*sp));
	sp->resource_lbl = resource_lbl;
	if (service)
		strlcpy(sp->service, service, sizeof(sp->service));

	otlp_traces_json_id(json_object_get(js, "traceId"), sp->trace_id, sizeof(sp->trace_id));
	otlp_traces_json_id(json_object_get(js, "spanId"), sp->span_id, sizeof(sp->span_id));
	otlp_traces_json_id(json_object_get(js, "parentSpanId"), sp->parent_span_id, sizeof(sp->parent_span_id));
	j = json_object_get(js, "name");
	if (j && json_is_string(j) && json_string_value(j))
		strlcpy(sp->name, json_string_value(j), sizeof(sp->name));
	strlcpy(sp->kind, otlp_traces_kind_name(otlp_traces_parse_kind(json_object_get(js, "kind"))), sizeof(sp->kind));
	otlp_traces_json_nanos(json_object_get(js, "startTimeUnixNano"), &sp->start_nano);
	otlp_traces_json_nanos(json_object_get(js, "endTimeUnixNano"), &sp->end_nano);
	otlp_traces_json_attrs(json_object_get(js, "attributes"), &sp->attrs, &sp->attrs_n);

	st = json_object_get(js, "status");
	if (st && json_is_object(st))
	{
		strlcpy(sp->status_code, otlp_traces_status_name(otlp_traces_parse_status(json_object_get(st, "code"))), sizeof(sp->status_code));
		j = json_object_get(st, "message");
		if (j && json_is_string(j) && json_string_value(j))
			strlcpy(sp->status_message, json_string_value(j), sizeof(sp->status_message));
	}

	events = json_object_get(js, "events");
	if (events && json_is_array(events))
	{
		n = json_array_size(events);
		if (n > OTLP_TRACES_MAX_EVENTS)
			n = OTLP_TRACES_MAX_EVENTS;
		if (n)
		{
			sp->events = calloc(n, sizeof(*sp->events));
			if (!sp->events)
				return 0;
			for (i = 0; i < n; i++)
			{
				json_t *ev = json_array_get(events, i);
				json_t *en;

				if (!json_is_object(ev))
					continue;
				en = json_object_get(ev, "name");
				if (en && json_is_string(en) && json_string_value(en))
					strlcpy(sp->events[sp->events_n].name, json_string_value(en), sizeof(sp->events[sp->events_n].name));
				otlp_traces_json_nanos(json_object_get(ev, "timeUnixNano"), &sp->events[sp->events_n].time_nano);
				otlp_traces_json_attrs(json_object_get(ev, "attributes"),
					&sp->events[sp->events_n].attrs, &sp->events[sp->events_n].attrs_n);
				sp->events_n++;
			}
		}
	}
	otlp_span_finish(sp);
	return 1;
}

static int otlp_traces_pb_kv(const uint8_t *p, size_t len, char *key, size_t keysz, char *val, size_t valsz)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	int have_key = 0, have_val = 0;

	key[0] = '\0';
	val[0] = '\0';
	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			if (sl >= keysz)
				sl = keysz - 1;
			memcpy(key, s, sl);
			key[sl] = '\0';
			have_key = 1;
			continue;
		}
		if (tag == 2 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			have_val = otlp_traces_pb_anyvalue_to_buf(s, sl, val, valsz);
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return 0;
	}
	return have_key && have_val;
}

static int otlp_traces_pb_resource_labels(const uint8_t *p, size_t len, char *service, size_t servicesz,
	alligator_ht **out_lbl)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	alligator_ht *lbl = alligator_ht_init(NULL);
	size_t added = 0;
	int bad_wire = 0;

	if (out_lbl)
		*out_lbl = NULL;
	if (service && servicesz)
		service[0] = '\0';
	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
		{
			bad_wire = 1;
			break;
		}
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			char key[OTLP_TRACES_KEY_MAX];
			char val[OTLP_TRACES_VAL_MAX];

			if (!pbwire_read_len(&cur, end, &s, &sl))
			{
				bad_wire = 1;
				break;
			}
			if (added < OTLP_TRACES_MAX_ATTRS && otlp_traces_pb_kv(s, sl, key, sizeof(key), val, sizeof(val)))
			{
				otlp_traces_sanitize_key(key);
				if (metric_label_validator(key, strlen(key)))
				{
					metric_label_value_validator_normalizer(val, strlen(val));
					if (lbl)
						labels_hash_insert_nocache(lbl, key, val);
					added++;
				}
				if (service && !strcmp(key, "service.name"))
					strlcpy(service, val, servicesz);
			}
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
		{
			bad_wire = 1;
			break;
		}
	}
	if (!bad_wire && cur != end)
		bad_wire = 1;
	if (bad_wire)
	{
		labels_hash_free(lbl);
		return -1;
	}
	if (!added)
	{
		labels_hash_free(lbl);
		return 0;
	}
	if (out_lbl)
		*out_lbl = lbl;
	else
		labels_hash_free(lbl);
	return 1;
}

static alligator_ht *otlp_traces_json_resource_labels(json_t *attrs, char *service, size_t servicesz)
{
	alligator_ht *lbl;
	size_t n, i, added = 0;

	if (service && servicesz)
		service[0] = '\0';
	if (!attrs || !json_is_array(attrs))
		return NULL;
	n = json_array_size(attrs);
	if (!n)
		return NULL;
	lbl = alligator_ht_init(NULL);
	for (i = 0; i < n && added < OTLP_TRACES_MAX_ATTRS; i++)
	{
		json_t *kv = json_array_get(attrs, i);
		json_t *jkey, *jwrap;
		const char *ks;
		char kbuf[OTLP_TRACES_KEY_MAX];
		char vbuf[OTLP_TRACES_VAL_MAX];

		if (!json_is_object(kv))
			continue;
		jkey = json_object_get(kv, "key");
		ks = json_is_string(jkey) ? json_string_value(jkey) : NULL;
		if (!ks)
			continue;
		strlcpy(kbuf, ks, sizeof(kbuf));
		otlp_traces_sanitize_key(kbuf);
		if (!metric_label_validator(kbuf, strlen(kbuf)))
			continue;
		jwrap = json_object_get(kv, "value");
		if (!otlp_traces_anyvalue_to_buf(jwrap, vbuf, sizeof(vbuf)))
			continue;
		metric_label_value_validator_normalizer(vbuf, strlen(vbuf));
		labels_hash_insert_nocache(lbl, kbuf, vbuf);
		added++;
		if (service && !strcmp(kbuf, "service.name"))
			strlcpy(service, vbuf, servicesz);
	}
	if (!added)
	{
		labels_hash_free(lbl);
		return NULL;
	}
	return lbl;
}

static int otlp_traces_parse_event_pb(const uint8_t *p, size_t len, otlp_span_event *ev)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;

	memset(ev, 0, sizeof(*ev));
	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 1)
		{
			if (!pbwire_read_fixed64(&cur, end, &ev->time_nano))
				return 0;
			continue;
		}
		if (tag == 2 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			if (sl >= sizeof(ev->name))
				sl = sizeof(ev->name) - 1;
			memcpy(ev->name, s, sl);
			ev->name[sl] = '\0';
			continue;
		}
		if (tag == 3 && wire == 2)
		{
			char key[OTLP_TRACES_KEY_MAX];
			char val[OTLP_TRACES_VAL_MAX];

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			if (otlp_traces_pb_kv(s, sl, key, sizeof(key), val, sizeof(val)))
				otlp_span_add_attr(&ev->attrs, &ev->attrs_n, key, val);
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

static int otlp_traces_parse_span_pb(const uint8_t *p, size_t len, alligator_ht *resource_lbl, const char *service, otlp_span *sp)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	int kind = 0, status = 0;

	if (!sp)
		return 0;
	memset(sp, 0, sizeof(*sp));
	sp->resource_lbl = resource_lbl;
	if (service)
		strlcpy(sp->service, service, sizeof(sp->service));

	while (cur < end)
	{
		uint64_t tagv, v;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return -1;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			otlp_traces_bytes_to_hex(s, sl, sp->trace_id, sizeof(sp->trace_id));
			continue;
		}
		if (tag == 2 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			otlp_traces_bytes_to_hex(s, sl, sp->span_id, sizeof(sp->span_id));
			continue;
		}
		if (tag == 4 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			otlp_traces_bytes_to_hex(s, sl, sp->parent_span_id, sizeof(sp->parent_span_id));
			continue;
		}
		if (tag == 5 && wire == 2)
		{
			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			if (sl >= sizeof(sp->name))
				sl = sizeof(sp->name) - 1;
			memcpy(sp->name, s, sl);
			sp->name[sl] = '\0';
			continue;
		}
		if (tag == 6 && wire == 0)
		{
			if (!pbwire_read_varint(&cur, end, &v))
				return -1;
			kind = (int)v;
			continue;
		}
		if (tag == 7 && wire == 1)
		{
			if (!pbwire_read_fixed64(&cur, end, &sp->start_nano))
				return -1;
			continue;
		}
		if (tag == 8 && wire == 1)
		{
			if (!pbwire_read_fixed64(&cur, end, &sp->end_nano))
				return -1;
			continue;
		}
		if (tag == 9 && wire == 2)
		{
			char key[OTLP_TRACES_KEY_MAX];
			char val[OTLP_TRACES_VAL_MAX];

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			if (otlp_traces_pb_kv(s, sl, key, sizeof(key), val, sizeof(val)))
				otlp_span_add_attr(&sp->attrs, &sp->attrs_n, key, val);
			continue;
		}
		if (tag == 11 && wire == 2)
		{
			otlp_span_event ev;

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			if (sp->events_n < OTLP_TRACES_MAX_EVENTS && otlp_traces_parse_event_pb(s, sl, &ev))
			{
				otlp_span_event *grown = realloc(sp->events, (sp->events_n + 1) * sizeof(*sp->events));
				if (!grown)
				{
					free(ev.attrs);
					return 0;
				}
				sp->events = grown;
				sp->events[sp->events_n++] = ev;
			}
			continue;
		}
		if (tag == 15 && wire == 2)
		{
			const uint8_t *scur, *send;

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return -1;
			scur = s;
			send = s + sl;
			while (scur < send)
			{
				uint64_t stagv, sv;
				uint8_t swire;
				uint32_t stag;
				const uint8_t *ss;
				size_t ssl;

				if (!pbwire_read_varint(&scur, send, &stagv))
					return -1;
				swire = (uint8_t)(stagv & 0x7);
				stag = (uint32_t)(stagv >> 3);
				if (stag == 2 && swire == 2)
				{
					if (!pbwire_read_len(&scur, send, &ss, &ssl))
						return -1;
					if (ssl >= sizeof(sp->status_message))
						ssl = sizeof(sp->status_message) - 1;
					memcpy(sp->status_message, ss, ssl);
					sp->status_message[ssl] = '\0';
					continue;
				}
				if (stag == 3 && swire == 0)
				{
					if (!pbwire_read_varint(&scur, send, &sv))
						return -1;
					status = (int)sv;
					continue;
				}
				if (!pbwire_skip_field(&scur, send, swire))
					return -1;
			}
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return -1;
	}
	if (cur != end)
		return -1;
	strlcpy(sp->kind, otlp_traces_kind_name(kind), sizeof(sp->kind));
	strlcpy(sp->status_code, otlp_traces_status_name(status), sizeof(sp->status_code));
	otlp_span_finish(sp);
	return 1;
}

static void otlp_traces_fill_metric_labels(otlp_traces_node *cfg, otlp_span *sp, alligator_ht *lbl)
{
	size_t i;
	char vbuf[OTLP_TRACES_VAL_MAX];

	if (!lbl || !sp)
		return;
	if (otlp_traces_label_allowed(cfg, "service.name") && sp->service[0])
	{
		strlcpy(vbuf, sp->service, sizeof(vbuf));
		metric_label_value_validator_normalizer(vbuf, strlen(vbuf));
		labels_hash_insert_nocache(lbl, "service.name", vbuf);
	}
	if (otlp_traces_label_allowed(cfg, "span.name") && sp->name[0])
	{
		strlcpy(vbuf, sp->name, sizeof(vbuf));
		metric_label_value_validator_normalizer(vbuf, strlen(vbuf));
		labels_hash_insert_nocache(lbl, "span.name", vbuf);
	}
	if (otlp_traces_label_allowed(cfg, "span.kind"))
		labels_hash_insert_nocache(lbl, "span.kind", sp->kind);
	if (otlp_traces_label_allowed(cfg, "status.code"))
		labels_hash_insert_nocache(lbl, "status.code", sp->status_code);

	for (i = 0; i < sp->attrs_n; i++)
	{
		if (!otlp_traces_label_allowed(cfg, sp->attrs[i].key))
			continue;
		if (!strcmp(sp->attrs[i].key, "service.name") || !strcmp(sp->attrs[i].key, "span.name") ||
		    !strcmp(sp->attrs[i].key, "span.kind") || !strcmp(sp->attrs[i].key, "status.code"))
			continue;
		strlcpy(vbuf, sp->attrs[i].val, sizeof(vbuf));
		metric_label_value_validator_normalizer(vbuf, strlen(vbuf));
		labels_hash_insert_nocache(lbl, sp->attrs[i].key, vbuf);
	}
}

static alligator_ht *otlp_traces_dup_labels(alligator_ht *src)
{
	if (!src)
		return alligator_ht_init(NULL);
	return labels_dup(src);
}

static void otlp_traces_observe_histogram(context_arg *carg, const char *base, alligator_ht *labels, double seconds)
{
	char base_san[256];
	char metric[256];
	char lebuf[32];
	int i;
	uint64_t one = 1;
	double sum = seconds;

	if (!carg || !base || !labels)
		return;
	strlcpy(base_san, base, sizeof(base_san));
	otlp_traces_sanitize_metric_name(base_san, sizeof(base_san));
	namespace_metric_family_set_prom_type(carg, base_san, METRIC_TYPE_HISTOGRAM);
	for (i = 0; i < OTLP_TRACES_HIST_BUCKETS; i++)
	{
		alligator_ht *bl;

		if (seconds > otlp_traces_hist_le[i])
			continue;
		bl = otlp_traces_dup_labels(labels);
		if (!bl)
			continue;
		snprintf(lebuf, sizeof(lebuf), "%g", otlp_traces_hist_le[i]);
		labels_hash_insert_nocache(bl, "le", lebuf);
		snprintf(metric, sizeof(metric), "%s_bucket", base_san);
		metric_update(metric, bl, &one, DATATYPE_UINT, carg);
	}
	{
		alligator_ht *bl = otlp_traces_dup_labels(labels);
		if (bl)
		{
			labels_hash_insert_nocache(bl, "le", "+Inf");
			snprintf(metric, sizeof(metric), "%s_bucket", base_san);
			metric_update(metric, bl, &one, DATATYPE_UINT, carg);
		}
	}
	{
		alligator_ht *sl = otlp_traces_dup_labels(labels);
		if (sl)
		{
			snprintf(metric, sizeof(metric), "%s_sum", base_san);
			metric_update(metric, sl, &sum, DATATYPE_DOUBLE, carg);
		}
	}
	{
		alligator_ht *cl = otlp_traces_dup_labels(labels);
		if (cl)
		{
			snprintf(metric, sizeof(metric), "%s_count", base_san);
			metric_update(metric, cl, &one, DATATYPE_UINT, carg);
		}
	}
}

static void otlp_traces_emit_metrics(context_arg *carg, otlp_traces_node *cfg, otlp_span *sp)
{
	alligator_ht *lbl;
	uint64_t one = 1;
	const char *calls;
	const char *errors;
	const char *hist;

	if (!carg || !cfg || !sp || !cfg->metrics_enable)
		return;
	if (!otlp_traces_kind_ok(cfg, sp->kind))
		return;
	if (!otlp_traces_service_ok(cfg->include_service, cfg->include_service_n,
		cfg->exclude_service, cfg->exclude_service_n, sp->service))
		return;
	if (cfg->min_duration > 0 && sp->duration_s < cfg->min_duration)
		return;

	char calls_buf[256];
	char errors_buf[256];
	char hist_buf[256];

	calls = cfg->counter_calls ? cfg->counter_calls : "traces_span_calls_total";
	errors = cfg->counter_errors ? cfg->counter_errors : "traces_span_errors_total";
	hist = cfg->histogram ? cfg->histogram : "traces_span_duration_seconds";
	strlcpy(calls_buf, calls, sizeof(calls_buf));
	strlcpy(errors_buf, errors, sizeof(errors_buf));
	strlcpy(hist_buf, hist, sizeof(hist_buf));
	otlp_traces_sanitize_metric_name(calls_buf, sizeof(calls_buf));
	otlp_traces_sanitize_metric_name(errors_buf, sizeof(errors_buf));
	otlp_traces_sanitize_metric_name(hist_buf, sizeof(hist_buf));

	lbl = alligator_ht_init(NULL);
	if (!lbl)
		return;
	otlp_traces_fill_metric_labels(cfg, sp, lbl);
	namespace_metric_family_set(NULL, carg, calls_buf, METRIC_TYPE_COUNTER, "OTLP traces span calls.");
	metric_update(calls_buf, otlp_traces_dup_labels(lbl), &one, DATATYPE_UINT, carg);
	if (sp->is_error)
	{
		namespace_metric_family_set(NULL, carg, errors_buf, METRIC_TYPE_COUNTER, "OTLP traces span errors.");
		metric_update(errors_buf, otlp_traces_dup_labels(lbl), &one, DATATYPE_UINT, carg);
	}
	otlp_traces_observe_histogram(carg, hist_buf, lbl, sp->duration_s);
	labels_hash_free(lbl);
}

static int otlp_traces_log_reserved(const char *k)
{
	return k && (!strcmp(k, "message") || !strcmp(k, "@timestamp") ||
		!strcmp(k, "severity") || !strcmp(k, "trace_id") || !strcmp(k, "span_id") ||
		!strcmp(k, "parent_span_id") || !strcmp(k, "span_name") || !strcmp(k, "span_kind") ||
		!strcmp(k, "duration_ms") || !strcmp(k, "status_code") || !strcmp(k, "status_message") ||
		!strcmp(k, "event_name"));
}

static int otlp_traces_emit_doc(context_arg *carg, json_t *doc)
{
	int rc;

	if (!carg || !doc)
		return 0;
	if (carg->name)
	{
		if (!vrl_node_get(carg->name))
		{
			carglog(carg, L_ERROR, "otlp_traces_ingest: vrl '%s' not loaded; dropping record\n",
				carg->name);
			return 0;
		}
		rc = vrl_remap_emit_log_document(carg, doc);
		return rc > 0;
	}
	if (!carg->log_ch_out_n)
		return 1;
	carg_emit_log_document(carg, doc);
	return 1;
}

static void otlp_traces_doc_resource(json_t *doc, alligator_ht *lbl)
{
	json_t *tmp;
	const char *key;
	json_t *val;

	if (!doc || !lbl)
		return;
	tmp = labels_to_json(lbl);
	if (!tmp)
		return;
	json_object_foreach(tmp, key, val)
	{
		if (!json_is_string(val) || otlp_traces_log_reserved(key))
			continue;
		json_object_set(doc, key, val);
	}
	json_decref(tmp);
}

static void otlp_traces_doc_attrs(json_t *doc, otlp_traces_node *cfg, otlp_span_attr *attrs, size_t n)
{
	size_t i;

	if (!doc || !attrs)
		return;
	for (i = 0; i < n; i++)
	{
		if (otlp_traces_log_reserved(attrs[i].key))
			continue;
		if (otlp_traces_attr_excluded(cfg, attrs[i].key))
			continue;
		json_object_set_new(doc, attrs[i].key, json_string(attrs[i].val));
	}
}

static int otlp_traces_should_log(otlp_traces_node *cfg, otlp_span *sp)
{
	if (!cfg || !sp || !cfg->logs_enable)
		return 0;
	if (!otlp_traces_kind_ok(cfg, sp->kind))
		return 0;
	if (!otlp_traces_service_ok(cfg->logs_include_service, cfg->logs_include_service_n,
		cfg->logs_exclude_service, cfg->logs_exclude_service_n, sp->service))
		return 0;
	if (cfg->logs_when_all)
		return 1;
	if (cfg->logs_when_error && sp->is_error)
		return 1;
	if (cfg->slow_seconds > 0 && sp->duration_s >= cfg->slow_seconds)
		return 1;
	return 0;
}

static int otlp_traces_emit_span_log(context_arg *carg, otlp_traces_node *cfg, otlp_span *sp)
{
	json_t *doc;
	char ts[64];
	char msg[OTLP_TRACES_VAL_MAX];
	int ok;

	doc = json_object();
	if (!doc)
		return 0;
	otlp_traces_doc_resource(doc, sp->resource_lbl);
	otlp_traces_doc_attrs(doc, cfg, sp->attrs, sp->attrs_n);
	if (sp->start_nano)
	{
		otlp_traces_nanos_to_rfc3339(sp->start_nano, ts, sizeof(ts));
		json_object_set_new(doc, "@timestamp", json_string(ts));
	}
	if (sp->is_error)
		json_object_set_new(doc, "severity", json_string("ERROR"));
	snprintf(msg, sizeof(msg), "%s", sp->status_message[0] ? sp->status_message : (sp->name[0] ? sp->name : "span"));
	json_object_set_new(doc, "message", json_string(msg));
	if (sp->trace_id[0])
		json_object_set_new(doc, "trace_id", json_string(sp->trace_id));
	if (sp->span_id[0])
		json_object_set_new(doc, "span_id", json_string(sp->span_id));
	if (sp->parent_span_id[0])
		json_object_set_new(doc, "parent_span_id", json_string(sp->parent_span_id));
	if (sp->name[0])
		json_object_set_new(doc, "span_name", json_string(sp->name));
	json_object_set_new(doc, "span_kind", json_string(sp->kind));
	json_object_set_new(doc, "duration_ms", json_real(sp->duration_s * 1000.0));
	json_object_set_new(doc, "status_code", json_string(sp->status_code));
	if (sp->status_message[0])
		json_object_set_new(doc, "status_message", json_string(sp->status_message));
	ok = otlp_traces_emit_doc(carg, doc);
	json_decref(doc);
	return ok;
}

static int otlp_traces_emit_event_log(context_arg *carg, otlp_traces_node *cfg, otlp_span *sp, otlp_span_event *ev)
{
	json_t *doc;
	char ts[64];
	int ok;

	doc = json_object();
	if (!doc)
		return 0;
	otlp_traces_doc_resource(doc, sp->resource_lbl);
	otlp_traces_doc_attrs(doc, cfg, sp->attrs, sp->attrs_n);
	otlp_traces_doc_attrs(doc, cfg, ev->attrs, ev->attrs_n);
	if (ev->time_nano)
		otlp_traces_nanos_to_rfc3339(ev->time_nano, ts, sizeof(ts));
	else if (sp->start_nano)
		otlp_traces_nanos_to_rfc3339(sp->start_nano, ts, sizeof(ts));
	else
		ts[0] = '\0';
	if (ts[0])
		json_object_set_new(doc, "@timestamp", json_string(ts));
	if (sp->is_error)
		json_object_set_new(doc, "severity", json_string("ERROR"));
	json_object_set_new(doc, "message", json_string(ev->name[0] ? ev->name : "event"));
	if (ev->name[0])
		json_object_set_new(doc, "event_name", json_string(ev->name));
	if (sp->trace_id[0])
		json_object_set_new(doc, "trace_id", json_string(sp->trace_id));
	if (sp->span_id[0])
		json_object_set_new(doc, "span_id", json_string(sp->span_id));
	if (sp->parent_span_id[0])
		json_object_set_new(doc, "parent_span_id", json_string(sp->parent_span_id));
	if (sp->name[0])
		json_object_set_new(doc, "span_name", json_string(sp->name));
	json_object_set_new(doc, "span_kind", json_string(sp->kind));
	json_object_set_new(doc, "status_code", json_string(sp->status_code));
	ok = otlp_traces_emit_doc(carg, doc);
	json_decref(doc);
	return ok;
}

static int otlp_traces_process_span(context_arg *carg, otlp_traces_node *cfg, otlp_span *sp)
{
	size_t i;
	int log_ok = 1;

	if (!sp)
		return 0;
	otlp_traces_emit_metrics(carg, cfg, sp);
	if (!otlp_traces_should_log(cfg, sp))
		return 1;
	if (cfg->emit_span)
		log_ok = otlp_traces_emit_span_log(carg, cfg, sp);
	if (cfg->emit_event)
	{
		for (i = 0; i < sp->events_n; i++)
		{
			if (!otlp_traces_emit_event_log(carg, cfg, sp, &sp->events[i]))
				log_ok = 0;
		}
	}
	return log_ok;
}

static int otlp_traces_ingest_json(json_t *root, context_arg *carg, otlp_traces_node *cfg, uint64_t *ok, uint64_t *bad)
{
	json_t *rss = json_object_get(root, "resourceSpans");
	size_t nrs, i;
	uint64_t seen = 0;
	int truncated = 0;

	if (!rss || !json_is_array(rss))
		return 0;
	nrs = json_array_size(rss);
	for (i = 0; i < nrs; i++)
	{
		json_t *rs = json_array_get(rss, i);
		json_t *resource, *sss;
		alligator_ht *res_lbl = NULL;
		char service[OTLP_TRACES_VAL_MAX];
		size_t ns, j;

		if (!json_is_object(rs))
			continue;
		resource = json_object_get(rs, "resource");
		service[0] = '\0';
		if (resource && json_is_object(resource))
			res_lbl = otlp_traces_json_resource_labels(json_object_get(resource, "attributes"), service, sizeof(service));
		sss = json_object_get(rs, "scopeSpans");
		if (sss && json_is_array(sss))
		{
			ns = json_array_size(sss);
			for (j = 0; j < ns; j++)
			{
				json_t *ss = json_array_get(sss, j);
				json_t *spans;
				size_t nsp, k;

				if (!json_is_object(ss))
					continue;
				spans = json_object_get(ss, "spans");
				if (!spans || !json_is_array(spans))
					continue;
				nsp = json_array_size(spans);
				for (k = 0; k < nsp; k++)
				{
					otlp_span sp;

					if (seen >= OTLP_TRACES_MAX_SPANS)
					{
						if (!truncated)
						{
							truncated = 1;
							carglog(carg, L_WARN, "otlp_traces_ingest: truncated at %d spans\n",
								OTLP_TRACES_MAX_SPANS);
						}
						(*bad)++;
						continue;
					}
					seen++;
					if (!otlp_traces_parse_span_json(json_array_get(spans, k), res_lbl, service, &sp))
					{
						(*bad)++;
						otlp_span_free(&sp);
						continue;
					}
					if (otlp_traces_process_span(carg, cfg, &sp))
						(*ok)++;
					else
						(*bad)++;
					otlp_span_free(&sp);
				}
			}
		}
		labels_hash_free(res_lbl);
	}
	return 1;
}

static int otlp_traces_parse_scope_pb(const uint8_t *p, size_t len, alligator_ht *res_lbl, const char *service,
	context_arg *carg, otlp_traces_node *cfg, uint64_t *ok, uint64_t *bad, uint64_t *seen, int *truncated)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 2 && wire == 2)
		{
			otlp_span sp;

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return 0;
			if (seen && *seen >= OTLP_TRACES_MAX_SPANS)
			{
				if (truncated && !*truncated)
				{
					*truncated = 1;
					carglog(carg, L_WARN, "otlp_traces_ingest: truncated at %d spans\n",
						OTLP_TRACES_MAX_SPANS);
				}
				(*bad)++;
				continue;
			}
			if (seen)
				(*seen)++;
			{
				int sp_rc = otlp_traces_parse_span_pb(s, sl, res_lbl, service, &sp);

				if (sp_rc < 0)
					return 0;
				if (!sp_rc)
				{
					(*bad)++;
					otlp_span_free(&sp);
					continue;
				}
			}
			if (otlp_traces_process_span(carg, cfg, &sp))
				(*ok)++;
			else
				(*bad)++;
			otlp_span_free(&sp);
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

/* Returns 1 on success, 0 if no trace payload recognized, -1 on wire/inner parse error. */
int otlp_traces_ingest_protobuf(const char *body, size_t body_size, context_arg *carg, otlp_traces_node *cfg, uint64_t *ok, uint64_t *bad)
{
	const uint8_t *cur = (const uint8_t *)body;
	const uint8_t *end = cur + body_size;
	int parsed_any = 0;
	int parse_err = 0;
	uint64_t seen = 0;
	int truncated = 0;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!pbwire_read_varint(&cur, end, &tagv))
			return parsed_any ? -1 : 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			const uint8_t *rm_cur, *rm_end;
			alligator_ht *res_lbl = NULL;
			char service[OTLP_TRACES_VAL_MAX];

			if (!pbwire_read_len(&cur, end, &s, &sl))
				return parsed_any ? -1 : 0;
			parsed_any = 1;
			service[0] = '\0';
			rm_cur = s;
			rm_end = s + sl;
			while (rm_cur < rm_end)
			{
				uint64_t rtagv;
				uint8_t rwire;
				uint32_t rtag;
				const uint8_t *rs;
				size_t rsl;

				if (!pbwire_read_varint(&rm_cur, rm_end, &rtagv))
				{
					parse_err = 1;
					break;
				}
				rwire = (uint8_t)(rtagv & 0x7);
				rtag = (uint32_t)(rtagv >> 3);
				if (rtag == 1 && rwire == 2)
				{
					if (!pbwire_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					{
						int lbl_rc;

						labels_hash_free(res_lbl);
						res_lbl = NULL;
						lbl_rc = otlp_traces_pb_resource_labels(rs, rsl, service, sizeof(service), &res_lbl);
						if (lbl_rc < 0)
						{
							parse_err = 1;
							break;
						}
					}
					continue;
				}
				if (rtag == 2 && rwire == 2)
				{
					if (!pbwire_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					if (!otlp_traces_parse_scope_pb(rs, rsl, res_lbl, service, carg, cfg, ok, bad, &seen, &truncated))
					{
						parse_err = 1;
						break;
					}
					continue;
				}
				if (!pbwire_skip_field(&rm_cur, rm_end, rwire))
				{
					parse_err = 1;
					break;
				}
			}
			labels_hash_free(res_lbl);
			if (parse_err)
				return -1;
			continue;
		}
		if (!pbwire_skip_field(&cur, end, wire))
			return parsed_any ? -1 : 0;
	}
	return parsed_any ? 1 : 0;
}

static int otlp_traces_headers_protobuf(http_reply_data *http_data)
{
	char *h;

	if (!http_data || !http_data->headers)
		return 0;
	h = http_data->headers;
	if (otlp_traces_strcasestr(h, "content-type:") &&
		(otlp_traces_strcasestr(h, "application/x-protobuf") ||
		 otlp_traces_strcasestr(h, "application/protobuf") ||
		 otlp_traces_strcasestr(h, "application/octet-stream")))
		return 1;
	return 0;
}

static int otlp_traces_body_json(const char *body, size_t body_size)
{
	size_t i = 0;

	while (i < body_size && isspace((unsigned char)body[i]))
		i++;
	if (i >= body_size)
		return 0;
	return body[i] == '{' || body[i] == '[';
}

static void otlp_traces_content_type(http_reply_data *http_data, const char *body, size_t body_size, char *out, size_t outsz)
{
	char *h, *p, *e;
	size_t n;

	strlcpy(out, otlp_traces_body_json(body, body_size) ? "application/json" : "application/x-protobuf", outsz);
	if (!http_data || !http_data->headers)
		return;
	h = otlp_traces_strcasestr(http_data->headers, "content-type:");
	if (!h)
		return;
	p = h + strlen("content-type:");
	while (*p == ' ' || *p == '\t')
		p++;
	e = p;
	while (*e && *e != '\r' && *e != '\n')
		e++;
	n = (size_t)(e - p);
	if (!n || n >= outsz)
		return;
	memcpy(out, p, n);
	out[n] = '\0';
}

static void otlp_traces_forward_catch(char *metrics, size_t size, context_arg *carg)
{
	otlp_traces_forward_ctx *fwd;
	uint16_t code = carg ? carg->last_http_code : 0;

	(void)metrics;
	(void)size;
	fwd = carg ? (otlp_traces_forward_ctx *)carg->data : NULL;
	otlp_traces_forward_ctx_finish(fwd, code, 1);
}

static void otlp_traces_forward_async(context_arg *carg, otlp_traces_node *cfg, const char *body, size_t body_size,
	http_reply_data *http_data)
{
	char ctype[128];
	char cl[24];
	alligator_ht *env;
	string *payload;
	host_aggregator_info *hi;
	char *http_req;
	size_t http_len;
	context_arg hint;
	context_arg *shot;
	otlp_traces_forward_ctx *fwd;
	char *override_key;
	uint64_t inflight;
	uint64_t seq;

	if (!cfg || !cfg->forward_enable || !cfg->forward || !cfg->forward[0] || !body || !body_size)
		return;
	if (!ac || !ac->loop || !ac->aggregators)
	{
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}
	inflight = __atomic_add_fetch(&otlp_traces_forward_inflight, 1, __ATOMIC_RELAXED);
	if (inflight > OTLP_TRACES_FORWARD_MAX)
	{
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		carglog(carg, L_WARN, "otlp_traces_ingest: forward queue full; dropping payload\n");
		return;
	}

	fwd = calloc(1, sizeof(*fwd));
	if (!fwd)
	{
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}
	override_key = malloc(64);
	if (!override_key)
	{
		free(fwd);
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}
	seq = __atomic_add_fetch(&otlp_traces_forward_seq, 1, __ATOMIC_RELAXED);
	snprintf(override_key, 64, "otlp_traces_forward:%" PRIu64, seq);

	otlp_traces_content_type(http_data, body, body_size, ctype, sizeof(ctype));
	payload = string_init(body_size + 1);
	if (!payload)
	{
		free(override_key);
		free(fwd);
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}
	string_cat(payload, (char *)body, body_size);

	hi = parse_url(cfg->forward, strlen(cfg->forward));
	if (!hi)
	{
		string_free(payload);
		free(override_key);
		free(fwd);
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}

	env = alligator_ht_init(NULL);
	snprintf(cl, sizeof(cl), "%zu", body_size);
	if (env)
	{
		env_struct_push_alloc(env, "Content-Type", ctype);
		env_struct_push_alloc(env, "Content-Length", cl);
	}
	http_req = gen_http_query(HTTP_POST, hi->query, NULL, hi->host, "alligator", hi->auth, "1.1", env, NULL, payload);
	http_len = http_req ? http_query_size_with_body(http_req, payload->l) : 0;
	string_free(payload);
	if (env)
	{
		alligator_ht_foreach_arg(env, env_struct_free, env);
		alligator_ht_done(env);
		free(env);
	}
	url_free(hi);
	if (!http_req)
	{
		free(override_key);
		free(fwd);
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}

	memset(&hint, 0, sizeof(hint));
	if (carg && carg->timeout)
		hint.timeout = carg->timeout;
	if (carg && carg->proxy)
		hint.proxy = carg->proxy;

	shot = aggregator_oneshot(&hint, cfg->forward, strlen(cfg->forward), http_req, http_len,
		otlp_traces_forward_catch, "otlp_traces_forward", NULL, override_key, 0, fwd, NULL, 0, NULL, NULL);
	if (!shot)
	{
		free(fwd);
		otlp_traces_forward_inflight_dec();
		otlp_traces_metric_inc(carg, "alligator_otlp_traces_forward_total", "result", "drop");
		return;
	}
	shot->data_allocated = 1;
}

static void otlp_traces_list_free(char **list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		free(list[i]);
}

static void otlp_traces_node_free(otlp_traces_node *n)
{
	if (!n)
		return;
	free(n->name);
	free(n->forward);
	otlp_traces_list_free(n->include_kind, n->include_kind_n);
	otlp_traces_list_free(n->exclude_kind, n->exclude_kind_n);
	otlp_traces_list_free(n->include_service, n->include_service_n);
	otlp_traces_list_free(n->exclude_service, n->exclude_service_n);
	otlp_traces_list_free(n->label, n->label_n);
	free(n->histogram);
	free(n->counter_calls);
	free(n->counter_errors);
	otlp_traces_list_free(n->logs_include_service, n->logs_include_service_n);
	otlp_traces_list_free(n->logs_exclude_service, n->logs_exclude_service_n);
	otlp_traces_list_free(n->exclude_attr, n->exclude_attr_n);
	free(n);
}

static void otlp_traces_list_add(char **list, size_t *n, const char *v)
{
	if (!list || !n || !v || !*v || *n >= OTLP_TRACES_MAX_LIST)
		return;
	list[*n] = strdup(v);
	if (list[*n])
		(*n)++;
}

static void otlp_traces_json_list(json_t *j, char **list, size_t *n)
{
	size_t i;

	if (!j)
		return;
	if (json_is_string(j))
	{
		otlp_traces_list_add(list, n, json_string_value(j));
		return;
	}
	if (!json_is_array(j))
		return;
	for (i = 0; i < json_array_size(j); i++)
	{
		json_t *it = json_array_get(j, i);
		if (json_is_string(it))
			otlp_traces_list_add(list, n, json_string_value(it));
	}
}

static int otlp_traces_json_on(json_t *j, int dflt)
{
	if (!j)
		return dflt;
	if (json_is_boolean(j))
		return json_is_true(j);
	if (json_is_integer(j))
		return json_integer_value(j) != 0;
	if (json_is_string(j))
		return config_json_is_on(j);
	return dflt;
}

static double otlp_traces_json_duration(json_t *j)
{
	if (!j)
		return 0;
	if (json_is_real(j) || json_is_integer(j))
		return json_is_real(j) ? json_real_value(j) : (double)json_integer_value(j);
	if (json_is_string(j))
	{
		const char *s = json_string_value(j);
		int64_t ms;

		if (!s)
			return 0;
		ms = get_ms_from_human_range(s, strlen(s));
		if (ms > 0)
			return (double)ms / 1000.0;
		return atof(s);
	}
	return 0;
}

static void otlp_traces_apply_defaults(otlp_traces_node *n)
{
	if (!n)
		return;
	if (!n->include_kind_n)
	{
		otlp_traces_list_add(n->include_kind, &n->include_kind_n, "server");
		otlp_traces_list_add(n->include_kind, &n->include_kind_n, "client");
		otlp_traces_list_add(n->include_kind, &n->include_kind_n, "consumer");
		otlp_traces_list_add(n->include_kind, &n->include_kind_n, "producer");
	}
	if (!n->exclude_kind_n && !otlp_traces_list_has(n->include_kind, n->include_kind_n, "internal"))
		otlp_traces_list_add(n->exclude_kind, &n->exclude_kind_n, "internal");
	if (!n->label_n)
	{
		otlp_traces_list_add(n->label, &n->label_n, "service.name");
		otlp_traces_list_add(n->label, &n->label_n, "span.name");
		otlp_traces_list_add(n->label, &n->label_n, "span.kind");
		otlp_traces_list_add(n->label, &n->label_n, "status.code");
	}
	if (!n->exclude_attr_n)
	{
		otlp_traces_list_add(n->exclude_attr, &n->exclude_attr_n, "db.statement");
		otlp_traces_list_add(n->exclude_attr, &n->exclude_attr_n, "http.request.header.authorization");
	}
	if (!n->histogram)
		n->histogram = strdup("traces_span_duration_seconds");
	if (!n->counter_calls)
		n->counter_calls = strdup("traces_span_calls_total");
	if (!n->counter_errors)
		n->counter_errors = strdup("traces_span_errors_total");
}

static otlp_traces_node *otlp_traces_builtin_default(void)
{
	if (!otlp_traces_builtin_ready)
	{
		memset(&otlp_traces_builtin, 0, sizeof(otlp_traces_builtin));
		otlp_traces_builtin.name = "default";
		otlp_traces_builtin.metrics_enable = 1;
		otlp_traces_builtin.logs_enable = 1;
		otlp_traces_builtin.emit_span = 1;
		otlp_traces_builtin.emit_event = 1;
		otlp_traces_builtin.logs_when_error = 1;
		otlp_traces_apply_defaults(&otlp_traces_builtin);
		otlp_traces_builtin_ready = 1;
	}
	return &otlp_traces_builtin;
}

int otlp_traces_compare(const void *arg, const void *obj)
{
	return strcmp((const char *)arg, ((const otlp_traces_node *)obj)->name);
}

otlp_traces_node *otlp_traces_get(const char *name)
{
	if (!ac || !ac->otlp_traces || !name)
		return NULL;
	return alligator_ht_search(ac->otlp_traces, otlp_traces_compare, name, tommy_strhash_u32(0, name));
}

static otlp_traces_node *otlp_traces_resolve(context_arg *carg)
{
	otlp_traces_node *n = NULL;

	if (carg && carg->otlp_traces)
	{
		n = otlp_traces_get(carg->otlp_traces);
		if (!n)
			carglog(carg, L_WARN,
				"otlp_traces_ingest: otlp_traces block '%s' not found; using builtin defaults\n",
				carg->otlp_traces);
	}
	if (!n)
		n = otlp_traces_get("default");
	if (!n)
		n = otlp_traces_builtin_default();
	return n;
}

int otlp_traces_push(json_t *cfg)
{
	otlp_traces_node *n, *existing;
	json_t *metrics, *logs, *j;
	const char *name;

	if (!cfg || !json_is_object(cfg) || !ac)
		return 0;
	name = json_string_value(json_object_get(cfg, "name"));
	if (!name || !*name)
		name = "default";

	n = calloc(1, sizeof(*n));
	if (!n)
		return 0;
	n->name = strdup(name);
	j = json_object_get(cfg, "forward");
	if (j && json_is_string(j) && json_string_value(j) && json_string_value(j)[0])
	{
		n->forward = strdup(json_string_value(j));
		n->forward_enable = 1;
	}
	j = json_object_get(cfg, "forward_enable");
	if (j)
		n->forward_enable = (uint8_t)otlp_traces_json_on(j, n->forward_enable);

	metrics = json_object_get(cfg, "metrics");
	if (metrics && json_is_object(metrics))
	{
		n->metrics_enable = (uint8_t)otlp_traces_json_on(json_object_get(metrics, "enable"), 1);
		otlp_traces_json_list(json_object_get(metrics, "include_kind"), n->include_kind, &n->include_kind_n);
		otlp_traces_json_list(json_object_get(metrics, "exclude_kind"), n->exclude_kind, &n->exclude_kind_n);
		otlp_traces_json_list(json_object_get(metrics, "include_service"), n->include_service, &n->include_service_n);
		otlp_traces_json_list(json_object_get(metrics, "exclude_service"), n->exclude_service, &n->exclude_service_n);
		otlp_traces_json_list(json_object_get(metrics, "label"), n->label, &n->label_n);
		n->min_duration = otlp_traces_json_duration(json_object_get(metrics, "min_duration"));
		j = json_object_get(metrics, "histogram");
		if (j && json_is_string(j))
			n->histogram = strdup(json_string_value(j));
		j = json_object_get(metrics, "counter");
		if (j && json_is_string(j))
			n->counter_calls = strdup(json_string_value(j));
		j = json_object_get(metrics, "counter_calls");
		if (j && json_is_string(j))
		{
			free(n->counter_calls);
			n->counter_calls = strdup(json_string_value(j));
		}
		j = json_object_get(metrics, "counter_errors");
		if (j && json_is_string(j))
			n->counter_errors = strdup(json_string_value(j));
		/* plain `counter traces_span_calls_total` / second counter via array */
		j = json_object_get(metrics, "counter");
		if (j && json_is_array(j) && json_array_size(j) >= 1)
		{
			json_t *c0 = json_array_get(j, 0);
			json_t *c1 = json_array_size(j) > 1 ? json_array_get(j, 1) : NULL;
			if (json_is_string(c0))
			{
				free(n->counter_calls);
				n->counter_calls = strdup(json_string_value(c0));
			}
			if (c1 && json_is_string(c1))
			{
				free(n->counter_errors);
				n->counter_errors = strdup(json_string_value(c1));
			}
		}
	}
	else
		n->metrics_enable = 1;

	logs = json_object_get(cfg, "logs");
	if (logs && json_is_object(logs))
	{
		json_t *when, *emit;

		n->logs_enable = (uint8_t)otlp_traces_json_on(json_object_get(logs, "enable"), 1);
		emit = json_object_get(logs, "emit");
		if (emit)
		{
			n->emit_span = 0;
			n->emit_event = 0;
			if (json_is_string(emit))
			{
				const char *s = json_string_value(emit);
				if (s && !strcmp(s, "span"))
					n->emit_span = 1;
				else if (s && !strcmp(s, "event"))
					n->emit_event = 1;
				else
				{
					n->emit_span = 1;
					n->emit_event = 1;
				}
			}
			else if (json_is_array(emit))
			{
				size_t i;
				for (i = 0; i < json_array_size(emit); i++)
				{
					const char *s = json_string_value(json_array_get(emit, i));
					if (s && !strcmp(s, "span"))
						n->emit_span = 1;
					if (s && !strcmp(s, "event"))
						n->emit_event = 1;
				}
			}
		}
		else
		{
			n->emit_span = 1;
			n->emit_event = 1;
		}
		when = json_object_get(logs, "when");
		if (when && json_is_string(when) && json_string_value(when))
		{
			const char *s = json_string_value(when);
			n->logs_when_all = !strcmp(s, "all");
			n->logs_when_error = !strcmp(s, "error") || n->logs_when_all;
			if (!strcmp(s, "slow"))
			{
				n->logs_when_error = 0;
				n->logs_when_all = 0;
			}
		}
		else
			n->logs_when_error = 1;
		n->slow_seconds = otlp_traces_json_duration(json_object_get(logs, "slow"));
		otlp_traces_json_list(json_object_get(logs, "include_service"), n->logs_include_service, &n->logs_include_service_n);
		otlp_traces_json_list(json_object_get(logs, "exclude_service"), n->logs_exclude_service, &n->logs_exclude_service_n);
		otlp_traces_json_list(json_object_get(logs, "exclude_attr"), n->exclude_attr, &n->exclude_attr_n);
	}
	else
	{
		n->logs_enable = 1;
		n->emit_span = 1;
		n->emit_event = 1;
		n->logs_when_error = 1;
	}

	otlp_traces_apply_defaults(n);
	if (n->forward && n->forward[0] && !json_object_get(cfg, "forward_enable"))
		n->forward_enable = 1;

	if (!ac->otlp_traces)
	{
		ac->otlp_traces = alligator_ht_init(NULL);
		if (!ac->otlp_traces)
		{
			otlp_traces_node_free(n);
			return 0;
		}
	}
	existing = otlp_traces_get(n->name);
	if (existing)
	{
		alligator_ht_remove_existing(ac->otlp_traces, &(existing->node));
		otlp_traces_node_free(existing);
	}
	alligator_ht_insert(ac->otlp_traces, &(n->node), n, tommy_strhash_u32(0, n->name));
	glog(L_DEBUG, "otlp_traces_push: loaded '%s'\n", n->name);
	return 1;
}

int otlp_traces_del(json_t *cfg)
{
	const char *name;
	otlp_traces_node *n;

	if (!cfg)
		return 0;
	name = json_string_value(json_object_get(cfg, "name"));
	if (!name)
		return 0;
	n = otlp_traces_get(name);
	if (!n)
		return 0;
	alligator_ht_remove_existing(ac->otlp_traces, &(n->node));
	otlp_traces_node_free(n);
	return 1;
}

static void otlp_traces_dump_list(json_t *obj, const char *key, char **list, size_t n)
{
	json_t *arr;
	size_t i;

	if (!obj || !key || !n)
		return;
	arr = json_array();
	for (i = 0; i < n; i++)
	{
		if (list[i])
			json_array_append_new(arr, json_string(list[i]));
	}
	json_object_set_new(obj, key, arr);
}

char *mask_password(const char *url);

void otlp_traces_generate_conf(void *funcarg, void *arg)
{
	json_t *dst = funcarg;
	otlp_traces_node *n = arg;
	json_t *arr, *ctx, *metrics, *logs;
	char *safe_forward = NULL;

	if (!dst || !n)
		return;
	arr = json_object_get(dst, "otlp_traces");
	if (!arr)
	{
		arr = json_array();
		json_object_set_new(dst, "otlp_traces", arr);
	}
	ctx = json_object();
	json_array_append_new(arr, ctx);
	if (n->name)
		json_object_set_new(ctx, "name", json_string(n->name));
	if (n->forward) {
		safe_forward = mask_password(n->forward);
		json_object_set_new(ctx, "forward", json_string(safe_forward ? safe_forward : n->forward));
		free(safe_forward);
	}
	json_object_set_new(ctx, "forward_enable", json_string(n->forward_enable ? "on" : "off"));

	metrics = json_object();
	json_object_set_new(metrics, "enable", json_string(n->metrics_enable ? "on" : "off"));
	otlp_traces_dump_list(metrics, "include_kind", n->include_kind, n->include_kind_n);
	otlp_traces_dump_list(metrics, "exclude_kind", n->exclude_kind, n->exclude_kind_n);
	otlp_traces_dump_list(metrics, "include_service", n->include_service, n->include_service_n);
	otlp_traces_dump_list(metrics, "exclude_service", n->exclude_service, n->exclude_service_n);
	otlp_traces_dump_list(metrics, "label", n->label, n->label_n);
	json_object_set_new(metrics, "min_duration", json_real(n->min_duration));
	if (n->histogram)
		json_object_set_new(metrics, "histogram", json_string(n->histogram));
	if (n->counter_calls)
		json_object_set_new(metrics, "counter_calls", json_string(n->counter_calls));
	if (n->counter_errors)
		json_object_set_new(metrics, "counter_errors", json_string(n->counter_errors));
	json_object_set_new(ctx, "metrics", metrics);

	logs = json_object();
	json_object_set_new(logs, "enable", json_string(n->logs_enable ? "on" : "off"));
	{
		json_t *emit = json_array();
		if (n->emit_span)
			json_array_append_new(emit, json_string("span"));
		if (n->emit_event)
			json_array_append_new(emit, json_string("event"));
		json_object_set_new(logs, "emit", emit);
	}
	json_object_set_new(logs, "when", json_string(n->logs_when_all ? "all" : (n->logs_when_error ? "error" : "slow")));
	if (n->slow_seconds > 0)
		json_object_set_new(logs, "slow", json_real(n->slow_seconds));
	otlp_traces_dump_list(logs, "include_service", n->logs_include_service, n->logs_include_service_n);
	otlp_traces_dump_list(logs, "exclude_service", n->logs_exclude_service, n->logs_exclude_service_n);
	otlp_traces_dump_list(logs, "exclude_attr", n->exclude_attr, n->exclude_attr_n);
	json_object_set_new(ctx, "logs", logs);
}

void otlp_traces_free_all(void)
{
	if (!ac || !ac->otlp_traces)
		return;
	/* alligator_ht_forfree() already releases the inner table. */
	alligator_ht_forfree(ac->otlp_traces, (void *)otlp_traces_node_free);
	free(ac->otlp_traces);
	ac->otlp_traces = NULL;
}

void otlp_traces_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg)
{
	const char *body = http_data ? http_data->body : configbody;
	size_t body_size = http_data ? http_data->body_size : (configbody ? strlen(configbody) : 0);
	uint8_t method = http_data ? http_data->method : HTTP_METHOD_POST;
	char jsonbuf[192];
	char temp_resp[512];
	uint64_t spans_ok = 0;
	uint64_t spans_invalid = 0;
	json_error_t jerr;
	json_t *root = NULL;
	int parsed = 0;
	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);
	otlp_traces_node *cfg;

	if (!response)
		return;

	if (method != HTTP_METHOD_POST)
	{
		otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "405");
		snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 405 Method Not Allowed\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"use POST\"}\n");
		string_cat(response, temp_resp, strlen(temp_resp));
		return;
	}

	if (!mc)
	{
		snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 503 Service Unavailable\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"no context\"}\n");
		string_cat(response, temp_resp, strlen(temp_resp));
		return;
	}

	cfg = otlp_traces_resolve(carg);

	if (cfg->logs_enable && carg && !carg->name && !carg->log_ch_out_n)
		carglog(mc, L_WARN,
			"otlp_traces_ingest: no log_channel_out on entrypoint; span logs will be counted but not shipped\n");

	{
		char *owned = NULL;
		int gz = gzip_http_maybe_inflate(http_data ? http_data->headers : NULL, body, body_size,
			GZIP_MAX_COMPRESSED_DEFAULT, GZIP_MAX_INFLATED_DEFAULT, &owned, &body, &body_size);
		if (gz == 415)
		{
			otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "415");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 415 Unsupported Media Type\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"unsupported content-encoding\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}
		if (gz == 400)
		{
			otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "400");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"gzip inflate failed\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		if (!body || !body_size)
		{
			otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "202");
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":0}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 202 Accepted\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		/* Forward inflated bytes. Content-Type still comes from the request. */
		otlp_traces_forward_async(mc, cfg, body, body_size, http_data);

		if (otlp_traces_headers_protobuf(http_data))
		{
			parsed = otlp_traces_ingest_protobuf(body, body_size, mc, cfg, &spans_ok, &spans_invalid);
			if (parsed < 0)
			{
				otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "400");
				otlp_traces_metric_inc(mc, "alligator_otlp_traces_spans_total", "result", "invalid");
				snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
				snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
				carglog(mc, L_ERROR, "otlp_traces_ingest: protobuf payload truncated or invalid\n");
				string_cat(response, temp_resp, strlen(temp_resp));
				free(owned);
				return;
			}
			if (!parsed)
				root = json_loadb(body, body_size, 0, &jerr);
		}
		else
		{
			if (otlp_traces_body_json(body, body_size))
				root = json_loadb(body, body_size, 0, &jerr);
			if (root)
				parsed = 1;
			else
			{
				parsed = otlp_traces_ingest_protobuf(body, body_size, mc, cfg, &spans_ok, &spans_invalid);
				if (parsed < 0)
				{
					otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "400");
					otlp_traces_metric_inc(mc, "alligator_otlp_traces_spans_total", "result", "invalid");
					snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
					snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
					carglog(mc, L_ERROR, "otlp_traces_ingest: protobuf payload truncated or invalid\n");
					string_cat(response, temp_resp, strlen(temp_resp));
					free(owned);
					return;
				}
			}
		}

		if (root)
		{
			if (!json_is_object(root) || !otlp_traces_ingest_json(root, mc, cfg, &spans_ok, &spans_invalid))
			{
				json_decref(root);
				otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "400");
				otlp_traces_metric_inc(mc, "alligator_otlp_traces_spans_total", "result", "invalid");
				snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
				snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
				carglog(mc, L_ERROR, "otlp_traces_ingest: JSON missing or invalid resourceSpans\n");
				string_cat(response, temp_resp, strlen(temp_resp));
				free(owned);
				return;
			}
			json_decref(root);
		}
		else if (!parsed)
		{
			otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", "400");
			otlp_traces_metric_inc(mc, "alligator_otlp_traces_spans_total", "result", "invalid");
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			carglog(mc, L_ERROR, "otlp_traces_ingest: payload parse failed (expected OTLP json/protobuf)\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		otlp_traces_metric_add(mc, "alligator_otlp_traces_spans_total", "result", "ok", spans_ok);
		otlp_traces_metric_add(mc, "alligator_otlp_traces_spans_total", "result", "invalid", spans_invalid);
		snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":%" u64 ",\"linesInvalid\":%" u64 "}\n", spans_ok, spans_invalid);
		carglog(mc, L_DEBUG, "otlp_traces_ingest: linesOk=%" u64 ", linesInvalid=%" u64 "\n", spans_ok, spans_invalid);

		{
			uint16_t code = spans_invalid ? 400 : 202;
			const char *status = spans_invalid ? "Bad Request" : "Accepted";
			size_t jl = strlen(jsonbuf);

			otlp_traces_metric_inc(mc, "alligator_otlp_traces_requests_total", "status", spans_invalid ? "400" : "202");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 %" u16 " %s\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", code, status, jl, jsonbuf);
			string_cat(response, temp_resp, strlen(temp_resp));
		}
		free(owned);
		return;
	}
}

int otlp_traces_ingest_protobuf_rpc(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);
	otlp_traces_node *cfg;
	int parsed;

	if (ok)
		*ok = 0;
	if (bad)
		*bad = 0;
	if (!mc || !body || !body_size)
		return 0;

	cfg = otlp_traces_resolve(carg);
	if (cfg->logs_enable && carg && !carg->name && !carg->log_ch_out_n)
		carglog(mc, L_WARN,
			"otlp_traces_ingest: no log_channel_out on entrypoint; span logs will be counted but not shipped\n");

	otlp_traces_forward_async(mc, cfg, body, body_size, NULL);
	parsed = otlp_traces_ingest_protobuf(body, body_size, mc, cfg, ok, bad);
	if (parsed > 0)
	{
		otlp_traces_metric_add(mc, "alligator_otlp_traces_spans_total", "result", "ok", ok ? *ok : 0);
		otlp_traces_metric_add(mc, "alligator_otlp_traces_spans_total", "result", "invalid", bad ? *bad : 0);
	}
	return parsed;
}
