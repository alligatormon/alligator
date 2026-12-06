#include <stdio.h>
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/logs.h"
#include "main.h"

/* RRQ/WRQ wire: opcode(2) + filename\0 + mode\0. Do not use strlen(mesg): opcode starts with NUL. */
static const char *tftp_rrq_filename(const char *mesg, size_t mesg_len)
{
	size_t i;

	if (!mesg || mesg_len < 3)
		return "";
	for (i = 2; i < mesg_len; i++) {
		if (mesg[i] == '\0')
			return mesg + 2;
	}
	return "";
}

void tftp_handler(char *metrics, size_t size, context_arg *carg)
{
	if (!metrics || size < 4)
		return;
	uint64_t val = 0;
	if ((metrics[0] == '\0') && (metrics[1] == '\3'))
	{
		val = 1;
		carglog(carg, L_DEBUG, "tftp: data packet file='%s' exists=%"u64"\n", metrics+4, val);
	}
	if ((metrics[0] == '\0') && ((metrics[1] == '\5')))
	{
		carglog(carg, L_DEBUG, "tftp: error packet message='%s'\n", metrics+4);
	}
	carglog(carg, L_TRACE, "tftp: block id=%d:%d exists=%"u64"\n", metrics[2], metrics[3], val);
	const char *fname = tftp_rrq_filename(carg ? carg->mesg : NULL, carg ? carg->mesg_len : 0);
	namespace_metric_family_set(NULL, carg, "tftp_file_exists", METRIC_TYPE_GAUGE, "TFTP file presence probe result.");
	metric_add_labels("tftp_file_exists", &val, DATATYPE_UINT, carg, "name", (char*)fname);
	carg->parser_status = 1;

	//char *mesg = malloc(sizeof(mesg));
	//mesg[0] = 0;
	//mesg[1] = 4;
	//mesg[2] = metrics[2];
	//mesg[3] = metrics[3];
	//try_again(carg, mesg, 4, tftp_handler, "tftp");
}

string* tftp_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	size_t query_len = hi && hi->query ? strlen(hi->query) : 0;
	/* RRQ wire size is 9+query_len; +1 because string_init_add writes a NUL at s[len]. */
	char *query = malloc(9 + query_len + 1);
	if (!query)
		return NULL;
	query[0] = 0;
	query[1] = 1;
	if (hi && hi->query)
		strlcpy(query + 2, hi->query, query_len + 1);
	else
		query[2] = 0;
	strlcpy(query + 3 + query_len, "octet", 6);
	return string_init_add(query, 9 + query_len, 9 + query_len);
}

void tftp_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("tftp");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);

	actx->handler[0].name = tftp_handler;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = tftp_mesg;
	strlcpy(actx->handler[0].key,"tftp", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
