#include "common/selector.h"
#include "config/get.h"
#include "lang/type.h"
#include "x509/type.h"
#include "common/http.h"
#include "query/type.h"
#include "probe/probe.h"
#include "puppeteer/puppeteer.h"
#include "chromecdp/chromecdp.h"
#include "resolver/resolver.h"
#include "system/linux/sysctl.h"
#include "bpf/bpf.h"
#include "common/json_query.h"
#include "common/logs.h"
#include "common/crc32.h"
#include "common/xxh.h"
#include "common/murmurhash.h"
#include "common/file_stat.h"
#include "common/revocation.h"
#include "scheduler/type.h"
#include "mapping/type.h"
#include "amtail/type.h"
#include "vrl/type.h"
#include "grok/type.h"
#include "parsers/otlp_traces.h"
#include "parsers/multiparser.h"
#include "main.h"
#include "metric/metric_dump.h"
extern aconf *ac;

typedef struct config_get_arg
{
	void *arg;
	json_t *dst;
} config_get_arg;

/* Emit string when n==1, JSON array when n>1 (skip default/unnamed). */
static void conf_dump_log_channel_list(json_t *ctx, const char *key, log_channel **chs, size_t n)
{
	size_t i;
	size_t real_n = 0;
	const char *single = NULL;
	json_t *arr;

	if (!ctx || !key || !chs || !n)
		return;
	for (i = 0; i < n; ++i) {
		if (chs[i] && chs[i]->name && !chs[i]->is_default) {
			++real_n;
			single = chs[i]->name;
		}
	}
	if (!real_n)
		return;
	if (real_n == 1) {
		json_array_object_insert(ctx, (char *)key, json_string(single));
		return;
	}
	arr = json_array();
	for (i = 0; i < n; ++i) {
		if (chs[i] && chs[i]->name && !chs[i]->is_default)
			json_array_append_new(arr, json_string(chs[i]->name));
	}
	json_array_object_insert(ctx, (char *)key, arr);
}

void labels_kv_deserialize(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	labels_container *labelscont = arg;

	json_t *add_label = json_object_get(dst, "add_label");
	if (!add_label)
	{
		add_label = json_object();
		json_array_object_insert(dst, "add_label", add_label);
	}

	if (labelscont->name && labelscont->key)
	{
		json_t *name = json_string(labelscont->key);
		json_array_object_insert(add_label, labelscont->name, name);
	}
}

void env_struct_conf_deserialize(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	env_struct *es = arg;

	json_t *env = json_object_get(dst, "env");
	if (!env)
	{
		env = json_object();
		json_array_object_insert(dst, "env", env);
	}

	if (es->k && es->v)
	{
		json_t *value = json_string(es->v);
		json_array_object_insert(env, es->k, value);
	}
}

void config_global_get(json_t *dst)
{
	if (ac->log_level)
	{
		char *log = get_log_level_by_id(ac->log_level);
		json_t *log_level;
		if (!log)
			log_level =  json_integer(ac->log_level);
		else
			log_level = json_string(log);
		json_array_object_insert(dst, "log_level", log_level);
	}

	if (ac->log_dest)
	{
		json_t *log_dest = json_string(ac->log_dest);
		json_array_object_insert(dst, "log_dest", log_dest);
	}

	if (ac->aggregator_repeat)
	{
		json_t *aggregate_period = json_integer(ac->aggregator_repeat);
		json_array_object_insert(dst, "aggregate_period", aggregate_period);
	}
	if (ac->tls_fs_repeat)
	{
		json_t *aggregate_period = json_integer(ac->tls_fs_repeat);
		json_array_object_insert(dst, "tls_collect_period", aggregate_period);
	}
	if (ac->system_aggregator_repeat)
	{
		json_t *aggregate_period = json_integer(ac->system_aggregator_repeat);
		json_array_object_insert(dst, "system_collect_period", aggregate_period);
	}
	if (ac->query_repeat)
	{
		json_t *aggregate_period = json_integer(ac->query_repeat);
		json_array_object_insert(dst, "query_period", aggregate_period);
	}
	if (ac->cluster_repeat)
	{
		json_t *aggregate_period = json_integer(ac->cluster_repeat);
		json_array_object_insert(dst, "synchronization_period", aggregate_period);
	}
	if (ac->ttl)
	{
		json_t *ttl = json_integer(ac->ttl);
		json_array_object_insert(dst, "ttl", ttl);
	}
	if (ac->percentile_buffer_min)
	{
		json_t *pmin = json_integer(ac->percentile_buffer_min);
		json_array_object_insert(dst, "percentile_buffer_min", pmin);
	}
	if (ac->percentile_calc_every)
	{
		json_t *pce = json_integer(ac->percentile_calc_every);
		json_array_object_insert(dst, "percentile_calc_every", pce);
	}
	if (ac->quantile_window)
	{
		json_t *qw = json_integer(ac->quantile_window);
		json_array_object_insert(dst, "quantile_window", qw);
	}
	if (ac->quantile_window_empty == QUANTILE_WINDOW_EMPTY_ZERO)
	{
		json_t *qe = json_string("zero");
		json_array_object_insert(dst, "quantile_window_empty", qe);
	}

	if (ac->process_shell)
	{
		json_t *process_shell = json_string(ac->process_shell);
		json_array_object_insert(dst, "process_shell", process_shell);
	}

	if (ac->url_scheme_allow && ac->url_scheme_allow->l)
	{
		json_t *schemes = string_tokens_json(ac->url_scheme_allow);
		json_array_object_insert(dst, "url_scheme_allow", schemes);
	}

	if (ac->metrictree_hashfunc == alligator_ht_strhash) {
		json_t *metrictree_hashfunc = json_string("lookup3");
		json_array_object_insert(dst, "metrictree_hashfunc", metrictree_hashfunc);
	}
	else if (ac->metrictree_hashfunc == murmurhash) {
		json_t *metrictree_hashfunc = json_string("murmur");
		json_array_object_insert(dst, "metrictree_hashfunc", metrictree_hashfunc);
	}
	else if (ac->metrictree_hashfunc == crc32) {
		json_t *metrictree_hashfunc = json_string("crc32");
		json_array_object_insert(dst, "metrictree_hashfunc", metrictree_hashfunc);
	}
	else if (ac->metrictree_hashfunc == xxh3_run) {
		json_t *metrictree_hashfunc = json_string("XXH3");
		json_array_object_insert(dst, "metrictree_hashfunc", metrictree_hashfunc);
	}

	char *workers = getenv("UV_THREADPOOL_SIZE");
	uint64_t iworkers = 4;
	if (workers) {
		iworkers = strtoull(workers, NULL, 10);
	}
	json_t *cores = json_integer(iworkers);
	json_array_object_insert(dst, "workers", cores);

	if (ac->persistence_dir)
	{
		json_t *ctx = json_object();

		json_t *persistence_dir = json_string(ac->persistence_dir);
		json_t *persistence_period = json_integer(ac->aggregator_repeat);

		json_array_object_insert(dst, "persistence", ctx);

		json_array_object_insert(ctx, "directory", persistence_dir);
		json_array_object_insert(ctx, "period", persistence_period);
		persistence_promql_lock();
		if (ac->persistence_promql_count && ac->persistence_promql)
		{
			json_t *promql = json_array();
			size_t i;
			for (i = 0; i < ac->persistence_promql_count; i++)
				json_array_append_new(promql, json_string(ac->persistence_promql[i] ? ac->persistence_promql[i] : ""));
			json_array_object_insert(ctx, "promql", promql);
		}
		persistence_promql_unlock();
	}
}

char *mask_password(const char *url) {
	const char *scheme_end = strstr(url, "//");
	if (!scheme_end)
		return strdup(url);

	const char *at = strchr(scheme_end + 2, '@');
	if (!at)
		return strdup(url);

	/* Redact full userinfo (login and/or password) before '@'. */
	const char *mask = "*******";
	size_t prefix_len = (size_t)(scheme_end + 2 - url);
	size_t suffix_len = strlen(at);
	size_t mask_len = strlen(mask);

	char *result = malloc(prefix_len + mask_len + suffix_len + 1);
	if (!result)
		return NULL;

	memcpy(result, url, prefix_len);
	memcpy(result + prefix_len, mask, mask_len);
	memcpy(result + prefix_len + mask_len, at, suffix_len);
	result[prefix_len + mask_len + suffix_len] = '\0';

	return result;
}

void aggregator_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	context_arg *carg = arg;

	json_t *aggregate = json_object_get(dst, "aggregate");
	if (!aggregate)
	{
		aggregate = json_array();
		json_array_object_insert(dst, "aggregate", aggregate);
	}

	json_t *ctx = json_object();
	json_array_object_insert(aggregate, NULL, ctx);

	if (carg->url)
	{
		char *strurl = mask_password(carg->url);
		json_t *url = json_string(strurl);
		json_array_object_insert(ctx, "url", url);
		free(strurl);
	}

	if (carg->tls_ca_file)
	{
		json_t *ca_certificate = json_string(carg->tls_ca_file);
		json_array_object_insert(ctx, "tls_ca", ca_certificate);
	}

	if (carg->tls_cert_file)
	{
		json_t *tls_certificate = json_string(carg->tls_cert_file);
		json_array_object_insert(ctx, "tls_certificate", tls_certificate);
	}

	if (carg->tls_key_file)
	{
		json_t *tls_key = json_string(carg->tls_key_file);
		json_array_object_insert(ctx, "tls_key", tls_key);
	}

	if (carg->tls_server_name)
	{
		json_t *tls_server_name = json_string(carg->tls_server_name);
		json_array_object_insert(ctx, "tls_server_name", tls_server_name);
	}

	if (carg->tls_verify)
		json_array_object_insert(ctx, "tls_verify", json_string("on"));
	if (carg->tls_verify_client == REV_VERIFY_CLIENT_REQUIRE)
		json_array_object_insert(ctx, "tls_verify_client", json_string("require"));
	else if (carg->tls_verify_client == REV_VERIFY_CLIENT_OPTIONAL)
		json_array_object_insert(ctx, "tls_verify_client", json_string("optional"));
	revocation_policy_export_json(ctx, &carg->rev, 1);

	if (carg->parser_name)
	{
		json_t *parser_name = json_string(carg->parser_name);
		json_array_object_insert(ctx, "handler", parser_name);
	}

	if (carg->follow_redirects)
	{
		json_t *follow_redirects = json_integer(carg->follow_redirects);
		json_array_object_insert(ctx, "follow_redirects", follow_redirects);
	}

	if (carg->period)
	{
		json_t *period = json_integer(carg->period);
		json_array_object_insert(ctx, "period", period);
	}

	if (carg->parser_handler == dns_handler)
	{
		json_t *resolve = json_string(carg->data);
		json_array_object_insert(ctx, "resolve", resolve);
	}

	if (carg->key)
	{
		json_t *key = json_string(carg->key);
		json_array_object_insert(ctx, "key", key);
	}

	if (carg->bind_address)
	{
		char bind_address[255];
		snprintf(bind_address, 254, "%s:%d", carg->bind_address, carg->bind_port);
		json_t *jbind_address = json_string(carg->bind_address);
		json_array_object_insert(ctx, "bind_address", jbind_address);
	}

	if (carg->proxy && carg->proxy->url)
	{
		char *strproxy = mask_password(carg->proxy->url);
		json_t *jproxy = json_string(strproxy);
		json_array_object_insert(ctx, "proxy", jproxy);
		free(strproxy);
	}

	if (carg->script)
	{
		json_t *script = json_string(carg->script);
		json_array_object_insert(ctx, "script", script);
	}

	if (carg->threaded_loop_name)
	{
		json_t *threaded_loop_name = json_string(carg->threaded_loop_name);
		json_array_object_insert(ctx, "threaded_loop_name", threaded_loop_name);
	}

	if (carg->log_level_defined)
	{
		char *log = get_log_level_by_id(carg->log_level);
		json_t *log_level;
		if (!log)
			log_level =  json_integer(carg->log_level);
		else
			log_level = json_string(log);
		json_array_object_insert(ctx, "log_level", log_level);
	}

	if (carg->ml_enabled && carg->ml_start_pattern && carg->ml_condition_pattern)
	{
		json_array_object_insert(ctx, "start_pattern", json_string(carg->ml_start_pattern));
		json_array_object_insert(ctx, "condition_pattern", json_string(carg->ml_condition_pattern));
		json_array_object_insert(ctx, "multiline_mode",
					 json_string(alligator_ml_mode_to_str(carg->ml_mode)));
	}

	if (carg->log_ch && carg->log_ch->name && !carg->log_ch->is_default)
	{
		json_t *log_channel = json_string(carg->log_ch->name);
		json_array_object_insert(ctx, "log_channel", log_channel);
	}

	conf_dump_log_channel_list(ctx, "log_channel_raw", carg->log_ch_raw, carg->log_ch_raw_n);
	conf_dump_log_channel_list(ctx, "log_channel_out", carg->log_ch_out, carg->log_ch_out_n);

	if (carg->url && !strncmp(carg->url, "file://", 7))
	{
		if (carg->state == FILESTAT_STATE_BEGIN)
		{
			json_t *state = json_string("begin");
			json_array_object_insert(ctx, "state", state);
		}
		else if (carg->state == FILESTAT_STATE_SAVE)
		{
			json_t *state = json_string("save");
			json_array_object_insert(ctx, "state", state);
		}
		else if (carg->state == FILESTAT_STATE_FORGET)
		{
			json_t *state = json_string("forget");
			json_array_object_insert(ctx, "state", state);
		}
		else if (carg->state == FILESTAT_STATE_STREAM)
		{
			json_t *state = json_string("stream");
			json_array_object_insert(ctx, "state", state);
		}

		if (carg->notify == 1)
		{
			json_t *notify = json_string("true");
			json_array_object_insert(ctx, "notify", notify);
		}
		else if (carg->notify == 2)
		{
			json_t *notify = json_string("only");
			json_array_object_insert(ctx, "notify", notify);
		}

		if (carg->file_match)
			json_array_object_insert(ctx, "match", json_string(carg->file_match));
	}

	if (carg->labels)
		alligator_ht_foreach_arg(carg->labels, labels_kv_deserialize, ctx);


	if (carg->env)
		alligator_ht_foreach_arg(carg->env, env_struct_conf_deserialize, ctx);

	if (carg->pquery) {
		json_t *pquery_arr = json_array();
		json_array_object_insert(ctx, "pquery", pquery_arr);
		for (uint8_t i = 0; i < carg->pquery_size; ++i) {
			json_t *pquery = json_string(carg->pquery[i]);
			json_array_object_insert(pquery_arr, "", pquery);
		}
	}

	if (carg->metricstransform)
	{
		json_t *metricstransform = json_deep_copy(carg->metricstransform);
		if (metricstransform)
			json_array_object_insert(ctx, "metricstransform", metricstransform);
	}

	if (carg->metric_filter)
	{
		json_t *metric_filter = json_deep_copy(carg->metric_filter);
		if (metric_filter)
			json_array_object_insert(ctx, "metric_filter", metric_filter);
	}

	if (carg->metric_name_transform_pattern)
		json_array_object_insert(ctx, "metric_name_transform_pattern", json_string(carg->metric_name_transform_pattern));
	if (carg->metric_name_transform_replacement)
		json_array_object_insert(ctx, "metric_name_transform_replacement", json_string(carg->metric_name_transform_replacement));

	if (carg->buffer_request_size)
	{
		json_t *buffer_request_size = json_integer(carg->buffer_request_size);
		json_array_object_insert(ctx, "buffer_request_size", buffer_request_size);
	}

	if (carg->buffer_response_size)
	{
		json_t *buffer_response_size = json_integer(carg->buffer_response_size);
		json_array_object_insert(ctx, "buffer_response_size", buffer_response_size);
	}
}

void amtail_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	amtail_node *an = arg;

	json_t *mtail = json_object_get(dst, "mtail");
	if (!mtail)
	{
		mtail = json_array();
		json_array_object_insert(dst, "mtail", mtail);
	}

	json_t *ctx = json_object();
	json_array_object_insert(mtail, NULL, ctx);

	if (an->name)
		json_array_object_insert(ctx, "name", json_string(an->name));

	if (an->script)
		json_array_object_insert(ctx, "script", json_string(an->script));

	if (an->key)
		json_array_object_insert(ctx, "key", json_string(an->key));
}

void vrl_generate_conf(void *funcarg, void *arg)
{
	json_t *dst = funcarg;
	vrl_node *vn = arg;

	json_t *vrl = json_object_get(dst, "vrl");
	if (!vrl) {
		vrl = json_array();
		json_array_object_insert(dst, "vrl", vrl);
	}

	json_t *ctx = json_object();
	json_array_object_insert(vrl, NULL, ctx);

	if (vn->name)
		json_array_object_insert(ctx, "name", json_string(vn->name));
	if (vn->script)
		json_array_object_insert(ctx, "script", json_string(vn->script));
	if (vn->program)
		json_array_object_insert(ctx, "program", json_string(vn->program));
	if (vn->key)
		json_array_object_insert(ctx, "key", json_string(vn->key));
	if (vn->dns_timeout_ms)
		json_array_object_insert(ctx, "dns_timeout", json_integer((json_int_t)vn->dns_timeout_ms));
	if (vn->dns_poll_ms)
		json_array_object_insert(ctx, "dns_poll", json_integer((json_int_t)vn->dns_poll_ms));
	if (vn->dns_negative_ttl_ms)
		json_array_object_insert(ctx, "dns_negative_ttl",
					 json_integer((json_int_t)vn->dns_negative_ttl_ms));
	if (vn->dns_negative_cache_max)
		json_array_object_insert(ctx, "dns_negative_cache_max",
					 json_integer((json_int_t)vn->dns_negative_cache_max));
	if (vn->ml_enabled && vn->ml_start_pattern && vn->ml_condition_pattern) {
		json_t *ml = json_object();
		json_object_set_new(ml, "mode", json_string(alligator_ml_mode_to_str(vn->ml_mode)));
		json_object_set_new(ml, "start_pattern", json_string(vn->ml_start_pattern));
		json_object_set_new(ml, "condition_pattern", json_string(vn->ml_condition_pattern));
		json_object_set_new(ctx, "multiline", ml);
	}
}

typedef struct grok_config_get_arg
{
	json_t *dst;
	char *key;
} grok_config_get_arg;

void grok_node_generate_conf(void *funcarg, void* arg)
{
	grok_config_get_arg *garg = funcarg;
	grok_node *gn = arg;

	if (!garg || !garg->dst || !gn)
		return;

	json_t *grok = json_object_get(garg->dst, "grok");
	if (!grok)
	{
		grok = json_array();
		json_array_object_insert(garg->dst, "grok", grok);
	}

	json_t *ctx = json_object();
	json_array_object_insert(grok, NULL, ctx);

	if (gn->name)
	{
		json_array_object_insert(ctx, "name", json_string(gn->name));
		/* Keep legacy delete path compatible where grok_del expects "make". */
		json_array_object_insert(ctx, "make", json_string(gn->name));
	}

	if (garg->key)
		json_array_object_insert(ctx, "key", json_string(garg->key));

	if (gn->is_constant) {
		json_array_object_insert(ctx, "type", json_string("constant"));
		char vbuf[64];
		snprintf(vbuf, sizeof(vbuf), "%.17g", gn->constant_value);
		json_array_object_insert(ctx, "value", json_string(vbuf));
	} else if (gn->is_none) {
		json_array_object_insert(ctx, "type", json_string("none"));
	} else {
		if (gn->value)
			json_array_object_insert(ctx, "value", json_string(gn->value));
		if (gn->is_gauge)
			json_array_object_insert(ctx, "type", json_string("gauge"));
	}

	if (gn->match && gn->match->s)
		json_array_object_insert(ctx, "match", json_string(gn->match->s));
}

void grok_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	grok_ds *gps = arg;

	if (!dst || !gps || !gps->hash)
		return;

	grok_config_get_arg garg = { .dst = dst, .key = gps->key };
	alligator_ht_foreach_arg(gps->hash, grok_node_generate_conf, &garg);
}

void lang_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	lang_options *lo = arg;

	json_t *lang = json_object_get(dst, "lang");
	if (!lang)
	{
		lang = json_array();
		json_array_object_insert(dst, "lang", lang);
	}

	json_t *ctx = json_object();
	json_array_object_insert(lang, NULL, ctx);
	if (lo->key)
	{
		json_t *key = json_string(lo->key);
		json_array_object_insert(ctx, "key", key);
	}

	if (lo->lang)
	{
		json_t *lang = json_string(lo->lang);
		json_array_object_insert(ctx, "lang", lang);
	}

	if (lo->method)
	{
		json_t *method = json_string(lo->method);
		json_array_object_insert(ctx, "method", method);
	}

	if (!(lo->hidden_arg) && (lo->arg))
	{
		json_t *arg = json_string(lo->arg);
		json_array_object_insert(ctx, "arg", arg);
		json_array_object_insert(ctx, "hidden_arg", json_false());
	}

	if (lo->hidden_arg)
	{
		json_array_object_insert(ctx, "hidden_arg", json_true());
	}

	if (lo->file)
	{
		json_t *file = json_string(lo->file);
		json_array_object_insert(ctx, "file", file);
	}

	if (lo->module)
	{
		json_t *module = json_string(lo->module);
		json_array_object_insert(ctx, "module", module);
	}

	if (lo->query)
	{
		json_t *query = json_string(lo->query);
		json_array_object_insert(ctx, "query", query);
	}

	if (lo->log_level_defined)
	{
		char *log = get_log_level_by_id(lo->log_level);
		json_t *log_level;
		if (!log)
			log_level =  json_integer(lo->log_level);
		else
			log_level = json_string(log);
		json_array_object_insert(ctx, "log_level", log_level);
	}

	if (lo->conf)
	{
		json_t *conf = json_integer(lo->conf);
		json_array_object_insert(ctx, "conf", conf);
	}

	if (lo->serializer)
	{
		json_t *sertype = NULL;
		if (lo->serializer == METRIC_SERIALIZER_JSON)
			sertype = json_string("json");
		else if (lo->serializer == METRIC_SERIALIZER_OPENMETRICS)
			sertype = json_string("openmetrics");
		else if (lo->serializer == METRIC_SERIALIZER_DSV)
			sertype = json_string("dsv");
		else
			sertype = json_string("none");
		json_array_object_insert(ctx, "serializer", sertype);
	}

	if (lo->carg)
	{
		if (lo->carg->labels)
			alligator_ht_foreach_arg(lo->carg->labels, labels_kv_deserialize, ctx);
		if (lo->carg->metricstransform)
		{
			json_t *metricstransform = json_deep_copy(lo->carg->metricstransform);
			if (metricstransform)
				json_array_object_insert(ctx, "metricstransform", metricstransform);
		}
	}
}

void fs_x509_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	x509_fs_t *tls_fs = arg;

	json_t *x509 = json_object_get(dst, "x509");
	if (!x509)
	{
		x509 = json_array();
		json_array_object_insert(dst, "x509", x509);
	}

	json_t *ctx = json_object();
	json_array_object_insert(x509, NULL, ctx);

	if (tls_fs->path)
	{
		json_t *path = json_string(tls_fs->path);
		json_array_object_insert(ctx, "path", path);
	}

	if (tls_fs->name)
	{
		json_t *name = json_string(tls_fs->name);
		json_array_object_insert(ctx, "name", name);
	}

	if (tls_fs->match)
	{
		json_t *match = json_array();
		json_array_object_insert(ctx, "match", match);

		for (uint64_t i = 0; i < tls_fs->match->l; ++i) {
			json_t *token = json_string(tls_fs->match->str[i]->s);
			json_array_object_insert(match, "", token);
		}
	}

	if (tls_fs->except)
	{
		json_t *except = json_array();
		json_array_object_insert(ctx, "except", except);

		for (uint64_t i = 0; i < tls_fs->except->l; ++i) {
			json_t *token = json_string(tls_fs->except->str[i]->s);
			json_array_object_insert(except, "", token);
		}
	}

	if (tls_fs->ca_file)
	{
		json_t *ca_file = json_string(tls_fs->ca_file);
		json_array_object_insert(ctx, "ca_file", ca_file);
	}
	if (tls_fs->carg)
	{
		if (tls_fs->carg->labels)
			alligator_ht_foreach_arg(tls_fs->carg->labels, labels_kv_deserialize, ctx);
		if (tls_fs->carg->metricstransform)
		{
			json_t *metricstransform = json_deep_copy(tls_fs->carg->metricstransform);
			if (metricstransform)
				json_array_object_insert(ctx, "metricstransform", metricstransform);
		}
	}
	revocation_policy_export_json(ctx, &tls_fs->rev, 0);
}

void scheduler_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	scheduler_node *sn = arg;

	json_t *scheduler = json_object_get(dst, "scheduler");
	if (!scheduler)
	{
		scheduler = json_array();
		json_array_object_insert(dst, "scheduler", scheduler);
	}

	json_t *ctx = json_object();
	json_array_object_insert(scheduler, NULL, ctx);

	if (sn->name)
	{
		json_t *name = json_string(sn->name);
		json_array_object_insert(ctx, "name", name);
	}

	if (sn->period)
	{
		json_t *period = json_integer(sn->period);
		json_array_object_insert(ctx, "period", period);
	}

	if (sn->datasource)
	{
		json_t *datasource = json_string(sn->datasource);
		json_array_object_insert(ctx, "datasource", datasource);
	}

	if (sn->action)
	{
		json_t *action = json_string(sn->action);
		json_array_object_insert(ctx, "action", action);
	}

	if (sn->lang)
	{
		json_t *lang = json_string(sn->lang);
		json_array_object_insert(ctx, "lang", lang);
	}

	if (sn->expr)
	{
		json_t *expr = json_string(sn->expr->s);
		json_array_object_insert(ctx, "expr", expr);
	}
}

void query_node_generate_field_conf(void *funcarg, void* arg)
{
	json_t *field = funcarg;
	query_field *qf = arg;

	json_t *sfield = json_string(qf->field);
	json_array_object_insert(field, NULL, sfield);
}

void query_node_generate_pquery_conf(void *funcarg, void* arg)
{
	json_t *pquery = funcarg;
	char *item = arg;
	if (!item)
		return;

	json_t *spquery = json_string(item);
	json_array_object_insert(pquery, NULL, spquery);
}

void query_node_generate_except_hash_conf(void *funcarg, void* arg)
{
	json_t *except = funcarg;
	match_string *ms = arg;
	if (!ms || !ms->s)
		return;

	json_array_object_insert(except, NULL, json_string(ms->s));
}

void query_node_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	query_node *qn = arg;

	json_t *query = json_object_get(dst, "query");
	if (!query)
	{
		query = json_array();
		json_array_object_insert(dst, "query", query);
	}

	json_t *ctx = json_object();
	json_array_object_insert(query, NULL, ctx);

	if (qn->expr)
	{
		json_t *expr = json_string(qn->expr);
		json_array_object_insert(ctx, "expr", expr);
	}

	if (qn->make)
	{
		json_t *make = json_string(qn->make);
		json_array_object_insert(ctx, "make", make);
	}

	if (qn->action)
	{
		json_t *action = json_string(qn->action);
		json_array_object_insert(ctx, "action", action);
	}

	if (qn->ns)
	{
		json_t *ns = json_string(qn->ns);
		json_array_object_insert(ctx, "ns", ns);
	}

	if (qn->datasource)
	{
		json_t *datasource = json_string(qn->datasource);
		json_array_object_insert(ctx, "datasource", datasource);
	}

	if (qn->qf_hash)
	{
		json_t *qf_hash = json_array();
		alligator_ht_foreach_arg(qn->qf_hash, query_node_generate_field_conf, qf_hash);
		json_array_object_insert(ctx, "field", qf_hash);
	}

	if (qn->pquery && qn->pquery_size)
	{
		json_t *pquery = json_array();
		for (uint8_t i = 0; i < qn->pquery_size; i++)
		{
			if (!qn->pquery[i])
				continue;
			query_node_generate_pquery_conf(pquery, qn->pquery[i]);
		}
		json_array_object_insert(ctx, "jpath", pquery);
	}

	if (qn->except)
	{
		json_t *except = json_array();
		if (qn->except->hash)
			alligator_ht_foreach_arg(qn->except->hash, query_node_generate_except_hash_conf, except);
		regex_list *node = qn->except->head;
		while (node)
		{
			if (node->name)
			{
				char wrapped[512];
				snprintf(wrapped, sizeof(wrapped), "/%s/", node->name);
				json_array_object_insert(except, NULL, json_string(wrapped));
			}
			node = node->next;
		}
		json_array_object_insert(ctx, "except", except);
	}

	if (qn->add_labels)
		alligator_ht_foreach_arg(qn->add_labels, labels_kv_deserialize, ctx);

	if (qn->metricstransform)
	{
		json_t *metricstransform = json_deep_copy(qn->metricstransform);
		if (metricstransform)
			json_array_object_insert(ctx, "metricstransform", metricstransform);
	}
}

void query_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	query_ds *qds = arg;

	if (!qds)
		return;

	if (!qds->hash)
		return;

	alligator_ht_foreach_arg(qds->hash, query_node_generate_conf, dst);
}

void action_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	action_node *an = arg;

	json_t *action = json_object_get(dst, "action");
	if (!action)
	{
		action = json_array();
		json_array_object_insert(dst, "action", action);
	}

	json_t *ctx = json_object();
	json_array_object_insert(action, NULL, ctx);

	if (an->expr)
	{
		json_t *expr = json_string(an->expr);
		json_array_object_insert(ctx, "expr", expr);
	}

	if (an->name)
	{
		json_t *name = json_string(an->name);
		json_array_object_insert(ctx, "name", name);
	}

	if (an->ns)
	{
		json_t *ns = json_string(an->ns);
		json_array_object_insert(ctx, "ns", ns);
	}

	//if (an->datasource)
	//{
	//	json_t *datasource = json_string(an->datasource);
	//	json_array_object_insert(ctx, "datasource", datasource);
	//}

	if (an->follow_redirects)
	{
		json_t *follow_redirects = json_integer(an->follow_redirects);
		json_array_object_insert(ctx, "follow_redirects", follow_redirects);
	}

	if (an->dry_run)
	{
		json_array_object_insert(ctx, "dry_run", json_true());
	}

	if (an->serializer)
	{
		json_t *sertype = NULL;
		if (an->serializer == METRIC_SERIALIZER_JSON)
			sertype = json_string("json");
		else if (an->serializer == METRIC_SERIALIZER_OTLP)
			sertype = json_string("otlp");
		else if (an->serializer == METRIC_SERIALIZER_OTLP_PROTOBUF)
			sertype = json_string("otlp_protobuf");
		else if (an->serializer == METRIC_SERIALIZER_OTLP_GRPC)
			sertype = json_string("otlp_grpc");
		else if (an->serializer == METRIC_SERIALIZER_OPENMETRICS)
			sertype = json_string("openmetrics");
		else if (an->serializer == METRIC_SERIALIZER_CLICKHOUSE)
			sertype = json_string("clickhouse");
		else if (an->serializer == METRIC_SERIALIZER_ELASTICSEARCH)
			sertype = json_string("elasticsearch");
		else if (an->serializer == METRIC_SERIALIZER_DSV)
			sertype = json_string("dsv");
		else if (an->serializer == METRIC_SERIALIZER_CARBON2)
			sertype = json_string("carbon2");
		else if (an->serializer == METRIC_SERIALIZER_GRAPHITE)
			sertype = json_string("graphite");
		else if (an->serializer == METRIC_SERIALIZER_STATSD)
			sertype = json_string("statsd");
		else if (an->serializer == METRIC_SERIALIZER_DOGSTATSD)
			sertype = json_string("dogstatsd");
		else if (an->serializer == METRIC_SERIALIZER_DYNATRACE)
			sertype = json_string("dynatrace");
		else if (an->serializer == METRIC_SERIALIZER_INFLUXDB)
			sertype = json_string("influxdb");
		else if (an->serializer == METRIC_SERIALIZER_PG)
			sertype = json_string("postgresql");
		else if (an->serializer == METRIC_SERIALIZER_CASSANDRA)
			sertype = json_string("cassandra");
		else
			sertype = json_string("none");
		json_array_object_insert(ctx, "serializer", sertype);
	}

	//if (an->type == ACTION_TYPE_SHELL)
	//	json_array_object_insert(ctx, "type", json_string("shell"));

	if (an->labels)
		alligator_ht_foreach_arg(an->labels, labels_kv_deserialize, ctx);

	if (an->metricstransform)
	{
		json_t *metricstransform = json_deep_copy(an->metricstransform);
		if (metricstransform)
			json_array_object_insert(ctx, "metricstransform", metricstransform);
	}

	if (an->tls_cert_file)
		json_array_object_insert(ctx, "tls_certificate", json_string(an->tls_cert_file));
	if (an->tls_key_file)
		json_array_object_insert(ctx, "tls_key", json_string(an->tls_key_file));
	if (an->tls_ca_file)
		json_array_object_insert(ctx, "tls_ca", json_string(an->tls_ca_file));
	if (an->tls_verify_defined)
		json_array_object_insert(ctx, "tls_verify", an->tls_verify ? json_string("on") : json_string("off"));
}

void probe_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	probe_node *pn = arg;

	json_t *probe = json_object_get(dst, "probe");
	if (!probe)
	{
		probe = json_array();
		json_array_object_insert(dst, "probe", probe);
	}

	json_t *ctx = json_object();
	json_array_object_insert(probe, NULL, ctx);

	if (pn->source_ip_address)
	{
		json_t *source_ip_address = json_string(pn->source_ip_address);
		json_array_object_insert(ctx, "source_ip_address", source_ip_address);
	}

	if (pn->body)
	{
		json_t *body = json_string(pn->body);
		json_array_object_insert(ctx, "body", body);
	}

	if (pn->body_file)
	{
		json_t *body_file = json_string(pn->body_file);
		json_array_object_insert(ctx, "body_file", body_file);
	}

	if (pn->url)
	{
		json_t *url = json_string(pn->url);
		json_array_object_insert(ctx, "url", url);
	}

	if (pn->query_type)
	{
		json_t *query_type = json_string(pn->query_type);
		json_array_object_insert(ctx, "type", query_type);
	}

	if (pn->prober_str)
	{
		json_t *prober_str = json_string(pn->prober_str);
		json_array_object_insert(ctx, "prober", prober_str);
	}

	if (pn->service)
		json_array_object_insert(ctx, "service", json_string(pn->service));

	if (pn->http_proxy_url)
	{
		json_t *http_proxy_url = json_string(pn->http_proxy_url);
		json_array_object_insert(ctx, "http_proxy_url", http_proxy_url);
	}

	if (pn->name)
	{
		json_t *name = json_string(pn->name);
		json_array_object_insert(ctx, "name", name);
	}

	if (pn->namespace)
	{
		json_t *ns = json_string(pn->namespace);
		json_array_object_insert(ctx, "namespace", ns);
	}

	if (pn->ca_file)
	{
		json_t *ca_file = json_string(pn->ca_file);
		json_array_object_insert(ctx, "ca_file", ca_file);
	}

	if (pn->cert_file)
	{
		json_t *cert_file = json_string(pn->cert_file);
		json_array_object_insert(ctx, "cert_file", cert_file);
	}

	if (pn->key_file)
	{
		json_t *key_file = json_string(pn->key_file);
		json_array_object_insert(ctx, "key_file", key_file);
	}

	if (pn->server_name)
	{
		json_t *server_name = json_string(pn->server_name);
		json_array_object_insert(ctx, "server_name", server_name);
	}

	if (pn->follow_redirects)
	{
		json_t *follow_redirects = json_integer(pn->follow_redirects);
		json_array_object_insert(ctx, "follow_redirects", follow_redirects);
	}

	if (pn->tls_verify)
	{
		json_t *tls_verify = json_integer(pn->tls_verify);
		json_array_object_insert(ctx, "tls_verify", tls_verify);
	}

	if (pn->timeout)
	{
		json_t *timeout = json_integer(pn->timeout);
		json_array_object_insert(ctx, "timeout", timeout);
	}

	if (pn->tls)
	{
		json_t *tls;
		if (pn->tls)
			tls = json_string("on");
		else
			tls = json_string("off");
		json_array_object_insert(ctx, "tls", tls);
	}

	if (pn->loop)
	{
		json_t *loop = json_integer(pn->loop);
		json_array_object_insert(ctx, "loop", loop);
	}

	if (pn->percent_success)
	{
		json_t *percent_success = json_real(pn->percent_success);
		json_array_object_insert(ctx, "percent", percent_success);
	}

	json_t *jmethod = NULL;
	if (pn->method == HTTP_GET)
		jmethod = json_string("GET");
	else if (pn->method == HTTP_POST)
		jmethod = json_string("POST");
	else if (pn->method == HTTP_HEAD)
		jmethod = json_string("HEAD");
	else if (pn->method == HTTP_PUT)
		jmethod = json_string("PUT");
	else if (pn->method == HTTP_DELETE)
		jmethod = json_string("DELETE");
	else if (pn->method == HTTP_PATCH)
		jmethod = json_string("PATCH");
	else
		jmethod = json_string("none");
	json_array_object_insert(ctx, "method", jmethod);

	if (pn->query_name)
		json_array_object_insert(ctx, "query_name", json_string(pn->query_name));
	if (pn->fail_if_ssl)
		json_array_object_insert(ctx, "fail_if_ssl", json_string("on"));
	if (pn->fail_if_not_ssl)
		json_array_object_insert(ctx, "fail_if_not_ssl", json_string("on"));
	if (pn->negative_test)
		json_array_object_insert(ctx, "negative_test", json_string("on"));
	if (pn->icmp_payload_size)
		json_array_object_insert(ctx, "payload_size", json_integer(pn->icmp_payload_size));
	if (pn->icmp_ttl)
		json_array_object_insert(ctx, "ttl", json_integer(pn->icmp_ttl));
	if (pn->icmp_tos)
		json_array_object_insert(ctx, "tos", json_integer(pn->icmp_tos));
	if (pn->icmp_interval)
		json_array_object_insert(ctx, "interval", json_integer(pn->icmp_interval));

	if (pn->query_response_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "query_response", arr);
		for (uint64_t i = 0; i < pn->query_response_size; i++) {
			json_t *st = json_object();
			if (pn->query_response[i].expect)
				json_object_set_new(st, "expect", json_string(pn->query_response[i].expect));
			if (pn->query_response[i].send)
				json_object_set_new(st, "send", json_string(pn->query_response[i].send));
			if (pn->query_response[i].expect_bytes)
				json_object_set_new(st, "expect_bytes", json_string(pn->query_response[i].expect_bytes));
			if (pn->query_response[i].starttls)
				json_object_set_new(st, "starttls", json_true());
			json_array_append_new(arr, st);
		}
	}

	if (pn->valid_rcodes_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "valid_rcodes", arr);
		for (uint64_t i = 0; i < pn->valid_rcodes_size; i++)
			json_array_object_insert(arr, NULL, json_string(pn->valid_rcodes[i]));
	}

	if (pn->fail_if_answer_matches_regexp_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "fail_if_answer_matches_regexp", arr);
		for (uint64_t i = 0; i < pn->fail_if_answer_matches_regexp_size; i++)
			json_array_object_insert(arr, NULL, json_string(pn->fail_if_answer_matches_regexp[i]));
	}

	if (pn->fail_if_answer_not_matches_regexp_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "fail_if_answer_not_matches_regexp", arr);
		for (uint64_t i = 0; i < pn->fail_if_answer_not_matches_regexp_size; i++)
			json_array_object_insert(arr, NULL, json_string(pn->fail_if_answer_not_matches_regexp[i]));
	}

	if (pn->payload)
		json_array_object_insert(ctx, "payload", json_string(pn->payload));

	if (pn->valid_status_codes_size)
	{
		json_t *valid_status_codes = json_array();
		json_array_object_insert(ctx, "valid_status_codes", valid_status_codes);
		for (uint64_t i = 0; i < pn->valid_status_codes_size; i++)
		{
			json_t *vss = json_string(pn->valid_status_codes[i]);
			json_array_object_insert(valid_status_codes, NULL, vss);
		}
	}

	if (pn->fail_if_body_matches_regexp_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "fail_if_body_matches_regexp", arr);
		for (uint64_t i = 0; i < pn->fail_if_body_matches_regexp_size; i++)
			json_array_object_insert(arr, NULL, json_string(pn->fail_if_body_matches_regexp[i]));
	}

	if (pn->fail_if_body_not_matches_regexp_size)
	{
		json_t *arr = json_array();
		json_array_object_insert(ctx, "fail_if_body_not_matches_regexp", arr);
		for (uint64_t i = 0; i < pn->fail_if_body_not_matches_regexp_size; i++)
			json_array_object_insert(arr, NULL, json_string(pn->fail_if_body_not_matches_regexp[i]));
	}

	if (pn->probe_ip_version[0])
	{
		json_t *ipver = json_integer(pn->probe_ip_version[0]);
		json_array_object_insert(ctx, "probe_ip_version", ipver);
	}

	if (pn->unixgram)
		json_array_object_insert(ctx, "unixgram", json_string("on"));

	if (pn->labels)
		alligator_ht_foreach_arg(pn->labels, labels_kv_deserialize, ctx);

	if (pn->metricstransform)
	{
		json_t *metricstransform = json_deep_copy(pn->metricstransform);
		if (metricstransform)
			json_array_object_insert(ctx, "metricstransform", metricstransform);
	}

	if (pn->metric_name_transform_pattern)
		json_array_object_insert(ctx, "metric_name_transform_pattern", json_string(pn->metric_name_transform_pattern));
	if (pn->metric_name_transform_replacement)
		json_array_object_insert(ctx, "metric_name_transform_replacement", json_string(pn->metric_name_transform_replacement));

	if (pn->env)
		alligator_ht_foreach_arg(pn->env, env_struct_conf_deserialize, ctx);
}

void puppeteer_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	puppeteer_node *pn = arg;

	json_t *puppeteer = json_object_get(dst, "puppeteer");
	if (!puppeteer)
	{
		puppeteer = json_object();
		json_array_object_insert(dst, "puppeteer", puppeteer);
	}

	if (pn->url)
	{
		json_t *url_ctx = NULL;

		if (pn->value)
		{
			json_error_t error;
			url_ctx = json_loads(pn->value, 0, &error);
		}

		if (!url_ctx)
		{
			url_ctx = json_object();
		}

		json_array_object_insert(puppeteer, pn->url->s, url_ctx);
	}
}

static void chromecdp_module_opts(json_t *chromecdp)
{
	if (ac->chromecdp_port > 0)
	{
		json_t *port = json_integer(ac->chromecdp_port);
		json_array_object_insert(chromecdp, "port", port);
	}

	if (ac->chromecdp_exec && ac->chromecdp_exec[0])
	{
		json_t *executable = json_string(ac->chromecdp_exec);
		json_array_object_insert(chromecdp, "executable", executable);
	}

	if (chromecdp_config_log_level_defined()) {
		int log_level = chromecdp_config_log_level();
		char *ll_name = get_log_level_by_id((uint64_t)log_level);
		if (ll_name)
			json_array_object_insert(chromecdp, "log_level", json_string(ll_name));
		else
			json_array_object_insert(chromecdp, "log_level",
			    json_integer((json_int_t)log_level));
	}

	if (chromecdp_config_concurrency() != CHROMECDP_DEFAULT_MAX_CONCURRENT)
		json_array_object_insert(chromecdp, "concurrency",
		    json_integer(chromecdp_config_concurrency()));

	if (chromecdp_config_batch_size() != CHROMECDP_DEFAULT_BATCH_SIZE)
		json_array_object_insert(chromecdp, "batch_size",
		    json_integer(chromecdp_config_batch_size()));

	if (chromecdp_config_batch_interval_ms() != CHROMECDP_BATCH_INTERVAL_MS)
		json_array_object_insert(chromecdp, "batch_interval",
		    json_integer((json_int_t)chromecdp_config_batch_interval_ms()));

	if (chromecdp_config_setup_budget_ms() != CHROMECDP_SETUP_BUDGET_MS)
		json_array_object_insert(chromecdp, "setup_budget",
		    json_integer((json_int_t)chromecdp_config_setup_budget_ms()));

	if (chromecdp_config_post_nav_budget_ms() != CHROMECDP_POST_NAV_BUDGET_MS)
		json_array_object_insert(chromecdp, "post_nav_budget",
		    json_integer((json_int_t)chromecdp_config_post_nav_budget_ms()));
}

void chromecdp_root_generate_conf(json_t *dst)
{
	if (!ac->chromecdp)
		return;

	if (!alligator_ht_count(ac->chromecdp) &&
	    ac->chromecdp_port <= 0 &&
	    (!ac->chromecdp_exec || !ac->chromecdp_exec[0]) &&
	    chromecdp_config_log_level() == L_OFF &&
	    chromecdp_config_concurrency() == CHROMECDP_DEFAULT_MAX_CONCURRENT &&
	    chromecdp_config_batch_size() == CHROMECDP_DEFAULT_BATCH_SIZE &&
	    chromecdp_config_batch_interval_ms() == CHROMECDP_BATCH_INTERVAL_MS &&
	    chromecdp_config_setup_budget_ms() == CHROMECDP_SETUP_BUDGET_MS &&
	    chromecdp_config_post_nav_budget_ms() == CHROMECDP_POST_NAV_BUDGET_MS)
		return;

	json_t *chromecdp = json_object_get(dst, "chromecdp");
	if (!chromecdp)
	{
		chromecdp = json_object();
		json_array_object_insert(dst, "chromecdp", chromecdp);
	}

	chromecdp_module_opts(chromecdp);
}

void chromecdp_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	cdp_node *pn = arg;

	json_t *chromecdp = json_object_get(dst, "chromecdp");
	if (!chromecdp)
	{
		chromecdp = json_object();
		json_array_object_insert(dst, "chromecdp", chromecdp);
	}

	chromecdp_module_opts(chromecdp);

	if (pn->url)
	{
		json_t *url_ctx = NULL;

		if (pn->value)
		{
			json_error_t error;
			url_ctx = json_loads(pn->value, 0, &error);
		}

		if (!url_ctx)
			url_ctx = json_object();

		json_array_object_insert(chromecdp, pn->url->s, url_ctx);
	}
}


void cluster_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	cluster_node *cn = arg;

	json_t *cluster = json_object_get(dst, "cluster");
	if (!cluster)
	{
		cluster = json_object();
		json_array_object_insert(dst, "cluster", cluster);
	}

	json_t *name_ctx = json_string(cn->name);
	json_array_object_insert(cluster, "name", name_ctx);

	/* oplog ring capacity (config `size`), not servers_size — that was a /conf bug */
	json_t *size_ctx = json_integer(cn->size);
	json_array_object_insert(cluster, "size", size_ctx);

	json_t *replica_factor_ctx = json_integer(cn->replica_factor);
	json_array_object_insert(cluster, "replica_factor", replica_factor_ctx);

	json_t *servers_ctx = json_array();
	json_array_object_insert(cluster, "servers", servers_ctx);

	for (uint64_t i = 0; i < cn->servers_size; i++)
	{
		json_t *srv_ctx = json_object();
		json_t *server_name = json_string(cn->servers[i].name);
		json_t *is_me = json_integer(cn->servers[i].is_me);

		json_array_object_insert(srv_ctx, "name", server_name);
		json_array_object_insert(srv_ctx, "is_me", is_me);
		json_array_object_insert(servers_ctx, "", srv_ctx);
	}
}

void entrypoints_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	context_arg *carg = arg;

	json_t *entrypoint = json_object_get(dst, "entrypoint");
	if (!entrypoint)
	{
		entrypoint = json_array();
		json_array_object_insert(dst, "entrypoint", entrypoint);
	}

	json_t *ctx = json_object();
	json_array_object_insert(entrypoint, NULL, ctx);

	if (carg->ttl)
	{
		json_t *ttl = json_integer(carg->ttl);
		json_array_object_insert(ctx, "ttl", ttl);
	}

	if (carg->pingloop)
	{
		json_t *pingloop = json_integer(carg->pingloop);
		json_array_object_insert(ctx, "pingloop", pingloop);
	}

	if (carg->threads)
	{
		json_t *threads = json_integer(carg->threads);
		json_array_object_insert(ctx, "threads", threads);
	}

	if (carg->api_enable)
	{
		json_t *api_enable = json_integer(carg->api_enable);
		json_array_object_insert(ctx, "api", api_enable);
	}

	if (carg->key)
	{
		json_t *key = json_string(carg->key);
		json_array_object_insert(ctx, "key", key);
	}

	if (carg->cluster)
	{
		json_t *cluster = json_string(carg->cluster);
		json_array_object_insert(ctx, "cluster", cluster);
	}

	if (carg->instance)
	{
		json_t *instance = json_string(carg->instance);
		json_array_object_insert(ctx, "instance", instance);
	}

	if (carg->lang)
	{
		json_t *lang = json_string(carg->lang);
		json_array_object_insert(ctx, "lang", lang);
	}

	if (carg->name)
	{
		json_t *name = json_string(carg->name);
		json_array_object_insert(ctx, "name", name);
	}

	if (carg->otlp_traces)
		json_array_object_insert(ctx, "otlp_traces", json_string(carg->otlp_traces));

	if (carg->parser_handler == &log_handler)
		json_array_object_insert(ctx, "handler", json_string("log"));
	else if (carg->parser_handler == &grok_handler)
		json_array_object_insert(ctx, "handler", json_string("grok"));
	else if (carg->parser_handler == &amtail_handler)
		json_array_object_insert(ctx, "handler", json_string("mtail"));
	else if (carg->parser_handler == &vrl_handler)
		json_array_object_insert(ctx, "handler", json_string("vrl"));
	else if (carg->parser_handler == &rsyslog_impstats_handler)
		json_array_object_insert(ctx, "handler", json_string("rsyslog-impstats"));
	else if (carg->parser_handler == &auditd_handler)
		json_array_object_insert(ctx, "handler", json_string("auditd"));
	else if (carg->parser_handler == &lang_parser_handler)
		json_array_object_insert(ctx, "handler", json_string("lang"));
	else if (carg->handler_otlp_grpc)
		json_array_object_insert(ctx, "handler", json_string("otlp_grpc"));
	else if (carg->parser_name)
		json_array_object_insert(ctx, "handler", json_string(carg->parser_name));
	if (carg->handler_otlp_grpc && carg->grpc_max_recv)
		json_array_object_insert(ctx, "grpc_max_recv", json_integer((json_int_t)carg->grpc_max_recv));
	if (carg->handler_otlp_grpc && carg->grpc_max_inflate)
		json_array_object_insert(ctx, "grpc_max_inflate", json_integer((json_int_t)carg->grpc_max_inflate));

	if (carg->log_ch && carg->log_ch->name && !carg->log_ch->is_default)
		json_array_object_insert(ctx, "log_channel", json_string(carg->log_ch->name));
	conf_dump_log_channel_list(ctx, "log_channel_raw", carg->log_ch_raw, carg->log_ch_raw_n);
	conf_dump_log_channel_list(ctx, "log_channel_out", carg->log_ch_out, carg->log_ch_out_n);

	if (carg->metric_aggregation)
	{
		if (carg->metric_aggregation == ENTRYPOINT_AGGREGATION_COUNT)
		{
			json_t *metric_aggregation = json_string("count");
			json_array_object_insert(ctx, "metric_aggregation", metric_aggregation);
		}
	}

	if (carg->metrics_openmetrics_set)
	{
		json_t *format = json_string(carg->metrics_openmetrics ? "openmetrics" : "prometheus");
		json_array_object_insert(ctx, "format", format);
	}

	if (carg->labels)
		alligator_ht_foreach_arg(carg->labels, labels_kv_deserialize, ctx);


	if (carg->env)
		alligator_ht_foreach_arg(carg->env, env_struct_conf_deserialize, ctx);

	if (carg->metricstransform)
	{
		json_t *metricstransform = json_deep_copy(carg->metricstransform);
		if (metricstransform)
			json_array_object_insert(ctx, "metricstransform", metricstransform);
	}

	if (carg->metric_filter)
	{
		json_t *metric_filter = json_deep_copy(carg->metric_filter);
		if (metric_filter)
			json_array_object_insert(ctx, "metric_filter", metric_filter);
	}

	if (carg->metric_name_transform_pattern)
		json_array_object_insert(ctx, "metric_name_transform_pattern", json_string(carg->metric_name_transform_pattern));
	if (carg->metric_name_transform_replacement)
		json_array_object_insert(ctx, "metric_name_transform_replacement", json_string(carg->metric_name_transform_replacement));

	if (carg->buffer_request_size)
	{
		json_t *buffer_request_size = json_integer(carg->buffer_request_size);
		json_array_object_insert(ctx, "buffer_request_size", buffer_request_size);
	}

	if (carg->buffer_response_size)
	{
		json_t *buffer_response_size = json_integer(carg->buffer_response_size);
		json_array_object_insert(ctx, "buffer_response_size", buffer_response_size);
	}

	if (carg->mm)
	{
		json_t *mapping = mapping_metric_list_to_json(carg->mm);
		if (mapping)
			json_array_object_insert(ctx, "mapping", mapping);
	}

	if (carg->tls_ca_file)
		json_array_object_insert(ctx, "tls_ca", json_string(carg->tls_ca_file));
	if (carg->tls_cert_file)
		json_array_object_insert(ctx, "tls_certificate", json_string(carg->tls_cert_file));
	if (carg->tls_key_file)
		json_array_object_insert(ctx, "tls_key", json_string(carg->tls_key_file));
	if (carg->tls_verify)
		json_array_object_insert(ctx, "tls_verify", json_string("on"));
	if (carg->tls_verify_client == REV_VERIFY_CLIENT_REQUIRE)
		json_array_object_insert(ctx, "tls_verify_client", json_string("require"));
	else if (carg->tls_verify_client == REV_VERIFY_CLIENT_OPTIONAL)
		json_array_object_insert(ctx, "tls_verify_client", json_string("optional"));
	revocation_policy_export_json(ctx, &carg->rev, 1);
}

void system_config_get(json_t *dst)
{
	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	if (ac->system_base) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "base", ctxsys);
	}

	if (ac->system_disk) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "disk", ctxsys);
	}

	if (ac->system_network) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "network", ctxsys);
	}

	if (ac->system_ethtool) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "ethtool", ctxsys);
	}

	if (ac->system_nfs) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "nfs", ctxsys);
	}

	if (ac->system_wifi) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "wifi", ctxsys);
	}

	if (ac->system_wireguard) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "wireguard", ctxsys);
	}

	if (ac->system_zfs) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "zfs", ctxsys);
	}

	if (ac->system_smart) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "smart", ctxsys);
	}

	if (ac->system_ipmi) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "ipmi", ctxsys);
	}

	if (ac->system_nvml) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "nvml", ctxsys);
	}

	if (ac->system_dcgm) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "dcgm", ctxsys);
	}

	if (ac->system_amdgpu) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "amdgpu", ctxsys);
	}

	if (ac->system_macos_gpu) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "macos_gpu", ctxsys);
	}

	if (ac->system_interrupts) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "interrupts", ctxsys);
	}

	if (ac->system_memory) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "memory", ctxsys);
	}

	if (ac->system_firewall) {
		json_t *ctxsys = json_object();
		if (ac->system_ipset_entries)
		{
			json_t *entries = json_string("entries");
			json_array_object_insert(ctxsys, "ipset", entries);
		}
		else if (ac->system_ipset)
		{
			json_t *entries = json_string("on");
			json_array_object_insert(ctxsys, "ipset", entries);
		}
		json_array_object_insert(system, "firewall", ctxsys);
	}

	if (ac->system_cadvisor) {
		json_t *ctxsys = json_object();
		if (ac->cadvisor_perf_events)
			json_array_object_insert(ctxsys, "perf_events", json_true());
		json_array_object_insert(system, "cadvisor", ctxsys);
	}

	if (ac->system_perf_events) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "perf_events", ctxsys);
	}

	if (ac->system_perf_functions) {
		json_t *ctxsys = json_object();
		json_t *fns = json_array();
		size_t i;
		double sp = ac->system_perf_functions_sys_percent;
		json_array_object_insert(ctxsys, "freq", json_integer((json_int_t)ac->system_perf_functions_freq));
		json_array_object_insert(ctxsys, "top", json_integer((json_int_t)ac->system_perf_functions_top));
		if (sp == (double)(json_int_t)sp)
			json_array_object_insert(ctxsys, "sys_percent", json_integer((json_int_t)sp));
		else
			json_array_object_insert(ctxsys, "sys_percent", json_real(sp));
		for (i = 0; i < ac->system_perf_functions_allow_n; i++) {
			if (ac->system_perf_functions_allow[i])
				json_array_append_new(fns, json_string(ac->system_perf_functions_allow[i]));
		}
		json_array_object_insert(ctxsys, "functions", fns);
		json_array_object_insert(system, "perf_functions", ctxsys);
	}

	if (ac->system_memory_bandwidth) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "memory_bandwidth", ctxsys);
	}

	if (ac->system_packages) {
		json_t *ctxsys = json_array();
		json_array_object_insert(system, "packages", ctxsys);
	}

	if (ac->system_services) {
		json_t *ctxsys = json_array();
		json_array_object_insert(system, "services", ctxsys);
	}

	if (ac->system_services_process) {
		json_t *ctxsys = json_array();
		json_array_object_insert(system, "services_process", ctxsys);
	}

	if (ac->system_process) {
		json_t *ctxsys = json_array();
		json_array_object_insert(system, "process", ctxsys);
	}

	if (ac->system_cpuavg) {
		json_t *ctxsys = json_object();
		json_array_object_insert(system, "cpuavg", ctxsys);
	}

	if (ac->system_sysfs) {
		json_t *ctxsys = json_string(ac->system_sysfs);
		json_array_object_insert(system, "sysfs", ctxsys);
	}

	if (ac->system_procfs) {
		json_t *ctxsys = json_string(ac->system_procfs);
		json_array_object_insert(system, "procfs", ctxsys);
	}

	if (ac->system_rundir) {
		json_t *ctxsys = json_string(ac->system_rundir);
		json_array_object_insert(system, "rundir", ctxsys);
	}

	if (ac->system_usrdir) {
		json_t *ctxsys = json_string(ac->system_usrdir);
		json_array_object_insert(system, "usrdir", ctxsys);
	}

	if (ac->system_etcdir) {
		json_t *ctxsys = json_string(ac->system_etcdir);
		json_array_object_insert(system, "etcdir", ctxsys);
	}

	if (ac->system_carg)
	{
		if (ac->system_carg->ttl)
			json_array_object_insert(system, "ttl", json_integer(ac->system_carg->ttl));
		if (ac->system_carg->labels)
			alligator_ht_foreach_arg(ac->system_carg->labels, labels_kv_deserialize, system);
		if (ac->system_carg->metricstransform)
		{
			json_t *metricstransform = json_deep_copy(ac->system_carg->metricstransform);
			if (metricstransform)
				json_array_object_insert(system, "metricstransform", metricstransform);
		}
	}
}

void userprocess_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	userprocess_node *upn = arg;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *userprocess = json_object_get(system, "userprocess");
	if (!userprocess)
	{
		userprocess = json_array();
		json_array_object_insert(system, "userprocess", userprocess);
	}

	if (upn->name)
	{
		json_t *name = json_string(upn->name);
		json_array_object_insert(userprocess, NULL, name);
	}
}

void groupprocess_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	userprocess_node *upn = arg;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *groupprocess = json_object_get(system, "groupprocess");
	if (!groupprocess)
	{
		groupprocess = json_array();
		json_array_object_insert(system, "groupprocess", groupprocess);
	}

	if (upn->name)
	{
		json_t *name = json_string(upn->name);
		json_array_object_insert(groupprocess, NULL, name);
	}
}

void sysctl_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	sysctl_node *scn = arg;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *sysctlsystem = json_object_get(system, "sysctl");
	if (!sysctlsystem)
	{
		sysctlsystem = json_array();
		json_array_object_insert(system, "sysctl", sysctlsystem);
	}

	if (scn->name)
	{
		json_t *name = json_string(scn->name);
		json_array_object_insert(sysctlsystem, NULL, name);
	}
}

void services_checking_users_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	system_string_node *node = arg;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *users = json_object_get(system, "services_checking_users");
	if (!users)
	{
		users = json_array();
		json_array_object_insert(system, "services_checking_users", users);
	}

	if (node->name)
	{
		json_t *name = json_string(node->name);
		json_array_object_insert(users, NULL, name);
	}
}

void system_mapper_generate_conf(void *funcarg, void* arg)
{
	config_get_arg *cgarg = funcarg;
	json_t *dst = cgarg->dst;
	char *smapper = cgarg->arg;
	match_string *ms = arg;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *systemmapper = json_object_get(system, smapper);
	if (!systemmapper)
	{
		systemmapper = json_array();
		json_array_object_insert(system, smapper, systemmapper);
	}

	if (ms->s)
	{
		json_t *name = json_string(ms->s);
		json_array_object_insert(systemmapper, NULL, name);
	}
}

void system_pidfile_generate_conf(json_t *dst)
{
	if (!ac->system_pidfile)
		return;

	pidfile_node *node = ac->system_pidfile->head;
	if (!node)
		return;

	json_t *system = json_object_get(dst, "system");
	if (!system)
	{
		system = json_object();
		json_array_object_insert(dst, "system", system);
	}

	json_t *pidfile = NULL;
	char *pidfile_type = NULL;

	while (node)
	{
		if (node->type == 0)
		{
			pidfile_type = "pidfile";
		}
		else if (node->type == 1)
		{
			pidfile_type = "cgroup";
		}
		else
			continue;

		pidfile = json_object_get(system, pidfile_type);
		if (!pidfile)
		{
			pidfile = json_array();
			json_array_object_insert(system, pidfile_type, pidfile);
		}

		if (node->pidfile)
		{
			json_t *name = json_string(node->pidfile);
			json_array_object_insert(pidfile, NULL, name);
		}

		node = node->next;
	}
}

void modules_generate_conf(void *funcarg, void* arg)
{
	json_t *dst = funcarg;
	module_t *module = arg;

	json_t *modules = json_object_get(dst, "modules");
	if (!modules)
	{
		modules = json_object();
		json_array_object_insert(dst, "modules", modules);
	}

	if (module->path && module->key)
	{
		json_t *path = json_string(module->path);
		json_array_object_insert(modules, module->key, path);
	}
}

void resolver_generate_conf(json_t *dst)
{
	if (!ac->resolver_size)
		return;

	json_t *resolver = json_array();

	for (uint64_t i = 0; i < ac->resolver_size; ++i)
	{
		json_t *json_data = json_object();

		json_t *host = json_string(ac->srv_resolver[i]->hi->host);
		json_array_object_insert(json_data, "host", host);

		json_t *port = json_string(ac->srv_resolver[i]->hi->port);
		json_array_object_insert(json_data, "port", port);

		json_t *url = json_string(ac->srv_resolver[i]->hi->url);
		json_array_object_insert(json_data, "url", url);

		json_t *user = json_string(ac->srv_resolver[i]->hi->user ? ac->srv_resolver[i]->hi->user : "");
		json_array_object_insert(json_data, "user", user);

		json_t *transport_string = json_string(ac->srv_resolver[i]->hi->transport_string);
		json_array_object_insert(json_data, "transport", transport_string);

		json_array_object_insert(resolver, NULL, json_data);
	}

	json_array_object_insert(dst, "resolver", resolver);
}

json_t *config_get()
{
	json_t *dst = json_object();
	config_get_arg cgarg;
	cgarg.dst = dst;

	config_global_get(dst);
	log_channels_generate_conf(dst);
	alligator_ht_foreach_arg(ac->aggregators, aggregator_generate_conf, dst);
	alligator_ht_foreach_arg(ac->lang_aggregator, lang_generate_conf, dst);
	alligator_ht_foreach_arg(ac->fs_x509, fs_x509_generate_conf, dst);
	alligator_ht_foreach_arg(ac->scheduler, scheduler_generate_conf, dst);
	alligator_ht_foreach_arg(ac->query, query_generate_conf, dst);
	alligator_ht_foreach_arg(ac->action, action_generate_conf, dst);
	alligator_ht_foreach_arg(ac->probe, probe_generate_conf, dst);
	alligator_ht_foreach_arg(ac->entrypoints, entrypoints_generate_conf, dst);
	system_config_get(dst);
	bpf_config_get(dst);
	alligator_ht_foreach_arg(ac->puppeteer, puppeteer_generate_conf, dst);
	chromecdp_root_generate_conf(dst);
	alligator_ht_foreach_arg(ac->chromecdp, chromecdp_generate_conf, dst);
	alligator_ht_foreach_arg(ac->cluster, cluster_generate_conf, dst);
	alligator_ht_foreach_arg(ac->system_userprocess,  userprocess_generate_conf, dst);
	alligator_ht_foreach_arg(ac->system_groupprocess, groupprocess_generate_conf, dst);
	alligator_ht_foreach_arg(ac->system_services_checking_users, services_checking_users_generate_conf, dst);
	alligator_ht_foreach_arg(ac->system_sysctl, sysctl_generate_conf, dst);
	alligator_ht_foreach_arg(ac->modules, modules_generate_conf, dst);
	if (ac->amtail)
		alligator_ht_foreach_arg(ac->amtail, amtail_generate_conf, dst);
	if (ac->vrl)
		alligator_ht_foreach_arg(ac->vrl, vrl_generate_conf, dst);
	if (ac->enrichment_tables)
		alligator_ht_foreach_arg(ac->enrichment_tables, vrl_enrich_generate_conf, dst);
	if (ac->grok)
		alligator_ht_foreach_arg(ac->grok, grok_generate_conf, dst);
	if (ac->otlp_traces)
		alligator_ht_foreach_arg(ac->otlp_traces, otlp_traces_generate_conf, dst);
	system_pidfile_generate_conf(dst);
	resolver_generate_conf(dst);

	cgarg.arg = "process";
	alligator_ht_foreach_arg(ac->process_match->hash, system_mapper_generate_conf, &cgarg);

	cgarg.arg = "packages";
	alligator_ht_foreach_arg(ac->packages_match->hash, system_mapper_generate_conf, &cgarg);

	cgarg.arg = "services";
	alligator_ht_foreach_arg(ac->services_match->hash, system_mapper_generate_conf, &cgarg);

	cgarg.arg = "services_process";
	alligator_ht_foreach_arg(ac->services_process_match->hash, system_mapper_generate_conf, &cgarg);

	return dst;
}

string *config_get_string()
{
	string *ret = NULL;
	json_t *dst = config_get();

	char *dvalue = json_dumps(dst, JSON_INDENT(1));
	if (dvalue)
	{
		size_t dvalsize = strlen(dvalue);
		ret = string_init_add(dvalue, dvalsize, dvalsize);
	}

	json_decref(dst);

	return ret;
}
