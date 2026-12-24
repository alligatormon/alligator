#include "amtail/type.h"
#include "common/logs.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/http.h"
#include "external/amtail/compile.h"
#include "external/amtail/parser.h"
#include "external/amtail/variables.h"
#include "external/amtail/vm.h"
#include "metric/labels.h"
#include "metric/namespace.h"
#include "main.h"
#include "common/rtime.h"
#include "common/validator.h"
#include <ctype.h>
#include <inttypes.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern aconf *ac;

/* Default full-export interval (seconds) when carg->amtail_full_export_ttl_interval_sec == 0. */
enum { AMTAIL_FULL_EXPORT_TTL_INTERVAL_DEFAULT_SEC = 10 };

/* Registry mutex protects ac->amtail, node reference counts, node removal flags
 * and the list of per-context bindings. Lock order: binding lock -> registry
 * lock -> node lock. The registry mutex is never held while taking a binding
 * lock, so teardown/GC cannot deadlock against active handlers. */
static pthread_mutex_t amtail_registry_mutex = PTHREAD_MUTEX_INITIALIZER;

struct amtail_context_binding {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	context_arg *carg;
	amtail_node *node;
	uint32_t refs;
	/* Number of handler calls that already obtained this binding. Protected by
	 * amtail_registry_mutex; cleanup waits for zero before returning. */
	uint32_t active;
	uint8_t dead;
	uint8_t listed;
	uint8_t detaching;
	struct amtail_context_binding *next;
	struct amtail_context_binding *prev;
};

static struct amtail_context_binding *amtail_bindings_head = NULL;
static struct amtail_context_binding *amtail_bindings_tail = NULL;

static void amtail_carg_touch_clear(context_arg *carg, int free_buffer);
static void amtail_carg_var_removed(void *userdata, amtail_variable *var, amtail_remove_reason reason);
static void amtail_reset_generation_locked(const char *program_name, context_arg *carg);
static void amtail_lifecycle_sync_locked(amtail_node *an, context_arg *carg);
static void amtail_var_delete_series(amtail_variable *var, alligator_ht *variables, context_arg *carg);

int amtail_node_compare(const void* arg, const void* obj)
{
	char *s1 = (char*)arg;
	char *s2 = ((amtail_node*)obj)->name;
	return strcmp(s1, s2);
}

static void amtail_node_get_any_foreach(void *funcarg, void *arg)
{
	amtail_node **dst = funcarg;
	if (!*dst)
		*dst = arg;
}

/* Locked helpers (registry mutex held). */
static amtail_node *amtail_node_get_locked(const char *name)
{
	if (!ac || !ac->amtail || !name)
		return NULL;
	return alligator_ht_search(ac->amtail, amtail_node_compare, (void *)name, tommy_strhash_u32(0, (char *)name));
}

static amtail_node *amtail_node_get_any_locked(void)
{
	if (!ac || !ac->amtail)
		return NULL;
	amtail_node *an = NULL;
	alligator_ht_foreach_arg(ac->amtail, amtail_node_get_any_foreach, &an);
	return an;
}

amtail_node *amtail_node_get(char *name)
{
	pthread_mutex_lock(&amtail_registry_mutex);
	amtail_node *an = amtail_node_get_locked(name);
	pthread_mutex_unlock(&amtail_registry_mutex);
	return an;
}

amtail_node *amtail_node_get_any(void)
{
	pthread_mutex_lock(&amtail_registry_mutex);
	amtail_node *an = amtail_node_get_any_locked();
	pthread_mutex_unlock(&amtail_registry_mutex);
	return an;
}

amtail_node *amtail_node_acquire(char *name)
{
	if (!name)
		return NULL;
	pthread_mutex_lock(&amtail_registry_mutex);
	amtail_node *an = amtail_node_get_locked(name);
	if (an && !an->removed)
		++an->refs;
	else
		an = NULL;
	pthread_mutex_unlock(&amtail_registry_mutex);
	return an;
}

amtail_node *amtail_node_acquire_any(void)
{
	pthread_mutex_lock(&amtail_registry_mutex);
	amtail_node *an = amtail_node_get_any_locked();
	if (an && !an->removed)
		++an->refs;
	else
		an = NULL;
	pthread_mutex_unlock(&amtail_registry_mutex);
	return an;
}

void amtail_node_release(amtail_node *an)
{
	if (!an)
		return;
	int do_free = 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	if (an->refs > 0) {
		--an->refs;
		if (an->refs == 0)
			do_free = 1;
	}
	pthread_mutex_unlock(&amtail_registry_mutex);
	if (do_free)
		amtail_node_free(an);
}

int amtail_node_install(amtail_node *an)
{
	if (!an || !an->name)
		return 0;
	if (!amtail_init() || !ac || !ac->amtail)
		return 0;

	if (!an->refs)
		an->refs = 1;
	an->removed = 0;

	amtail_node *old = NULL;
	pthread_mutex_lock(&amtail_registry_mutex);
	old = amtail_node_get_locked(an->name);
	if (old) {
		alligator_ht_remove_existing(ac->amtail, &old->node);
		old->removed = 1;
	}
	alligator_ht_insert(ac->amtail, &(an->node), an, tommy_strhash_u32(0, an->name));
	pthread_mutex_unlock(&amtail_registry_mutex);

	if (old)
		amtail_node_release(old);
	return 1;
}

int amtail_node_remove(char *name)
{
	if (!ac || !name)
		return 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	if (!ac->amtail) {
		pthread_mutex_unlock(&amtail_registry_mutex);
		glog(L_ERROR, "amtail '%s' not found\n", name);
		return 0;
	}
	amtail_node *an = amtail_node_get_locked(name);
	if (!an) {
		pthread_mutex_unlock(&amtail_registry_mutex);
		glog(L_ERROR, "amtail '%s' not found\n", name);
		return 0;
	}
	alligator_ht_remove_existing(ac->amtail, &an->node);
	an->removed = 1;
	pthread_mutex_unlock(&amtail_registry_mutex);

	amtail_node_release(an);
	return 1;
}

static amtail_node *amtail_node_load_for_carg(context_arg *carg)
{
	if (!carg || !carg->script)
		return NULL;

	char *name = carg->name;
	if (!name)
		name = carg->script;
	amtail_node *an = amtail_node_acquire(name);
	if (an)
		return an;

	json_t *tmp = json_object();
	json_array_object_insert(tmp, "name", json_string(name));
	json_array_object_insert(tmp, "script", json_string(carg->script));
	if (carg->key)
		json_array_object_insert(tmp, "key", json_string(carg->key));

	int rc = amtail_push(tmp);
	json_decref(tmp);
	if (!rc)
		return NULL;
	return amtail_node_acquire(name);
}

void amtail_node_free(amtail_node *an)
{
	if (!an)
		return;
	if (an->tail)
		string_free(an->tail);
	if (an->bytecode)
		amtail_code_free(an->bytecode);
	if (an->variables) {
		amtail_variables_free(an->variables);
		an->variables = NULL;
	}
	if (an->labels) {
		alligator_ht_done(an->labels);
		free(an->labels);
	}
	if (an->name)
		free(an->name);
	if (an->key)
		free(an->key);
	if (an->script)
		free(an->script);
	if (an->vm_thread)
	{
		amtail_thread_free(an->vm_thread);
		an->vm_thread = NULL;
	}
	uv_mutex_destroy(&an->lock);
	free(an);
}

struct amtail_collect_ctx {
	amtail_node **buf;
	size_t n;
	size_t cap;
};

static void amtail_collect_ptr(void *funcarg, void *arg)
{
	struct amtail_collect_ctx *ctx = funcarg;
	if (ctx->n >= ctx->cap) {
		size_t ncap = ctx->cap ? ctx->cap * 2 : 8;
		amtail_node **nb = realloc(ctx->buf, ncap * sizeof(*nb));
		if (!nb)
			return;
		ctx->buf = nb;
		ctx->cap = ncap;
	}
	ctx->buf[ctx->n++] = arg;
}

int amtail_init()
{
	static uint8_t vm_initialized = 0;
	if (!ac)
		return 0;

	pthread_mutex_lock(&amtail_registry_mutex);
	if (!ac->amtail)
	{
		ac->amtail = calloc(1, sizeof(alligator_ht));
		alligator_ht_init(ac->amtail);
	}

	if (!vm_initialized)
	{
		amtail_parser_init();
		amtail_vm_init();
		vm_initialized = 1;
	}
	pthread_mutex_unlock(&amtail_registry_mutex);

	return 1;
}

void amtail_free()
{
	if (!ac)
		return;

	struct amtail_collect_ctx ctx = { NULL, 0, 0 };
	pthread_mutex_lock(&amtail_registry_mutex);
	if (!ac->amtail) {
		pthread_mutex_unlock(&amtail_registry_mutex);
		return;
	}
	alligator_ht_foreach_arg(ac->amtail, amtail_collect_ptr, &ctx);
	for (size_t i = 0; i < ctx.n; ++i) {
		alligator_ht_remove_existing(ac->amtail, &(ctx.buf[i]->node));
		ctx.buf[i]->removed = 1;
	}
	alligator_ht_done(ac->amtail);
	free(ac->amtail);
	ac->amtail = NULL;
	pthread_mutex_unlock(&amtail_registry_mutex);

	for (size_t i = 0; i < ctx.n; ++i)
		amtail_node_release(ctx.buf[i]);
	free(ctx.buf);
}

/* ---- Per-context bindings ---- */

static void amtail_binding_unref(struct amtail_context_binding *b)
{
	if (!b)
		return;
	int do_free = 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	if (b->refs > 0) {
		--b->refs;
		if (b->refs == 0)
			do_free = 1;
	}
	pthread_mutex_unlock(&amtail_registry_mutex);
	if (do_free) {
		pthread_cond_destroy(&b->cond);
		pthread_mutex_destroy(&b->lock);
		free(b);
	}
}

static void amtail_binding_handler_done(struct amtail_context_binding *b)
{
	if (!b)
		return;
	int do_free = 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	if (b->active > 0)
		--b->active;
	if (b->refs > 0) {
		--b->refs;
		if (b->refs == 0)
			do_free = 1;
	}
	pthread_cond_broadcast(&b->cond);
	pthread_mutex_unlock(&amtail_registry_mutex);
	if (do_free) {
		pthread_cond_destroy(&b->cond);
		pthread_mutex_destroy(&b->lock);
		free(b);
	}
}

static struct amtail_context_binding *amtail_binding_get_or_create(context_arg *carg)
{
	struct amtail_context_binding *b = NULL;
	pthread_mutex_lock(&amtail_registry_mutex);
	b = carg->amtail_binding;
	if (!b) {
		b = calloc(1, sizeof(*b));
		if (b) {
			pthread_mutex_init(&b->lock, NULL);
			pthread_cond_init(&b->cond, NULL);
			b->carg = carg;
			b->refs = 1; /* owned by carg */
			b->listed = 1;
			b->prev = amtail_bindings_tail;
			if (amtail_bindings_tail)
				amtail_bindings_tail->next = b;
			else
				amtail_bindings_head = b;
			amtail_bindings_tail = b;
			carg->amtail_binding = b;
		}
	}
	if (b) {
		++b->refs; /* caller reference held for the duration of the handler */
		++b->active;
	}
	pthread_mutex_unlock(&amtail_registry_mutex);
	return b;
}

static amtail_node *amtail_resolve_node_for_carg(context_arg *carg)
{
	amtail_node *an = NULL;
	if (carg->name)
		an = amtail_node_acquire(carg->name);
	if (!an)
		an = amtail_node_load_for_carg(carg);
	if (!an)
		an = amtail_node_acquire_any();
	return an;
}

void amtail_carg_cleanup(context_arg *carg)
{
	if (!carg)
		return;

	struct amtail_context_binding *b = NULL;
	int already_detaching = 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	b = carg->amtail_binding;
	if (b) {
		if (b->detaching)
			already_detaching = 1;
		else {
			b->detaching = 1;
			++b->refs; /* temporary reference for teardown */
		}
	}
	pthread_mutex_unlock(&amtail_registry_mutex);

	if (already_detaching)
		return;
	if (!b) {
		amtail_reset_generation_locked(carg->name, carg);
		return;
	}

	/* Mark dead and reset the generation while carg is still valid. An
	 * active handler either already holds b->lock (and is waited for here)
	 * or will observe b->dead after locking it. */
	pthread_mutex_lock(&b->lock);
	if (!b->dead) {
		b->dead = 1;
		const char *program = (b->node && b->node->name) ? b->node->name : carg->name;
		amtail_reset_generation_locked(program, carg);
		if (b->node) {
			amtail_node_release(b->node);
			b->node = NULL;
		}
		b->carg = NULL;
	}
	pthread_mutex_unlock(&b->lock);

	pthread_mutex_lock(&amtail_registry_mutex);
	if (b->listed) {
		if (b->prev)
			b->prev->next = b->next;
		else
			amtail_bindings_head = b->next;
		if (b->next)
			b->next->prev = b->prev;
		else
			amtail_bindings_tail = b->prev;
		b->prev = NULL;
		b->next = NULL;
		b->listed = 0;
	}
	/* Keep carg->amtail_binding pointing at the dead binding until in-flight
	 * handlers drain, so late handlers observe dead instead of creating a
	 * second binding concurrently with teardown. */
	while (b->active > 0)
		pthread_cond_wait(&b->cond, &amtail_registry_mutex);
	if (carg->amtail_binding == b)
		carg->amtail_binding = NULL;
	pthread_mutex_unlock(&amtail_registry_mutex);

	amtail_binding_unref(b); /* temporary */
	amtail_binding_unref(b); /* carg ownership */
}

string* amtail_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
    if ((hi->proto == APROTO_HTTP) || (hi->proto == APROTO_HTTPS))
        return string_init_add_auto(gen_http_query(0, hi->query, "", hi->host, "alligator", hi->auth, NULL, env, proxy_settings, NULL));
    else if (hi->query)
        return string_init_alloc(hi->query, 0);
    else
        return NULL;
}

typedef struct amtail_metric_ctx {
	context_arg *carg;
	alligator_ht *variables;
	uint8_t force_emit;
	int64_t now_ns;
} amtail_metric_ctx;

static alligator_ht *amtail_labels_dup_or_new(alligator_ht *labels)
{
	if (labels)
		return labels_dup(labels);
	return alligator_ht_init(NULL);
}

static void amtail_histogram_emit(amtail_variable *var, alligator_ht *base_labels, context_arg *carg)
{
	if (!var || !var->export_name || !var->export_name->s || !carg || !var->bucket_hits)
		return;

	char metric_name[512];
	char le_buf[128];

	for (uint8_t i = 0; i < var->bucket_count; ++i)
	{
		if (!var->bucket || !var->bucket[i] || !var->bucket[i]->s)
			continue;

		const char *le_value = var->bucket[i]->s;
		char *end = NULL;
		double bound = strtod(le_value, &end);
		if (end && *end == '\0' && fabs(bound) >= 1000000.0)
		{
			snprintf(le_buf, sizeof(le_buf), "%.6e", bound);
			le_value = le_buf;
		}

		alligator_ht *bucket_labels = amtail_labels_dup_or_new(base_labels);
		labels_hash_insert_nocache(bucket_labels, "le", (char*)le_value);

		snprintf(metric_name, sizeof(metric_name), "%s_bucket", var->export_name->s);
		uint64_t bucket_value = var->bucket_hits[i];
		metric_add(metric_name, bucket_labels, &bucket_value, DATATYPE_UINT, carg);
	}

	alligator_ht *inf_labels = amtail_labels_dup_or_new(base_labels);
	labels_hash_insert_nocache(inf_labels, "le", "+Inf");
	snprintf(metric_name, sizeof(metric_name), "%s_bucket", var->export_name->s);
	uint64_t inf_value = var->bucket_hits[var->bucket_count];
	metric_add(metric_name, inf_labels, &inf_value, DATATYPE_UINT, carg);

	snprintf(metric_name, sizeof(metric_name), "%s_sum", var->export_name->s);
	metric_add(metric_name, base_labels ? labels_dup(base_labels) : NULL, &var->histogram_sum, DATATYPE_DOUBLE, carg);

	snprintf(metric_name, sizeof(metric_name), "%s_count", var->export_name->s);
	metric_add(metric_name, base_labels ? labels_dup(base_labels) : NULL, &var->histogram_count, DATATYPE_UINT, carg);
}

static char *amtail_value_from_variable(amtail_variable *value_var)
{
	if (!value_var)
		return NULL;

	if (value_var->type == ALLIGATOR_VARTYPE_TEXT && value_var->s && value_var->s->s)
		return strdup(value_var->s->s);
	if (value_var->type == ALLIGATOR_VARTYPE_CONST)
	{
		if (value_var->facttype == ALLIGATOR_FACTTYPE_TEXT && value_var->s && value_var->s->s)
			return strdup(value_var->s->s);
		if (value_var->facttype == ALLIGATOR_FACTTYPE_INT)
		{
			char tmp[64];
			snprintf(tmp, sizeof(tmp), "%"PRId64, value_var->i);
			return strdup(tmp);
		}
		if (value_var->facttype == ALLIGATOR_FACTTYPE_DOUBLE)
		{
			char tmp[64];
			snprintf(tmp, sizeof(tmp), "%.17g", value_var->d);
			return strdup(tmp);
		}
	}
	if (value_var->type == ALLIGATOR_VARTYPE_COUNTER)
	{
		char tmp[64];
		snprintf(tmp, sizeof(tmp), "%"PRId64, value_var->i);
		return strdup(tmp);
	}
	if (value_var->type == ALLIGATOR_VARTYPE_GAUGE)
	{
		char tmp[64];
		snprintf(tmp, sizeof(tmp), "%.17g", value_var->d);
		return strdup(tmp);
	}

	return NULL;
}

static char *amtail_lookup_label_variable(const char *name, alligator_ht *variables)
{
	if (!name || !*name || !variables)
		return NULL;

	size_t name_len = strlen(name);
	amtail_lookup_key lk = { name, name_len };
	amtail_variable *resolved = alligator_ht_search(variables, amtail_variable_compare, &lk, amtail_hash((char*)name, name_len));
	if (!resolved && name[0] == '$' && name[1])
	{
		const char *trimmed = name + 1;
		size_t trimmed_len = strlen(trimmed);
		amtail_lookup_key lk2 = { trimmed, trimmed_len };
		resolved = alligator_ht_search(variables, amtail_variable_compare, &lk2, amtail_hash((char*)trimmed, trimmed_len));
	}

	return amtail_value_from_variable(resolved);
}

static char *amtail_resolve_label_value(const char *raw, size_t raw_len, alligator_ht *variables)
{
	if (!raw || !raw_len)
		return NULL;

	string *tmp = string_init_alloc((char*)raw, raw_len);
	if (!tmp || !tmp->s)
		return NULL;

	char *start = tmp->s;
	while (*start && isspace((unsigned char)*start))
		++start;

	char *end = tmp->s + strlen(tmp->s);
	while (end > start && isspace((unsigned char)*(end - 1)))
		--end;
	*end = '\0';

	size_t len = strlen(start);
	if (len >= 2 && ((start[0] == '"' && start[len - 1] == '"') || (start[0] == '\'' && start[len - 1] == '\'')))
	{
		start[len - 1] = '\0';
		++start;
	}

	char *resolved = NULL;
	if (*start == '$' && variables)
		resolved = amtail_lookup_label_variable(start, variables);
	if (!resolved)
		resolved = strdup(start);

	string_free(tmp);
	return resolved;
}

static alligator_ht *amtail_variable_make_labels(amtail_variable *var, alligator_ht *variables)
{
	if (!var || !var->by || !var->by_count || !var->by_positions || !var->key || !var->key->s)
		return NULL;

	alligator_ht *labels = NULL;
	size_t key_len = var->key->l;
	for (uint8_t i = 0; i < var->by_count; ++i)
	{
		if (!var->by[i] || !var->by[i]->s)
			continue;

		size_t start = var->by_positions[i];
		size_t next = var->by_positions[i + 1];
		if (start >= key_len || next <= start + 2)
			continue;
		if (next > key_len + 1)
			next = key_len + 1;

		/* next - start - 2 may be 0 for empty captures (e.g. cache_status="").
		 * Still emit the label; skipping would hide empty values and break series. */
		size_t value_len = next - start - 2;

		if (!labels)
			labels = alligator_ht_init(NULL);

		char *value = value_len
			? amtail_resolve_label_value(var->key->s + start, value_len, variables)
			: strdup("");
		if (!value)
			continue;
		metric_label_value_validator_normalizer(value, strlen(value));
		labels_hash_insert_nocache(labels, var->by[i]->s, value);
		free(value);
	}

	return labels;
}

static void amtail_variable_metric_emit_one(amtail_metric_ctx *ctx, amtail_variable *var)
{
	context_arg *carg = ctx->carg;

	if (!ctx || !carg || !var || !var->export_name || !var->export_name->s || var->is_template || var->hidden)
		return;
	if (ctx->now_ns && amtail_variable_is_expired(var, ctx->now_ns))
		return;

	int8_t dtype = DATATYPE_NONE;
	void *metric_value = NULL;
	uint8_t skip_emit = 0;

	int64_t i_value = 0;
	double d_value = 0;

	if (var->type == ALLIGATOR_VARTYPE_COUNTER)
	{
		i_value = var->i;
		dtype = DATATYPE_INT;
		metric_value = &i_value;
		if (!ctx->force_emit && var->emit_initialized && var->last_emit_i == i_value)
			skip_emit = 1;
	}
	else if (var->type == ALLIGATOR_VARTYPE_GAUGE || var->type == ALLIGATOR_VARTYPE_HISTOGRAM)
	{
		d_value = var->d;
		dtype = DATATYPE_DOUBLE;
		metric_value = &d_value;
		if (var->type == ALLIGATOR_VARTYPE_GAUGE &&
		    !ctx->force_emit && var->emit_initialized && var->last_emit_d == d_value)
			skip_emit = 1;
	}

	if (var->type == ALLIGATOR_VARTYPE_HISTOGRAM)
	{
		if (var->histogram_count == 0)
			return;

		if (!ctx->force_emit && var->emit_initialized &&
		    var->last_emit_hist_count == var->histogram_count &&
		    var->last_emit_hist_sum == var->histogram_sum)
			return;

		alligator_ht *labels = amtail_variable_make_labels(var, ctx->variables);
		amtail_histogram_emit(var, labels, ctx->carg);
		if (labels)
			labels_hash_free(labels);
		var->emit_initialized = 1;
		var->last_emit_hist_count = var->histogram_count;
		var->last_emit_hist_sum = var->histogram_sum;
	}
	else if (metric_value && dtype != DATATYPE_NONE) {
		if (skip_emit)
			return;
		alligator_ht *labels = amtail_variable_make_labels(var, ctx->variables);
		if (dtype == DATATYPE_INT)
			carglog(carg, L_DEBUG, "mtail metric_add int: %s, %"PRId64", %d, %p\n", var->export_name->s, *((int64_t*)metric_value), dtype, carg);
		else if (dtype == DATATYPE_UINT)
			carglog(carg, L_DEBUG, "mtail metric_add uint: %s, %"PRIu64", %d, %p\n", var->export_name->s, *((uint64_t*)metric_value), dtype, carg);
		else if (dtype == DATATYPE_DOUBLE)
			carglog(carg, L_DEBUG, "mtail metric_add double: %s, %.17g, %d, %p\n", var->export_name->s, *((double*)metric_value), dtype, carg);
		metric_add(var->export_name->s, labels, metric_value, dtype, ctx->carg);
		var->emit_initialized = 1;
		if (dtype == DATATYPE_INT)
			var->last_emit_i = i_value;
		else if (dtype == DATATYPE_DOUBLE)
			var->last_emit_d = d_value;
	}
}

static amtail_variable *amtail_find_variable_nolock(alligator_ht *variables, const char *key, size_t key_len)
{
	if (!variables || !key)
		return NULL;
	amtail_lookup_key lk = { key, key_len };
	return alligator_ht_search_nolock(variables, amtail_variable_compare, &lk,
		amtail_hash((char *)key, key_len));
}

static void amtail_variables_export_touched(context_arg *carg, int64_t now_ns)
{
	if (!carg)
		return;
	if (carg->amtail_variables) {
		amtail_metric_ctx ctx = {
			.carg = carg,
			.variables = carg->amtail_variables,
			.force_emit = 0,
			.now_ns = now_ns,
		};
		for (size_t i = 0; i < carg->amtail_touch_n; ++i) {
			amtail_touch_entry *entry = &carg->amtail_touch_buf[i];
			if (!entry->key)
				continue;
			amtail_variable *var = amtail_find_variable_nolock(carg->amtail_variables, entry->key, entry->key_len);
			if (!var || var->is_template || var->hidden)
				continue;
			amtail_variable_metric_emit_one(&ctx, var);
		}
	}
	amtail_carg_touch_clear(carg, 0);
}

static void amtail_variable_metric_add_foreach(void *funcarg, void *arg)
{
	amtail_metric_ctx *ctx = funcarg;
	amtail_variable *var = arg;
	amtail_variable_metric_emit_one(ctx, var);
}

static void amtail_variables_export_all(context_arg *carg, int64_t now_ns)
{
	if (!carg || !carg->amtail_variables)
		return;
	amtail_metric_ctx ctx = {
		.carg = carg,
		.variables = carg->amtail_variables,
		.force_emit = 1,
		.now_ns = now_ns,
	};
	alligator_ht_foreach_arg(carg->amtail_variables, amtail_variable_metric_add_foreach, &ctx);
}

static void amtail_carg_touch_clear(context_arg *carg, int free_buffer)
{
	if (!carg)
		return;
	if (carg->amtail_touch_buf) {
		for (size_t i = 0; i < carg->amtail_touch_n; ++i) {
			free(carg->amtail_touch_buf[i].key);
			carg->amtail_touch_buf[i].key = NULL;
			carg->amtail_touch_buf[i].key_len = 0;
		}
		if (free_buffer) {
			free(carg->amtail_touch_buf);
			carg->amtail_touch_buf = NULL;
			carg->amtail_touch_cap = 0;
		}
	}
	carg->amtail_touch_n = 0;
}

static void amtail_carg_touch_scrub(context_arg *carg, const char *key, size_t key_len)
{
	if (!carg || !key || !carg->amtail_touch_buf)
		return;
	for (size_t i = 0; i < carg->amtail_touch_n; ) {
		amtail_touch_entry *entry = &carg->amtail_touch_buf[i];
		if (entry->key && entry->key_len == key_len && !memcmp(entry->key, key, key_len)) {
			free(entry->key);
			--carg->amtail_touch_n;
			if (i != carg->amtail_touch_n)
				carg->amtail_touch_buf[i] = carg->amtail_touch_buf[carg->amtail_touch_n];
			carg->amtail_touch_buf[carg->amtail_touch_n].key = NULL;
			carg->amtail_touch_buf[carg->amtail_touch_n].key_len = 0;
		} else {
			++i;
		}
	}
}

static void amtail_carg_touch_begin(context_arg *carg)
{
	if (!carg)
		return;
	amtail_carg_touch_clear(carg, 0);
	++carg->amtail_touch_seq;
	if (carg->amtail_touch_seq == 0)
		carg->amtail_touch_seq = 1;
}

static void amtail_carg_var_touched(void *userdata, amtail_variable *v)
{
	context_arg *carg = userdata;
	if (!carg || !v || !v->key || !v->key->s)
		return;
	if (v->touch_seq == carg->amtail_touch_seq)
		return;
	if (carg->amtail_touch_n >= carg->amtail_touch_cap) {
		size_t ncap = carg->amtail_touch_cap ? carg->amtail_touch_cap * 2 : 64;
		amtail_touch_entry *nb = realloc(carg->amtail_touch_buf, ncap * sizeof(*nb));
		if (!nb)
			return;
		carg->amtail_touch_buf = nb;
		carg->amtail_touch_cap = ncap;
	}
	char *copy = malloc(v->key->l + 1);
	if (!copy)
		return;
	memcpy(copy, v->key->s, v->key->l);
	copy[v->key->l] = '\0';
	carg->amtail_touch_buf[carg->amtail_touch_n].key = copy;
	carg->amtail_touch_buf[carg->amtail_touch_n].key_len = v->key->l;
	++carg->amtail_touch_n;
	v->touch_seq = carg->amtail_touch_seq;
}

static void amtail_histogram_delete(amtail_variable *var, alligator_ht *base_labels, context_arg *carg)
{
	if (!var || !var->export_name || !var->export_name->s || !carg)
		return;

	char metric_name[512];
	char le_buf[128];

	for (uint8_t i = 0; i < var->bucket_count; ++i) {
		if (!var->bucket || !var->bucket[i] || !var->bucket[i]->s)
			continue;
		const char *le_value = var->bucket[i]->s;
		char *end = NULL;
		double bound = strtod(le_value, &end);
		if (end && *end == '\0' && fabs(bound) >= 1000000.0) {
			snprintf(le_buf, sizeof(le_buf), "%.6e", bound);
			le_value = le_buf;
		}
		alligator_ht *bucket_labels = amtail_labels_dup_or_new(base_labels);
		labels_hash_insert_nocache(bucket_labels, "le", (char*)le_value);
		snprintf(metric_name, sizeof(metric_name), "%s_bucket", var->export_name->s);
		metric_delete_ctx(metric_name, bucket_labels, carg);
	}

	alligator_ht *inf_labels = amtail_labels_dup_or_new(base_labels);
	labels_hash_insert_nocache(inf_labels, "le", "+Inf");
	snprintf(metric_name, sizeof(metric_name), "%s_bucket", var->export_name->s);
	metric_delete_ctx(metric_name, inf_labels, carg);

	snprintf(metric_name, sizeof(metric_name), "%s_sum", var->export_name->s);
	metric_delete_ctx(metric_name, base_labels ? labels_dup(base_labels) : NULL, carg);

	snprintf(metric_name, sizeof(metric_name), "%s_count", var->export_name->s);
	metric_delete_ctx(metric_name, base_labels ? labels_dup(base_labels) : NULL, carg);
}

static void amtail_var_delete_series(amtail_variable *var, alligator_ht *variables, context_arg *carg)
{
	if (!var || !carg || !var->export_name || !var->export_name->s || var->is_template || var->hidden)
		return;
	if (var->type != ALLIGATOR_VARTYPE_COUNTER &&
	    var->type != ALLIGATOR_VARTYPE_GAUGE &&
	    var->type != ALLIGATOR_VARTYPE_HISTOGRAM)
		return;

	alligator_ht *labels = amtail_variable_make_labels(var, variables);
	if (var->type == ALLIGATOR_VARTYPE_HISTOGRAM) {
		amtail_histogram_delete(var, labels, carg);
		if (labels)
			labels_hash_free(labels);
	} else {
		metric_delete_ctx(var->export_name->s, labels, carg);
	}
}

static void amtail_carg_var_removed(void *userdata, amtail_variable *var, amtail_remove_reason reason)
{
	(void)reason;
	context_arg *carg = userdata;
	if (!carg || !var)
		return;
	if (var->key && var->key->s)
		amtail_carg_touch_scrub(carg, var->key->s, var->key->l);
	amtail_var_delete_series(var, carg->amtail_variables, carg);
}

static const char *amtail_context_label(context_arg *carg)
{
	if (!carg)
		return "";
	if (carg->key && carg->key[0])
		return carg->key;
	if (carg->name && carg->name[0])
		return carg->name;
	return "";
}

static void amtail_lifecycle_metric_add(const char *program, const char *context, const char *variable,
	const char *metric_name, uint64_t value, context_arg *carg)
{
	alligator_ht *labels = alligator_ht_init(NULL);
	if (!labels)
		return;
	labels_hash_insert_nocache(labels, "program", (char *)(program ? program : ""));
	labels_hash_insert_nocache(labels, "context", (char *)(context ? context : ""));
	labels_hash_insert_nocache(labels, "variable", (char *)(variable ? variable : ""));
	metric_add((char *)metric_name, labels, &value, DATATYPE_UINT, carg);
}

static void amtail_lifecycle_metric_delete(const char *program, const char *context, const char *variable,
	const char *metric_name, context_arg *carg)
{
	alligator_ht *labels = alligator_ht_init(NULL);
	if (!labels)
		return;
	labels_hash_insert_nocache(labels, "program", (char *)(program ? program : ""));
	labels_hash_insert_nocache(labels, "context", (char *)(context ? context : ""));
	labels_hash_insert_nocache(labels, "variable", (char *)(variable ? variable : ""));
	metric_delete_ctx((char *)metric_name, labels, carg);
}

static void amtail_lifecycle_template_delete(const char *program, context_arg *carg, const char *variable)
{
	const char *context = amtail_context_label(carg);
	amtail_lifecycle_metric_delete(program, context, variable, "alligator_mtail_variables_entries", carg);
	amtail_lifecycle_metric_delete(program, context, variable, "alligator_mtail_variables_deleted_total", carg);
	amtail_lifecycle_metric_delete(program, context, variable, "alligator_mtail_variables_expired_total", carg);
	amtail_lifecycle_metric_delete(program, context, variable, "alligator_mtail_variables_evicted_total", carg);
}

typedef struct amtail_lifecycle_sync_ctx {
	const char *program;
	const char *context;
	context_arg *carg;
} amtail_lifecycle_sync_ctx;

static void amtail_lifecycle_sync_foreach(void *funcarg, void *arg)
{
	amtail_lifecycle_sync_ctx *ctx = funcarg;
	amtail_variable *var = arg;
	if (!ctx || !var || !var->is_template || !var->export_name || !var->export_name->s)
		return;
	amtail_template_state *state = var->template_state;
	uint64_t entries = state ? state->entries : 0;
	uint64_t deleted = state ? state->del_count : 0;
	uint64_t expired = state ? state->expired_count : 0;
	uint64_t evicted = state ? state->evicted_count : 0;
	const char *variable = var->export_name->s;
	amtail_lifecycle_metric_add(ctx->program, ctx->context, variable,
		"alligator_mtail_variables_entries", entries, ctx->carg);
	amtail_lifecycle_metric_add(ctx->program, ctx->context, variable,
		"alligator_mtail_variables_deleted_total", deleted, ctx->carg);
	amtail_lifecycle_metric_add(ctx->program, ctx->context, variable,
		"alligator_mtail_variables_expired_total", expired, ctx->carg);
	amtail_lifecycle_metric_add(ctx->program, ctx->context, variable,
		"alligator_mtail_variables_evicted_total", evicted, ctx->carg);
}

static void amtail_lifecycle_sync_locked(amtail_node *an, context_arg *carg)
{
	if (!an || !carg || !carg->amtail_variables)
		return;
	amtail_lifecycle_sync_ctx ctx = {
		.program = an->name ? an->name : "",
		.context = amtail_context_label(carg),
		.carg = carg,
	};
	alligator_ht_foreach_arg(carg->amtail_variables, amtail_lifecycle_sync_foreach, &ctx);
}

typedef struct amtail_reset_ctx {
	const char *program;
	context_arg *carg;
} amtail_reset_ctx;

static void amtail_reset_foreach(void *funcarg, void *arg)
{
	amtail_reset_ctx *ctx = funcarg;
	amtail_variable *var = arg;
	if (!ctx || !var)
		return;
	if (var->is_template) {
		if (var->export_name && var->export_name->s)
			amtail_lifecycle_template_delete(ctx->program, ctx->carg, var->export_name->s);
		return;
	}
	amtail_var_delete_series(var, ctx->carg->amtail_variables, ctx->carg);
}

static void amtail_reset_generation_locked(const char *program_name, context_arg *carg)
{
	if (!carg)
		return;

	if (carg->amtail_variables) {
		amtail_reset_ctx ctx = {
			.program = program_name ? program_name : "",
			.carg = carg,
		};
		alligator_ht_foreach_arg(carg->amtail_variables, amtail_reset_foreach, &ctx);
		amtail_variables_free(carg->amtail_variables);
		carg->amtail_variables = NULL;
	}
	amtail_carg_touch_clear(carg, 1);
	carg->amtail_touch_seq = 0;
	carg->amtail_last_ttl_refresh_sec = 0;
	carg->amtail_variables_prepared = 0;
}

void amtail_gc_all(void)
{
	if (!ac)
		return;

	struct amtail_context_binding **items = NULL;
	size_t n = 0, cap = 0;
	pthread_mutex_lock(&amtail_registry_mutex);
	for (struct amtail_context_binding *b = amtail_bindings_head; b; b = b->next) {
		if (n >= cap) {
			size_t ncap = cap ? cap * 2 : 8;
			struct amtail_context_binding **nb = realloc(items, ncap * sizeof(*nb));
			if (!nb)
				break;
			items = nb;
			cap = ncap;
		}
		++b->refs;
		items[n++] = b;
	}
	pthread_mutex_unlock(&amtail_registry_mutex);

	for (size_t i = 0; i < n; ++i) {
		struct amtail_context_binding *b = items[i];
		pthread_mutex_lock(&b->lock);
		if (!b->dead && b->node && b->carg) {
			context_arg *carg = b->carg;
			amtail_node *an = b->node;
			uv_mutex_lock(&an->lock);
			if (!an->vm_thread)
				an->vm_thread = amtail_thread_init();
			int64_t now_ns = amtail_thread_now_ns(an->vm_thread);
			amtail_touch_callbacks cb = {
				.userdata = carg,
				.on_var_removed = amtail_carg_var_removed,
			};
			if (carg->amtail_variables)
				amtail_variables_gc(carg->amtail_variables, now_ns, &cb);
			amtail_lifecycle_sync_locked(an, carg);
			uv_mutex_unlock(&an->lock);
		}
		pthread_mutex_unlock(&b->lock);
		amtail_binding_unref(b);
	}
	free(items);
}

static void amtail_carg_emit_log(void *userdata, const char *data, size_t len)
{
	carg_emit_log((context_arg *)userdata, data, len);
}

typedef struct amtail_ml_ud {
	amtail_node *an;
	context_arg *carg;
	amtail_touch_callbacks *touch_cb;
	const char *log_filename;
	string *line;
	int rc;
} amtail_ml_ud;

static void amtail_record_cb(void *vud, const char *record, size_t len)
{
	amtail_ml_ud *ud = vud;
	if (!len)
		return;
	string_null(ud->line);
	string_cat(ud->line, (char *)record, len);
	carglog(ud->carg, L_DEBUG, "amtail process string with size %zu: '%s'\n",
		len, ud->line->s);
	if (!amtail_run_file(ud->an->bytecode, ud->carg->amtail_variables, ud->line,
			     ud->log_filename, ud->an->amtail_ll, ud->touch_cb,
			     ud->an->vm_thread, &ud->carg->amtail_variables_prepared))
		ud->rc = 0;
}

void amtail_handler(char *metrics, size_t size, context_arg *carg)
{
	if (!metrics || !size || !carg)
	{
		if (carg)
			carg->parser_status = 0;
		return;
	}

	struct amtail_context_binding *binding = amtail_binding_get_or_create(carg);
	if (!binding)
	{
		carg->parser_status = 0;
		return;
	}

	pthread_mutex_lock(&binding->lock);
	if (binding->dead)
	{
		carg->parser_status = 0;
		pthread_mutex_unlock(&binding->lock);
		amtail_binding_handler_done(binding);
		return;
	}

	amtail_node *desired = amtail_resolve_node_for_carg(carg);
	if (desired != binding->node)
	{
		const char *old_program = binding->node && binding->node->name ? binding->node->name : carg->name;
		if (binding->node || carg->amtail_variables || carg->amtail_touch_buf || carg->amtail_variables_prepared)
			amtail_reset_generation_locked(old_program, carg);
		amtail_node *old_node = binding->node;
		binding->node = desired;
		if (old_node)
			amtail_node_release(old_node);
	}
	else if (desired)
	{
		amtail_node_release(desired);
	}

	amtail_node *an = binding->node;
	if (!an || !an->bytecode)
	{
		carglog(carg, L_ERROR, "amtail: no compiled script loaded (set name=... on aggregate, or mtail=... on entrypoint, and push script first)\n");
		carg->parser_status = 0;
		pthread_mutex_unlock(&binding->lock);
		amtail_binding_handler_done(binding);
		return;
	}

	uv_mutex_lock(&an->lock);
	if (!an->vm_thread)
		an->vm_thread = amtail_thread_init();
	amtail_touch_callbacks touch_cb = {
		.userdata = carg,
		.on_var_touched = amtail_carg_var_touched,
		.on_emit_log = amtail_carg_emit_log,
		.on_var_removed = amtail_carg_var_removed,
	};
	amtail_carg_touch_begin(carg);
	if (!carg->amtail_variables)
		carg->amtail_variables = amtail_variables_init();

	const char *log_filename = NULL;
	char log_filename_buf[1024];
	if (carg->path && carg->path[0])
	{
		if (carg->is_dir && carg->filename && carg->filename[0])
		{
			snprintf(log_filename_buf, sizeof(log_filename_buf), "%s%s", carg->path, carg->filename);
			log_filename = log_filename_buf;
		}
		else
			log_filename = carg->path;
	}
	else if (carg->host[0])
		log_filename = carg->host;

	amtail_ml_ud ud = {
		.an = an,
		.carg = carg,
		.touch_cb = &touch_cb,
		.log_filename = log_filename,
		.line = string_new(),
		.rc = 1,
	};

	carg_linebuf_ensure(carg);

	/* Migrate legacy incomplete-line buffer into linebuf once. */
	if (carg->amtail_tail && carg->amtail_tail->l) {
		if (!carg->ml_lb.tail) {
			carg->ml_lb.tail = malloc(carg->amtail_tail->l + 1);
			if (carg->ml_lb.tail) {
				memcpy(carg->ml_lb.tail, carg->amtail_tail->s, carg->amtail_tail->l);
				carg->ml_lb.tail[carg->amtail_tail->l] = '\0';
				carg->ml_lb.tail_len = carg->amtail_tail->l;
				carg->ml_lb.tail_cap = carg->amtail_tail->l + 1;
			}
		}
		string_free(carg->amtail_tail);
		carg->amtail_tail = NULL;
	}

	alligator_linebuf_feed(&carg->ml_lb, metrics, size, amtail_record_cb, &ud);

	/* Expiry GC runs under the owning binding/node locks before any export.
	 * Lookup expiry during VM execution also removes expired values. */
	int64_t now_ns = amtail_thread_now_ns(an->vm_thread);
	if (carg->amtail_variables)
		amtail_variables_gc(carg->amtail_variables, now_ns, &touch_cb);

	if (carg_effective_log_level(carg) >= L_DEBUG && carg->amtail_variables)
		amtail_variables_dump(carg->amtail_variables);

	{
		r_time now = setrtime();
		int64_t full_iv = carg->amtail_full_export_ttl_interval_sec
			? (int64_t)carg->amtail_full_export_ttl_interval_sec
			: (int64_t)AMTAIL_FULL_EXPORT_TTL_INTERVAL_DEFAULT_SEC;
		int need_full = (carg->amtail_last_ttl_refresh_sec == 0) ||
			((int64_t)now.sec - carg->amtail_last_ttl_refresh_sec >= full_iv);
		if (need_full)
		{
			amtail_variables_export_all(carg, now_ns);
			carg->amtail_last_ttl_refresh_sec = (int64_t)now.sec;
			amtail_carg_touch_clear(carg, 0);
		}
		else
			amtail_variables_export_touched(carg, now_ns);
	}

	amtail_lifecycle_sync_locked(an, carg);

	string_free(ud.line);
	uv_mutex_unlock(&an->lock);
	carg->parser_status = ud.rc ? 1 : 0;
	pthread_mutex_unlock(&binding->lock);
	amtail_binding_handler_done(binding);
}

void amtail_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("mtail");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler) * actx->handlers);

	actx->handler[0].name = amtail_handler;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = amtail_mesg;
	strlcpy(actx->handler[0].key, "mtail", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
