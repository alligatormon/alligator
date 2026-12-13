#include <stdio.h>
#include <string.h>
#include "common/selector.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "main.h"
#define GEARMAND_NAME_SIZE 1000

static inline void gearmand_metric_set(context_arg *carg, const char *metric_name)
{
	namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "Gearmand exported metric value.");
}

void gearmand_handler(char *metrics, size_t size, context_arg *carg)
{
	char cdc[GEARMAND_NAME_SIZE];
	int64_t i;
	int64_t total = 0;
	int64_t running = 0;
	int64_t available_workers = 0;

	int64_t ctx_total = 0;
	int64_t ctx_running = 0;
	int64_t ctx_available_workers = 0;

	for (i = 0; i < (int64_t)size; )
	{
		size_t remain = size - (size_t)i;
		uint64_t cursor = 0;
		size_t to;
		size_t copy_len;

		if (remain == 0)
			break;

		to = 0;
		while (to < remain && metrics[i + to] != '\t' && metrics[i + to] != '\n')
			++to;

		copy_len = to;
		if (copy_len > remain)
			copy_len = remain;
		if (copy_len > GEARMAND_NAME_SIZE - 1)
			copy_len = GEARMAND_NAME_SIZE - 1;
		memcpy(cdc, metrics + i, copy_len);
		cdc[copy_len] = '\0';
		if (cdc[0] == '.' && (to == 1 || (to == 2 && cdc[1] == '\r')))
			break;

		ctx_total = int_get_next(metrics + i, remain, '\t', &cursor);
		gearmand_metric_set(carg, "gearmand_jobs");
		metric_add_labels("gearmand_jobs", &ctx_total, DATATYPE_INT, carg, "function", cdc);

		ctx_running = int_get_next(metrics + i, remain, '\t', &cursor);
		gearmand_metric_set(carg, "gearmand_running");
		metric_add_labels("gearmand_running", &ctx_running, DATATYPE_INT, carg, "function", cdc);

		ctx_available_workers = int_get_next(metrics + i, remain, '\t', &cursor);
		gearmand_metric_set(carg, "gearmand_available_workers");
		metric_add_labels("gearmand_available_workers", &ctx_available_workers, DATATYPE_INT, carg, "function", cdc);

		total += ctx_total;
		running += ctx_running;
		available_workers += ctx_available_workers;

		if (cursor == 0)
			i += (to > 0) ? (int64_t)(to + 1) : 1;
		else
			i += (int64_t)cursor;
	}

	gearmand_metric_set(carg, "gearmand_server_jobs");
	metric_add_auto("gearmand_server_jobs", &total, DATATYPE_INT, carg);
	gearmand_metric_set(carg, "gearmand_server_running");
	metric_add_auto("gearmand_server_running", &running, DATATYPE_INT, carg);
	gearmand_metric_set(carg, "gearmand_server_available_workers");
	metric_add_auto("gearmand_server_available_workers", &available_workers, DATATYPE_INT, carg);
	carg->parser_status = 1;
}

int8_t gearmand_validator(context_arg *carg, char *data, size_t size)
{
	size_t k;

	(void)carg;
	if (!data || size < 3)
		return 0;

	for (k = 0; k + 2 < size; ++k)
	{
		if (data[k] == '\n' && data[k + 1] == '.' && data[k + 2] == '\n')
			return 1;
	}

	return 0;
}

string* gearmand_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	return string_init_add_auto(strdup("status\r\n"));
}

void gearmand_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("gearmand");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);

	actx->handler[0].name = gearmand_handler;
	actx->handler[0].validator = gearmand_validator;
	actx->handler[0].mesg_func = gearmand_mesg;
	strlcpy(actx->handler[0].key,"gearmand", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}