#include <stdio.h>
#include "metric/namespace.h"
#include "events/context_arg.h"
#include "common/logs.h"
#include "common/aggregator.h"
#include "common/http.h"
#include "metric/metric_types.h"
#include "main.h"
#include "kubernetes_common.h"
#include "kubernetes_watch.h"

static kubernetes_operator_opts *kubernetes_operator_global_opts;

kubernetes_operator_opts *kubernetes_operator_opts_current(void)
{
	return kubernetes_operator_global_opts;
}

void *kubernetes_operator_data_func(host_aggregator_info *hi, void *arg, void *data)
{
	aggregate_context *actx = arg;
	kubernetes_operator_opts *old = kubernetes_operator_global_opts;
	kubernetes_operator_opts *opts = kubernetes_operator_opts_from_json(data, hi);

	/*
	 * api_v1.c frees actx->data before calling data_func, so `old` is already
	 * released when it still aliases actx->data; freeing it here would be a
	 * double free and corrupt the heap (which then corrupts NODE_NAME and the
	 * API request path). The watch stream keeps its own copy of the options,
	 * so it does not depend on this block either.
	 */
	if (old && (!actx || actx->data != (void *)old))
		kubernetes_operator_opts_free(old);

	kubernetes_operator_global_opts = opts;
	if (opts && opts->watch)
		kubernetes_watch_start(hi, opts);
	return opts;
}

void kubernetes_operator_handler(char *metrics, size_t size, context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "kubernetes", METRIC_TYPE_GAUGE, "Kubernetes operator metrics.");

	json_error_t error;
	json_t *root = json_loads(metrics, 0, &error);
	if (!root)
	{
		carglog(carg, L_ERROR, "kubernetes_operator json error on line %d: %s\n", error.line, error.text);
		return;
	}

	/*
	 * carg->data is a borrowed pointer to actx->data, which the config layer
	 * releases with a plain free() on every re-apply; a response that arrives
	 * afterwards would read freed memory. The global pointer is always the
	 * current options block (replaced under the same single-threaded loop), so
	 * prefer it and fall back to carg->data only if it was never set.
	 */
	kubernetes_operator_opts *opts = kubernetes_operator_global_opts;
	if (!opts)
		opts = carg->data;

	kubernetes_reconcile_begin();

	json_t *items = json_object_get(root, "items");
	uint64_t items_size = json_array_size(items);
	for (uint64_t i = 0; i < items_size; i++)
	{
		json_t *item = json_array_get(items, i);
		kubernetes_reconcile_pod(item, carg, opts);
	}

	kubernetes_reconcile_end(carg);

	json_decref(root);
	carg->parser_status = 1;
}

string *kubernetes_operator_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	/*
	 * mesg_func receives the aggregate_context as `arg`; the parsed operator
	 * options live in actx->data. Casting arg directly to kubernetes_operator_opts
	 * reads unrelated struct bytes as node_local/node_name and produces a
	 * malformed fieldSelector (API server 400).
	 */
	aggregate_context *actx = arg;
	kubernetes_operator_opts *opts = actx ? (kubernetes_operator_opts *)actx->data : NULL;
	if (!opts)
		opts = kubernetes_operator_global_opts;
	if (opts && opts->watch && kubernetes_watch_active())
		return (string *)-1;
	return kubernetes_pods_list_mesg(hi, opts, env, proxy_settings);
}

void kubernetes_operator_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("kubernetes_operator");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler) * actx->handlers);
	actx->data_func = kubernetes_operator_data_func;

	actx->handler[0].name = kubernetes_operator_handler;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = kubernetes_operator_mesg;
	strlcpy(actx->handler[0].key, "kubernetes_operator", sizeof(actx->handler[0].key));

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
