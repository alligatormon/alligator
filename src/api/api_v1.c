#include <jansson.h>
#include <stdlib.h>
#include "main.h"
#include "parsers/http_proto.h"
#include "common/url.h"
#include "common/http.h"
#include "x509/type.h"
#include "common/selector.h"
#include "cadvisor/run.h"
#include "cadvisor/metrics.h"
#include "lang/type.h"
#include "query/type.h"
#include "grok/type.h"
#include "amtail/type.h"
#include "vrl/type.h"
#include "parsers/otlp_traces.h"
#include "common/netlib.h"
#include "probe/probe.h"
#include "probe/grpc.h"
#include "scheduler/type.h"
#include "common/mkdirp.h"
#include "metric/metric_dump.h"
#include "common/json_query.h"
#include "parsers/multiparser.h"
#include "mapping/type.h"
#include "action/type.h"
#include "events/context_arg.h"
#include "metric/namespace.h"
#include "events/server.h"
#include "events/udp.h"
#include "events/unix_server.h"
#include "events/unixgram.h"
#include "common/base64.h"
#include "cluster/type.h"
#include "system/common.h"
#include "system/linux/perf_functions.h"
#include "bpf/bpf.h"
#include "common/json_query.h"
#include "common/logs.h"
#include "puppeteer/puppeteer.h"
#include "chromecdp/chromecdp.h"
#include "common/units.h"
#include "common/auth.h"
#include "common/authorize.h"
#include "common/http_limit.h"
#include "common/crc32.h"
#include "common/murmurhash.h"
#include "common/xxh.h"
#include <unistd.h>
#define DOCKERSOCK "http://unix:/var/run/docker.sock:/containers/json"

uint16_t http_error_handler_v1(int8_t ret, char *mesg_good, char *mesg_fail, const char *proto, const char *address, uint16_t port, char *status, char* respbody)
{
	uint16_t code = 200;
	if (!ret)
	{
		snprintf(status, 100, "Bad Request");
		snprintf(respbody, 1000, "%s context with proto '%s', address '%s' and port '%"u16"\n", mesg_fail, proto, address, port);
		code = 400;
	}
	else
	{
		snprintf(status, 100, "Created");
		snprintf(respbody, 1000, "%s context with proto '%s', address '%s' and port '%"u16"\n", mesg_good, proto, address, port);
		code = 200;
	}
	return code;
}

static void api_v1_system_path_set(char **dest, const char *path, const char *name, int enforce_schemes)
{
	if (!path || !*path)
		return;
	if (enforce_schemes) {
		glog(L_ERROR, "api_v1: ignore remote system.%s override\n", name);
		return;
	}
	if (!filesystem_path_is_safe(path)) {
		glog(L_ERROR, "api_v1: reject unsafe system.%s path '%s'\n", name, path);
		return;
	}
	free(*dest);
	*dest = strdup(path);
}

static void http_api_v1_apply(string *response, http_reply_data* http_data, const char *configbody, int enforce_schemes)
{
	extern aconf *ac;
	const char *body = http_data ? http_data->body : configbody;
	uint8_t method = http_data ? http_data->method : HTTP_METHOD_PUT;
	uint16_t code = 200;
	char respbody[1000];
	char status[100];
	respbody[0] = '\0';
	snprintf(status, 100, "OK");
	//printf("http_api_v1 is %s\n", body);

	json_error_t error;
	json_t *root = json_loads(body, 0, &error);
	if (!root)
	{
		code = 400;
		snprintf(status, 100, "Bad Request");
		snprintf(respbody, 1000, "json error on line %d: %s\n", error.line, error.text);
		glog(L_DEBUG, "api_v1: %s\n", respbody);
	}

	if (root)
	{
		const char *key;
		json_t *value;

		/* Apply named log channels before entrypoint/aggregate so
		 * log_channel[_raw|_out] references resolve to real sinks, not default. */
		value = json_object_get(root, "log_channel");
		if (value)
		{
			log_channels_config_json(value);
			ac->update_log_dest = 1;
		}
		value = json_object_get(root, "log_dest");
		if (value)
		{
			const char *dest = json_string_value(value);
			if (dest)
			{
				if (ac->log_dest)
					free(ac->log_dest);
				ac->log_dest = strdup(dest);
				ac->update_log_dest = 1;
			}
		}

		json_object_foreach(root, key, value)
		{
			if (!strcmp(key, "url_scheme_allow"))
			{
				if (enforce_schemes)
					glog(L_ERROR, "api_v1: url_scheme_allow ignored from remote/API source\n");
				else
					url_scheme_allow_set_from_json(value);
				continue;
			}
			if (!strcmp(key, "log_level"))
			{
				int parsed = -1;
				if (json_typeof(value) == JSON_STRING) {
					if (!log_level_parse(json_string_value(value), json_string_length(value), &parsed)) {
						glog(L_ERROR, "api: unknown log_level '%s', keeping %s\n",
							json_string_value(value),
							get_log_level_by_id(ac->log_level) ? get_log_level_by_id(ac->log_level) : "?");
					}
				} else
					parsed = (int)json_integer_value(value);
				if (parsed >= L_OFF && parsed <= L_TRACE) {
					ac->log_level = parsed;
					if (!ac->system_carg->log_level_defined)
						ac->system_carg->log_level = ac->log_level;
				}
			}
			if (!strcmp(key, "log_dest") || !strcmp(key, "log_channel"))
			{
				/* already applied above */
				continue;
			}
			if (!strcmp(key, "process_shell"))
			{
				const char *shell = json_string_value(value);
				if (!shell)
					continue;
				if (ac->process_shell)
					free(ac->process_shell);
				ac->process_shell = strdup(shell);
			}
			if (!strcmp(key, "log_form"))
			{
				const char *form = json_string_value(value);
				if (!form)
					continue;
				ac->log_form = FORM_SIMPLE;
				if (!strcmp(form, "syslog")) {
					ac->log_form = FORM_SYSLOG;
				}
			}
			if (!strcmp(key, "log_time"))
			{
				if (json_is_true(value))
					ac->log_time = 1;
				else if (json_is_false(value))
					ac->log_time = 0;
				else if (json_typeof(value) == JSON_INTEGER)
					ac->log_time = json_integer_value(value) != 0;
				else if (json_typeof(value) == JSON_STRING)
				{
					const char *v = json_string_value(value);
					ac->log_time = !strcasecmp(v, "on") || !strcasecmp(v, "true") ||
					    !strcasecmp(v, "yes") || !strcmp(v, "1");
				}
			}
			if (!strcmp(key, "log_time_format"))
			{
				const char *fmt = json_string_value(value);
				if (!fmt)
					continue;
				if (ac->log_time_format)
					free(ac->log_time_format);
				ac->log_time_format = strdup(fmt);
			}
			if (!strcmp(key, "aggregate_period"))
			{
				uint64_t aggregator_repeat;
				if (json_typeof(value) == JSON_STRING)
					aggregator_repeat = get_ms_from_human_range(json_string_value(value), json_string_length(value));
				else
					aggregator_repeat = json_integer_value(value);

				ac->aggregator_repeat = ac->iggregator_repeat = ac->unixgram_aggregator_repeat = ac->file_aggregator_repeat = aggregator_repeat;
			}
			if (!strcmp(key, "system_collect_period"))
			{
				uint64_t aggregator_repeat;
				if (json_typeof(value) == JSON_STRING)
					aggregator_repeat = get_ms_from_human_range(json_string_value(value), json_string_length(value));
				else
					aggregator_repeat = json_integer_value(value);

				ac->system_aggregator_repeat = aggregator_repeat;
			}
			if (!strcmp(key, "tls_collect_period"))
			{
				uint64_t aggregator_repeat;
				if (json_typeof(value) == JSON_STRING)
					aggregator_repeat = get_ms_from_human_range(json_string_value(value), json_string_length(value));
				else
					aggregator_repeat = json_integer_value(value);

				ac->tls_fs_repeat = aggregator_repeat;
			}
			if (!strcmp(key, "query_period"))
			{
				uint64_t query_repeat;
				if (json_typeof(value) == JSON_STRING)
					query_repeat = get_ms_from_human_range(json_string_value(value), json_string_length(value));
				else
					query_repeat = json_integer_value(value);

				ac->query_repeat = query_repeat;
			}
			if (!strcmp(key, "synchronization_period"))
			{
				uint64_t cluster_repeat;
				if (json_typeof(value) == JSON_STRING)
					cluster_repeat = get_ms_from_human_range(json_string_value(value), json_string_length(value));
				else
					cluster_repeat = json_integer_value(value);

				ac->cluster_repeat = cluster_repeat;
			}
			if (!strcmp(key, "ttl"))
			{
				if (json_typeof(value) == JSON_STRING)
					ac->ttl = get_sec_from_human_range(json_string_value(value), json_string_length(value));
				else
					ac->ttl = json_integer_value(value);
				/* Inherit into system_carg unless system { ttl } already set it. */
				if (ac->system_carg && !ac->system_ttl_set && ac->ttl > 0)
				{
					ac->system_carg->ttl = ac->ttl;
					if (ac->system_carg->ttl < 600)
						ac->system_carg->ttl = 600;
				}
			}
			if (!strcmp(key, "percentile_buffer_min"))
			{
				if (json_typeof(value) == JSON_STRING)
					ac->percentile_buffer_min = strtoll(json_string_value(value), NULL, 10);
				else
					ac->percentile_buffer_min = json_integer_value(value);
				if (ac->percentile_buffer_min < 0)
					ac->percentile_buffer_min = 0;
			}
			if (!strcmp(key, "percentile_calc_every"))
			{
				if (json_typeof(value) == JSON_STRING)
					ac->percentile_calc_every = strtoll(json_string_value(value), NULL, 10);
				else
					ac->percentile_calc_every = json_integer_value(value);
				if (ac->percentile_calc_every < 0)
					ac->percentile_calc_every = 0;
			}
			if (!strcmp(key, "quantile_window"))
			{
				int64_t sec = 0;
				if (json_typeof(value) == JSON_STRING)
				{
					const char *s = json_string_value(value);
					size_t n = json_string_length(value);
					if (!quantile_window_parse(s, n, &sec))
					{
						glog(L_WARN, "quantile_window: cannot parse '%s', using 0\n", s ? s : "");
						sec = 0;
					}
				}
				else
					sec = json_integer_value(value);
				if (sec < 0)
				{
					glog(L_WARN, "quantile_window: negative value %lld, using 0\n", (long long)sec);
					sec = 0;
				}
				ac->quantile_window = sec;
			}
			if (!strcmp(key, "quantile_window_empty"))
			{
				if (json_typeof(value) == JSON_STRING)
					ac->quantile_window_empty = quantile_window_empty_parse_string(json_string_value(value));
				else if (json_typeof(value) == JSON_INTEGER && json_integer_value(value) == QUANTILE_WINDOW_EMPTY_ZERO)
					ac->quantile_window_empty = QUANTILE_WINDOW_EMPTY_ZERO;
				else if (json_typeof(value) == JSON_INTEGER && json_integer_value(value) == QUANTILE_WINDOW_EMPTY_DELETE)
					ac->quantile_window_empty = QUANTILE_WINDOW_EMPTY_DELETE;
				else
				{
					glog(L_WARN, "quantile_window_empty: unknown value, using delete\n");
					ac->quantile_window_empty = QUANTILE_WINDOW_EMPTY_DELETE;
				}
			}
			if (!strcmp(key, "workers"))
			{
				if (json_typeof(value) == JSON_STRING) {
					const char *data = json_string_value(value);
					if (!strcmp(data, "auto")) {
						ac->workers = _SC_NPROCESSORS_ONLN;
					}
					else
						ac->workers = strtoull(data, NULL, 10);
				}
				else {
					uint64_t workers = json_integer_value(value);
					ac->workers = workers;
				}
			}
			if (!strcmp(key, "metrictree_hashfunc")) // TODO: it can cause race condition if some hashes had been calculated before and after the change with new hash function
			{
				if (json_typeof(value) == JSON_STRING) {
					const char *hashfunc = json_string_value(value);
					if (!hashfunc) {
						glog(L_ERROR, "error, metrictree_hashfunc is null\n");
					}
					if (!strcmp(hashfunc, "lookup3")) {
						ac->metrictree_hashfunc = alligator_ht_strhash;
						ac->metrictree_hashfunc_get = alligator_ht_strhash_get;
					}
					else if (!strcmp(hashfunc, "murmur")) {
						ac->metrictree_hashfunc = murmurhash;
						ac->metrictree_hashfunc_get = murmurhash_get;
					}
					else if (!strcmp(hashfunc, "crc32")) {
						ac->metrictree_hashfunc = crc32;
						ac->metrictree_hashfunc_get = crc32_get;
					}
					else if (!strcmp(hashfunc, "XXH3")) {
						ac->metrictree_hashfunc = xxh3_run;
						ac->metrictree_hashfunc_get = xxh3_get;
					}
				}
				else
					glog(L_ERROR, "error, metrictree_hashfunc is not a string\n");
			}
			if (!strcmp(key, "modules"))
			{
				if (enforce_schemes)
				{
					glog(L_ERROR, "api_v1: modules ignored from remote/API source\n");
					continue;
				}
				json_t *module_path;
				const char *module_key;
				json_object_foreach(value, module_key, module_path)
				{
					if (method == HTTP_METHOD_DELETE)
					{
						module_t *module = alligator_ht_search(ac->modules, module_compare, module_key, tommy_strhash_u32(0, module_key));
						if (!module)
							continue;
						free(module->key);
						free(module->path);
						alligator_ht_remove_existing(ac->modules, &(module->node));

						free(module);
						continue;
					}

					char *path = (char*)json_string_value(module_path);
					if (!path)
						continue;

					module_t *module = calloc(1, sizeof(*module));
					module->key = strdup(module_key);
					module->path = strdup(path);

					alligator_ht_insert(ac->modules, &(module->node), module, tommy_strhash_u32(0, module->key));
				}
			}
			if (!strcmp(key, "x509"))
			{
				uint64_t x509_size = json_array_size(value);
				for (uint64_t i = 0; i < x509_size; i++)
				{
					json_t *x509 = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						x509_del(x509);
						continue;
					}

					x509_push(x509);
				}
			}
			if (!strcmp(key, "grok_patterns"))
			{
				if (json_typeof(value) == JSON_ARRAY) {
					uint64_t grok_size = json_array_size(value);
					ac->grok_patterns_path = string_tokens_new();
					for (uint64_t i = 0; i < grok_size; i++)
					{
						json_t *grok = json_array_get(value, i);
						const char *grok_patterns = json_string_value(grok);
						string_tokens_push(ac->grok_patterns_path, strdup(grok_patterns), json_string_length(grok));
					}
					grok_patterns_init();
				}
				else
					glog(L_ERROR, "error, grok_patterns is not an array\n");
			}
			if (!strcmp(key, "grok"))
			{
				uint64_t grok_size = json_array_size(value);
				for (uint64_t i = 0; i < grok_size; i++)
				{
					json_t *grok = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						grok_del(grok);
						continue;
					}

					grok_push(grok);
				}
			}
			if (!strcmp(key, "mtail"))
			{
				uint64_t mtail_size = json_array_size(value);
				for (uint64_t i = 0; i < mtail_size; i++)
				{
					json_t *mtail = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						char *name = (char*)json_string_value(json_object_get(mtail, "name"));
						if (name)
							amtail_del(name);
						continue;
					}

					amtail_push(mtail);
				}
			}
			if (!strcmp(key, "vrl"))
			{
				uint64_t vrl_size = json_array_size(value);
				for (uint64_t i = 0; i < vrl_size; i++)
				{
					json_t *vrl = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						char *name = (char*)json_string_value(json_object_get(vrl, "name"));
						if (name)
							vrl_del(name);
						continue;
					}

					vrl_push(vrl);
				}
			}
			if (!strcmp(key, "otlp_traces"))
			{
				uint64_t traces_size = json_array_size(value);
				for (uint64_t i = 0; i < traces_size; i++)
				{
					json_t *tr = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						otlp_traces_del(tr);
						continue;
					}

					otlp_traces_push(tr);
				}
			}
			if (!strcmp(key, "bpf"))
			{
				if (method == HTTP_METHOD_DELETE)
					bpf_config_apply(NULL, 1);
				else if (json_typeof(value) == JSON_OBJECT)
					bpf_config_apply(value, 0);
			}
			if (!strcmp(key, "namespace"))
			{
				uint64_t namespace_size = json_array_size(value);
				for (uint64_t i = 0; i < namespace_size; i++)
				{
					json_t *namespace = json_array_get(value, i);
					if (method == HTTP_METHOD_DELETE)
					{
						// TODO: implement namespace deletion
						//namespace_del(namespace);
						continue;
					}

					char *name = (char*)json_string_value(json_object_get(namespace, "name"));
					if (!name)
					{
						glog(L_ERROR, "error, namespace name is not a string\n");
						continue;
					}

					json_t *max_emit = json_object_get(namespace, "max_emit");
					uint64_t max_emit_value = 0;
					/* UINT64_MAX = leave existing max_series unchanged when omitted. */
					uint64_t max_series_value = UINT64_MAX;
					json_t *max_series = json_object_get(namespace, "max_series");
					if (max_emit)
					{
						max_emit_value = json_integer_value(max_emit);
					}
					if (max_series)
					{
						if (json_is_integer(max_series))
							max_series_value = (uint64_t)json_integer_value(max_series);
						else if (json_is_string(max_series))
							max_series_value = strtoull(json_string_value(max_series), NULL, 10);
						else
							max_series_value = UINT64_MAX;
					}

					insert_namespace(name, max_emit_value, max_series_value);
				}
			}
			if (!strcmp(key, "query"))
			{
				uint64_t query_size = json_array_size(value);
				for (uint64_t i = 0; i < query_size; i++)
				{
					json_t *query = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						query_del(query);
						continue;
					}

					query_push(query);
				}
			}
			if (!strcmp(key, "action"))
			{
				uint64_t action_size = json_array_size(value);
				for (uint64_t i = 0; i < action_size; i++)
				{
					json_t *action = json_array_get(value, i);
					if (method == HTTP_METHOD_DELETE)
					{
						action_del(action);
						continue;
					}

					if (enforce_schemes)
					{
						json_t *jexpr = json_object_get(action, "expr");
						const char *expr = jexpr ? json_string_value(jexpr) : NULL;
						if (expr && strstr(expr, "://") && !url_scheme_allowed(expr))
						{
							glog(L_ERROR, "api_v1: reject action expr scheme for '%s' (not in url_scheme_allow)\n", expr);
							snprintf(status, 100, "ERROR");
							snprintf(respbody, 1000, "url scheme not allowed");
							continue;
						}
					}

					action_push(action);
				}
			}
			if (!strcmp(key, "probe"))
			{
				if (enforce_schemes)
				{
					glog(L_ERROR, "api_v1: probe ignored from remote/API source\n");
					continue;
				}
				uint64_t probe_size = json_array_size(value);
				for (uint64_t i = 0; i < probe_size; i++)
				{
					json_t *probe = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						probe_del_json(probe);
						continue;
					}

					probe_push_json(probe);
				}
			}
			if (!strcmp(key, "resolver"))
			{
				uint64_t resolver_size = json_array_size(value);
				for (uint64_t i = 0; i < resolver_size; i++)
				{
					json_t *resolver = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						resolver_del_json(resolver);
						continue;
					}

					resolver_push_json(resolver);
				}
			}
			if (!strcmp(key, "cluster"))
			{
				uint64_t cluster_size = json_array_size(value);
				for (uint64_t i = 0; i < cluster_size; i++)
				{
					json_t *cluster = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						cluster_del_json(cluster);
						continue;
					}

					cluster_push_json(cluster);
				}
			}
			if (!strcmp(key, "scheduler"))
			{
				uint64_t scheduler_size = json_array_size(value);
				for (uint64_t i = 0; i < scheduler_size; i++)
				{
					json_t *scheduler = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						scheduler_del_json(scheduler);
						continue;
					}

					scheduler_push_json(scheduler);
				}
			}
			if (!strcmp(key, "enrichment_table"))
			{
				uint64_t n = json_array_size(value);
				for (uint64_t i = 0; i < n; i++)
				{
					json_t *tbl = json_array_get(value, i);
					if (method == HTTP_METHOD_DELETE) {
						vrl_enrich_del_json(tbl);
						continue;
					}
					vrl_enrich_push_json(tbl);
				}
			}
			if (!strcmp(key, "threaded_loop"))
			{
				uint64_t threaded_loop_size = json_array_size(value);
				for (uint64_t i = 0; i < threaded_loop_size; i++)
				{
					json_t *threaded_loop = json_array_get(value, i);
					json_t *name_j = json_object_get(threaded_loop, "name");
					char *name = (char*)json_string_value(name_j);
					json_t *threads_j = json_object_get(threaded_loop, "threads");
					uint64_t threads = get_threads_num(threads_j);

					if (method == HTTP_METHOD_DELETE)
						threads = 0;

					thread_loop_set(name, threads);
				}
			}
			if (!strcmp(key, "persistence"))
			{
				if (method == HTTP_METHOD_DELETE)
				{
					if (ac->persistence_dir)
					{
						free(ac->persistence_dir);
						ac->persistence_dir = NULL;
					}
					persistence_promql_free();
					continue;
				}

				json_t *directory = json_object_get(value, "directory");
				if (directory && (json_typeof(directory) == JSON_STRING))
					ac->persistence_dir = strdup(json_string_value(directory));
				else
					ac->persistence_dir = strdup("/var/lib/alligator");

				mkdirp(ac->persistence_dir);

				json_t *period = json_object_get(value, "period");
				if (period)
					ac->persistence_period = json_integer_value(period)*1000;
				else
					ac->persistence_period = 300;

				persistence_promql_apply(json_object_get(value, "promql"));
			}
			if (!strcmp(key, "lang"))
			{
				if (enforce_schemes)
				{
					glog(L_ERROR, "api_v1: lang ignored from remote/API source\n");
					continue;
				}
				uint64_t lang_size = json_array_size(value);
				for (uint64_t i = 0; i < lang_size; i++)
				{
					json_t *lang = json_array_get(value, i);

					if (method == HTTP_METHOD_DELETE)
					{
						lang_delete(lang);
						continue;
					}

					lang_push(lang);
				}
			}
			if (!strcmp(key, "entrypoint"))
			{
				//if (method == HTTP_METHOD_DELETE)
				//{
				//	char *port = strstr(tcp_string, ":");
				//	if (port)
				//	{
				//		char *host = strndup(tcp_string, port - tcp_string);
				//	tls_server_delete(ac->loop, host, port, proto);
				//	continue;
				//}
				uint64_t entrypoint_size = json_array_size(value);
				for (uint64_t i = 0; i < entrypoint_size; i++)
				{
					json_t *entrypoint = json_array_get(value, i);

					context_arg *carg = calloc(1, sizeof(*carg)); // TODO: memory leak
					carg->buffer_request_size = 1024;
					carg->buffer_response_size = 1024;
					carg->http_keepalive = 1;
					carg->http_idle_timeout_sec = 75;

					json_t *json_http_keepalive = json_object_get(entrypoint, "http_keepalive");
					if (json_http_keepalive)
					{
						if (json_is_false(json_http_keepalive))
							carg->http_keepalive = 0;
						else if (json_is_string(json_http_keepalive))
						{
							const char *s = json_string_value(json_http_keepalive);
							if (s && (!strcmp(s, "off") || !strcmp(s, "false") || !strcmp(s, "0")))
								carg->http_keepalive = 0;
						}
					}

					json_t *json_http_idle = json_object_get(entrypoint, "http_idle_timeout");
					if (json_http_idle)
					{
						int t = json_typeof(json_http_idle);
						int64_t v = 0;
						if (t == JSON_STRING)
							v = get_sec_from_human_range(json_string_value(json_http_idle), json_string_length(json_http_idle));
						else if (t == JSON_REAL)
							v = (int64_t)json_real_value(json_http_idle);
						else if (t == JSON_INTEGER)
							v = json_integer_value(json_http_idle);
						if (v > 0 && v <= 86400000)
							carg->http_idle_timeout_sec = (uint32_t)v;
					}

					json_t *json_auth_header = json_object_get(entrypoint, "auth_header");
					if (json_auth_header)
						carg->auth_header = strdup((char*)json_string_value(json_auth_header));
					else
						carg->auth_header = strdup("Authorization");

					carg->ttl = -1;
					json_t *carg_ttl = json_object_get(entrypoint, "ttl");
					if (carg_ttl) {
						int carg_ttl_type = json_typeof(carg_ttl);
						if (carg_ttl_type == JSON_STRING)
							carg->ttl = get_sec_from_human_range(json_string_value(carg_ttl), json_string_length(carg_ttl));
						else if (carg_ttl_type == JSON_REAL)
							carg->ttl = json_real_value(carg_ttl);
						else if (carg_ttl_type == JSON_INTEGER)
							carg->ttl = json_real_value(carg_ttl);
					}

					json_t *carg_mtail_full_export = json_object_get(entrypoint, "mtail_full_export_interval");
					if (carg_mtail_full_export) {
						int carg_mfe_type = json_typeof(carg_mtail_full_export);
						int64_t v = 0;
						if (carg_mfe_type == JSON_STRING)
							v = get_sec_from_human_range(json_string_value(carg_mtail_full_export), json_string_length(carg_mtail_full_export));
						else if (carg_mfe_type == JSON_REAL)
							v = (int64_t)json_real_value(carg_mtail_full_export);
						else if (carg_mfe_type == JSON_INTEGER)
							v = (int64_t)json_real_value(carg_mtail_full_export);
						if (v > 0 && v <= 86400000)
							carg->amtail_full_export_ttl_interval_sec = (uint32_t)v;
					}

					json_t *carg_read_metric_iv = json_object_get(entrypoint, "read_metric_interval");
					if (carg_read_metric_iv) {
						int t = json_typeof(carg_read_metric_iv);
						int64_t v = 0;
						if (t == JSON_STRING)
							v = get_sec_from_human_range(json_string_value(carg_read_metric_iv), json_string_length(carg_read_metric_iv));
						else if (t == JSON_REAL)
							v = (int64_t)json_real_value(carg_read_metric_iv);
						else if (t == JSON_INTEGER)
							v = json_integer_value(carg_read_metric_iv);
						if (v > 0 && v <= 86400000)
							carg->read_metric_interval_sec = (uint32_t)v;
					}

					{
						json_t *jrecv = json_object_get(entrypoint, "grpc_max_recv");
						json_t *jinf = json_object_get(entrypoint, "grpc_max_inflate");
						if (json_is_integer(jrecv) && json_integer_value(jrecv) > 0)
							carg->grpc_max_recv = (uint64_t)json_integer_value(jrecv);
						else if (json_is_string(jrecv)) {
							const char *s = json_string_value(jrecv);
							char *end = NULL;
							unsigned long long v = strtoull(s, &end, 10);
							if (end && (*end == 'k' || *end == 'K'))
								v *= 1024ull;
							else if (end && (*end == 'm' || *end == 'M'))
								v *= 1024ull * 1024ull;
							if (v)
								carg->grpc_max_recv = (uint64_t)v;
						}
						if (json_is_integer(jinf) && json_integer_value(jinf) > 0)
							carg->grpc_max_inflate = (uint64_t)json_integer_value(jinf);
						else if (json_is_string(jinf)) {
							const char *s = json_string_value(jinf);
							char *end = NULL;
							unsigned long long v = strtoull(s, &end, 10);
							if (end && (*end == 'k' || *end == 'K'))
								v *= 1024ull;
							else if (end && (*end == 'm' || *end == 'M'))
								v *= 1024ull * 1024ull;
							if (v)
								carg->grpc_max_inflate = (uint64_t)v;
						}
					}

					json_t *carg_buffer_request_size = json_object_get(entrypoint, "buffer_request_size");
					if (carg_buffer_request_size) {
						int64_t v = json_integer_value(carg_buffer_request_size);
						if (v > 0)
							carg->buffer_request_size = (uint64_t)v;
					}

					json_t *carg_buffer_response_size = json_object_get(entrypoint, "buffer_response_size");
					if (carg_buffer_response_size) {
						int64_t v = json_integer_value(carg_buffer_response_size);
						if (v > 0)
							carg->buffer_response_size = (uint64_t)v;
					}

					json_t *carg_log_level = json_object_get(entrypoint, "log_level");
					if (carg_log_level) {
						int carg_log_level_type = json_typeof(carg_log_level);
						if (carg_log_level_type == JSON_STRING) {
							int parsed;
							if (log_level_parse(json_string_value(carg_log_level), json_string_length(carg_log_level), &parsed))
								carg_set_log_level(carg, parsed);
							else
								glog(L_ERROR, "entrypoint: unknown log_level '%s', keeping inherit\n",
									json_string_value(carg_log_level));
						} else if (carg_log_level_type == JSON_REAL)
							carg_set_log_level(carg, (int)json_real_value(carg_log_level));
						else if (carg_log_level_type == JSON_INTEGER)
							carg_set_log_level(carg, (int)json_integer_value(carg_log_level));
					}

					json_t *carg_log_channel = json_object_get(entrypoint, "log_channel");
					if (carg_log_channel && json_typeof(carg_log_channel) == JSON_STRING)
					{
						const char *chname = json_string_value(carg_log_channel);
						carg->log_ch = log_channel_get(chname);
						if (carg->log_ch && carg->log_ch->is_default && chname && strcmp(chname, "default"))
							glog(L_WARN, "entrypoint: log_channel '%s' not found, using default\n", chname);
					}

					carg_bind_log_channel_raw(carg, json_object_get(entrypoint, "log_channel_raw"));
					carg_bind_log_channel_out(carg, json_object_get(entrypoint, "log_channel_out"));

					json_t *carg_api = json_object_get(entrypoint, "api");
					char *api = (char*)json_string_value(carg_api);
					if (api && !strcmp(api, "on"))
						carg->api_enable = 1;
					else
						carg->api_enable = 0;

					carg->pingloop = 1;
					json_t *carg_pingloop = json_object_get(entrypoint, "pingloop");
					uint64_t pingloop = json_integer_value(carg_pingloop);
					if (pingloop)
						carg->pingloop = pingloop;

					carg->threads = 0;
					json_t *carg_threads = json_object_get(entrypoint, "threads");
					uint64_t threads = json_integer_value(carg_threads);
					if (threads)
						carg->threads = threads;

					json_t *carg_handler = json_object_get(entrypoint, "handler");
					char *str_handler = (char*)json_string_value(carg_handler);
					if (str_handler) {
						if (!strcmp(str_handler, "rsyslog-impstats"))
							carg->parser_handler =  &rsyslog_impstats_handler;
						else if (!strcmp(str_handler, "auditd"))
							carg->parser_handler =  &auditd_handler;
						else if (!strcmp(str_handler, "lang"))
							carg->parser_handler =  &lang_parser_handler;
						else if (!strcmp(str_handler, "log")) {
							carg->parser_handler =  &log_handler;
							carg->no_metric = 1;
						}
						else if (!strcmp(str_handler, "grok"))
							carg->parser_handler =  &grok_handler;
						else if (!strcmp(str_handler, "mtail"))
							carg->parser_handler =  &amtail_handler;
						else if (!strcmp(str_handler, "vrl"))
							carg->parser_handler =  &vrl_handler;
						else if (!strcmp(str_handler, "prometheus") ||
						         !strcmp(str_handler, "openmetrics"))
							carg->parser_handler = NULL;
						else if (!strcmp(str_handler, "otlp_grpc")) {
							carg->parser_handler = NULL;
							carg->handler_otlp_grpc = 1;
							carg->parser_name = "otlp_grpc";
						}
						else
							glog(L_FATAL, "unknown entrypoint handler '%s'; falling back to the default prometheus handler\n", str_handler);
					}

					if (carg->log_ch_out_n &&
					    carg->parser_handler &&
					    carg->parser_handler != &grok_handler &&
					    carg->parser_handler != &amtail_handler &&
					    carg->parser_handler != &vrl_handler)
						glog(L_WARN, "entrypoint %s: log_channel_out is set but handler is not grok/mtail/vrl (and not default prometheus for OTLP /v1/logs or /v1/traces); transformed logs may not be emitted (use handler grok/vrl, OTLP /v1/logs, /v1/traces, or log_channel_raw for passthrough)\n",
						    carg->key ? carg->key : "?");

					json_t *json_namespace = json_object_get(entrypoint, "namespace");
					if (json_namespace)
					{   
						carg->namespace = strdup(json_string_value(json_namespace));
						carg->namespace_allocated = 1;
						insert_namespace(carg->namespace, 0, UINT64_MAX);
					}   

					json_t *json_cert = json_object_get(entrypoint, "tls_certificate");
					char *str_cert = (char*)json_string_value(json_cert);
					if (str_cert)
						carg->tls_cert_file = strdup(str_cert);

					json_t *json_tls_key = json_object_get(entrypoint, "tls_key");
					char *str_tls_key = (char*)json_string_value(json_tls_key);
					if (str_tls_key)
						carg->tls_key_file = strdup(str_tls_key);

					json_t *json_ca = json_object_get(entrypoint, "tls_ca");
					char *str_ca = (char*)json_string_value(json_ca);
					if (str_ca)
						carg->tls_ca_file = strdup(str_ca);

					json_t *json_tls_verify = json_object_get(entrypoint, "tls_verify");
					if (json_tls_verify)
					{
						carg->tls_verify_defined = 1;
						carg->tls_verify = config_json_is_on(json_tls_verify) ? 1 : 0;
					}

					json_t *json_tls_verify_client = json_object_get(entrypoint, "tls_verify_client");
					if (json_tls_verify_client)
						carg->tls_verify_client = (uint8_t)config_json_verify_client(json_tls_verify_client);

					revocation_policy_init(&carg->rev);
					revocation_policy_parse_json(&carg->rev, entrypoint, 1);

					json_t *json_grok = json_object_get(entrypoint, "grok");
					char *str_grok = (char*)json_string_value(json_grok);
					if (str_grok)
						carg->name = strdup(str_grok);

					json_t *json_mtail = json_object_get(entrypoint, "mtail");
					char *str_mtail = (char*)json_string_value(json_mtail);
					if (str_mtail)
						carg->name = strdup(str_mtail);

					json_t *json_vrl = json_object_get(entrypoint, "vrl");
					char *str_vrl = (char*)json_string_value(json_vrl);
					if (str_vrl)
						carg->name = strdup(str_vrl);

					json_t *json_otlp_traces = json_object_get(entrypoint, "otlp_traces");
					char *str_otlp_traces = (char*)json_string_value(json_otlp_traces);
					if (str_otlp_traces)
						carg->otlp_traces = strdup(str_otlp_traces);

					carg->env = env_struct_parser(entrypoint);

					json_t *allow = json_object_get(entrypoint, "allow");
					if (allow)
					{
						uint64_t allow_size = json_array_size(allow);
						for (uint64_t i = 0; i < allow_size; i++)
						{
							json_t *allow_obj = json_array_get(allow, i);
							char *allow_str = (char*)json_string_value(allow_obj);

							if (method == HTTP_METHOD_DELETE)
								network_range_delete(carg->net_tree_acl, carg->net6_tree_acl, allow_str);
							else
								network_range_push(&carg->net_tree_acl, &carg->net6_tree_acl, allow_str, IPACCESS_ALLOW);
						}
					}
					json_t *deny = json_object_get(entrypoint, "deny");
					if (deny)
					{
						uint64_t deny_size = json_array_size(deny);
						for (uint64_t i = 0; i < deny_size; i++)
						{
							json_t *deny_obj = json_array_get(deny, i);
							char *deny_str = (char*)json_string_value(deny_obj);

							if (method == HTTP_METHOD_DELETE)
								network_range_delete(carg->net_tree_acl, carg->net6_tree_acl, deny_str);
							else
								network_range_push(&carg->net_tree_acl, &carg->net6_tree_acl, deny_str, IPACCESS_DENY);
						}
					}

					json_t *reject = json_object_get(entrypoint, "reject");
					if (reject)
					{
						carglog(carg, L_WARN,
							"entrypoint '%s': 'reject' is removed; migrate to metric_filter exclude_label "
							"(ignored, no silent migration)\n",
							carg->key ? carg->key : "?");
					}
					json_t *mapping = json_object_get(entrypoint, "mapping");
					if (mapping)
					{
						uint64_t mapping_size = json_array_size(mapping);
						for (uint64_t i = 0; i < mapping_size; i++)
						{
							json_t *mapping_obj = json_array_get(mapping, i);
							mapping_metric *mm = json_mapping_parser(mapping_obj);

							if (!carg->mm)
								carg->mm = mm;
							else
								push_mapping_metric(carg->mm, mm);
						}
					}

					json_t *json_cluster = json_object_get(entrypoint, "cluster");
					if (json_cluster)
					{
						carg->cluster = strdup(json_string_value(json_cluster));
						carg->cluster_size = json_string_length(json_cluster);
					}

					json_t *json_instance = json_object_get(entrypoint, "instance");
					if (json_instance)
					{
						carg->instance = strdup(json_string_value(json_instance));
					}

					json_t *json_return = json_object_get(entrypoint, "return");
					if (json_return)
					{
						char *str_return = (char*)json_string_value(json_return);
						if (!strcmp(str_return, "empty"))
							carg->rreturn = ENTRYPOINT_RETURN_EMPTY;
					}

					json_t *json_lang = json_object_get(entrypoint, "lang");
					if (json_lang)
					{
						carg->lang = strdup(json_string_value(json_lang));
					}

					json_t *json_aggregation = json_object_get(entrypoint, "metric_aggregation");
					if (json_aggregation)
					{
						const char *aggregation = json_string_value(json_aggregation);
						if (!strcmp(aggregation, "count"))
						{
							carg->metric_aggregation = ENTRYPOINT_AGGREGATION_COUNT;
						}
					}

					json_t *json_format = json_object_get(entrypoint, "format");
					if (json_format)
					{
						const char *format = json_string_value(json_format);
						if (format)
						{
							carg->metrics_openmetrics_set = 1;
							if (!strcmp(format, "prometheus"))
								carg->metrics_openmetrics = 0;
							else if (!strcmp(format, "openmetrics"))
								carg->metrics_openmetrics = 1;
							else
								glog(L_ERROR, "entrypoint error: unknown format '%s', use openmetrics or prometheus\n", format);
						}
					}

					json_t *json_add_label = json_object_get(entrypoint, "add_label");
					if (json_add_label)
					{
						if (!carg->labels)
							carg->labels = alligator_ht_init(NULL);
						const char *name;
						json_t *jkey;
						json_object_foreach(json_add_label, name, jkey)
						{
							char *key = (char*)json_string_value(jkey);
							labels_hash_insert_nocache(carg->labels, (char*)name, key);
						}
					}

					json_t *json_metricstransform = json_object_get(entrypoint, "metricstransform");
					if (json_metricstransform && (json_is_object(json_metricstransform) || json_is_array(json_metricstransform)))
					{
						carg->metricstransform = json_incref(json_metricstransform);
					}
					else if (json_metricstransform && json_is_string(json_metricstransform))
					{
						const char *mtx_str = json_string_value(json_metricstransform);
						json_error_t mtx_error;
						json_t *mtx_obj = mtx_str ? json_loads(mtx_str, 0, &mtx_error) : NULL;
						if (mtx_obj && (json_is_object(mtx_obj) || json_is_array(mtx_obj)))
						{
							carg->metricstransform = mtx_obj;
						}
						else if (mtx_obj)
							json_decref(mtx_obj);
					}

					parse_metric_name_transform(carg, entrypoint);
					parse_metric_filter(carg, entrypoint);

					json_t *json_auth = json_object_get(entrypoint, "auth");
					if (json_auth)
					{
						uint64_t auth_size = json_array_size(json_auth);

						for (uint64_t i = 0; i < auth_size; i++)
						{
							json_t *auth_obj = json_array_get(json_auth, i);

							json_t *json_auth_type = json_object_get(auth_obj, "type");
							char *auth_type = (char*)json_string_value(json_auth_type);

							json_t *json_auth_data = json_object_get(auth_obj, "data");
							char *auth_data = (char*)json_string_value(json_auth_data);
							size_t auth_data_len = json_string_length(json_auth_data);

							if (!strcmp(auth_type, "basic"))
							{
								if (!carg->auth_basic)
									carg->auth_basic = alligator_ht_init(NULL);

								size_t b64sz;
								char *b64_encoded_string = base64_encode(auth_data, auth_data_len, &b64sz);
								http_auth_push(carg->auth_basic, b64_encoded_string);
								free(b64_encoded_string);
							}
							else if (!strcmp(auth_type, "bearer"))
							{
								if (!carg->auth_bearer)
									carg->auth_bearer = alligator_ht_init(NULL);

								http_auth_push(carg->auth_bearer, auth_data);
							}
							else if (!strcmp(auth_type, "other"))
							{
								if (!carg->auth_other)
									carg->auth_other = alligator_ht_init(NULL);

								http_auth_push(carg->auth_other, auth_data);
							}

						}
					}

					json_t *json_satisfy = json_object_get(entrypoint, "satisfy");
					if (json_satisfy && json_is_string(json_satisfy))
					{
						const char *satisfy = json_string_value(json_satisfy);
						if (satisfy && !strcmp(satisfy, "all"))
							carg->satisfy = SATISFY_ALL;
						else if (satisfy && !strcmp(satisfy, "any"))
							carg->satisfy = SATISFY_ANY;
						else
							glog(L_ERROR, "entrypoint: unknown satisfy '%s', using any\n", satisfy ? satisfy : "");
					}

					json_t *json_authorize = json_object_get(entrypoint, "authorize");
					if (json_authorize && json_is_object(json_authorize))
					{
						json_t *jsecret = json_object_get(json_authorize, "secret");
						json_t *jperiod = json_object_get(json_authorize, "period");
						const char *secret = (jsecret && json_is_string(jsecret)) ? json_string_value(jsecret) : NULL;
						int64_t period = 0;

						if (jperiod)
						{
							if (json_is_string(jperiod))
								period = get_sec_from_human_range(json_string_value(jperiod), json_string_length(jperiod));
							else if (json_is_integer(jperiod))
								period = json_integer_value(jperiod);
							else if (json_is_real(jperiod))
								period = (int64_t)json_real_value(jperiod);
						}

						if (secret && secret[0])
						{
							if (period <= 0)
								glog(L_ERROR, "entrypoint: authorize secret is set but period is missing or zero; authorize disabled\n");
							else
							{
								json_t *jset = json_object_get(json_authorize, "set");
								json_t *jvalidate = json_object_get(json_authorize, "validate");
								json_t *jcookie = json_object_get(json_authorize, "cookie_name");
								json_t *jheader = json_object_get(json_authorize, "header_name");
								const char *set = (jset && json_is_string(jset)) ? json_string_value(jset) : NULL;
								const char *validate = (jvalidate && json_is_string(jvalidate)) ? json_string_value(jvalidate) : NULL;
								const char *cookie_name = (jcookie && json_is_string(jcookie)) ? json_string_value(jcookie) : NULL;
								const char *header_name = (jheader && json_is_string(jheader)) ? json_string_value(jheader) : NULL;

								carg->authorize_secret = strdup(secret);
								carg->authorize_period = (uint64_t)period;
								carg->authorize_set = AUTHORIZE_SET_COOKIE;
								carg->authorize_validate = AUTHORIZE_VALIDATE_COOKIE;
								if (set && !strcmp(set, "header"))
									carg->authorize_set = AUTHORIZE_SET_HEADER;
								else if (set && !strcmp(set, "json"))
									carg->authorize_set = AUTHORIZE_SET_JSON;
								else if (set && strcmp(set, "cookie"))
									glog(L_ERROR, "entrypoint: unknown authorize set '%s', using cookie\n", set);
								if (validate && !strcmp(validate, "header"))
									carg->authorize_validate = AUTHORIZE_VALIDATE_HEADER;
								else if (validate && strcmp(validate, "cookie"))
									glog(L_ERROR, "entrypoint: unknown authorize validate '%s', using cookie\n", validate);
								if (!cookie_name || !cookie_name[0])
									cookie_name = "alligator_auth";
								if (!header_name || !header_name[0])
									header_name = "X-Alligator-Auth";
								carg->authorize_cookie_name = strdup(cookie_name);
								carg->authorize_header_name = strdup(header_name);
								authorize_binds_apply_json(carg, json_object_get(json_authorize, "bind"));
							}
						}
					}

					if (method != HTTP_METHOD_DELETE && carg->api_enable &&
					    !carg->auth_basic && !carg->auth_bearer && !carg->auth_other &&
					    !(carg->authorize_secret && carg->authorize_secret[0] && carg->authorize_period))
					{
						/* Always emit (even at log_level=off), same tone as alligator_stop. */
						printf("entrypoint: api is enabled without authentication: it's dangerous because anyone with access to the port can change the configuration, and the alligator won't be able to bite them :(\n");
					}

					{
						json_t *json_limit = json_object_get(entrypoint, "limit");
						json_t *json_limit_error = json_object_get(entrypoint, "limit_error");

						if (json_is_true(json_limit_error))
							carg->http_limit_config_error = 1;
						if (json_limit)
							http_limit_apply_json(carg, json_limit);
					}

					json_t *tcp_json = json_object_get(entrypoint, "tcp");
					uint64_t tcp_size = json_array_size(tcp_json);
					for (uint64_t i = 0; i < tcp_size; i++)
					{
						json_t *tcp_object = json_array_get(tcp_json, i);
						char *tcp_string = (char*)json_string_value(tcp_object);
						char *port = strstr(tcp_string, ":");

						// delete
						if (method == HTTP_METHOD_DELETE)
						{
							if (port)
							{
								char *host = strndup(tcp_string, port - tcp_string);
								tcp_server_stop(host, strtoll(port+1, NULL, 10));
								free(host);
							}
							else
								tcp_server_stop("0.0.0.0", strtoll(tcp_string, NULL, 10));

							continue;
						}

						// create
						context_arg *passcarg = carg_copy(carg);
						if (port)
						{
							char *host = strndup(tcp_string, port - tcp_string);
							tcp_server_init(ac->loop, host, strtoll(port+1, NULL, 10), 0, passcarg);
							carg_free(passcarg);
							free(host);
						}
						else
						{
							tcp_server_init(ac->loop, "0.0.0.0", strtoll(tcp_string, NULL, 10), 0, passcarg);
							carg_free(passcarg);
						}
					}

					json_t *tls_json = json_object_get(entrypoint, "tls");
					uint64_t tls_size = json_array_size(tls_json);
					for (uint64_t i = 0; i < tls_size; i++)
					{
						json_t *tls_object = json_array_get(tls_json, i);
						char *tls_string = (char*)json_string_value(tls_object);

						char *port = strstr(tls_string, ":");

						// delete
						if (method == HTTP_METHOD_DELETE)
						{
							if (port)
							{
								char *host = strndup(tls_string, port - tls_string);
								tcp_server_stop(host, strtoll(port+1, NULL, 10));
								free(host);
							}
							else
								tcp_server_stop("0.0.0.0", strtoll(tls_string, NULL, 10));

							continue;
						}

						// create
						context_arg *passcarg = carg_copy(carg);
						if (port)
						{
							char *host = strndup(tls_string, port - tls_string);
							tcp_server_init(ac->loop, host, strtoll(port+1, NULL, 10), 1, passcarg);
							free(host);
							carg_free(passcarg);
						}
						else
						{
							tcp_server_init(ac->loop, "0.0.0.0", strtoll(tls_string, NULL, 10), 1, passcarg);
							carg_free(passcarg);
						}
					}

					json_t *udp_json = json_object_get(entrypoint, "udp");
					uint64_t udp_size = json_array_size(udp_json);
					for (uint64_t i = 0; i < udp_size; i++)
					{
						json_t *udp_object = json_array_get(udp_json, i);
						char *udp_string = (char*)json_string_value(udp_object);
						char *port = strstr(udp_string, ":");

						// delete
						if (method == HTTP_METHOD_DELETE)
						{
							if (port)
							{
								char *host = strndup(udp_string, port - udp_string);
								udp_server_stop(host, strtoll(port+1, NULL, 10));
								free(host);
							}
							else
								udp_server_stop("0.0.0.0", strtoll(udp_string, NULL, 10));

							continue;
						}

						// create
						context_arg *passcarg = carg_copy(carg);
						if (port)
						{
							char *host = strndup(udp_string, port - udp_string);
							udp_server_init(ac->loop, host, strtoll(port+1, NULL, 10), 0, passcarg);
							carg_free(passcarg);
							free(host);
						}
						else {
							udp_server_init(ac->loop, "0.0.0.0", strtoll(udp_string, NULL, 10), 0, passcarg);
							carg_free(passcarg);
						}
					}

					json_t *unix_json = json_object_get(entrypoint, "unix");
					uint64_t unix_size = json_array_size(unix_json);
					for (uint64_t i = 0; i < unix_size; i++)
					{
						json_t *unix_object = json_array_get(unix_json, i);
						char *unix_string = (char*)json_string_value(unix_object);
						if (method == HTTP_METHOD_DELETE)
						{
							unix_server_stop(unix_string);
						}
						else
						{
							context_arg *passcarg = carg_copy(carg);
							unix_server_init(ac->loop, unix_string, passcarg);
						}
					}

					json_t *unixgram_json = json_object_get(entrypoint, "unixgram");
					uint64_t unixgram_size = json_array_size(unixgram_json);
					for (uint64_t i = 0; i < unixgram_size; i++)
					{
						json_t *unixgram_object = json_array_get(unixgram_json, i);
						char *unixgram_string = (char*)json_string_value(unixgram_object);
						if (method == HTTP_METHOD_DELETE)
						{
							unixgram_server_stop(unixgram_string);
						}
						else
						{
							context_arg *passcarg = carg_copy(carg);
							unixgram_server_init(ac->loop, (char *)unixgram_string, passcarg);
						}
					}
					int8_t ret = 1;
					code = http_error_handler_v1(ret, "Created", "Cannot bind", "", "", 0, status, respbody);
					carg_free(carg);
				}
			}
			if (!strcmp(key, "system"))
			{
				int type = json_typeof(value);
				if (type != JSON_OBJECT)
				{
					code = 400;
					snprintf(status, 100, "Bad Request");
					snprintf(respbody, 1000, "{\"error\": \"tag system is not an object\"}\n");
					glog(L_DEBUG, "api_v1: %s\n", respbody);
				}
				else
				{
					parse_add_label(ac->system_carg, value);
					parse_metricstransform(ac->system_carg, value);
					const char *system_key;
					json_t *sys_value;
					json_object_foreach(value, system_key, sys_value)
					{
						uint8_t enkey = 1;
						if (method == HTTP_METHOD_DELETE)
							enkey = 0;
						
						if (!strcmp(system_key, "base"))
							ac->system_base = enkey;
						else if (!strcmp(system_key, "disk"))
							ac->system_disk = enkey;
						else if (!strcmp(system_key, "network"))
							ac->system_network = enkey;
						else if (!strcmp(system_key, "ethtool"))
							ac->system_ethtool = enkey;
						else if (!strcmp(system_key, "nfs"))
							ac->system_nfs = enkey;
						else if (!strcmp(system_key, "wifi"))
							ac->system_wifi = enkey;
						else if (!strcmp(system_key, "wireguard"))
							ac->system_wireguard = enkey;
						else if (!strcmp(system_key, "zfs"))
							ac->system_zfs = enkey;
						else if (!strcmp(system_key, "smart"))
							ac->system_smart = enkey;
						else if (!strcmp(system_key, "interrupts"))
							ac->system_interrupts = enkey;
						else if (!strcmp(system_key, "memory"))
							ac->system_memory = enkey;
						else if (!strcmp(system_key, "firewall"))
						{
							ac->system_firewall = enkey;
							json_t *cvalue = json_object_get(sys_value, "ipset");
							if (cvalue)
							{
								const char *dt = json_string_value(cvalue);
								if (!strcmp(dt, "on"))
									ac->system_ipset = 1;
								else if (!strcmp(dt, "off"))
								{
									ac->system_ipset = 0;
									ac->system_ipset_entries = 0;
								}
								else if (!strcmp(dt, "entries"))
								{
									ac->system_ipset = 1;
									ac->system_ipset_entries = 1;
								}
							}
						}
						else if (!strcmp(system_key, "sysfs"))
							api_v1_system_path_set(&ac->system_sysfs, json_string_value(sys_value), "sysfs", enforce_schemes);
						else if (!strcmp(system_key, "procfs"))
							api_v1_system_path_set(&ac->system_procfs, json_string_value(sys_value), "procfs", enforce_schemes);
						else if (!strcmp(system_key, "rundir"))
							api_v1_system_path_set(&ac->system_rundir, json_string_value(sys_value), "rundir", enforce_schemes);
						else if (!strcmp(system_key, "usrdir"))
							api_v1_system_path_set(&ac->system_usrdir, json_string_value(sys_value), "usrdir", enforce_schemes);
						else if (!strcmp(system_key, "etcdir"))
							api_v1_system_path_set(&ac->system_etcdir, json_string_value(sys_value), "etcdir", enforce_schemes);
						else if (!strcmp(system_key, "nvml"))
						{
							ac->system_nvml = 1;
						}
						else if (!strcmp(system_key, "dcgm"))
						{
							ac->system_dcgm = 1;
						}
						else if (!strcmp(system_key, "amdgpu"))
						{
							ac->system_amdgpu = 1;
						}
						else if (!strcmp(system_key, "macos_gpu"))
						{
							ac->system_macos_gpu = 1;
						}
#ifdef __linux__
						else if (!strcmp(system_key, "ipmi"))
						{
							ac->system_ipmi = 1;
						}
						else if (!strcmp(system_key, "perf_events"))
						{
							ac->system_perf_events = enkey;
						}
						else if (!strcmp(system_key, "memory_bandwidth"))
						{
							ac->system_memory_bandwidth = enkey;
						}
						else if (!strcmp(system_key, "cadvisor"))
						{
							ac->system_cadvisor = enkey;
							json_t *cvalue = json_object_get(sys_value, "docker");
							char *dockersock = cvalue ? (char*)json_string_value(cvalue) : DOCKERSOCK;

							if (!ac->cadvisor_carg) {
								ac->cadvisor_carg = calloc(1, sizeof(*ac->cadvisor_carg));
								ac->cadvisor_carg->ttl = 300;
								cadvisor_register_metric_families(ac->cadvisor_carg);
							}

							parse_add_label(ac->cadvisor_carg, sys_value);

							{
								json_t *perf = json_object_get(sys_value, "perf_events");
								int on = 0;
								if (json_is_true(perf) || json_is_object(perf) || json_is_array(perf))
									on = 1;
								else if (json_is_integer(perf))
									on = json_integer_value(perf) != 0;
								else if (json_is_string(perf)) {
									const char *s = json_string_value(perf);
									if (s && strcmp(s, "0") && strcmp(s, "off") && strcmp(s, "false") && strcmp(s, "no"))
										on = 1;
								}
								ac->cadvisor_perf_events = enkey ? on : 0;
							}

							json_t *json_log_level = json_object_get(sys_value, "log_level");
							if (json_log_level) {
								if (json_typeof(json_log_level) == JSON_STRING) {
									int parsed;
									if (log_level_parse(json_string_value(json_log_level), json_string_length(json_log_level), &parsed))
										carg_set_log_level(ac->cadvisor_carg, parsed);
									else
										glog(L_ERROR, "cadvisor: unknown log_level '%s', keeping inherit\n",
											json_string_value(json_log_level));
								} else
									carg_set_log_level(ac->cadvisor_carg, (int)json_integer_value(json_log_level));
							}

							if (enforce_schemes && dockersock && strstr(dockersock, "://") &&
							    !url_scheme_allowed(dockersock))
							{
								glog(L_ERROR, "api_v1: reject system cadvisor docker url scheme for '%s' (not in url_scheme_allow)\n",
									dockersock);
							}
							else
							{
								host_aggregator_info *hi = parse_url(dockersock, strlen(dockersock));

								char *query = gen_http_query(0, hi->query, NULL, hi->host, "alligator", hi->auth, "1.0", NULL, NULL, NULL);
								context_arg *carg = context_arg_json_fill(cvalue, hi, docker_labels, "docker_labels", query, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
								/* Unix ENOENT and a TCP/TLS refused or timed-out connect share this flag.
								   An explicitly configured non-docker scrape stays on the error path. */
								if (carg)
									carg->docker_sock_probe = 1;
								if (!smart_aggregator(carg))
									carg_free(carg);

								url_free(hi);
							}
						}
#endif
						else if (!strcmp(system_key, "cpuavg"))
						{
							ac->system_cpuavg = enkey;
							ac->system_cpuavg_period = 5*60;
							json_t *cvalue = json_object_get(sys_value, "period");
							if (cvalue)
							{
								ac->system_cpuavg_period = (json_integer_value(cvalue)*60);
							}

							if (ac->system_avg_metrics)
								free(ac->system_avg_metrics);

							ac->system_avg_metrics = calloc(1, sizeof(double)*ac->system_cpuavg_period);
						}
						else if (!strcmp(system_key, "perf_functions"))
						{
							uint64_t freq = 99;
							uint64_t top = 20;
							double sys_percent = 0;
							json_t *jf;
							json_t *fns;
							size_t n = 0, i, kept = 0;
							const char **names = NULL;

							jf = json_object_get(sys_value, "freq");
							if (json_is_integer(jf) && json_integer_value(jf) > 0)
								freq = (uint64_t)json_integer_value(jf);
							else if (json_is_real(jf) && json_real_value(jf) > 0)
								freq = (uint64_t)json_real_value(jf);
							else if (json_is_string(jf) && json_string_value(jf))
								freq = strtoull(json_string_value(jf), NULL, 10);

							jf = json_object_get(sys_value, "top");
							if (json_is_integer(jf) && json_integer_value(jf) > 0)
								top = (uint64_t)json_integer_value(jf);
							else if (json_is_real(jf) && json_real_value(jf) > 0)
								top = (uint64_t)json_real_value(jf);
							else if (json_is_string(jf) && json_string_value(jf))
								top = strtoull(json_string_value(jf), NULL, 10);

							jf = json_object_get(sys_value, "sys_percent");
							if (json_is_integer(jf))
								sys_percent = (double)json_integer_value(jf);
							else if (json_is_real(jf))
								sys_percent = json_real_value(jf);
							else if (json_is_string(jf) && json_string_value(jf))
								sys_percent = strtod(json_string_value(jf), NULL);

							fns = json_object_get(sys_value, "functions");
							n = json_array_size(fns);
							if (n) {
								names = calloc(n, sizeof(*names));
								if (names) {
									for (i = 0; i < n; i++) {
										json_t *item = json_array_get(fns, i);
										const char *s = json_string_value(item);
										if (s)
											names[kept++] = s;
									}
								}
							}
							if (!enkey)
								perf_functions_config_set(0, freq, top, sys_percent, NULL, 0);
							else
								perf_functions_config_set(1, freq, top, sys_percent, names, names ? kept : 0);
							free(names);
						}
						else if (!strcmp(system_key, "packages"))
						{
							ac->system_packages = enkey;
							uint64_t packages_size = json_array_size(sys_value);

							// disable scrape if packages not selected
							if (enkey || (!enkey && !packages_size))
								ac->system_packages = enkey;

							// enable or disable selected packageses
							for (uint64_t i = 0; i < packages_size; i++)
							{
								json_t *packages_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(packages_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(packages_obj);
									uint64_t obj_len = json_string_length(packages_obj);
									if (enkey)
										match_push(ac->packages_match, obj_str, obj_len);
									else
										match_del(ac->packages_match, obj_str, obj_len);
								}
							}
						}
						else if (!strcmp(system_key, "services"))
						{
							ac->system_services = enkey;
							uint64_t services_size = json_array_size(sys_value);

							// disable scrape if services not selected
							if (enkey || (!enkey && !services_size))
								ac->system_services = enkey;

							// enable or disable selected serviceses
							for (uint64_t i = 0; i < services_size; i++)
							{
								json_t *services_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(services_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(services_obj);
									uint64_t obj_len = json_string_length(services_obj);
									if (enkey)
										match_push(ac->services_match, obj_str, obj_len);
									else
										match_del(ac->services_match, obj_str, obj_len);
								}
							}
						}
						else if (!strcmp(system_key, "services_process"))
						{
							ac->system_services_process = enkey;
							uint64_t service_process_size = json_array_size(sys_value);

							if (enkey || (!enkey && !service_process_size))
								ac->system_services_process = enkey;

							for (uint64_t i = 0; i < service_process_size; i++)
							{
								json_t *service_process_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(service_process_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(service_process_obj);
									uint64_t obj_len = json_string_length(service_process_obj);
									if (enkey)
										match_push(ac->services_process_match, obj_str, obj_len);
									else
										match_del(ac->services_process_match, obj_str, obj_len);
								}
							}
						}
						else if (!strcmp(system_key, "services_checking_users"))
						{
							uint64_t users_size = json_array_size(sys_value);
							if (enkey)
								service_user_clear(ac->system_services_checking_users);

							for (uint64_t i = 0; i < users_size; i++)
							{
								json_t *user_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(user_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(user_obj);
									if (enkey)
										service_user_push(ac->system_services_checking_users, obj_str);
									else
										service_user_del(ac->system_services_checking_users, obj_str);
								}
							}
						}
						else if (!strcmp(system_key, "process"))
						{
							uint64_t process_size = json_array_size(sys_value);

							// disable scrape if processes not selected
							if (enkey || (!enkey && !process_size))
								ac->system_process = enkey;

							// enable or disable selected processes
							for (uint64_t i = 0; i < process_size; i++)
							{
								json_t *process_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(process_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(process_obj);
									uint64_t obj_len = json_string_length(process_obj);
									if (enkey)
										match_push(ac->process_match, obj_str, obj_len);
									else
										match_del(ac->process_match, obj_str, obj_len);
								}
							}
						}
						else if (!strcmp(system_key, "pidfile"))
						{
							uint64_t pidfile_size = json_array_size(sys_value);

							// enable or disable selected processes
							for (uint64_t i = 0; i < pidfile_size; i++)
							{
								json_t *pidfile_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(pidfile_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(pidfile_obj);
									//uint64_t obj_len = json_string_length(pidfile_obj);
									if (enkey)
										pidfile_push(obj_str, 0);
									else
										pidfile_del(obj_str, 0);
								}
							}
						}
						else if (!strcmp(system_key, "cgroup"))
						{
							uint64_t pidfile_size = json_array_size(sys_value);

							// enable or disable selected processes
							for (uint64_t i = 0; i < pidfile_size; i++)
							{
								json_t *pidfile_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(pidfile_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(pidfile_obj);
									//uint64_t obj_len = json_string_length(pidfile_obj);
									if (enkey)
										pidfile_push(obj_str, 1);
									else
										pidfile_del(obj_str, 1);
								}
							}
						}
						else if (!strcmp(system_key, "userprocess"))
						{
							uint64_t userprocess_size = json_array_size(sys_value);

							// enable or disable selected processes
							for (uint64_t i = 0; i < userprocess_size; i++)
							{
								json_t *userprocess_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(userprocess_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(userprocess_obj);
									if (enkey)
										userprocess_push(ac->system_userprocess, obj_str);
									else
										userprocess_del(ac->system_userprocess, obj_str);
								}
							}
						}
						else if (!strcmp(system_key, "groupprocess"))
						{
							uint64_t groupprocess_size = json_array_size(sys_value);

							// enable or disable selected processes
							for (uint64_t i = 0; i < groupprocess_size; i++)
							{
								json_t *groupprocess_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(groupprocess_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(groupprocess_obj);
									if (enkey)
										userprocess_push(ac->system_groupprocess, obj_str);
									else
										userprocess_del(ac->system_groupprocess, obj_str);
								}
							}
						}
						else if (!strcmp(system_key, "sysctl"))
						{
							uint64_t sysctl_size = json_array_size(sys_value);

							// enable or disable selected processes
							for (uint64_t i = 0; i < sysctl_size; i++)
							{
								json_t *sysctl_obj = json_array_get(sys_value, i);
								int obj_type = json_typeof(sysctl_obj);
								if (obj_type == JSON_STRING)
								{
									char *obj_str = (char*)json_string_value(sysctl_obj);
									if (enkey)
										sysctl_push(ac->system_sysctl, obj_str);
									else
										sysctl_del(ac->system_sysctl, obj_str);
								}
							}
						}
						else if (!strcmp(system_key, "ttl"))
						{
							int64_t system_ttl = 0;
							if (json_typeof(sys_value) == JSON_STRING)
								system_ttl = get_sec_from_human_range(json_string_value(sys_value), json_string_length(sys_value));
							else if (json_typeof(sys_value) == JSON_REAL)
								system_ttl = (int64_t)json_real_value(sys_value);
							else
								system_ttl = json_integer_value(sys_value);
							/* Override inherited global ttl. Floor 600s (packages ~5m);
							 * ttl<=0 would make get_ttl() fall back to global — keep floor. */
							if (ac->system_carg) {
								if (system_ttl < 600)
									ac->system_carg->ttl = 600;
								else
									ac->system_carg->ttl = system_ttl;
								ac->system_ttl_set = 1;
							}
						}
						else if (!strcmp(system_key, "log_level"))
						{
							if (json_typeof(sys_value) == JSON_STRING) {
								int parsed;
								if (log_level_parse(json_string_value(sys_value), json_string_length(sys_value), &parsed))
									carg_set_log_level(ac->system_carg, parsed);
								else
									glog(L_ERROR, "system: unknown log_level '%s', keeping inherit\n",
										json_string_value(sys_value));
							} else
								carg_set_log_level(ac->system_carg, (int)json_integer_value(sys_value));
						}
						else if (!strcmp(system_key, "log_channel"))
						{
							if (json_typeof(sys_value) == JSON_STRING)
								ac->system_carg->log_ch = log_channel_get(json_string_value(sys_value));
						}
					}
					code = 202;
					snprintf(status, 100, "Accepted");
					snprintf(respbody, 1000, "{\"success\": \"accepted\"}\n");
					glog(L_DEBUG, "api_v1: %s\n", respbody);
				}
			}
			if (!strcmp(key, "aggregate"))
			{
				uint8_t enkey = 1;
				if (method == HTTP_METHOD_DELETE)
					enkey = 0;

				uint64_t aggregate_size = json_array_size(value);
				for (uint64_t i = 0; i < aggregate_size; i++)
				{
					json_t *aggregate = json_array_get(value, i);

					json_t *jhandler = json_object_get(aggregate, "handler");
					if (!jhandler)
						continue;

					char *handler = (char*)json_string_value(jhandler);
					if (!handler)
						continue;

					json_t *jurl = json_object_get(aggregate, "url");
					if (!jurl)
						continue;

					char *url = (char*)json_string_value(jurl);
					if (!url)
						continue;

					if (enforce_schemes && method != HTTP_METHOD_DELETE && !url_scheme_allowed(url))
					{
						glog(L_ERROR, "api_v1: reject aggregate url scheme for '%s' (not in url_scheme_allow)\n", url);
						snprintf(status, 100, "ERROR");
						snprintf(respbody, 1000, "url scheme not allowed");
						continue;
					}

					uint8_t follow_redirects = config_get_intstr_json(aggregate, "follow_redirects");

					host_aggregator_info *hi = parse_url(url, strlen(url));
					//char *query;
					//if ((hi->proto == APROTO_HTTP) || (hi->proto == APROTO_HTTPS))
					//	query = gen_http_query(0, hi->query, NULL, hi->host, "alligator", hi->auth, 0, NULL);
					//else
					//	query = hi->query;

					aggregate_context *actx = alligator_ht_search(ac->aggregate_ctx, actx_compare, handler, tommy_strhash_u32(0, handler));
					if (!actx)
						continue;
					alligator_ht *env = env_struct_parser(aggregate);

					if (actx->data_func) {
						if (actx->data)
							free(actx->data);
						actx->data = actx->data_func(hi, actx, aggregate);
					}

					for (uint64_t j = 0; j < actx->handlers; j++)
					{
						string *query = NULL;
						char *writemesg = NULL;
						uint64_t writelen = 0;
						if (actx->handler[j].mesg_func)
						{
							// check for NULL (non-write aggregates)
							query = actx->handler[j].mesg_func(hi, actx, env, NULL);
							if (query && query != (string*)-1)
							{
								writemesg = query->s;
								writelen = query->l;
								query->s = NULL;
								string_free(query);
							}
						}

						if (enkey)
						{
							/* mesg_func returns (string*)-1 when the aggregate must not be
							 * (re)created at all — e.g. kubernetes_operator with an active
							 * watch already streams pod events. Otherwise an empty carg
							 * would be registered and reconnect every period, sending no
							 * request. */
							if (query == (string*)-1)
								continue;

							/* ldap_mesg returns NULL when cleartext password bind is refused.
							 * Only block CREATE; DELETE must still remove the aggregator key. */
							if (!strcmp(handler, "ldap") && actx->handler[j].mesg_func && !writemesg)
							{
								snprintf(status, 100, "ERROR");
								snprintf(respbody, 1000, "ldap mesg refused (cleartext bind?)");
								continue;
							}

							context_arg *carg = context_arg_json_fill(aggregate, hi, actx->handler[j].name, actx->handler[j].key, writemesg, writelen, actx->data, actx->handler[j].validator, actx->handler[j].headers_pass, ac->loop, env, follow_redirects, NULL, 0);
							carg->no_exit_status = actx->handler[j].no_exit_status;
							carg->no_metric = actx->handler[j].no_metric;
							if (!strcmp(handler, "ldap"))
								ldap_carg_secure(carg, hi);
							if (hi->proto == APROTO_GRPC) {
								json_t *jsvc = json_object_get(aggregate, "service");
								const char *service = jsvc ? json_string_value(jsvc) : NULL;
								probe_grpc_arm_carg(carg, hi, service, env);
							}
							if (actx->handler[j].smart_aggregator_replace) {
								if (!actx->handler[j].smart_aggregator_replace(carg)) {
									carg_free(carg);
									snprintf(status, 100, "ERROR");
									snprintf(respbody, 1000, "Error (maybe already created?)");
								}
								else
								{
									snprintf(status, 100, "OK");
									snprintf(respbody, 1000, "Accepted");
								}
							}
							else {
								if (!smart_aggregator(carg))
								{
									carg_free(carg);
									snprintf(status, 100, "ERROR");
									snprintf(respbody, 1000, "Error (maybe already created?)");
								}
								else
								{
									snprintf(status, 100, "OK");
									snprintf(respbody, 1000, "Accepted");
								}
							}
						}
						else
						{
							smart_aggregator_del_key_gen(hi->transport_string, actx->handler[j].key, hi->host, hi->port, hi->query);
							snprintf(status, 100, "OK");
							snprintf(respbody, 1000, "Deleted OK");
						}
					}

					//free env
					if (env)
						env_free(env);

					//free hi
					url_free(hi);
				}
			}
			if (!strcmp(key, "puppeteer"))
			{
				if (enforce_schemes)
				{
					glog(L_ERROR, "api_v1: puppeteer ignored from remote/API source\n");
					continue;
				}
				if (method == HTTP_METHOD_DELETE)
					puppeteer_delete(value);
				else
					puppeteer_insert(value);
			}
			if (!strcmp(key, "chromecdp"))
			{
				if (enforce_schemes)
				{
					glog(L_ERROR, "api_v1: chromecdp ignored from remote/API source\n");
					continue;
				}
				if (method == HTTP_METHOD_DELETE)
					cdp_delete(value);
				else
					cdp_insert(value);
			}
		}

		json_decref(root);
	}

	if (ac->update_log_dest) {
		log_init();
		ac->update_log_dest = 0;
	}

	if (response)
	{
		size_t body_len = strlen(respbody) + 1;
		char headers[512];
		int n = snprintf(headers, sizeof(headers),
			"HTTP/1.1 %"u16" %s\r\n"
			"Server: alligator\r\n"
			"Content-Type: text/plain\r\n"
			"Connection: close\r\n"
			"Content-Length: %zu\r\n"
			"\r\n",
			code, status, body_len);
		if (n > 0 && (size_t)n < sizeof(headers))
			string_cat(response, headers, (size_t)n);
		string_cat(response, respbody, strlen(respbody));
		string_cat(response, "\n", 1);
	}
}

void http_api_v1(string *response, http_reply_data* http_data, const char *configbody)
{
	/* HTTP API requests enforce the scheme allowlist; local file/env do not. */
	http_api_v1_apply(response, http_data, configbody, http_data != NULL);
}

void http_api_v1_untrusted(const char *configbody)
{
	http_api_v1_apply(NULL, NULL, configbody, 1);
}
