#include "common/selector.h"
#include "common/numeric.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "common/rtime.h"
#include "common/selector.h"
#include "common/json_query.h"
#include "common/validator.h"
#include "common/logs.h"
#include "main.h"
#include <uuid/uuid.h>
#include <time.h>
#include <inttypes.h>
#include <stdlib.h>
#include <math.h>
#define SQL_CREATE "CREATE TABLE IF NOT EXISTS "
#define SQL_INSERT "INSERT INTO "
#define CLICKHOUSE_ENGINE "ENGINE=MergeTree ORDER BY timestamp"
#define CLICKHOUSE_STANDARD_FIELDS "(timestamp DateTime, value Float64"
#define CLICKHOUSE_INSERT_FIELDS "(timestamp, value"
#define PG_STANDARD_FIELDS "(ts tm, value double precision"
#define PG_INSERT_FIELDS "(ts, value"
#define CASSANDRA_STANDARD_FIELDS "(id UUID PRIMARY KEY, time TIMESTAMP, value DOUBLE"
#define CASSANDRA_INSERT_FIELDS "(time, id, value"
extern aconf *ac;
void otlp_protobuf_serialize(metric_node *x, serializer_context *sc, alligator_ht *add_labels);

typedef struct serializer_family_seen
{
	tommy_node node;
	char *key;
} serializer_family_seen;

static int serializer_family_seen_compare(const void *arg, const void *obj)
{
	return strcmp((const char *)arg, ((const serializer_family_seen *)obj)->key);
}

static int serializer_family_seen_add(serializer_context *sc, const char *family)
{
	serializer_family_seen *seen;
	uint32_t hash;

	if (!sc || !family)
		return 1;
	if (!sc->emitted_families)
		return 1;

	hash = tommy_strhash_u32(0, family);
	if (alligator_ht_search(sc->emitted_families, serializer_family_seen_compare, family, hash))
		return 0;

	seen = calloc(1, sizeof(*seen));
	if (!seen)
		return 1;
	seen->key = strdup(family);
	if (!seen->key)
	{
		free(seen);
		return 1;
	}
	alligator_ht_insert(sc->emitted_families, &seen->node, seen, hash);
	return 1;
}

static void serializer_family_seen_free_foreach(void *funcarg, void *arg)
{
	(void)funcarg;
	serializer_family_seen *seen = arg;
	free(seen->key);
	free(seen);
}

/* metricstransform export: rewrite label key and/or value. Caller frees *tk_out and *tv_out when non-NULL. */
static void metric_serializer_label_kv_transform(
	char *metric_name_for_transform,
	char *metric_transform_alt,
	labels_t *labels,
	json_t *metricstransform,
	serializer_context *sc,
	char **tk_out,
	char **tv_out,
	char **key_use,
	size_t *key_len_use)
{
	*tk_out = metric_transform_label_key(metric_name_for_transform, metric_transform_alt,
	    labels->name, labels->key, metricstransform, NULL, sc->an);
	*tv_out = metric_transform_label_value(metric_name_for_transform, metric_transform_alt,
	    labels->name, labels->key, metricstransform, NULL, sc->an);
	*key_use = *tk_out ? *tk_out : labels->name;
	*key_len_use = *tk_out ? strlen(*tk_out) : labels->name_len;
}

int metric_serializer_stored_label_superseded_by_add_label(
	char *metric_name_for_transform,
	char *metric_transform_alt,
	labels_t *labels,
	json_t *metricstransform,
	action_node *an,
	alligator_ht *add_labels)
{
	if (!add_labels || !alligator_ht_count(add_labels) || !labels || !labels->name)
		return 0;
	if (!alligator_ht_search(add_labels, labels_hash_compare, labels->name, ac->metrictree_hashfunc_get(labels->name)))
		return 0;
	if (!metricstransform)
		return 1;
	char *tk = metric_transform_label_key(metric_name_for_transform, metric_transform_alt,
	    labels->name, labels->key, metricstransform, NULL, an);
	if (tk)
	{
		int renamed_off = strcmp(tk, labels->name) != 0;
		free(tk);
		if (renamed_off)
			return 0;
	}
	return 1;
}

static json_t *otlp_export_metrics_root_new(void)
{
	json_t *root = json_object();
	json_t *resourceMetrics = json_array();
	json_t *rm = json_object();
	json_t *resource = json_object();
	json_object_set_new(resource, "attributes", json_array());
	json_object_set_new(rm, "resource", resource);
	json_t *scopeMetrics = json_array();
	json_t *sm = json_object();
	json_object_set_new(sm, "scope", json_object());
	json_t *metrics = json_array();
	json_object_set_new(sm, "metrics", metrics);
	json_array_append_new(scopeMetrics, sm);
	json_object_set_new(rm, "scopeMetrics", scopeMetrics);
	json_array_append_new(resourceMetrics, rm);
	json_object_set_new(root, "resourceMetrics", resourceMetrics);
	return root;
}

static json_t *otlp_metrics_array_from_root(json_t *root)
{
	json_t *rms, *rm, *sms, *sm;

	if (!root)
		return NULL;
	rms = json_object_get(root, "resourceMetrics");
	if (!rms || json_typeof(rms) != JSON_ARRAY || json_array_size(rms) < 1)
		return NULL;
	rm = json_array_get(rms, 0);
	sms = json_object_get(rm, "scopeMetrics");
	if (!sms || json_typeof(sms) != JSON_ARRAY || json_array_size(sms) < 1)
		return NULL;
	sm = json_array_get(sms, 0);
	return json_object_get(sm, "metrics");
}

static json_t *otlp_key_value_string(const char *k, size_t klen, const char *v, size_t vlen)
{
	json_t *kv = json_object();
	json_t *valwrap = json_object();
	json_object_set_new(kv, "key", json_stringn(k, klen));
	json_object_set_new(valwrap, "stringValue", json_stringn(v, vlen));
	json_object_set_new(kv, "value", valwrap);
	return kv;
}

static void otlp_data_point_set_value(json_t *dp, metric_node *x)
{
	int8_t type = x->type;

	if (type == DATATYPE_INT)
	{
		json_object_set_new(dp, "asInt", json_integer(x->i));
	}
	else if (type == DATATYPE_UINT)
	{
		if (x->u <= (uint64_t)INT64_MAX)
		{
			json_object_set_new(dp, "asInt", json_integer((int64_t)x->u));
		}
		else
			json_object_set_new(dp, "asDouble", json_real((double)x->u));
	}
	else if (type == DATATYPE_DOUBLE)
		json_object_set_new(dp, "asDouble", json_real(x->d));
	else
		json_object_set_new(dp, "asDouble", json_real(0.0));
}

serializer_context *serializer_init(int serializer, string *str, char delimiter, string *engine, string *index_template, action_node *an, namespace_struct *ns)
{
	serializer_context *sc = calloc(1, sizeof(*sc));
	if (!sc)
		return NULL;

	sc->serializer = serializer;
	sc->openmetrics = 1;
	sc->an = an;
	sc->ns = ns;
	if (serializer == METRIC_SERIALIZER_OPENMETRICS)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_GRAPHITE)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_STATSD)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_DOGSTATSD)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_DYNATRACE)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_CARBON2)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_INFLUXDB)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_CLICKHOUSE)
	{
		sc->str = str;
		//sc->multistring = calloc(1, 1000*sizeof(void*)); // TODO: why 1000?
		//sc->ms_size = 0;
		sc->multistring = string_tokens_new();
	}
	else if (serializer == METRIC_SERIALIZER_PG)
	{
		sc->str = str;
		//sc->multistring = calloc(1, 1000*sizeof(void*)); // TODO: why 1000?
		//sc->ms_size = 0;
		sc->multistring = string_tokens_new();
	}
	else if (serializer == METRIC_SERIALIZER_JSON)
		sc->json = json_array();
	else if (serializer == METRIC_SERIALIZER_OTLP)
		sc->json = otlp_export_metrics_root_new();
	else if (serializer == METRIC_SERIALIZER_OTLP_PROTOBUF
		|| serializer == METRIC_SERIALIZER_OTLP_GRPC)
		sc->str = str;
	else if (serializer == METRIC_SERIALIZER_DSV)
	{
		sc->str = str;
		sc->delimiter = delimiter;
	}
	else if (serializer == METRIC_SERIALIZER_ELASTICSEARCH)
	{
		sc->str = str;
	}
	else if (serializer == METRIC_SERIALIZER_CASSANDRA)
	{
		sc->str = str;
		//sc->multistring = calloc(1, 1000*sizeof(void*));
		//sc->ms_size = 0;
		sc->multistring = string_tokens_new();
	}

	if (engine)
	{
		sc->engine = string_string_init_dup(engine);
	}

	if (index_template)
	{
		char index_name[255];
		//char index_time_template[255];
		//size_t size = strftime(index_time_template, 255, sc->index_template, localtime(&time.sec));
		//r_time time = setrtime();

		time_t rawtime;
		time(&rawtime);
		size_t size = strftime(index_name, 255, index_template->s, localtime(&rawtime));
		//strlcpy(index_name, sc->index_name->s, sc->index_name->l + 1);
		//strlcpy(index_name + sc->index_name->l, index_time_template, size + 1);
		sc->index_name = string_init_dupn(index_name, size);
	}

	sc->last_metric = "";
	sc->last_family[0] = '\0';
	sc->emitted_families = alligator_ht_init(NULL);

	return sc;
}

void serializer_do(serializer_context *sc, string *str)
{
	if (!sc || !str)
		return;

	int serializer = sc->serializer;
	if (serializer == METRIC_SERIALIZER_JSON && sc->json)
	{
		char *ret = json_dumps(sc->json, JSON_INDENT(2));
		if (ret)
		{
			string_cat(str, ret, strlen(ret));
			free(ret);
		}
	}
	else if (serializer == METRIC_SERIALIZER_OTLP && sc->json)
	{
		char *ret = json_dumps(sc->json, JSON_INDENT(2));
		if (ret)
		{
			string_cat(str, ret, strlen(ret));
			free(ret);
		}
	}
}

void serializer_free(serializer_context *sc)
{
	if (!sc)
		return;

	int serializer = sc->serializer;
	if (serializer == METRIC_SERIALIZER_JSON || serializer == METRIC_SERIALIZER_OTLP)
		json_decref(sc->json);

	if (sc->engine)
		string_free(sc->engine);

	if (sc->index_name)
		string_free(sc->index_name);

	if (sc->emitted_families)
	{
		alligator_ht_foreach_arg(sc->emitted_families, serializer_family_seen_free_foreach, NULL);
		alligator_ht_done(sc->emitted_families);
		free(sc->emitted_families);
	}

	free(sc);
}

void metric_value_serialize_string(metric_node *x, string *str)
{
	int8_t type = x->type;
	if (type == DATATYPE_INT)
		string_int(str, x->i);
	else if (type == DATATYPE_UINT)
		string_uint(str, x->u);
	else if (type == DATATYPE_DOUBLE)
		string_double(str, x->d);
}

json_t *metric_value_serialize_json(metric_node *x)
{
	int8_t type = x->type;
	if (type == DATATYPE_INT)
		return json_integer(x->i);
	else if (type == DATATYPE_UINT)
	{
		if (x->u <= (uint64_t)INT64_MAX)
			return json_integer((json_int_t)x->u);
		/* JSON/jansson integers are int64; keep the exact value as text
		   instead of silently wrapping through a double. */
		{
			char buf[METRIC_NUMBER_MAX_TEXT];
			metric_uint_format(buf, sizeof(buf), x->u);
			return json_string(buf);
		}
	}
	else if (type == DATATYPE_DOUBLE)
	{
		if (isnan(x->d) || isinf(x->d))
		{
			char buf[METRIC_NUMBER_MAX_TEXT];
			metric_double_format(buf, sizeof(buf), x->d);
			return json_string(buf);
		}
		return json_real(x->d);
	}

	return json_integer(0);
}

void json_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	json_t *jlabels = funcarg;
	json_t *value = json_string(labelscont->key);
	json_array_object_insert(jlabels, labelscont->name, value);
}

static void serializer_openmetrics_emit_family_headers(serializer_context *sc, const char *stored_key, const char *export_key)
{
	char family_buf[256];
	char stored_buf[256];
	metric_family_metadata *meta = NULL;
	const char *family_name;
	size_t family_name_len;
	const char *export_for_family;

	if (!sc || !sc->str || !stored_key)
		return;

	export_for_family = (export_key && *export_key) ? export_key : stored_key;
	family_name = prom_family_exposition_resolve(sc->ns, export_for_family, &meta, family_buf, sizeof(family_buf));
	if (!meta && stored_key && strcmp(export_for_family, stored_key) != 0)
	{
		metric_family_metadata *stored_meta = NULL;
		prom_family_exposition_resolve(sc->ns, stored_key, &stored_meta, stored_buf, sizeof(stored_buf));
		meta = stored_meta;
	}
	family_name_len = strlen(family_name);
	if (sc->last_family[0] && !strcmp(sc->last_family, family_name))
		return;
	/* Ordering in the metric tree can interleave components of one family.
	   Emit each family once per scrape regardless of traversal order. */
	if (!serializer_family_seen_add(sc, family_name))
	{
		sc->last_family[0] = '\0';
		return;
	}

	string_cat(sc->str, "# HELP ", 7);
	string_cat(sc->str, (char *)family_name, family_name_len);
	string_cat(sc->str, " ", 1);
	if (meta && meta->help)
		prom_help_escape_and_cat(sc->str, meta->help);
	else
		string_cat(sc->str, (char *)family_name, family_name_len);
	string_cat(sc->str, "\n", 1);

	string_cat(sc->str, "# TYPE ", 7);
	string_cat(sc->str, (char *)family_name, family_name_len);
	string_cat(sc->str, " ", 1);
	{
		const char *metric_type = prom_type_exposition_keyword(meta ? meta->type : METRIC_TYPE_UNTYPED, sc->openmetrics);
		string_cat(sc->str, (char *)metric_type, strlen(metric_type));
	}
	string_cat(sc->str, "\n", 1);

	strlcpy(sc->last_family, family_name, sizeof(sc->last_family));
}

void serialize_json(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	char *transformed_metric_name = labels ? metric_transform_name(labels->key, sc->an) : NULL;
	const char *metric_name_for_transform = transformed_metric_name ? transformed_metric_name : (labels ? labels->key : NULL);
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels ? labels->key : NULL);
	const char *metric_key = labels ? labels->key : NULL;


	json_t *obj = json_object();
	json_t *jlabels = json_object();
	json_t *samples = json_array();


	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, json_add_label_foreach, jlabels);
	}

	while (labels)
	{
		if (labels->key_len && labels->name)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			const char *label_value = tv ? tv : labels->key;
			json_t *value = json_string(label_value);
			json_array_object_insert(jlabels, nk, value);
			if (tk)
				free(tk);
			if (tv)
				free(tv);
		}
		labels = labels->next;
	}

	json_t *sample_value = metric_value_serialize_json(x);
	json_t *sample_expire = json_integer(x->expire_node ? x->expire_node->key : 0);
	r_time time = setrtime();
	int64_t sample_ts = x->sample_ts_set
		? x->sample_ts_ms
		: (int64_t)time.sec * 1000 + (int64_t)(time.nsec / 1000000);
	json_t *sample_timestamp = json_integer(sample_ts);

	json_t *sample = json_object();
	json_array_object_insert(sample, "timestamp", sample_timestamp);
	json_array_object_insert(sample, "value", sample_value);
	json_array_object_insert(sample, "expire", sample_expire);
	json_array_object_insert(samples, "", sample);

	if (metric_key)
	{
		uint8_t prom_type = prom_resolve_type(sc ? sc->ns : NULL, metric_key, NULL);
		json_array_object_insert(obj, "type", json_string(prom_type_exposition_keyword(prom_type, 1)));
	}

	json_array_object_insert(obj, "labels", jlabels);
	json_array_object_insert(obj, "samples", samples);
	json_array_object_insert(sc->json, "", obj);
	if (transformed_metric_name)
		free(transformed_metric_name);
}

void otlp_add_label_foreach(void *funcarg, void* arg)
{
	labels_container *labelscont = (labels_container*)arg;
	json_t *attrs = funcarg;
	glog(L_TRACE, "otlp_add_label_foreach: %s=%s\n", labelscont->name, labelscont->key);
	json_array_append_new(attrs, otlp_key_value_string(labelscont->name, strlen(labelscont->name), labelscont->key, strlen(labelscont->key)));
}

void serialize_otlp(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	json_t *metrics = otlp_metrics_array_from_root(sc->json);
	json_t *metric;
	json_t *attrs;
	json_t *dp;
	json_t *dps;
	json_t *wrap;
	r_time now;
	uint64_t tns;
	char timestr[32];
	int as_sum;

	if (!labels || !metrics)
		return;

	as_sum = prom_metric_serializes_as_otlp_sum(sc ? sc->ns : NULL, labels->key, x->type);

	metric = json_object();
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);
	if (new_name)
	{
		json_object_set_new(metric, "name", json_stringn(new_name, strlen(new_name)));
	}
	else
	{
		json_object_set_new(metric, "name", json_stringn(labels->key, labels->key_len));
	}

	attrs = json_array();
	for (labels = labels->next; labels; labels = labels->next)
	{
		if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			continue;

		if (labels->key_len)
		{
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			const char *label_value = tv ? tv : labels->key;
			size_t label_value_len = tv ? strlen(tv) : labels->key_len;
			json_array_append_new(attrs, otlp_key_value_string(nk, nkl, label_value, label_value_len));
			if (tk)
				free(tk);
			if (tv)
				free(tv);
		}
	}

	if (add_labels)
	{
		alligator_ht_foreach_arg(add_labels, otlp_add_label_foreach, attrs);
	}

	if (x->sample_ts_set)
		tns = (uint64_t)x->sample_ts_ms * 1000000ULL;
	else
	{
		now = setrtime();
		tns = (uint64_t)now.sec * 1000000000ULL + (uint64_t)now.nsec;
	}
	snprintf(timestr, sizeof(timestr), "%" PRIu64, tns);

	dp = json_object();
	if (json_array_size(attrs) > 0)
		json_object_set_new(dp, "attributes", attrs);
	else
		json_decref(attrs);

	json_object_set_new(dp, "timeUnixNano", json_string(timestr));
	otlp_data_point_set_value(dp, x);

	dps = json_array();
	json_array_append_new(dps, dp);

	wrap = json_object();
	json_object_set_new(wrap, "dataPoints", dps);
	if (as_sum)
	{
		json_object_set_new(wrap, "aggregationTemporality", json_integer(2));
		json_object_set_new(wrap, "isMonotonic", json_true());
		json_object_set_new(metric, "sum", wrap);
	}
	else
	{
		json_object_set_new(metric, "gauge", wrap);
	}

	json_array_append_new(metrics, metric);
	if (new_name)
		free(new_name);
}


void serialize_elasticsearch(metric_node *x, serializer_context *sc)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	json_t *obj = json_object();
	json_t *jlabels = json_array();
	//json_t *samples = json_array();

	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	json_t *metric_name = new_name ? json_string(new_name) : json_stringn(labels->key, labels->key_len);
	const char *metric_key = labels->key;

	labels = labels->next;
	while (labels)
	{
		if (labels->key_len && labels->name)
		{
			json_t *label = json_object();
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			json_t *name = json_string(nk);
			json_t *value = tv ? json_string(tv) : json_stringn(labels->key, labels->key_len);
			if (tk)
				free(tk);
			if (tv)
				free(tv);
			json_array_object_insert(label, "name", name);
			json_array_object_insert(label, "value", value);
			json_array_object_insert(jlabels, "", label);
		}
		labels = labels->next;
	}
	if (new_name)
		free(new_name);

	json_t *sample_value = metric_value_serialize_json(x);
	json_t *sample_expire = json_integer(x->expire_node ? x->expire_node->key : 0);

	//r_time time = setrtime();
	char buff[20];
	time_t rawtime;
	time(&rawtime);
	strftime(buff, 20, "%Y-%m-%d %H:%M:%S", localtime(&rawtime));
	json_t *timestamp = json_string(buff);

	json_t *batch_index = json_object();
	json_t *batch__index = json_object();
	json_array_object_insert(batch_index, "index", batch__index);
	if (sc->index_name && sc->index_name->s)
	{
		json_t *jindex_name = json_string(sc->index_name->s);
		json_array_object_insert(batch__index, "_index", jindex_name);
	}

	//json_t *sample = json_object();
	//json_array_object_insert(sample, "metric_name", metric_name);
	//json_array_object_insert(sample, "timestamp", timestamp);
	//json_array_object_insert(sample, "value", sample_value);
	//json_array_object_insert(sample, "expire", sample_expire);
	//json_array_object_insert(samples, "", sample);
	//json_array_object_insert(obj, "samples", samples);
	
	json_array_object_insert(obj, "metric_name", metric_name);
	json_array_object_insert(obj, "timestamp", timestamp);
	json_array_object_insert(obj, "value", sample_value);
	json_array_object_insert(obj, "expire", sample_expire);
	{
		uint8_t prom_type = prom_resolve_type(sc ? sc->ns : NULL, metric_key, NULL);
		json_array_object_insert(obj, "metric_type", json_string(prom_type_exposition_keyword(prom_type, 1)));
	}

	json_array_object_insert(obj, "labels", jlabels);

	string *res = sc->str;

	char *string_index = json_dumps(batch_index, 0);
	if (string_index)
	{
		string_cat(res, string_index, strlen(string_index));
		string_cat(res, "\n", 1);
		free(string_index);
	}

	char *string_obj = json_dumps(obj, 0);
	if (string_obj)
	{
		string_cat(res, string_obj, strlen(string_obj));
		string_cat(res, "\n", 1);
		free(string_obj);
	}
	json_decref(obj);
	json_decref(batch_index);
}

typedef struct openmetrics_add_label_ctx
{
	string *res;
	uint8_t first;
} openmetrics_add_label_ctx;

void openmetrics_add_label_foreach(void *funcarg, void* arg)
{
	labels_container *labelscont = (labels_container*)arg;
	openmetrics_add_label_ctx *ctx = funcarg;
	string *res = ctx->res;

	if (!ctx->first)
		string_cat(res, ",", 1);
	ctx->first = 0;

	string_cat(res, labelscont->name, strlen(labelscont->name));
	string_cat(res, "=\"", 2);
	string_cat_label_value(res, labelscont->key, strlen(labelscont->key));
	string_cat(res, "\"", 1);
}

void serialize_openmetrics(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);
	serializer_openmetrics_emit_family_headers(sc, labels->key, metric_name_for_transform);
	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
	}
	else
	{
		string_cat(res, labels->key, strlen(labels->key));
	}
	int init = 1;

	labels = labels->next;

	if (add_labels && alligator_ht_count(add_labels))
	{
		init = 0;
		string_cat(res, "{", 1);
		openmetrics_add_label_ctx add_labels_ctx = { .res = res, .first = 1 };
		alligator_ht_foreach_arg(add_labels, openmetrics_add_label_foreach, &add_labels_ctx);
	}

	while (labels)
	{
		//printf("labels %p, labels->name: '%s' (%zu), labels->key: '%s' (%zu)\n", labels, labels->name, labels->name_len, labels->key, labels->key_len);
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			if (init)
			{
				string_cat(res, "{", 1);
				init = 0;
			}
			else
				string_cat(res, ",", 1);

			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			string_cat(res, nk, nkl);
			string_cat(res, "=\"", 2);
			if (tv)
			{
				string_cat_label_value(res, tv, strlen(tv));
				free(tv);
			}
			else
				string_cat_label_value(res, labels->key, labels->key_len);
			if (tk)
				free(tk);
			string_cat(res, "\"", 1);
		}
		labels = labels->next;
	}

	if (!init)
		string_cat(res, "}", 1);
	string_cat(res, " ", 1);

	metric_value_serialize_string(x, res);
	if (x->sample_ts_set)
	{
		char ts[METRIC_NUMBER_MAX_TEXT];
		string_cat(res, " ", 1);
		string_cat(res, ts, metric_timestamp_format(ts, sizeof(ts), x->sample_ts_ms, sc->openmetrics));
	}
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}


void graphite_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	string *res = funcarg;
	string_cat(res, ";", 1);
	uint64_t metric_str_start_position = res->l;
	string_cat(res, labelscont->name, strlen(labelscont->name));
	tag_normalizer_graphite(res->s + metric_str_start_position, strlen(labelscont->name));

	string_cat(res, "=", 1);
	metric_str_start_position = res->l;
	string_cat(res, labelscont->key, strlen(labelscont->key));
	tag_normalizer_graphite(res->s + metric_str_start_position, strlen(labelscont->key));
}

void serialize_graphite(metric_node *x, serializer_context *sc, uint64_t sec, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;
	uint64_t metric_str_start_position = res->l;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
		tag_normalizer_graphite(res->s + metric_str_start_position, strlen(new_name));
	}
	else
	{
		string_cat(res, labels->key, labels->key_len);
		tag_normalizer_graphite(res->s + metric_str_start_position, labels->key_len);
	}

	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, graphite_add_label_foreach, res);
	}

	labels = labels->next;
	while (labels)
	{
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			string_cat(res, ";", 1);
			uint64_t metric_str_start_position = res->l;
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			string_cat(res, nk, nkl);
			tag_normalizer_graphite(res->s + metric_str_start_position, nkl);

			string_cat(res, "=", 1);
			metric_str_start_position = res->l;
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				tag_normalizer_graphite(res->s + metric_str_start_position, strlen(tv));
				free(tv);
			}
			else
			{
				string_cat(res, labels->key, labels->key_len);
				tag_normalizer_graphite(res->s + metric_str_start_position, labels->key_len);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}

	string_cat(res, " ", 1);

	metric_value_serialize_string(x, res);
	string_cat(res, " ", 1);
	string_uint(res, sec);
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}

static void carbon2_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	string *res = funcarg;

	string_cat(res, ";", 1);
	string_cat(res, labelscont->name, strlen(labelscont->name));
	string_cat(res, "=", 1);
	string_cat(res, labelscont->key, strlen(labelscont->key));
}

void serialize_carbon2(metric_node *x, serializer_context *sc, uint64_t sec, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);
	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
	}
	else
	{
		string_cat(res, labels->key, strlen(labels->key));
	}

	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, carbon2_add_label_foreach, res);
	}

	labels = labels->next;
	while (labels)
	{
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			string_cat(res, ";", 1);
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			string_cat(res, nk, nkl);
			string_cat(res, "=", 1);
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				free(tv);
			}
			else
				string_cat(res, labels->key, labels->key_len);
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}
	string_cat(res, " ", 1);
	metric_value_serialize_string(x, res);
	string_cat(res, " ", 1);
	string_uint(res, sec);
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}

void influxdb_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	string *res = funcarg;
	string_cat(res, ",", 1);
	string_cat(res, labelscont->name, strlen(labelscont->name));
	string_cat(res, "=", 1);
	string_cat(res, labelscont->key, strlen(labelscont->key));
}

void serialize_influxdb(metric_node *x, serializer_context *sc, r_time now, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;

	uint64_t metric_str_start_position = res->l;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
		metric_str_start_position = res->l - (uint64_t)strlen(new_name);
	}
	else
	{
		string_cat(res, labels->key, labels->key_len);
	}
	tag_normalizer_influxdb(res->s + metric_str_start_position, new_name ? strlen(new_name) : labels->key_len);

	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, influxdb_add_label_foreach, res);
	}

	labels = labels->next;
	while (labels)
	{
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			string_cat(res, ",", 1);
			uint64_t metric_str_start_position = res->l;
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			string_cat(res, nk, nkl);
			tag_normalizer_influxdb(res->s + metric_str_start_position, nkl);

			string_cat(res, "=", 1);
			metric_str_start_position = res->l;
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				tag_normalizer_influxdb(res->s + metric_str_start_position, strlen(tv));
				free(tv);
			}
			else
			{
				string_cat(res, labels->key, labels->key_len);
				tag_normalizer_influxdb(res->s + metric_str_start_position, labels->key_len);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}

	string_cat(res, " value=", 7);
	metric_value_serialize_string(x, res);
	string_cat(res, " ", 1);
	string_uint(res, now.sec);
	string_uint(res, now.nsec);
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}

void serialize_clickhouse(metric_node *x, serializer_context *sc, uint64_t sec)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	char *mtx_new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = mtx_new_name ? mtx_new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	string *res = NULL;

	string *column_names = NULL;
	string *create_table = NULL;
	string *data = NULL;

	if (strcmp(sc->last_metric, labels->key))
	{
		string *res = string_new();
		string_tokens_string_push(sc->multistring, res);

		sc->last_metric = labels->key;
		create_table = string_new();
		string_cat(create_table, SQL_CREATE, strlen(SQL_CREATE));
		string_cat(create_table, labels->key, labels->key_len);
		string_cat(create_table, CLICKHOUSE_STANDARD_FIELDS, strlen(CLICKHOUSE_STANDARD_FIELDS));

		column_names = string_new();
		string_cat(column_names, CLICKHOUSE_INSERT_FIELDS, strlen(CLICKHOUSE_INSERT_FIELDS));

		data = string_new();
		string_cat(data, "(", 1);
		string_uint(data, sec);
		string_cat(data, ",", 1);
		metric_value_serialize_string(x, data);
	}
	else
	{
		string_cat(res, "(", 1);
		string_uint(res, sec);
		string_cat(res, ",", 1);
		metric_value_serialize_string(x, res);
	}

	labels = labels->next;

	while (labels)
	{
		if (labels->key_len)
		{
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			if (data && create_table && column_names)
			{
				string_cat(data, ",'", 2);
				if (tv)
				{
					string_cat(data, tv, strlen(tv));
					free(tv);
				}
				else
					string_cat(data, labels->key, labels->key_len);
				string_cat(data, "'", 1);

				string_cat(create_table, ", ", 1);
				string_cat(create_table, nk, nkl);
				string_cat(create_table, " String ", 8);

				string_cat(column_names, ",", 1);
				string_cat(column_names, nk, nkl);
			}
			else
			{
				string_cat(res, ",'", 2);
				if (tv)
				{
					string_cat(res, tv, strlen(tv));
					free(tv);
				}
				else
					string_cat(res, labels->key, labels->key_len);
				string_cat(res, "'", 1);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}

	if (data && create_table && column_names)
	{
		string_cat(create_table, ") ", 2);

		if (sc->engine)
			string_string_cat(create_table, sc->engine);
		else
			string_cat(create_table, CLICKHOUSE_ENGINE, strlen(CLICKHOUSE_ENGINE));

		string_cat(create_table, ";\n", 2);

		string_merge(res, create_table);


		string *res = string_new();
		string_tokens_string_push(sc->multistring, res);

		string_cat(res, SQL_INSERT, strlen(SQL_INSERT));
		string_cat(res, sc->last_metric, strlen(sc->last_metric));

		string_cat(column_names, ") VALUES", 8);
		string_merge(res, column_names);
		string_cat(res, "\n", 1);

		string_merge(res, data);
	}

	string_cat(res, "),\n", 3);
	if (mtx_new_name)
		free(mtx_new_name);
}

void serialize_cassandra(metric_node *x, serializer_context *sc, uint64_t sec)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	char *mtx_new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = mtx_new_name ? mtx_new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	string *res = NULL;

	string *column_names = NULL;
	string *create_table = NULL;
	string *data = NULL;
	if (strcmp(sc->last_metric, labels->key))
	{
		res = string_new();
		string_tokens_string_push(sc->multistring, res);

		sc->last_metric = labels->key;
		create_table = string_new();
		string_cat(create_table, SQL_CREATE, strlen(SQL_CREATE));
		string_cat(create_table, labels->key, labels->key_len);
		string_cat(create_table, CASSANDRA_STANDARD_FIELDS, strlen(CASSANDRA_STANDARD_FIELDS));

		column_names = string_new();
		string_cat(column_names, CASSANDRA_INSERT_FIELDS, strlen(CASSANDRA_INSERT_FIELDS));

		data = string_new();

		uuid_t uuid;
		uuid_generate_time_safe(uuid);
		char uuid_str[37];
		uuid_unparse_lower(uuid, uuid_str);

		string_cat(data, "(", 1);
		string_uint(data, sec);
		string_cat(data, ",", 1);
		string_cat(data, uuid_str, 36);
		string_cat(data, ",", 1);
		metric_value_serialize_string(x, data);
	}
	else
	{
		uuid_t uuid;
		uuid_generate_time_safe(uuid);
		char uuid_str[37];
		uuid_unparse_lower(uuid, uuid_str);

		string_cat(res, "(", 1);
		string_uint(res, sec);
		string_cat(res, ",", 1);
		string_cat(res, uuid_str, 36);
		string_cat(res, ",", 1);
		metric_value_serialize_string(x, res);
		string_cat(res, "),\n", 3);
	}

	labels = labels->next;

	if (labels) {
		while (labels)
		{
			if (labels->key_len)
			{
				char *tk, *tv;
				char *nk;
				size_t nkl;
				metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
				if (data && create_table && column_names)
				{
					string_cat(data, ",'", 2);
					if (tv)
					{
						string_cat(data, tv, strlen(tv));
						free(tv);
					}
					else
						string_cat(data, labels->key, labels->key_len);
					string_cat(data, "'", 1);

					string_cat(create_table, ", ", 1);
					string_cat(create_table, nk, nkl);
					string_cat(create_table, " TEXT ", 6);

					string_cat(column_names, ",", 1);
					string_cat(column_names, nk, nkl);
				}
				else
				{
					string_cat(res, ",'", 2);
					if (tv)
					{
						string_cat(res, tv, strlen(tv));
						free(tv);
					}
					else
						string_cat(res, labels->key, labels->key_len);
					string_cat(res, "'", 1);
				}
				if (tk)
					free(tk);
			}
			labels = labels->next;
		}
	}

	if (data && create_table && column_names)
	{
		string_cat(create_table, ");\n", 3);

		string_merge(res, create_table);


		string *res = string_new();
		string_tokens_string_push(sc->multistring, res);

		string_cat(res, SQL_INSERT, strlen(SQL_INSERT));
		string_cat(res, sc->last_metric, strlen(sc->last_metric));

		string_cat(column_names, ") VALUES", 8);
		string_merge(res, column_names);
		string_cat(res, "\n", 1);

		string_merge(res, data);
		string_cat(res, ");\n", 3);
	}
	if (mtx_new_name)
		free(mtx_new_name);
}

void serialize_pg(metric_node *x, serializer_context *sc, uint64_t sec)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	char *mtx_new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = mtx_new_name ? mtx_new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	string *res = NULL;

	string *column_names = NULL;
	string *create_table = NULL;
	string *data = NULL;
	if (strcmp(sc->last_metric, labels->key))
	{
		string *res = string_new();
		string_tokens_string_push(sc->multistring, res);

		sc->last_metric = labels->key;
		create_table = string_new();
		string_cat(create_table, SQL_CREATE, strlen(SQL_CREATE));
		string_cat(create_table, labels->key, labels->key_len);
		string_cat(create_table, PG_STANDARD_FIELDS, strlen(PG_STANDARD_FIELDS));

		column_names = string_new();
		string_cat(column_names, PG_INSERT_FIELDS, strlen(PG_INSERT_FIELDS));

		data = string_new();
		string_cat(data, "(", 1);
		string_uint(data, sec);
		string_cat(data, ",", 1);
		metric_value_serialize_string(x, data);
	}
	else
	{
		string_cat(res, "(", 1);
		string_uint(res, sec);
		string_cat(res, ",", 1);
		metric_value_serialize_string(x, res);
	}

	labels = labels->next;

	while (labels)
	{
		if (labels->key_len)
		{
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			if (data && create_table && column_names)
			{
				string_cat(data, ",'", 2);
				if (tv)
				{
					string_cat(data, tv, strlen(tv));
					free(tv);
				}
				else
					string_cat(data, labels->key, labels->key_len);
				string_cat(data, "'", 1);

				string_cat(create_table, ", ", 1);
				string_cat(create_table, nk, nkl);
				string_cat(create_table, " String ", 8);

				string_cat(column_names, ",", 1);
				string_cat(column_names, nk, nkl);
			}
			else
			{
				string_cat(res, ",'", 2);
				if (tv)
				{
					string_cat(res, tv, strlen(tv));
					free(tv);
				}
				else
					string_cat(res, labels->key, labels->key_len);
				string_cat(res, "'", 1);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}

	if (data && create_table && column_names)
	{
		string_cat(create_table, ") ", 2);

		string_cat(create_table, ";\n", 2);

		string_merge(res, create_table);


		string *res = string_new();
		string_tokens_string_push(sc->multistring, res);

		string_cat(res, SQL_INSERT, strlen(SQL_INSERT));
		string_cat(res, sc->last_metric, strlen(sc->last_metric));

		string_cat(column_names, ") VALUES", 8);
		string_merge(res, column_names);
		string_cat(res, "\n", 1);

		string_merge(res, data);
	}

	string_cat(res, "),\n", 3);
	if (mtx_new_name)
		free(mtx_new_name);
}

void serialize_dsv(metric_node *x, serializer_context *sc)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;

	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	while (labels)
	{
		if (labels->key_len)
		{
			char *transformed = metric_transform_label_value((char *)metric_name_for_transform, metric_transform_alt, labels->name, labels->key, metricstransform, NULL, sc->an);
			if (transformed)
			{
				string_cat(res, transformed, strlen(transformed));
				free(transformed);
			}
			else
				string_cat(res, labels->key, labels->key_len);
			string_cat(res, &sc->delimiter, 1);
		}
		else
			string_cat(res, &sc->delimiter, 1);
		labels = labels->next;
	}

	if (new_name)
		free(new_name);

	metric_value_serialize_string(x, res);
	string_cat(res, "\n", 1);
}

void statsd_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	string *res = funcarg;
	string_cat(res, ".", 1);
	uint64_t metric_str_start_position = res->l;
	string_cat(res, labelscont->name, strlen(labelscont->name));
	tag_normalizer_statsd(res->s + metric_str_start_position, strlen(labelscont->name));
	string_cat(res, ".", 1);
	metric_str_start_position = res->l;
	string_cat(res, labelscont->key, strlen(labelscont->key));
	tag_normalizer_statsd(res->s + metric_str_start_position, strlen(labelscont->key));
}

void serialize_statsd(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;
	uint64_t metric_str_start_position = res->l;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);
	const char *metric_key = labels->key;

	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
		metric_str_start_position = res->l - (uint64_t)strlen(new_name);
	}
	else
	{
		string_cat(res, labels->key, labels->key_len);
	}
	tag_normalizer_statsd(res->s + metric_str_start_position, new_name ? strlen(new_name) : labels->key_len);
	labels = labels->next;

	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, statsd_add_label_foreach, res);
	}

	while (labels)
	{
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			string_cat(res, ".", 1);

			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			metric_str_start_position = res->l;
			string_cat(res, nk, nkl);
			tag_normalizer_statsd(res->s + metric_str_start_position, nkl);

			string_cat(res, ".", 1);

			metric_str_start_position = res->l;
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				tag_normalizer_statsd(res->s + metric_str_start_position, strlen(tv));
				free(tv);
			}
			else
			{
				string_cat(res, labels->key, labels->key_len);
				tag_normalizer_statsd(res->s + metric_str_start_position, labels->key_len);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}

	string_cat(res, ":", 1);
	metric_value_serialize_string(x, res);
	string_cat(res, "|", 1);
	if (prom_metric_serializes_as_counter(sc ? sc->ns : NULL, metric_key, x->type))
		string_cat(res, "c", 1);
	else
		string_cat(res, "g", 1);
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}

typedef struct dogstatsd_add_label_ctx
{
	string *res;
	uint8_t first;
} dogstatsd_add_label_ctx;

void dogstatsd_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	dogstatsd_add_label_ctx *ctx = funcarg;
	if (!ctx->first)
		string_cat(ctx->res, ",", 1);
	else
		string_cat(ctx->res, "|#", 2);
	ctx->first = 0;
	string_cat(ctx->res, labelscont->name, strlen(labelscont->name));
	string_cat(ctx->res, ":", 1);
	string_cat(ctx->res, labelscont->key, strlen(labelscont->key));
}

void serialize_dogstatsd(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;

	string *res = sc->str;
	uint64_t metric_str_start_position = res->l;

	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);

	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
		metric_str_start_position = res->l - (uint64_t)strlen(new_name);
	}
	else
	{
		string_cat(res, labels->key, labels->key_len);
	}

	tag_normalizer_statsd(res->s + metric_str_start_position, (size_t)(res->l - metric_str_start_position));

	string_cat(res, ":", 1);
	metric_value_serialize_string(x, res);
	string_cat(res, "|", 1);
	if (prom_metric_serializes_as_counter(sc ? sc->ns : NULL, labels->key, x->type))
		string_cat(res, "c", 1);
	else
		string_cat(res, "g", 1);

	labels = labels->next;

	int tags_start = 1;

	if (add_labels && alligator_ht_count(add_labels))
	{
		dogstatsd_add_label_ctx add_labels_ctx = { .res = res, .first = 1 };
		alligator_ht_foreach_arg(add_labels, dogstatsd_add_label_foreach, &add_labels_ctx);
		tags_start = 0;
	}

	while (labels)
	{
		if (labels->key_len)
		{
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			if (tags_start) {
				tags_start = 0;
				string_cat(res, "|#", 2);
			}
			else
				string_cat(res, ",", 1);

			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			metric_str_start_position = res->l;
			string_cat(res, nk, nkl);
			tag_normalizer_statsd(res->s + metric_str_start_position, nkl);

			string_cat(res, ":", 1);

			metric_str_start_position = res->l;
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				tag_normalizer_statsd(res->s + metric_str_start_position, strlen(tv));
				free(tv);
			}
			else
			{
				string_cat(res, labels->key, labels->key_len);
				tag_normalizer_statsd(res->s + metric_str_start_position, labels->key_len);
			}
			if (tk)
				free(tk);
		}
		labels = labels->next;
	}
	string_cat(res, "\n", 1);
	if (new_name)
		free(new_name);
}

void dynatrace_add_label_foreach(void *funcarg, void *arg)
{
	labels_container *labelscont = (labels_container *)arg;
	string *res = funcarg;
	string_cat(res, ",", 1);
	string_cat(res, labelscont->name, strlen(labelscont->name));
	string_cat(res, "=", 1);
	string_cat(res, labelscont->key, strlen(labelscont->key));
}

typedef struct dynatrace_counter_last {
	char *key;
	double last;
	tommy_node node;
} dynatrace_counter_last;

static int dynatrace_counter_last_compare(const void *arg, const void *obj)
{
	return strcmp((const char *)arg, ((dynatrace_counter_last *)obj)->key);
}

static void dynatrace_counter_last_free_foreach(void *funcarg, void *arg)
{
	(void)funcarg;
	dynatrace_counter_last *entry = arg;
	if (entry->key)
		free(entry->key);
	free(entry);
}

void dynatrace_action_counter_state_free(action_node *an)
{
	if (!an || !an->dynatrace_counter_last)
		return;

	alligator_ht_foreach_arg(an->dynatrace_counter_last, dynatrace_counter_last_free_foreach, NULL);
	alligator_ht_done(an->dynatrace_counter_last);
	free(an->dynatrace_counter_last);
	an->dynatrace_counter_last = NULL;
}

static double dynatrace_metric_node_value(metric_node *x)
{
	if (x->type == DATATYPE_INT)
		return (double)x->i;
	if (x->type == DATATYPE_UINT)
		return (double)x->u;
	if (x->type == DATATYPE_DOUBLE)
	{
		if (isnan(x->d) || isinf(x->d))
			return 0.0;
		return x->d;
	}
	return 0.0;
}

static char *dynatrace_series_key(const char *metric_key, labels_t *labels)
{
	string *key = string_new();

	if (!key || !metric_key)
		return NULL;

	string_cat(key, (char *)metric_key, strlen(metric_key));
	for (labels = labels ? labels->next : NULL; labels; labels = labels->next)
	{
		if (!labels->name_len)
			continue;
		string_cat(key, ",", 1);
		string_cat(key, labels->name, labels->name_len);
		string_cat(key, "=", 1);
		string_cat(key, labels->key, labels->key_len);
	}
	char *ret = strdup(key->s);
	string_free(key);
	return ret;
}

static double dynatrace_counter_delta(action_node *an, const char *series_key, double current)
{
	dynatrace_counter_last *entry;
	uint32_t key_hash;
	double delta;

	if (!series_key)
		return current;

	if (!an)
		return current;

	if (!an->dynatrace_counter_last)
		an->dynatrace_counter_last = alligator_ht_init(NULL);

	key_hash = tommy_strhash_u32(0, (void *)series_key);
	entry = alligator_ht_search(an->dynatrace_counter_last, dynatrace_counter_last_compare, (void *)series_key, key_hash);
	if (!entry)
	{
		entry = calloc(1, sizeof(*entry));
		if (!entry)
			return current;
		entry->key = strdup(series_key);
		if (!entry->key)
		{
			free(entry);
			return current;
		}
		entry->last = current;
		alligator_ht_insert(an->dynatrace_counter_last, &(entry->node), entry, key_hash);
		return current;
	}

	if (current < entry->last)
		delta = current;
	else
		delta = current - entry->last;
	entry->last = current;
	return delta;
}

static void dynatrace_serialize_payload(string *res, metric_node *x, int is_count, action_node *an, const char *series_key)
{
	double delta;

	string_cat(res, " ", 1);
	if (!is_count)
	{
		metric_value_serialize_string(x, res);
		return;
	}

	delta = dynatrace_counter_delta(an, series_key, dynatrace_metric_node_value(x));
	string_cat(res, "count,delta=", 12);
	if (delta == (double)(int64_t)delta)
		string_int(res, (int64_t)delta);
	else
		string_double(res, delta);
}

void serialize_dynatrace(metric_node *x, serializer_context *sc, alligator_ht *add_labels)
{
	labels_t *labels = x->labels;
	json_t *metricstransform = sc && sc->an ? sc->an->metricstransform : NULL;
	string *res = sc->str;

	uint64_t metric_str_start_position = res->l;
	char *new_name = metric_transform_name(labels->key, sc->an);
	const char *metric_name_for_transform = new_name ? new_name : labels->key;
	char *metric_transform_alt = metric_transform_alt_for_include(metric_name_for_transform, labels->key);
	int is_count = prom_metric_serializes_as_counter(sc ? sc->ns : NULL, labels->key, x->type);
	char *series_key = is_count ? dynatrace_series_key(labels->key, labels) : NULL;

	if (new_name)
	{
		string_cat(res, new_name, strlen(new_name));
	}
	else
	{
		string_cat(res, labels->key, labels->key_len);
	}

	tag_normalizer_dynatrace(res->s + metric_str_start_position, (size_t)(res->l - metric_str_start_position));
	labels = labels->next;

	if (add_labels && alligator_ht_count(add_labels))
	{
		alligator_ht_foreach_arg(add_labels, dynatrace_add_label_foreach, res);
	}

	while (labels)
	{
		if (labels->key_len) {
			if (metric_serializer_stored_label_superseded_by_add_label((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc->an, add_labels))
			{
				labels = labels->next;
				continue;
			}

			string_cat(res, ",", 1);
			char *tk, *tv;
			char *nk;
			size_t nkl;
			metric_serializer_label_kv_transform((char *)metric_name_for_transform, metric_transform_alt, labels, metricstransform, sc, &tk, &tv, &nk, &nkl);
			metric_str_start_position = res->l;
			string_cat(res, nk, nkl);
			tag_normalizer_dynatrace(res->s + metric_str_start_position, nkl);

			string_cat(res, "=", 1);

			string_cat(res, "\"", 1);
			metric_str_start_position = res->l;
			if (tv)
			{
				string_cat(res, tv, strlen(tv));
				tag_normalizer_dynatrace(res->s + metric_str_start_position, strlen(tv));
				free(tv);
			}
			else
			{
				string_cat(res, labels->key, labels->key_len);
				tag_normalizer_dynatrace(res->s + metric_str_start_position, labels->key_len);
			}
			if (tk)
				free(tk);
			string_cat(res, "\"", 1);
		}
		labels = labels->next;
	}
	dynatrace_serialize_payload(res, x, is_count, sc ? sc->an : NULL, series_key);
	string_cat(res, "\n", 1);
	if (series_key)
		free(series_key);
	if (new_name)
		free(new_name);
}


void metric_node_serialize(metric_node *x, serializer_context *sc)
{
	action_node *an = sc->an;
	alligator_ht *add_labels = an ? an->labels : NULL;
	if (sc->serializer == METRIC_SERIALIZER_OPENMETRICS)
	{
		serialize_openmetrics(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_GRAPHITE)
	{
		r_time now = setrtime();
		serialize_graphite(x, sc, now.sec, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_STATSD)
	{
		serialize_statsd(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_DOGSTATSD)
	{
		serialize_dogstatsd(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_DYNATRACE)
	{
		serialize_dynatrace(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_CARBON2)
	{
		r_time now = setrtime();
		serialize_carbon2(x, sc, now.sec, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_INFLUXDB)
	{
		r_time now = setrtime();
		serialize_influxdb(x, sc, now, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_CLICKHOUSE)
	{
		r_time now = setrtime();
		serialize_clickhouse(x, sc, now.sec);
	}
	else if (sc->serializer == METRIC_SERIALIZER_PG)
	{
		r_time now = setrtime();
		serialize_pg(x, sc, now.sec);
	}
	else if (sc->serializer == METRIC_SERIALIZER_JSON)
	{
		serialize_json(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_OTLP)
	{
		serialize_otlp(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_OTLP_PROTOBUF
		|| sc->serializer == METRIC_SERIALIZER_OTLP_GRPC)
	{
		otlp_protobuf_serialize(x, sc, add_labels);
	}
	else if (sc->serializer == METRIC_SERIALIZER_ELASTICSEARCH)
	{
		serialize_elasticsearch(x, sc);
	}
	else if (sc->serializer == METRIC_SERIALIZER_DSV)
	{
		serialize_dsv(x, sc);
	}
	else if (sc->serializer == METRIC_SERIALIZER_CASSANDRA)
	{
		r_time now = setrtime();
		serialize_cassandra(x, sc, now.sec);
	}
}
