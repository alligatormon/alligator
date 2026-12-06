#include <jansson.h>
#include <string.h>
#include <stdio.h>
#include <inttypes.h>
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "common/http.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/logs.h"
#include "main.h"
#define OPENTSDB_METRIC_SIZE 1000

static inline void opentsdb_metric_set(context_arg *carg, const char *metric_name)
{
	namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "OpenTSDB exported metric value.");
}

void opentsdb_handler(char *metrics, size_t size, context_arg *carg)
{
	json_t *root;
	json_error_t error;

	root = json_loads(metrics, 0, &error);

	if (!root)
	{
		carglog(carg, L_ERROR, "opentsdb json error on line %d: %s\n", error.line, error.text);
		return;
	}

	size_t i;
	size_t arr_sz = json_array_size(root);

	for (i = 0; i < arr_sz; i++)
	{
		json_t *arr_obj = json_array_get(root, i);
		if ( json_typeof(arr_obj) != JSON_OBJECT )
			return;

		json_t *jsonname = json_object_get(arr_obj, "metric");
		char *tname = (char*)json_string_value(jsonname);

		json_t *jsonvalue = json_object_get(arr_obj, "value");
		int64_t tvalue = atoll(json_string_value(jsonvalue));

		char metricname[OPENTSDB_METRIC_SIZE];
		strlcpy(metricname, "opentsdb_", 10);
		char *latency = strstr(tname, "latency_");
		if (latency)
		{
			size_t prefix_len = (size_t)(latency - tname);
			size_t n = prefix_len < sizeof(metricname) - 10 ? prefix_len : sizeof(metricname) - 10;

			memcpy(metricname + 9, tname, n);
			metricname[9 + n] = '\0';
			char *latencyname = latency+8;
			opentsdb_metric_set(carg, metricname);
			metric_add_labels(metricname, &tvalue, DATATYPE_INT, carg, "latency", latencyname);
		}
		else
		{
			strlcpy(metricname + 9, tname, sizeof(metricname) - 9);
			opentsdb_metric_set(carg, metricname);
			metric_add_auto(metricname, &tvalue, DATATYPE_INT, carg);
		}
	}
	json_decref(root);
	carg->parser_status = 1;
}

string* opentsdb_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	return string_init_add_auto(gen_http_query(0, hi->query, NULL, hi->host, "alligator", hi->auth, NULL, env, proxy_settings, NULL));
}

void opentsdb_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("opentsdb");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);

	actx->handler[0].name = opentsdb_handler;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = opentsdb_mesg;
	strlcpy(actx->handler[0].key,"opentsdb", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
