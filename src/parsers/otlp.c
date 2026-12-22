#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <strings.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <jansson.h>
#include "common/selector.h"
#include "common/numeric.h"
#include "metric/namespace.h"
#include "metric/labels.h"
#include "events/context_arg.h"
#include "common/http.h"
#include "common/logs.h"
#include "common/protobuf_wire.h"
#include "common/http2_grpc.h"
#include "common/rtime.h"
#include "common/validator.h"
#include "cluster/pass.h"
#include "metric/metric_types.h"
#include "parsers/http_proto.h"
#include "parsers/otlp.h"
#include "common/gzip.h"
#include "metric/labels.h"
#include "vrl/type.h"
#include "main.h"

#define OTLP_KEY_MAX 256
#define OTLP_VAL_MAX 1024
#define OTLP_NAME_MAX 1024
#define OTLP_LOGS_MAX_RECORDS 10000
#define OTLP_LOGS_MAX_ATTRS 128

static void otlp_sanitize_attr_key(char *k, size_t len)
{
	for (size_t i = 0; i < len; i++)
	{
		unsigned char c = (unsigned char)k[i];
		if (isalpha(c) || isdigit(c) || c == '_' || c == ':' || c == '.' || c == '-')
			continue;
		k[i] = '_';
	}
}

static int otlp_json_nanos(json_t *j, uint64_t *out);

static int otlp_ingest_value_labels(char *metric_name, metric_number *value, alligator_ht *resource_lbl, alligator_ht *dp_lbl, context_arg *carg, uint8_t metric_type, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	alligator_ht *lbl = NULL;
	int8_t datatype = metric_number_datatype(value);
	void *value_ptr = datatype == DATATYPE_INT ? (void *)&value->i
	                : datatype == DATATYPE_UINT ? (void *)&value->u
	                : (void *)&value->d;

	if (resource_lbl)
		lbl = labels_dup(resource_lbl);
	if (dp_lbl)
	{
		if (lbl)
			labels_merge(lbl, dp_lbl);
		else
			lbl = labels_dup(dp_lbl);
	}

	if (cluster_pass(carg, metric_name, lbl, value_ptr, datatype, METRIC_TYPE_UNTYPED, sample_ts_ms, sample_ts_set))
	{
		labels_hash_free(lbl);
		return 1;
	}
	if (metric_type == METRIC_TYPE_UNTYPED)
		metric_type = METRIC_TYPE_GAUGE;
	namespace_metric_family_set(NULL, carg, metric_name, metric_type, "OTLP exported metric value.");
	metric_add_ttl_ts(metric_name, lbl, value_ptr, datatype, carg, NULL, -1, sample_ts_ms, sample_ts_set);
	return 1;
}

static int otlp_anyvalue_to_buf(json_t *wrap, char *buf, size_t bufsz)
{
	json_t *v;

	if (!wrap || !json_is_object(wrap))
		return 0;
	v = json_object_get(wrap, "stringValue");
	if (v && json_is_string(v))
	{
		const char *s = json_string_value(v);
		if (strlcpy(buf, s ? s : "", bufsz) >= bufsz)
			return 0;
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
		const char *s = json_string_value(v);
		if (strlcpy(buf, s ? s : "", bufsz) >= bufsz)
			return 0;
		return 1;
	}
	v = json_object_get(wrap, "doubleValue");
	if (v && json_is_real(v))
	{
		snprintf(buf, bufsz, "%.17g", json_real_value(v));
		return 1;
	}
	if (v && json_is_string(v))
	{
		const char *s = json_string_value(v);
		if (strlcpy(buf, s ? s : "", bufsz) >= bufsz)
			return 0;
		return 1;
	}
	return 0;
}

static alligator_ht *otlp_kv_array_to_labels(json_t *attrs, context_arg *carg)
{
	size_t n, added = 0;
	alligator_ht *lbl;

	if (!attrs || !json_is_array(attrs))
		return NULL;
	n = json_array_size(attrs);
	if (!n)
		return NULL;

	lbl = alligator_ht_init(NULL);
	for (size_t i = 0; i < n; i++)
	{
		json_t *kv = json_array_get(attrs, i);
		json_t *jkey, *jwrap;
		const char *ks;
		char kbuf[OTLP_KEY_MAX];
		char vbuf[OTLP_VAL_MAX];
		size_t kl;

		if (!json_is_object(kv))
			continue;
		jkey = json_object_get(kv, "key");
		ks = json_is_string(jkey) ? json_string_value(jkey) : NULL;
		if (!ks)
			continue;
		kl = strlcpy(kbuf, ks, sizeof(kbuf));
		if (kl >= sizeof(kbuf))
			continue;
		otlp_sanitize_attr_key(kbuf, strlen(kbuf));
		if (!metric_label_validator(kbuf, strlen(kbuf)))
			continue;
		jwrap = json_object_get(kv, "value");
		if (!otlp_anyvalue_to_buf(jwrap, vbuf, sizeof(vbuf)))
			continue;
		metric_label_value_validator_normalizer(vbuf, strlen(vbuf));
		labels_hash_insert_nocache(lbl, kbuf, vbuf);
		added++;
	}
	if (!added)
	{
		labels_hash_free(lbl);
		return NULL;
	}
	return lbl;
}

/* OTLP JSON normally uses number types; some encoders emit quoted numbers ("asInt":"42"). */
static int otlp_json_scalar_to_double(json_t *j, double *out)
{
	const char *s;
	char *end;

	if (!j)
		return 0;
	if (json_is_real(j))
	{
		*out = json_real_value(j);
		return 1;
	}
	if (json_is_integer(j))
	{
		*out = (double)json_integer_value(j);
		return 1;
	}
	if (json_is_string(j))
	{
		s = json_string_value(j);
		if (!s || !*s)
			return 0;
		*out = strtod(s, &end);
		if (end == s || (end && *end != '\0'))
			return 0;
		return 1;
	}
	return 0;
}

/* Integer-valued OTLP fields must not go through double: asInt is an int64
   and quoted 64-bit values may exceed 2^53. */
static int otlp_json_scalar_to_number(json_t *j, metric_number *out)
{
	out->kind = METRIC_NUMBER_INVALID;
	if (!j)
		return 0;
	if (json_is_real(j))
	{
		out->kind = METRIC_NUMBER_DOUBLE;
		out->d = json_real_value(j);
		return 1;
	}
	if (json_is_integer(j))
	{
		out->kind = METRIC_NUMBER_INT;
		out->i = (int64_t)json_integer_value(j);
		return 1;
	}
	if (json_is_string(j))
	{
		const char *s = json_string_value(j);
		return s && metric_number_parse_cstr(s, out);
	}
	return 0;
}

static int otlp_number_datapoint_value(json_t *dp, metric_number *out)
{
	json_t *j;

	if (!dp || !json_is_object(dp) || !out)
		return 0;
	out->kind = METRIC_NUMBER_INVALID;

	j = json_object_get(dp, "asDouble");
	if (!j)
		j = json_object_get(dp, "doubleValue");
	if (j)
	{
		double d;
		if (otlp_json_scalar_to_double(j, &d))
		{
			out->kind = METRIC_NUMBER_DOUBLE;
			out->d = d;
			return 1;
		}
	}

	j = json_object_get(dp, "asInt");
	if (!j)
		j = json_object_get(dp, "intValue");
	if (j && otlp_json_scalar_to_number(j, out))
		return out->kind != METRIC_NUMBER_INVALID;

	return 0;
}

static uint8_t otlp_ingest_one_datapoint(char *metric_name, json_t *dp, alligator_ht *resource_lbl, context_arg *carg, uint8_t metric_type)
{
	alligator_ht *dp_lbl = NULL;
	json_t *dp_attrs;
	metric_number value;
	int64_t sample_ts_ms = 0;
	uint8_t sample_ts_set = 0;
	uint64_t nanos = 0;

	if (!otlp_number_datapoint_value(dp, &value))
		return 0;

	if (otlp_json_nanos(json_object_get(dp, "timeUnixNano"), &nanos) && nanos)
	{
		sample_ts_ms = (int64_t)(nanos / 1000000ULL);
		sample_ts_set = 1;
	}

	dp_attrs = json_object_get(dp, "attributes");
	if (dp_attrs && json_is_array(dp_attrs) && json_array_size(dp_attrs) > 0)
		dp_lbl = otlp_kv_array_to_labels(dp_attrs, carg);

	otlp_ingest_value_labels(metric_name, &value, resource_lbl, dp_lbl, carg, metric_type, sample_ts_ms, sample_ts_set);
	labels_hash_free(dp_lbl);
	return 1;
}

static uint8_t otlp_json_metric_type(json_t *metric)
{
	json_t *sum_wrap;

	if (!metric || !json_is_object(metric))
		return METRIC_TYPE_GAUGE;
	if (json_object_get(metric, "gauge"))
		return METRIC_TYPE_GAUGE;
	sum_wrap = json_object_get(metric, "sum");
	if (sum_wrap && json_is_object(sum_wrap))
	{
		json_t *mono = json_object_get(sum_wrap, "isMonotonic");
		if (!mono || json_is_true(mono))
			return METRIC_TYPE_COUNTER;
	}
	return METRIC_TYPE_GAUGE;
}

static void otlp_ingest_metric_object(json_t *metric, alligator_ht *resource_lbl, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	json_t *jname, *wrap, *dps;
	const char *name_raw;
	char metric_name[OTLP_NAME_MAX];
	size_t name_len;
	size_t ndp, i;

	if (!metric || !json_is_object(metric))
		return;
	jname = json_object_get(metric, "name");
	name_raw = json_is_string(jname) ? json_string_value(jname) : NULL;
	if (!name_raw)
		return;
	name_len = strlcpy(metric_name, name_raw, sizeof(metric_name));
	if (name_len >= sizeof(metric_name))
	{
		(*bad)++;
		return;
	}
	if (!name_len)
		return;

	wrap = json_object_get(metric, "gauge");
	if (!wrap)
		wrap = json_object_get(metric, "sum");
	if (!wrap || !json_is_object(wrap))
		return;
	dps = json_object_get(wrap, "dataPoints");
	if (!dps || !json_is_array(dps))
		return;
	ndp = json_array_size(dps);
	if (!metric_name_validator_promstatsd(metric_name, name_len))
	{
		*bad += ndp;
		return;
	}
	metric_name_normalizer(metric_name, name_len);
	for (i = 0; i < ndp; i++)
	{
		json_t *dp = json_array_get(dps, i);
		if (otlp_ingest_one_datapoint(metric_name, dp, resource_lbl, carg, otlp_json_metric_type(metric)))
		{
			(*ok)++;
			carg->push_accepted_lines++;
			carg->parser_status = 1;
		}
		else
			(*bad)++;
	}
}

static void otlp_ingest_resource_metrics_json(json_t *root, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	json_t *rms = json_object_get(root, "resourceMetrics");
	size_t nrm, i;

	if (!rms || !json_is_array(rms))
		return;
	nrm = json_array_size(rms);
	for (i = 0; i < nrm; i++)
	{
		json_t *rm = json_array_get(rms, i);
		json_t *resource, *sms;
		alligator_ht *res_lbl = NULL;
		size_t ns, j;

		if (!json_is_object(rm))
			continue;
		resource = json_object_get(rm, "resource");
		if (resource && json_is_object(resource))
			res_lbl = otlp_kv_array_to_labels(json_object_get(resource, "attributes"), carg);
		sms = json_object_get(rm, "scopeMetrics");
		if (sms && json_is_array(sms))
		{
			ns = json_array_size(sms);
			for (j = 0; j < ns; j++)
			{
				json_t *sm = json_array_get(sms, j);
				json_t *metrics;
				size_t nm, k;

				if (!json_is_object(sm))
					continue;
				metrics = json_object_get(sm, "metrics");
				if (!metrics || !json_is_array(metrics))
					continue;
				nm = json_array_size(metrics);
				for (k = 0; k < nm; k++)
					otlp_ingest_metric_object(json_array_get(metrics, k), res_lbl, carg, ok, bad);
			}
		}
		labels_hash_free(res_lbl);
	}
}

static int otlp_pb_read_varint(const uint8_t **p, const uint8_t *end, uint64_t *out)
{
	return pbwire_read_varint(p, end, out);
}

static int otlp_pb_read_fixed64(const uint8_t **p, const uint8_t *end, uint64_t *out)
{
	return pbwire_read_fixed64(p, end, out);
}

static int otlp_pb_read_len(const uint8_t **p, const uint8_t *end, const uint8_t **start, size_t *len)
{
	return pbwire_read_len(p, end, start, len);
}

static int otlp_pb_skip_field(const uint8_t **p, const uint8_t *end, uint8_t wire)
{
	return pbwire_skip_field(p, end, wire);
}

static int otlp_pb_anyvalue_to_buf(const uint8_t *p, size_t len, char *buf, size_t bufsz)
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

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);

		if (tag == 1 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (sl >= bufsz)
				return 0;
			memcpy(buf, s, sl);
			buf[sl] = '\0';
			return 1;
		}
		if (tag == 2 && wire == 0)
		{
			if (!otlp_pb_read_varint(&cur, end, &v))
				return 0;
			snprintf(buf, bufsz, "%s", v ? "true" : "false");
			return 1;
		}
		if (tag == 3 && wire == 0)
		{
			if (!otlp_pb_read_varint(&cur, end, &v))
				return 0;
			snprintf(buf, bufsz, "%" d64, (int64_t)v);
			return 1;
		}
		if (tag == 4 && wire == 1)
		{
			uint64_t u;
			double d;
			if (!otlp_pb_read_fixed64(&cur, end, &u))
				return 0;
			memcpy(&d, &u, sizeof(d));
			snprintf(buf, bufsz, "%.17g", d);
			return 1;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return 0;
}

static int otlp_pb_kv_to_label(const uint8_t *p, size_t len, context_arg *carg, alligator_ht *dst)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	char key[OTLP_KEY_MAX] = {0};
	char val[OTLP_VAL_MAX] = {0};
	int have_key = 0;
	int have_val = 0;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);

		if (tag == 1 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (sl >= sizeof(key))
				return 0;
			memcpy(key, s, sl);
			key[sl] = '\0';
			have_key = 1;
			continue;
		}
		if (tag == 2 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			have_val = otlp_pb_anyvalue_to_buf(s, sl, val, sizeof(val));
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}

	if (!have_key || !have_val)
		return 0;
	otlp_sanitize_attr_key(key, strlen(key));
	if (!metric_label_validator(key, strlen(key)))
		return 0;
	metric_label_value_validator_normalizer(val, strlen(val));
	labels_hash_insert_nocache(dst, key, val);
	return 1;
}

static size_t otlp_pb_count_number_datapoints(const uint8_t *p, size_t len)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	size_t count = 0;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			break;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				break;
			count++;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			break;
	}
	return count;
}

static int otlp_pb_parse_number_datapoint(const uint8_t *p, size_t len, context_arg *carg, alligator_ht **dp_lbl, metric_number *value, int64_t *sample_ts_ms, uint8_t *sample_ts_set)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	alligator_ht *lbl = alligator_ht_init(NULL);
	size_t added = 0;
	int have_value = 0;

	value->kind = METRIC_NUMBER_INVALID;
	*sample_ts_ms = 0;
	*sample_ts_set = 0;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			break;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 7 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				break;
			if (otlp_pb_kv_to_label(s, sl, carg, lbl))
				added++;
			continue;
		}
		if (tag == 3 && wire == 1)
		{
			uint64_t nanos = 0;
			if (!otlp_pb_read_fixed64(&cur, end, &nanos))
				break;
			*sample_ts_ms = (int64_t)(nanos / 1000000ULL);
			*sample_ts_set = nanos ? 1 : 0;
			continue;
		}
		if (tag == 4 && wire == 1)
		{
			uint64_t u;
			double d;
			if (!otlp_pb_read_fixed64(&cur, end, &u))
				break;
			memcpy(&d, &u, sizeof(d));
			value->kind = METRIC_NUMBER_DOUBLE;
			value->d = d;
			have_value = 1;
			continue;
		}
		if (tag == 6 && wire == 1)
		{
			uint64_t u;
			int64_t iv;
			if (!otlp_pb_read_fixed64(&cur, end, &u))
				break;
			memcpy(&iv, &u, sizeof(iv));
			value->kind = METRIC_NUMBER_INT;
			value->i = iv;
			have_value = 1;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			break;
	}

	if (cur != end)
	{
		labels_hash_free(lbl);
		return -1;
	}
	if (!have_value)
	{
		labels_hash_free(lbl);
		return 0;
	}
	if (!added)
	{
		labels_hash_free(lbl);
		lbl = NULL;
	}
	*dp_lbl = lbl;
	return 1;
}

static void otlp_pbw_field_varint(string *dst, uint32_t field, uint64_t v)
{
	pbwire_write_tag(dst, field, 0);
	pbwire_write_varint(dst, v);
}

static uint8_t otlp_pb_sum_is_monotonic(const uint8_t *p, size_t len)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			break;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 3 && wire == 0)
		{
			uint64_t mono = 0;
			if (!otlp_pb_read_varint(&cur, end, &mono))
				break;
			return mono ? METRIC_TYPE_COUNTER : METRIC_TYPE_GAUGE;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			break;
	}
	return METRIC_TYPE_COUNTER;
}

static int otlp_pb_parse_number_data(const uint8_t *p, size_t len, const char *metric_name, int metric_ok, alligator_ht *resource_lbl, context_arg *carg, uint64_t *ok, uint64_t *bad, uint8_t metric_type)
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

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			alligator_ht *dp_lbl = NULL;
			metric_number value;
			int64_t sample_ts_ms = 0;
			uint8_t sample_ts_set = 0;
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (!metric_ok)
			{
				(*bad)++;
				continue;
			}
			{
				int dp_rc = otlp_pb_parse_number_datapoint(s, sl, carg, &dp_lbl, &value, &sample_ts_ms, &sample_ts_set);

				if (dp_rc < 0)
					return 0;
				if (!dp_rc)
				{
					(*bad)++;
					continue;
				}
			}
			otlp_ingest_value_labels((char *)metric_name, &value, resource_lbl, dp_lbl, carg, metric_type, sample_ts_ms, sample_ts_set);
			labels_hash_free(dp_lbl);
			(*ok)++;
			carg->push_accepted_lines++;
			carg->parser_status = 1;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

static int otlp_pb_metric_name(const uint8_t *p, size_t len, char *metric_name, size_t metric_name_sz)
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
		if (!otlp_pb_read_varint(&cur, end, &tagv))
			break;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				break;
			if (sl >= metric_name_sz)
				return 0;
			memcpy(metric_name, s, sl);
			metric_name[sl] = '\0';
			return 1;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			break;
	}
	return 0;
}

static int otlp_pb_parse_metric(const uint8_t *p, size_t len, alligator_ht *resource_lbl, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	char metric_name[OTLP_NAME_MAX];
	int name_ok = otlp_pb_metric_name(p, len, metric_name, sizeof(metric_name));
	int metric_ok = 0;

	if (name_ok)
	{
		size_t nlen = strlen(metric_name);
		if (metric_name_validator_promstatsd(metric_name, nlen))
		{
			metric_name_normalizer(metric_name, nlen);
			metric_ok = 1;
		}
	}

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;
		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if ((tag == 5 || tag == 7) && wire == 2)
		{
			uint8_t metric_type = METRIC_TYPE_GAUGE;

			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (tag == 7)
				metric_type = otlp_pb_sum_is_monotonic(s, sl);
			if (!metric_ok)
				*bad += otlp_pb_count_number_datapoints(s, sl);
			else if (!otlp_pb_parse_number_data(s, sl, metric_name, metric_ok, resource_lbl, carg, ok, bad, metric_type))
				return 0;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

static int otlp_pb_parse_scope_metrics(const uint8_t *p, size_t len, alligator_ht *resource_lbl, context_arg *carg, uint64_t *ok, uint64_t *bad)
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
		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 2 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (!otlp_pb_parse_metric(s, sl, resource_lbl, carg, ok, bad))
				return 0;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

static int otlp_pb_parse_resource_labels(const uint8_t *p, size_t len, context_arg *carg, alligator_ht **out_lbl)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	alligator_ht *lbl = alligator_ht_init(NULL);
	size_t added = 0;
	int bad_wire = 0;

	if (out_lbl)
		*out_lbl = NULL;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;
		if (!otlp_pb_read_varint(&cur, end, &tagv))
		{
			bad_wire = 1;
			break;
		}
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				bad_wire = 1;
				break;
			}
			if (otlp_pb_kv_to_label(s, sl, carg, lbl))
				added++;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
		{
			bad_wire = 1;
			break;
		}
	}

	if (bad_wire)
	{
		labels_hash_free(lbl);
		return 0;
	}
	if (!added)
	{
		labels_hash_free(lbl);
		return 1;
	}
	if (out_lbl)
		*out_lbl = lbl;
	else
		labels_hash_free(lbl);
	return 1;
}

int otlp_ingest_resource_metrics_protobuf(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	const uint8_t *cur = (const uint8_t *)body;
	const uint8_t *end = cur + body_size;
	int parsed_any = 0;
	int parse_err = 0;

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;
		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			const uint8_t *rm_cur;
			const uint8_t *rm_end;
			alligator_ht *res_lbl = NULL;
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			parsed_any = 1;
			rm_cur = s;
			rm_end = s + sl;
			while (rm_cur < rm_end)
			{
				uint64_t rtagv;
				uint8_t rwire;
				uint32_t rtag;
				const uint8_t *rs;
				size_t rsl;
				if (!otlp_pb_read_varint(&rm_cur, rm_end, &rtagv))
				{
					parse_err = 1;
					break;
				}
				rwire = (uint8_t)(rtagv & 0x7);
				rtag = (uint32_t)(rtagv >> 3);
				if (rtag == 1 && rwire == 2)
				{
					if (!otlp_pb_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					labels_hash_free(res_lbl);
					if (!otlp_pb_parse_resource_labels(rs, rsl, carg, &res_lbl))
					{
						parse_err = 1;
						break;
					}
					continue;
				}
				if (rtag == 2 && rwire == 2)
				{
					if (!otlp_pb_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					if (!otlp_pb_parse_scope_metrics(rs, rsl, res_lbl, carg, ok, bad))
					{
						parse_err = 1;
						break;
					}
					continue;
				}
				if (!otlp_pb_skip_field(&rm_cur, rm_end, rwire))
				{
					parse_err = 1;
					break;
				}
			}
			labels_hash_free(res_lbl);
			if (parse_err)
				return 0;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return parsed_any;
}

/* strcasestr is not ISO C99; avoid _GNU_SOURCE and implicit declarations. */
static char *otlp_strcasestr(char *haystack, char *needle)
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

static int otlp_headers_have_protobuf(http_reply_data *http_data)
{
	char *h;
	if (!http_data || !http_data->headers)
		return 0;
	h = http_data->headers;
	if (otlp_strcasestr(h, "content-type:") &&
		(otlp_strcasestr(h, "application/x-protobuf") ||
		 otlp_strcasestr(h, "application/protobuf") ||
		 otlp_strcasestr(h, "application/octet-stream")))
		return 1;
	return 0;
}

static int otlp_body_looks_json(const char *body, size_t body_size)
{
	size_t i = 0;
	while (i < body_size && isspace((unsigned char)body[i]))
		i++;
	if (i >= body_size)
		return 0;
	return body[i] == '{' || body[i] == '[';
}

static void otlp_pbw_tag(string *dst, uint32_t field, uint8_t wire)
{
	pbwire_write_tag(dst, field, wire);
}

static void otlp_pbw_len(string *dst, char *data, size_t len)
{
	pbwire_write_len(dst, data, len);
}

static void otlp_pbw_field_lenmsg(string *dst, uint32_t field, string *msg)
{
	pbwire_write_field_lenmsg(dst, field, msg);
}

static void otlp_pbw_field_fixed64(string *dst, uint32_t field, uint64_t raw)
{
	pbwire_write_field_fixed64(dst, field, raw);
}

static string *otlp_pbw_any_string(char *s, size_t len)
{
	string *msg = string_init(len + 8);
	otlp_pbw_tag(msg, 1, 2);
	otlp_pbw_len(msg, s, len);
	return msg;
}

static string *otlp_pbw_key_value_string(char *k, size_t klen, char *v, size_t vlen)
{
	string *kv = string_init(klen + vlen + 32);
	string *any = otlp_pbw_any_string(v, vlen);
	otlp_pbw_tag(kv, 1, 2);
	otlp_pbw_len(kv, k, klen);
	otlp_pbw_field_lenmsg(kv, 2, any);
	string_free(any);
	return kv;
}

static int otlp_metric_to_pb_value(metric_node *x, uint8_t *field, uint64_t *raw)
{
	double d = 0.0;
	int64_t i = 0;

	if (x->type == DATATYPE_INT)
	{
		i = x->i;
		*field = 6;
		memcpy(raw, &i, sizeof(i));
		return 1;
	}
	if (x->type == DATATYPE_UINT)
	{
		if (x->u <= (uint64_t)INT64_MAX)
		{
			i = (int64_t)x->u;
			*field = 6;
			memcpy(raw, &i, sizeof(i));
			return 1;
		}
		d = (double)x->u;
		*field = 4;
		memcpy(raw, &d, sizeof(d));
		return 1;
	}
	if (x->type == DATATYPE_DOUBLE)
	{
		d = x->d;
		*field = 4;
		memcpy(raw, &d, sizeof(d));
		return 1;
	}
	*field = 4;
	d = 0.0;
	memcpy(raw, &d, sizeof(d));
	return 1;
}

static uint64_t otlp_safe_unix_nano_now(void)
{
	r_time now = setrtime();
	uint64_t sec;

	if (now.sec > 0 && now.nsec >= 0 && now.nsec < 1000000000)
		return (uint64_t)now.sec * 1000000000ULL + (uint64_t)now.nsec;

	sec = (uint64_t)time(NULL);
	if (sec == 0)
		sec = 1;
	return sec * 1000000000ULL;
}

void otlp_protobuf_add_labels_foreach(void *funcarg, void* arg)
{
	labels_container *labelscont = (labels_container*)arg;
	string *dp = (string*)funcarg;
	string *kv = otlp_pbw_key_value_string(labelscont->name, strlen(labelscont->name), labelscont->key, strlen(labelscont->key));
	otlp_pbw_field_lenmsg(dp, 7, kv);
	string_free(kv);
}

void otlp_protobuf_serialize(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x ? x->labels : NULL;
	string *req, *rm, *sm, *metric, *wrap, *dp;
	uint8_t value_field = 0;
	uint64_t value_raw = 0;
	uint64_t time_unix_nano;
	json_t *metricstransform;
	char *new_name;
	const char *metric_name_for_transform;
	char *metric_transform_alt;
	int as_sum;
	uint32_t metric_wrap_field;

	if (!sc || !sc->str || !labels || !labels->key || !labels->key_len)
		return;
	if (!otlp_metric_to_pb_value(x, &value_field, &value_raw))
		return;

	as_sum = prom_metric_serializes_as_otlp_sum(sc->ns, labels->key, x->type);
	metric_wrap_field = as_sum ? 7 : 5;

	metricstransform = sc->an ? sc->an->metricstransform : NULL;
	new_name = metric_transform_name(labels->key, sc->an);
	metric_name_for_transform = new_name ? new_name : labels->key;
	metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	req = string_init(256);
	rm = string_init(256);
	sm = string_init(256);
	metric = string_init(256);
	wrap = string_init(128);
	dp = string_init(256);

	if (add_labels)
	{
		alligator_ht_foreach_arg(add_labels, otlp_protobuf_add_labels_foreach, dp);
	}

	for (labels_t *it = labels->next; it; it = it->next)
	{
		if (it->name_len && it->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, it, metricstransform, sc->an, add_labels))
				continue;

			char *transformed_key = metric_transform_label_key((char *)metric_name_for_transform, metric_transform_alt, it->name, it->key, metricstransform, NULL, sc->an);
			char *transformed = metric_transform_label_value((char *)metric_name_for_transform, metric_transform_alt, it->name, it->key, metricstransform, NULL, sc->an);
			char *kptr = transformed_key ? transformed_key : it->name;
			size_t klen = transformed_key ? strlen(transformed_key) : it->name_len;
			string *kv = transformed
				? otlp_pbw_key_value_string(kptr, klen, transformed, strlen(transformed))
				: otlp_pbw_key_value_string(kptr, klen, it->key, it->key_len);
			if (transformed_key)
				free(transformed_key);
			if (transformed)
				free(transformed);
			otlp_pbw_field_lenmsg(dp, 7, kv);
			string_free(kv);
		}
	}

	time_unix_nano = x->sample_ts_set
		? (uint64_t)x->sample_ts_ms * 1000000ULL
		: otlp_safe_unix_nano_now();
	otlp_pbw_field_fixed64(dp, 3, time_unix_nano);

	otlp_pbw_field_fixed64(dp, value_field, value_raw);
	otlp_pbw_field_lenmsg(wrap, 1, dp);
	if (as_sum)
	{
		otlp_pbw_field_varint(wrap, 2, 2);
		otlp_pbw_field_varint(wrap, 3, 1);
	}

	otlp_pbw_tag(metric, 1, 2);
	if (new_name)
		otlp_pbw_len(metric, new_name, strlen(new_name));
	else
		otlp_pbw_len(metric, labels->key, labels->key_len);
	otlp_pbw_field_lenmsg(metric, metric_wrap_field, wrap);

	otlp_pbw_field_lenmsg(sm, 2, metric);
	otlp_pbw_field_lenmsg(rm, 2, sm);
	otlp_pbw_field_lenmsg(req, 1, rm);

	string_cat(sc->str, req->s, req->l);

	string_free(dp);
	string_free(wrap);
	string_free(metric);
	string_free(sm);
	string_free(rm);
	string_free(req);
	if (new_name)
		free(new_name);
}

/* ---------------- OTLP logs ingest (POST /v1/logs) ---------------- */

static void otlp_logs_metric_inc(context_arg *carg, const char *name, const char *lname, const char *lval)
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

static void otlp_logs_metric_add(context_arg *carg, const char *name, const char *lname, const char *lval, uint64_t n)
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

static void otlp_nanos_to_rfc3339(uint64_t nanos, char *buf, size_t bufsz)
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

static int otlp_json_nanos(json_t *j, uint64_t *out)
{
	double d;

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
	if (otlp_json_scalar_to_double(j, &d))
	{
		if (d < 0)
			return 0;
		*out = (uint64_t)d;
		return 1;
	}
	return 0;
}

static void otlp_bytes_to_hex(const uint8_t *p, size_t len, char *buf, size_t bufsz)
{
	static const char *hex = "0123456789abcdef";
	size_t i;

	if (!buf || !bufsz)
		return;
	if (!p || !len || bufsz < len * 2 + 1)
	{
		buf[0] = '\0';
		return;
	}
	for (i = 0; i < len; i++)
	{
		buf[i * 2] = hex[(p[i] >> 4) & 0xf];
		buf[i * 2 + 1] = hex[p[i] & 0xf];
	}
	buf[len * 2] = '\0';
}

static void otlp_json_hex_field(json_t *doc, const char *key, json_t *j)
{
	const char *s;

	if (!doc || !key || !j)
		return;
	if (json_is_string(j))
	{
		s = json_string_value(j);
		if (s && *s)
			json_object_set_new(doc, key, json_string(s));
	}
}

static int otlp_log_reserved_key(const char *k)
{
	return k && (!strcmp(k, "message") || !strcmp(k, "@timestamp") ||
		!strcmp(k, "severity") || !strcmp(k, "severity_number") ||
		!strcmp(k, "trace_id") || !strcmp(k, "span_id"));
}

static void otlp_attrs_json_into_object(json_t *doc, json_t *attrs)
{
	size_t n, i, added = 0;

	if (!doc || !attrs || !json_is_array(attrs))
		return;
	n = json_array_size(attrs);
	for (i = 0; i < n; i++)
	{
		json_t *kv = json_array_get(attrs, i);
		json_t *jkey, *jwrap;
		const char *ks;
		char kbuf[OTLP_KEY_MAX];
		char vbuf[OTLP_VAL_MAX];
		size_t kl;

		if (added >= OTLP_LOGS_MAX_ATTRS)
			break;
		if (!json_is_object(kv))
			continue;
		jkey = json_object_get(kv, "key");
		ks = json_is_string(jkey) ? json_string_value(jkey) : NULL;
		if (!ks)
			continue;
		kl = strlcpy(kbuf, ks, sizeof(kbuf));
		if (kl >= sizeof(kbuf))
			continue;
		otlp_sanitize_attr_key(kbuf, strlen(kbuf));
		if (otlp_log_reserved_key(kbuf))
			continue;
		jwrap = json_object_get(kv, "value");
		if (!otlp_anyvalue_to_buf(jwrap, vbuf, sizeof(vbuf)))
			continue;
		json_object_set_new(doc, kbuf, json_string(vbuf));
		added++;
	}
}

static void otlp_labels_into_object(json_t *doc, alligator_ht *lbl)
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
		if (!json_is_string(val) || otlp_log_reserved_key(key))
			continue;
		json_object_set(doc, key, val);
	}
	json_decref(tmp);
}

static int otlp_emit_log_document(context_arg *carg, json_t *doc)
{
	int rc;

	if (!carg || !doc)
		return 0;
	if (carg->name)
	{
		if (!vrl_node_get(carg->name))
		{
			carglog(carg, L_ERROR, "otlp_logs_ingest: vrl '%s' not loaded; dropping record\n",
				carg->name);
			return 0;
		}
		rc = vrl_remap_emit_log_document(carg, doc);
		return rc > 0;
	}
	if (!carg->log_ch_out_n)
		return 1; /* parsed ok; nowhere to ship */
	carg_emit_log_document(carg, doc);
	return 1;
}

static int otlp_ingest_one_log_record_json(json_t *lr, alligator_ht *resource_lbl, context_arg *carg)
{
	json_t *doc;
	json_t *body;
	json_t *j;
	char msg[OTLP_VAL_MAX];
	char ts[64];
	uint64_t nanos = 0;
	int have_body = 0;

	if (!lr || !json_is_object(lr) || !carg)
		return 0;

	doc = json_object();
	if (!doc)
		return 0;

	otlp_labels_into_object(doc, resource_lbl);

	j = json_object_get(lr, "timeUnixNano");
	if (!otlp_json_nanos(j, &nanos))
	{
		j = json_object_get(lr, "observedTimeUnixNano");
		otlp_json_nanos(j, &nanos);
	}
	if (nanos)
	{
		otlp_nanos_to_rfc3339(nanos, ts, sizeof(ts));
		json_object_set_new(doc, "@timestamp", json_string(ts));
	}

	j = json_object_get(lr, "severityText");
	if (j && json_is_string(j) && json_string_value(j) && json_string_value(j)[0])
		json_object_set_new(doc, "severity", json_string(json_string_value(j)));

	j = json_object_get(lr, "severityNumber");
	if (j)
	{
		if (json_is_integer(j))
			json_object_set_new(doc, "severity_number", json_integer(json_integer_value(j)));
		else if (json_is_string(j))
		{
			long long sn = atoll(json_string_value(j));
			json_object_set_new(doc, "severity_number", json_integer(sn));
		}
	}

	/* Attributes first (skip reserved keys); mapped OTLP fields always win. */
	otlp_attrs_json_into_object(doc, json_object_get(lr, "attributes"));

	body = json_object_get(lr, "body");
	if (body)
	{
		if (otlp_anyvalue_to_buf(body, msg, sizeof(msg)))
			have_body = 1;
		else
		{
			/* bytes/array/kvlist: keep the record, surface a stable placeholder. */
			strlcpy(msg, "(unrepresentable body)", sizeof(msg));
			have_body = 1;
		}
	}
	json_object_set_new(doc, "message", json_string(have_body ? msg : ""));

	otlp_json_hex_field(doc, "trace_id", json_object_get(lr, "traceId"));
	otlp_json_hex_field(doc, "span_id", json_object_get(lr, "spanId"));

	if (!otlp_emit_log_document(carg, doc))
	{
		json_decref(doc);
		return 0;
	}
	json_decref(doc);
	return 1;
}

static void otlp_ingest_resource_logs_json(json_t *root, context_arg *carg, uint64_t *ok, uint64_t *bad)
{
	json_t *rls = json_object_get(root, "resourceLogs");
	size_t nrl, i;
	uint64_t seen = 0;
	int truncated = 0;

	if (!rls || !json_is_array(rls))
		return;
	nrl = json_array_size(rls);
	for (i = 0; i < nrl; i++)
	{
		json_t *rl = json_array_get(rls, i);
		json_t *resource, *sls;
		alligator_ht *res_lbl = NULL;
		size_t ns, j;

		if (!json_is_object(rl))
			continue;
		resource = json_object_get(rl, "resource");
		if (resource && json_is_object(resource))
			res_lbl = otlp_kv_array_to_labels(json_object_get(resource, "attributes"), carg);
		sls = json_object_get(rl, "scopeLogs");
		if (sls && json_is_array(sls))
		{
			ns = json_array_size(sls);
			for (j = 0; j < ns; j++)
			{
				json_t *sl = json_array_get(sls, j);
				json_t *records;
				size_t nr, k;

				if (!json_is_object(sl))
					continue;
				records = json_object_get(sl, "logRecords");
				if (!records || !json_is_array(records))
					continue;
				nr = json_array_size(records);
				for (k = 0; k < nr; k++)
				{
					if (seen >= OTLP_LOGS_MAX_RECORDS)
					{
						if (!truncated)
						{
							truncated = 1;
							carglog(carg, L_WARN, "otlp_logs_ingest: truncated at %d records\n",
								OTLP_LOGS_MAX_RECORDS);
						}
						(*bad)++;
						continue;
					}
					seen++;
					if (otlp_ingest_one_log_record_json(json_array_get(records, k), res_lbl, carg))
						(*ok)++;
					else
						(*bad)++;
				}
			}
		}
		labels_hash_free(res_lbl);
	}
}

static int otlp_pb_parse_log_record(const uint8_t *p, size_t len, alligator_ht *resource_lbl, context_arg *carg)
{
	const uint8_t *cur = p;
	const uint8_t *end = p + len;
	json_t *doc;
	char msg[OTLP_VAL_MAX];
	char ts[64];
	char hex[132];
	uint64_t time_nano = 0;
	uint64_t observed_nano = 0;
	uint64_t severity_number = 0;
	int have_severity_number = 0;
	int have_body = 0;
	char severity_text[OTLP_VAL_MAX];
	int have_severity_text = 0;
	const uint8_t *trace_p = NULL;
	size_t trace_len = 0;
	const uint8_t *span_p = NULL;
	size_t span_len = 0;
	alligator_ht *albl = alligator_ht_init(NULL);
	size_t attrs_added = 0;

	severity_text[0] = '\0';
	msg[0] = '\0';

	while (cur < end)
	{
		uint64_t tagv;
		uint8_t wire;
		uint32_t tag;
		const uint8_t *s;
		size_t sl;

		if (!otlp_pb_read_varint(&cur, end, &tagv))
		{
			labels_hash_free(albl);
			return -1;
		}
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 1)
		{
			if (!otlp_pb_read_fixed64(&cur, end, &time_nano))
			{
				labels_hash_free(albl);
				return -1;
			}
			continue;
		}
		if (tag == 2 && wire == 0)
		{
			if (!otlp_pb_read_varint(&cur, end, &severity_number))
			{
				labels_hash_free(albl);
				return -1;
			}
			have_severity_number = 1;
			continue;
		}
		if (tag == 3 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				labels_hash_free(albl);
				return -1;
			}
			if (sl >= sizeof(severity_text))
				sl = sizeof(severity_text) - 1;
			memcpy(severity_text, s, sl);
			severity_text[sl] = '\0';
			have_severity_text = 1;
			continue;
		}
		if (tag == 5 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				labels_hash_free(albl);
				return -1;
			}
			if (otlp_pb_anyvalue_to_buf(s, sl, msg, sizeof(msg)))
				have_body = 1;
			else
			{
				strlcpy(msg, "(unrepresentable body)", sizeof(msg));
				have_body = 1;
			}
			continue;
		}
		if (tag == 6 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				labels_hash_free(albl);
				return -1;
			}
			if (albl && attrs_added < OTLP_LOGS_MAX_ATTRS &&
			    otlp_pb_kv_to_label(s, sl, carg, albl))
				attrs_added++;
			continue;
		}
		if (tag == 9 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				labels_hash_free(albl);
				return -1;
			}
			trace_p = s;
			trace_len = sl;
			continue;
		}
		if (tag == 10 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
			{
				labels_hash_free(albl);
				return -1;
			}
			span_p = s;
			span_len = sl;
			continue;
		}
		if (tag == 11 && wire == 1)
		{
			if (!otlp_pb_read_fixed64(&cur, end, &observed_nano))
			{
				labels_hash_free(albl);
				return -1;
			}
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
		{
			labels_hash_free(albl);
			return -1;
		}
	}

	if (cur != end)
	{
		labels_hash_free(albl);
		return -1;
	}

	doc = json_object();
	if (!doc)
	{
		labels_hash_free(albl);
		return 0;
	}
	otlp_labels_into_object(doc, resource_lbl);
	if (attrs_added)
		otlp_labels_into_object(doc, albl);
	labels_hash_free(albl);

	if (!time_nano)
		time_nano = observed_nano;
	if (time_nano)
	{
		otlp_nanos_to_rfc3339(time_nano, ts, sizeof(ts));
		json_object_set_new(doc, "@timestamp", json_string(ts));
	}
	if (have_severity_text)
		json_object_set_new(doc, "severity", json_string(severity_text));
	if (have_severity_number)
		json_object_set_new(doc, "severity_number", json_integer((json_int_t)severity_number));
	json_object_set_new(doc, "message", json_string(have_body ? msg : ""));

	if (trace_p && trace_len && trace_len <= 64)
	{
		otlp_bytes_to_hex(trace_p, trace_len, hex, sizeof(hex));
		json_object_set_new(doc, "trace_id", json_string(hex));
	}
	if (span_p && span_len && span_len <= 64)
	{
		otlp_bytes_to_hex(span_p, span_len, hex, sizeof(hex));
		json_object_set_new(doc, "span_id", json_string(hex));
	}

	if (!otlp_emit_log_document(carg, doc))
	{
		json_decref(doc);
		return 0;
	}
	json_decref(doc);
	return 1;
}

static int otlp_pb_parse_scope_logs(const uint8_t *p, size_t len, alligator_ht *resource_lbl, context_arg *carg, uint64_t *ok, uint64_t *bad, uint64_t *seen, int *truncated)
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

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 2 && wire == 2)
		{
			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			if (seen && *seen >= OTLP_LOGS_MAX_RECORDS)
			{
				if (truncated && !*truncated)
				{
					*truncated = 1;
					carglog(carg, L_WARN, "otlp_logs_ingest: truncated at %d records\n",
						OTLP_LOGS_MAX_RECORDS);
				}
				(*bad)++;
				continue;
			}
			if (seen)
				(*seen)++;
			{
				int lr = otlp_pb_parse_log_record(s, sl, resource_lbl, carg);

				if (lr < 0)
					return 0;
				if (lr)
					(*ok)++;
				else
					(*bad)++;
			}
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return 1;
}

int otlp_ingest_resource_logs_protobuf(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad)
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

		if (!otlp_pb_read_varint(&cur, end, &tagv))
			return 0;
		wire = (uint8_t)(tagv & 0x7);
		tag = (uint32_t)(tagv >> 3);
		if (tag == 1 && wire == 2)
		{
			const uint8_t *rm_cur;
			const uint8_t *rm_end;
			alligator_ht *res_lbl = NULL;

			if (!otlp_pb_read_len(&cur, end, &s, &sl))
				return 0;
			parsed_any = 1;
			rm_cur = s;
			rm_end = s + sl;
			while (rm_cur < rm_end)
			{
				uint64_t rtagv;
				uint8_t rwire;
				uint32_t rtag;
				const uint8_t *rs;
				size_t rsl;

				if (!otlp_pb_read_varint(&rm_cur, rm_end, &rtagv))
				{
					parse_err = 1;
					break;
				}
				rwire = (uint8_t)(rtagv & 0x7);
				rtag = (uint32_t)(rtagv >> 3);
				if (rtag == 1 && rwire == 2)
				{
					if (!otlp_pb_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					labels_hash_free(res_lbl);
					if (!otlp_pb_parse_resource_labels(rs, rsl, carg, &res_lbl))
					{
						parse_err = 1;
						break;
					}
					continue;
				}
				if (rtag == 2 && rwire == 2)
				{
					if (!otlp_pb_read_len(&rm_cur, rm_end, &rs, &rsl))
					{
						parse_err = 1;
						break;
					}
					if (!otlp_pb_parse_scope_logs(rs, rsl, res_lbl, carg, ok, bad, &seen, &truncated))
					{
						parse_err = 1;
						break;
					}
					continue;
				}
				if (!otlp_pb_skip_field(&rm_cur, rm_end, rwire))
				{
					parse_err = 1;
					break;
				}
			}
			labels_hash_free(res_lbl);
			if (parse_err)
				return 0;
			continue;
		}
		if (!otlp_pb_skip_field(&cur, end, wire))
			return 0;
	}
	return parsed_any;
}

void otlp_logs_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg)
{
	const char *body = http_data ? http_data->body : configbody;
	size_t body_size = http_data ? http_data->body_size : (configbody ? strlen(configbody) : 0);
	uint8_t method = http_data ? http_data->method : HTTP_METHOD_PUT;
	char jsonbuf[192];
	char temp_resp[512];
	uint64_t lines_ok = 0;
	uint64_t lines_invalid = 0;
	json_error_t jerr;
	json_t *root = NULL;
	int parsed = 0;
	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);

	if (!response)
		return;

	if (method != HTTP_METHOD_POST)
	{
		otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", "405");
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

	if (!carg || !carg->log_ch_out_n)
		carglog(mc, L_WARN, "otlp_logs_ingest: no log_channel_out on entrypoint; records will be counted but not shipped\n");

	{
		char *owned = NULL;
		int gz = gzip_http_maybe_inflate(http_data ? http_data->headers : NULL, body, body_size,
			GZIP_MAX_COMPRESSED_DEFAULT, GZIP_MAX_INFLATED_DEFAULT, &owned, &body, &body_size);
		if (gz == 415)
		{
			otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", "415");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 415 Unsupported Media Type\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"unsupported content-encoding\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}
		if (gz == 400)
		{
			otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", "400");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"gzip inflate failed\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}
		if (!body || !body_size)
		{
			free(owned);
			otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", "202");
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":0}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 202 Accepted\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			string_cat(response, temp_resp, strlen(temp_resp));
			return;
		}

		if (otlp_headers_have_protobuf(http_data))
		{
			parsed = otlp_ingest_resource_logs_protobuf(body, body_size, mc, &lines_ok, &lines_invalid);
			if (!parsed)
				root = json_loadb(body, body_size, 0, &jerr);
		}
		else
		{
			if (otlp_body_looks_json(body, body_size))
				root = json_loadb(body, body_size, 0, &jerr);
			if (root)
				parsed = 1;
			else
				parsed = otlp_ingest_resource_logs_protobuf(body, body_size, mc, &lines_ok, &lines_invalid);
		}

		if (root)
		{
			otlp_ingest_resource_logs_json(root, mc, &lines_ok, &lines_invalid);
			json_decref(root);
		}
		else if (!parsed)
		{
			otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", "400");
			otlp_logs_metric_inc(mc, "alligator_otlp_logs_records_total", "result", "invalid");
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			carglog(mc, L_ERROR, "otlp_logs_ingest: payload parse failed (expected OTLP json/protobuf)\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		otlp_logs_metric_add(mc, "alligator_otlp_logs_records_total", "result", "ok", lines_ok);
		otlp_logs_metric_add(mc, "alligator_otlp_logs_records_total", "result", "invalid", lines_invalid);

		snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":%" u64 ",\"linesInvalid\":%" u64 "}\n", lines_ok, lines_invalid);
		carglog(mc, L_DEBUG, "otlp_logs_ingest: linesOk=%" u64 ", linesInvalid=%" u64 "\n", lines_ok, lines_invalid);

		{
			uint16_t code = lines_invalid ? 400 : 202;
			const char *status = lines_invalid ? "Bad Request" : "Accepted";
			size_t jl = strlen(jsonbuf);

			otlp_logs_metric_inc(mc, "alligator_otlp_logs_requests_total", "status", lines_invalid ? "400" : "202");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 %" u16 " %s\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", code, status, jl, jsonbuf);
			string_cat(response, temp_resp, strlen(temp_resp));
		}
		free(owned);
		return;
	}
}

void otlp_metrics_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg)
{
	const char *body = http_data ? http_data->body : configbody;
	size_t body_size = http_data ? http_data->body_size : (configbody ? strlen(configbody) : 0);
	uint8_t method = http_data ? http_data->method : HTTP_METHOD_PUT;
	char jsonbuf[192];
	char temp_resp[512];
	uint64_t lines_ok = 0;
	uint64_t lines_invalid = 0;
	json_error_t jerr;
	json_t *root = NULL;
	int parsed = 0;

	context_arg *mc = carg ? carg : (ac ? ac->system_carg : NULL);

	if (!response)
		return;

	if (method != HTTP_METHOD_POST)
	{
		snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 405 Method Not Allowed\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"use POST\"}\n");
		string_cat(response, temp_resp, strlen(temp_resp));
		return;
	}

	if (!mc)
	{
		snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 503 Service Unavailable\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"no metric context\"}\n");
		string_cat(response, temp_resp, strlen(temp_resp));
		return;
	}

	mc->push_accepted_lines = 0;
	mc->parser_status = 0;

	{
		char *owned = NULL;
		int gz = gzip_http_maybe_inflate(http_data ? http_data->headers : NULL, body, body_size,
			GZIP_MAX_COMPRESSED_DEFAULT, GZIP_MAX_INFLATED_DEFAULT, &owned, &body, &body_size);
		if (gz == 415)
		{
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 415 Unsupported Media Type\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"unsupported content-encoding\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}
		if (gz == 400)
		{
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n{\"error\":\"gzip inflate failed\"}\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		if (!body || !body_size)
		{
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":0}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 202 Accepted\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			carglog(mc, L_WARN, "otlp_metrics_ingest: empty body\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		if (otlp_headers_have_protobuf(http_data))
		{
			parsed = otlp_ingest_resource_metrics_protobuf(body, body_size, mc, &lines_ok, &lines_invalid);
			if (!parsed)
				root = json_loadb(body, body_size, 0, &jerr);
		}
		else
		{
			if (otlp_body_looks_json(body, body_size))
				root = json_loadb(body, body_size, 0, &jerr);
			if (root)
				parsed = 1;
			else
				parsed = otlp_ingest_resource_metrics_protobuf(body, body_size, mc, &lines_ok, &lines_invalid);
		}

		if (root)
		{
			otlp_ingest_resource_metrics_json(root, mc, &lines_ok, &lines_invalid);
			json_decref(root);
		}
		else if (!parsed)
		{
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":1}\n");
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 400 Bad Request\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", strlen(jsonbuf), jsonbuf);
			carglog(mc, L_ERROR, "otlp_metrics_ingest: payload parse failed (expected OTLP json/protobuf)\n");
			string_cat(response, temp_resp, strlen(temp_resp));
			free(owned);
			return;
		}

		if (lines_ok == 0 && lines_invalid == 0)
		{
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":0,\"linesInvalid\":0}\n");
			carglog(mc, L_ERROR, "otlp_metrics_ingest: no data points in payload\n");
		}
		else
		{
			snprintf(jsonbuf, sizeof(jsonbuf), "{\"linesOk\":%" u64 ",\"linesInvalid\":%" u64 "}\n", lines_ok, lines_invalid);
			carglog(mc, L_DEBUG, "otlp_metrics_ingest: linesOk=%" u64 ", linesInvalid=%" u64 "\n", lines_ok, lines_invalid);
		}

		{
			uint16_t code = lines_invalid ? 400 : 202;
			const char *status = lines_invalid ? "Bad Request" : "Accepted";
			size_t jl = strlen(jsonbuf);
			snprintf(temp_resp, sizeof(temp_resp), "HTTP/1.1 %" u16 " %s\r\nServer: alligator\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n%s", code, status, jl, jsonbuf);
			string_cat(response, temp_resp, strlen(temp_resp));
		}
		free(owned);
	}
}

void otlp_response_catch(char *metrics, size_t size, context_arg *carg)
{
	json_error_t error;
	json_t *root = json_loads(metrics, 0, &error);
	(void)size;
	if (!root)
	{
		carglog(carg, L_ERROR, "otlp_response_catch: json error on line %d: %s\n", error.line, error.text);
		return;
	}

	json_t *jpartialSuccess = json_object_get(root, "partialSuccess");
	if (jpartialSuccess)
		carg->parser_status = 1;
	else
		carglog(carg, L_ERROR, "otlp_response_catch: wrong answer: '%s'\n", metrics);
	json_decref(root);
}

static int otlp_parse_export_response_protobuf(const uint8_t *buf, size_t size, uint8_t *has_partial, uint64_t *rejected_data_points, char *error_message, size_t error_message_size)
{
	const uint8_t *p = buf;
	const uint8_t *end = buf + size;

	*has_partial = 0;
	*rejected_data_points = 0;
	if (error_message_size)
		error_message[0] = '\0';

	while (p < end)
	{
		uint64_t tag = 0;
		uint32_t field = 0;
		uint8_t wire = 0;

		if (!pbwire_read_varint(&p, end, &tag))
			return 0;
		field = (uint32_t)(tag >> 3);
		wire = (uint8_t)(tag & 0x7);

		if (field == 1 && wire == 2)
		{
			const uint8_t *ps = NULL;
			size_t plen = 0;
			const uint8_t *pp = NULL;
			const uint8_t *pend = NULL;

			if (!pbwire_read_len(&p, end, &ps, &plen))
				return 0;

			pp = ps;
			pend = ps + plen;
			*has_partial = 1;

			while (pp < pend)
			{
				uint64_t ptag = 0;
				uint32_t pfield = 0;
				uint8_t pwire = 0;

				if (!pbwire_read_varint(&pp, pend, &ptag))
					return 0;
				pfield = (uint32_t)(ptag >> 3);
				pwire = (uint8_t)(ptag & 0x7);

				if (pfield == 1 && pwire == 0)
				{
					uint64_t rejected = 0;
					if (!pbwire_read_varint(&pp, pend, &rejected))
						return 0;
					*rejected_data_points = rejected;
				}
				else if (pfield == 2 && pwire == 2)
				{
					const uint8_t *msg = NULL;
					size_t mlen = 0;
					size_t copy_len = 0;
					if (!pbwire_read_len(&pp, pend, &msg, &mlen))
						return 0;

					if (error_message_size)
					{
						copy_len = mlen < (error_message_size - 1) ? mlen : (error_message_size - 1);
						memcpy(error_message, msg, copy_len);
						error_message[copy_len] = '\0';
					}
				}
				else if (!pbwire_skip_field(&pp, pend, pwire))
				{
					return 0;
				}
			}
		}
		else if (!pbwire_skip_field(&p, end, wire))
		{
			return 0;
		}
	}

	return 1;
}

void otlp_protobuf_response_catch(char *metrics, size_t size, context_arg *carg)
{
	if (!carg)
		return;

	if (carg->last_http_code && (carg->last_http_code < 200 || carg->last_http_code > 299))
	{
		carglog(carg, L_ERROR, "otlp_protobuf_response_catch: HTTP status %"u16" indicates failure\n", carg->last_http_code);
		return;
	}

	if (size == 0)
	{
		/* Empty ExportMetricsServiceResponse is a valid protobuf success case. */
		carg->parser_status = 1;
		return;
	}

	if (!metrics)
	{
		carglog(carg, L_ERROR, "otlp_protobuf_response_catch: response size is %zu, but body pointer is NULL\n", size);
		return;
	}

	/*
	 * Some OTLP/HTTP endpoints may still return JSON (for example "{}" or
	 * {"partialSuccess": ...}) even when request payload is protobuf.
	 */
	size_t i = 0;
	while (i < size && (metrics[i] == ' ' || metrics[i] == '\t' || metrics[i] == '\r' || metrics[i] == '\n'))
		++i;

	if (i < size && (metrics[i] == '{' || metrics[i] == '['))
	{
		json_error_t error;
		json_t *root = json_loadb(metrics, size, 0, &error);
		if (!root)
		{
			carglog(carg, L_ERROR, "otlp_protobuf_response_catch: json error on line %d: %s\n", error.line, error.text);
			return;
		}

		if (!json_is_object(root))
		{
			carglog(carg, L_ERROR, "otlp_protobuf_response_catch: unexpected json response type\n");
			json_decref(root);
			return;
		}

		json_t *jpartialSuccess = json_object_get(root, "partialSuccess");
		if (jpartialSuccess || json_object_size(root) == 0)
			carg->parser_status = 1;
		else
			carglog(carg, L_ERROR, "otlp_protobuf_response_catch: unexpected json response body\n");

		json_decref(root);
		return;
	}

	{
		uint8_t has_partial = 0;
		uint64_t rejected_data_points = 0;
		char error_message[512];
		int ok = otlp_parse_export_response_protobuf((const uint8_t*)metrics, size, &has_partial, &rejected_data_points, error_message, sizeof(error_message));

		if (!ok)
		{
			carglog(carg, L_ERROR, "otlp_protobuf_response_catch: malformed protobuf ExportMetricsServiceResponse\n");
			return;
		}

		if (has_partial && (rejected_data_points > 0 || *error_message))
		{
			if (*error_message)
				carglog(carg, L_ERROR, "otlp_protobuf_response_catch: partial success rejected_data_points=%" u64 ", error=\"%s\"\n", rejected_data_points, error_message);
			else
				carglog(carg, L_ERROR, "otlp_protobuf_response_catch: partial success rejected_data_points=%" u64 "\n", rejected_data_points);
			return;
		}

		carg->parser_status = 1;
	}
}

void otlp_grpc_response_catch(char *metrics, size_t size, context_arg *carg)
{
	int grpc_status = -1;
	char status_msg[256];
	char *protobuf = NULL;
	size_t protobuf_len = 0;
	const char *detail;

	if (!carg)
		return;

	status_msg[0] = '\0';
	if (!otlp_grpc_http2_response_parse(metrics, size, &grpc_status, status_msg, sizeof(status_msg), &protobuf, &protobuf_len))
	{
		detail = status_msg[0] ? status_msg : "no detail (empty or truncated buffer)";
		carglog(carg, L_ERROR,
			"otlp_grpc_response_catch: HTTP/2 parse failed grpc-status=-1 detail=\"%s\" size=%zu\n",
			detail, size);
		free(protobuf);
		return;
	}

	detail = status_msg[0] ? status_msg : "no detail";
	if (grpc_status != 0)
	{
		/* -1 = peer GOAWAY/RST or missing trailers; >0 = gRPC application status. */
		carglog(carg, L_ERROR,
			"otlp_grpc_response_catch: export failed grpc-status=%d detail=\"%s\" size=%zu\n",
			grpc_status, detail, size);
		free(protobuf);
		return;
	}

	carglog(carg, L_DEBUG,
		"otlp_grpc_response_catch: ok grpc-status=0 detail=\"%s\" size=%zu protobuf_len=%zu\n",
		detail, size, protobuf_len);

	/* Reuse OTLP/HTTP protobuf response validation on the unwrapped body. */
	otlp_protobuf_response_catch(protobuf ? protobuf : "", protobuf_len, carg);
	free(protobuf);
}
