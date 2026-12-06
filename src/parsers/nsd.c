#include <stdio.h>
#include "metric/namespace.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/validator.h"
#include "metric/metric_types.h"
#include "main.h"
#define NSD_NAME_SIZE 1024

void nsd_handler(char *metrics, size_t size, context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "nsd_queries_total", METRIC_TYPE_COUNTER, "NSD query counters by type.");

	uint64_t i = 0;
	char tmp[NSD_NAME_SIZE];
	char tmp2[NSD_NAME_SIZE];
	char tmp3[NSD_NAME_SIZE];
	uint64_t copysize;
	char *argindex;
	uint64_t val = 0;

	for (; i < size; i++)
	{
		copysize = strcspn(metrics+i, " =");
		size_t tmp_copy = copysize < (sizeof(tmp) - 1) ? copysize : (sizeof(tmp) - 1);
		strlcpy(tmp, metrics+i, tmp_copy + 1);
		i += copysize;
		i += strspn(metrics+i, "= ");

		if (!strncmp(tmp, "num.type", 8))
		{
			val = strtoull(metrics+i, NULL, 10);
			metric_add_labels("nsd_queries_total", &val, DATATYPE_UINT, carg, "type", tmp+9);
		}
		else
		{
			val = strtoull(metrics+i, NULL, 10);

			char *lastdot = argindex = tmp;
			char *pre_lastdot = argindex = tmp;
			while (*argindex)
			{
				if (*argindex == '.')
				{
					pre_lastdot = lastdot;
					lastdot = argindex + 1;
				}
				++argindex;
			}
			strlcpy(tmp2, "nsd_", sizeof(tmp2));
			{
				size_t base_len;

				if (lastdot > tmp)
					base_len = (size_t)(lastdot - tmp) - 1;
				else
					base_len = strlen(tmp);
				if (base_len >= sizeof(tmp2) - 4)
					base_len = sizeof(tmp2) - 5;
				memcpy(tmp2 + 4, tmp, base_len);
				tmp2[4 + base_len] = 0;
				metric_name_normalizer(tmp2, strlen(tmp2));
			}
			{
				size_t lbl_len = (lastdot > pre_lastdot) ? (size_t)(lastdot - pre_lastdot) - 1 : 0;

				if (lbl_len >= sizeof(tmp3))
					lbl_len = sizeof(tmp3) - 1;
				memcpy(tmp3, pre_lastdot, lbl_len);
				tmp3[lbl_len] = 0;
			}
			namespace_metric_family_set(NULL, carg, tmp2, METRIC_TYPE_GAUGE, "NSD exported metric value.");
			metric_add_labels(tmp2, &val, DATATYPE_UINT, carg, tmp3, lastdot);
		}

		i += strcspn(metrics+i, "\n");
	}
	carg->parser_status = 1;
}

int8_t nsd_validator(context_arg *carg, char *data, size_t size)
{
	if (size < 500)
		return 0;
	char *ret = strstr(data, "zone.slave");
	if (ret)
		return 1;
	else
		return 0;
}

string* nsd_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	return string_init_alloc("NSDCT1 stats_noreset\n", 0);
}

void nsd_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("nsd");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);

	actx->handler[0].name = nsd_handler;
	actx->handler[0].validator = nsd_validator;
	actx->handler[0].mesg_func = nsd_mesg;
	strlcpy(actx->handler[0].key,"nsd", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
