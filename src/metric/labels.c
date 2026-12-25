#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include "metric/labels.h"
#include "metric/expiretree.h"
#include "dstructures/ht.h"
#include "metric/namespace.h"
#include "metric/filter.h"
#include "mapping/mapping.h"
#include "query/promql.h"
#include "common/json_query.h"
#include "action/type.h"
#include "events/context_arg.h"
#include "common/logs.h"
#include "main.h"
extern aconf *ac;

static inline void metric_apply_context_transform(char *name, alligator_ht *labels, context_arg *carg)
{
	if (!name || !labels)
		return;

	if (!carg)
		return;

	context_arg *transform_carg = carg;
	if (!transform_carg->metricstransform && carg->srv_carg)
	{
		context_arg *srv_carg = (context_arg*)carg->srv_carg;
		if (srv_carg && srv_carg->metricstransform)
			transform_carg = srv_carg;
	}

	if (!transform_carg->metricstransform) {
		return;
	}

	metric_transform_labels(name, NULL, labels, transform_carg->metricstransform, transform_carg, NULL);
}

void metric_apply_context_labels(char *name, alligator_ht *labels, context_arg *carg)
{
	if (carg && carg->labels)
		labels_merge(labels, carg->labels);
	metric_apply_context_transform(name, labels, carg);
}

int64_t get_ttl(context_arg *carg)
{
	if (!carg) {
		if (!ac->ttl)
			return INT64_MAX-UINT32_MAX;
		else
			return ac->ttl;
	}

	if (carg->curr_ttl > -1)
	{
		if (carg->curr_ttl == 0)
		{
			if (carg->ttl == 0)
				return INT64_MAX-UINT32_MAX; // LLONG_MAX for full clean tree
			else
				return carg->ttl;
		}

		return carg->curr_ttl;
	}

	if (carg->ttl > -1)
	{
		if (carg->ttl == 0)
		{
			if (ac->ttl == 0)
				return INT64_MAX-UINT32_MAX; // LLONG_MAX for full clean tree
			else
				return ac->ttl;
		}

		return carg->ttl;
	}

	if (ac->ttl == 0)
		return INT64_MAX-UINT32_MAX;

	return ac->ttl;
}

uint8_t numbercheck(char *str)
{
	for (uint64_t j = 0; str[j]; j++)
		if(str[j] >= '0' && str[j] <= '9')
			{}
		else
			return 0;

	return 1;
}

/*
 * Positional compare against the sort plan. A chain is built for the plan size
 * current at its creation, so an older chain is shorter than the plan after it
 * grows. A chain that ended means "no key at this and every later position",
 * which is the same thing a present-but-empty slot means. Stopping the walk at
 * the shorter chain instead made a label set compare equal to any set that
 * extends it, so series collapsed onto each other and the tree order went stale.
 */
int labels_cmp(sortplan *sort_plan, labels_t *labels1, labels_t *labels2)
{
	size_t i;
	size_t plan_size = __atomic_load_n(&sort_plan->size, __ATOMIC_ACQUIRE);
	for (i=0; i<plan_size && (labels1 || labels2); i++)
	{
		char *key1 = labels1 ? labels1->key : NULL;
		char *key2 = labels2 ? labels2->key : NULL;

		if (key1 && key2)
		{
			int ret = strcmp(key1, key2);
			if (ret)
				return ret;
		}
		else if (key1)
			return 1;
		else if (key2)
			return -1;

		if (labels1)
			labels1 = labels1->next;
		if (labels2)
			labels2 = labels2->next;
	}
	return 0;
}

/*
 * Selector match. labels1 is the stored series, labels2 is the query.
 * A missing chain node is an empty slot, same as labels_cmp: the plan index
 * and the chain stay aligned. An empty selector slot does not constrain the
 * series. A selector key with no stored key is not a match.
 * Return 0 when every constrained selector slot matched. Callers treat 0 as a hit.
 */
int labels_match(sortplan* sort_plan, labels_t *labels1, labels_t *labels2, size_t labels_count)
{
	size_t i;
	size_t plan_size;

	if (labels_count && labels2 && labels2->key_len)
		++labels_count;

	plan_size = __atomic_load_n(&sort_plan->size, __ATOMIC_ACQUIRE);
	for (i=0; i<plan_size && labels_count; i++)
	{
		char *key1 = labels1 ? labels1->key : NULL;
		char *key2 = labels2 ? labels2->key : NULL;

		if (!labels2)
			return 0;

		if (key2)
		{
			if (!key1 || strcmp(key1, key2))
				return (int)labels_count;
			--labels_count;
		}

		if (labels1)
			labels1 = labels1->next;
		if (labels2)
			labels2 = labels2->next;
	}
	return (int)labels_count;
}

int metric_name_match(labels_t *labels1, labels_t *labels2)
{
	if (!labels1 || !labels2)
		return 0;

	if (!labels2->key_len)
		return 0;

	return strcmp(labels1->key, labels2->key);
}

void labels_print(labels_t *labels, int l)
{
	labels_t *cur = labels;
	char indent[256];

	while (cur)
	{
		uint64_t i;
		if ((size_t)l >= sizeof(indent))
			l = (int)(sizeof(indent) - 1);
		for (i = 0; i < (uint64_t)l; i++)
			indent[i] = '\t';
		indent[l] = 0;
		glog(L_TRACE, "%s%s:%s (%zu/%zu), go to: %p\n", indent, cur->name, cur->key, cur->name_len, cur->key_len, cur->next);
		cur = cur->next;
	}
}

void labels_cat(labels_t *labels, int l, string *s, int64_t ttl, int color)
{
	labels_t *cur = labels;
	char tmps[1000];

	while (cur)
	{
		uint64_t i;
		for ( i=0; i<l; i++)
			string_cat(s, "\t", 1);
		int64_t size = snprintf(tmps, 1000, "%s:%s (%zu/%zu), ttl: %"d64", color: %s, go to: %p\n", cur->name, cur->key, cur->name_len, cur->key_len, ttl, color ? "RED" : "BLACK", cur->next);
		string_cat(s, tmps, size);
		cur = cur->next;
	}
}

int query_struct_compare(const void* arg, const void* obj)
{
        char *s1 = (char*)arg;
        char *s2 = ((query_struct*)obj)->key;
        return strcmp(s1, s2);
}

// Copy the next comma-separated group-by token. strlcpy's third argument is
// dest size, not source length: passing j+1 overflows tmp[255] when a PromQL
// by() token is 255 bytes or longer (/json?query= is always on).
static size_t labels_groupkey_token(const char *s, size_t slen, size_t i, char *tmp, size_t tmpsz)
{
	size_t remain = (i < slen) ? (slen - i) : 0;
	size_t j = 0;

	while (j < remain && s[i + j] && s[i + j] != ',')
		++j;

	size_t dstsz = j + 1;
	if (dstsz > tmpsz)
		dstsz = tmpsz;
	strlcpy(tmp, s + i, dstsz);
	return j;
}

string *labels_to_groupkey(labels_t *labels_list, string *groupkey)
{
	if (!groupkey || !groupkey->l)
	{
		return string_init_alloc("", 0);
	}

	string *label = string_init(255);
	char tmp[255];
	for (uint64_t i = 0; i < groupkey->l; )
	{
		size_t j = labels_groupkey_token(groupkey->s, groupkey->l, i, tmp, sizeof(tmp));

		labels_t *cur_labels = labels_list;
		while (cur_labels)
		{
			if (!strcmp(cur_labels->name, tmp))
			{
				string_cat(label, cur_labels->key, cur_labels->key_len);
				string_cat(label, ", ", 2);
			}
			cur_labels = cur_labels->next;
		}

		if (!j)
			break;
		i += j;
		if (i < groupkey->l && groupkey->s[i] == ',')
			++i;
	}

	return label;
}

alligator_ht *labels_to_hash(labels_t *labels_list, string *groupkey)
{
	alligator_ht *lbl = NULL;
	if (!groupkey || !groupkey->l)
	{
		return lbl;
	}

	char tmp[255];
	for (uint64_t i = 0; i < groupkey->l; )
	{
		size_t j = labels_groupkey_token(groupkey->s, groupkey->l, i, tmp, sizeof(tmp));

		labels_t *cur_labels = labels_list;
		while (cur_labels)
		{
			if (!strcmp(cur_labels->name, tmp))
			{
				if (!lbl)
				{
					lbl = alligator_ht_init(NULL);
				}

				labels_hash_insert_nocache(lbl, cur_labels->name, cur_labels->key);
			}
			cur_labels = cur_labels->next;
		}

		if (!j)
			break;
		i += j;
		if (i < groupkey->l && groupkey->s[i] == ',')
			++i;
	}

	return lbl;
}

void labels_gen_metric(labels_t *labels_list, int l, metric_node *x, string *groupkey, alligator_ht *res_hash, double opval)
{
	if (!labels_list)
		return;

	string *key = labels_to_groupkey(labels_list, groupkey);
	uint32_t key_hash = tommy_strhash_u32(0, key->s);
	query_struct *qs = alligator_ht_search(res_hash, query_struct_compare, key->s, key_hash);
	if (!qs)
	{
		qs = calloc(1, sizeof(*qs));
		qs->lbl = labels_to_hash(labels_list, groupkey);
		qs->count = 1;
		qs->key = key->s;
		qs->metric_name = labels_list->key;
		alligator_ht_insert(res_hash, &(qs->node), qs, key_hash);
	}
	else
	{
		free(key->s);
		++qs->count;
	}

	int8_t type = x->type;
	if (type == DATATYPE_INT) {
		qs->val += x->i;
		qs->lastvar = x->i;
		if (opval == x->i) {
			qs->equal_hits += 1;
		} else {
			qs->unequal_hits += 1;
		}
		if (qs->count == 1) {
			qs->min = x->i;
			qs->max = x->i;
		} else {
			if (qs->min > x->i)
				qs->min = x->i;
			if (qs->max < x->i)
				qs->max = x->i;
		}
	}
	else if (type == DATATYPE_UINT) {
		qs->val += x->u;
		qs->lastvar = x->u;
		if (opval == x->u) {
			qs->equal_hits += 1;
		} else {
			qs->unequal_hits += 1;
		}
		if (qs->count == 1) {
			qs->min = x->u;
			qs->max = x->u;
		} else {
			if (qs->min > x->u)
				qs->min = x->u;
			if (qs->max < x->u)
				qs->max = x->u;
		}
	}
	else if (type == DATATYPE_DOUBLE) {
		qs->val += x->d;
		qs->lastvar = x->d;
		if (opval == x->d) {
			qs->equal_hits += 1;
		} else {
			qs->unequal_hits += 1;
		}
		if (qs->count == 1) {
			qs->min = x->d;
			qs->max = x->d;
		} else {
			if (qs->min > x->d)
				qs->min = x->d;
			if (qs->max < x->d)
				qs->max = x->d;
		}
	}

	free(key);
}

int labels_hash_compare(const void* arg, const void* obj)
{
        char *s1 = (char*)arg;
        char *s2 = ((labels_container*)obj)->name;
        return strcmp(s1, s2);
}

int labels_word_hash_compare(const void* arg, const void* obj)
{
        char *s1 = (char*)arg;
        char *s2 = ((labels_words_cache*)obj)->w;
        return strcmp(s1, s2);
}

static int labels_ptr_in_slab(labels_t *p, void *slab_base, uint32_t slab_n)
{
	if (!slab_base || !slab_n || !p)
		return 0;
	return (char *)p >= (char *)slab_base
	    && (char *)p < (char *)slab_base + (size_t)slab_n * sizeof(labels_t);
}

static void labels_free_chain_struct(labels_t *p, void **slab_base, uint32_t *slab_n)
{
	if (labels_ptr_in_slab(p, *slab_base, *slab_n)) {
		if (p == (labels_t *)*slab_base + (size_t)*slab_n - 1) {
			free(*slab_base);
			*slab_base = NULL;
			*slab_n = 0;
		}
	} else
		free(p);
}

void labels_free(labels_t *labels, metric_tree *metrictree)
{
	if (!labels)
		return;

	void *slab_base = labels->slab_alloc;
	uint32_t slab_n = labels->slab_nnodes;

	labels_words_cache *labels_cache;
	alligator_ht *labels_words_hash = metrictree ? metrictree->labels_words_hash : NULL;
	
	while (labels)
	{
		uint32_t name_hash = tommy_strhash_u32(0, labels->name);
		labels_cache = alligator_ht_search(labels_words_hash, labels_word_hash_compare, labels->name, name_hash);
		if (labels_cache)
		{
			labels_cache->count--;
			if (labels_cache->count == 0)
			{
				free(labels_cache->w);
				alligator_ht_remove_existing(labels_words_hash, &(labels_cache->node));
				free(labels_cache);
				++ac->metric_freed;
			}
		}
		else
		{
			glog(L_ERROR, "unknown error 10\n");
		}

		if (!labels->key)
		{
			labels_t *labels_old = labels;
			labels = labels->next;
			labels_free_chain_struct(labels_old, &slab_base, &slab_n);

			continue;
		}
		uint32_t key_hash = tommy_strhash_u32(0, labels->key);
		labels_cache = alligator_ht_search(labels_words_hash, labels_word_hash_compare, labels->key, key_hash);
		if (labels_cache)
		{
			labels_cache->count--;
			if (labels_cache->count == 0)
			{
				free(labels_cache->w);
				alligator_ht_remove_existing(labels_words_hash, &(labels_cache->node));
				free(labels_cache);
				++ac->metric_freed;
			}
		}
		else
		{
			glog(L_ERROR, "unknown error 11\n");
		}

		labels_t *labels_old = labels;
		labels = labels->next;
		labels_free_chain_struct(labels_old, &slab_base, &slab_n);
	}
}

int check_collisions_compare(const void* arg, const void* obj)
{
	const char *name = arg;
	const sortplan_collision *sp_colls = obj;
	if (!name || !sp_colls || !sp_colls->name)
		return 1;
	return strcmp(name, sp_colls->name);
}

void labels_free_node(void *funcarg, void* arg);

/* Context for labels_new_plan_node(); the caller must hold sort_plan->lock. */
typedef struct labels_plan_ctx
{
	sortplan *sort_plan;
	labels_t *tail;     /* last node of the chain being built */
	size_t plan_size;   /* chain length == sort_plan->size the chain was built against */
} labels_plan_ctx;

void labels_new_plan_node(void *funcarg, void* arg)
{
	labels_container *labelscont = arg;
	labels_plan_ctx *ctx = funcarg;
	if (!labelscont)
		return;

	sortplan *sort_plan = ctx->sort_plan;
	size_t size = __atomic_load_n(&sort_plan->size, __ATOMIC_RELAXED); // writers are serialized by sort_plan->lock

	// the chain position must be equal to the sort plan index
	if (size != ctx->plan_size || size >= SORTPLAN_MAX)
	{
		glog(L_ERROR, "can't add label '%s' to the sort plan: plan size %zu, chain size %zu, limit %d\n", labelscont->name, size, ctx->plan_size, SORTPLAN_MAX);
		labels_free_node(NULL, labelscont);
		return;
	}

	// add element to labelscont
	labels_t *cur = malloc(sizeof(labels_t));
	memset(cur, 0, sizeof(*cur));
	ctx->tail->next = cur;
	ctx->tail = cur;
	ctx->plan_size++;
	cur->sort_plan = sort_plan;
	/* Defensive: callers must not insert NULL name/key (see labels_hash_insert),
	 * but treat empty string as a safe fallback if a corrupt HT entry slips in. */
	cur->name = strdup(labelscont->name ? labelscont->name : "");
	cur->name_len = strlen(cur->name);
	cur->name_hash = ac->metrictree_hashfunc(cur->name, cur->name_len, 0);
	cur->key = strdup(labelscont->key ? labelscont->key : "");
	cur->key_len = strlen(cur->key);
	//cur->key_hash = ac->metrictree_hashfunc(cur->key, cur->key_len, 0);
	cur->next = 0;

	cur->allocatedname = 1;
	cur->allocatedkey = 1;

	// add element to sortplan: fill the entry first and publish it by the size increment
	sort_plan->plan[size] = cur->name;
	sort_plan->hash[size] = cur->name_hash;
	sort_plan->len[size] = cur->name_len;

	sortplan_collision *sp_colls = alligator_ht_search(sort_plan->check_collisions, check_collisions_compare, cur->name, cur->name_hash);
	if (sp_colls) {
		glog(L_WARN, "There is a collision with the label name '%s' (%"PRIu64") and already added '%s' (%"PRIu64"). Alligator will use the `strcmp` function to compare such names, which may decrease performance.\n", cur->name, cur->name_hash, sort_plan->plan[sp_colls->index], sort_plan->hash[sp_colls->index]);
		//sort_plan->is_collision[sort_plan->size] = 1;
		//sort_plan->is_collision[sp_colls->index] = 1;
	}
	else {
		sortplan_collision *sp_colls = malloc(sizeof(*sp_colls));
		sp_colls->index = size;
		sp_colls->name = cur->name;
		alligator_ht_insert(sort_plan->check_collisions, &(sp_colls->node), sp_colls, sort_plan->hash[size]);
	}

	// publish the new entry to the lock-free readers
	__atomic_store_n(&sort_plan->size, size + 1, __ATOMIC_RELEASE);

	// name and key were copied to the chain node, release the original ones
	labels_free_node(NULL, labelscont);
}

void labels_head_free(labels_t *labels)
{
	void *slab_base = labels && labels->slab_alloc ? labels->slab_alloc : NULL;
	uint32_t slab_n = labels && labels->slab_alloc ? labels->slab_nnodes : 0;

	while (labels) {
		labels_t *new = labels->next;
		if (labels->allocatedkey)
			free(labels->key);
		labels_free_chain_struct(labels, &slab_base, &slab_n);
		labels = new;
	}
}

void labels_merge_for(void *funcarg, void* arg)
{
	alligator_ht *dst = funcarg;
	labels_container *labelscont = arg;

	labels_hash_insert_nocache(dst, labelscont->name, labelscont->key);
}

void labels_merge(alligator_ht *dst, alligator_ht *src)
{
	alligator_ht_foreach_arg(src, labels_merge_for, dst);
}

typedef struct labels_plan_check
{
	sortplan *sort_plan;
	int missing;
} labels_plan_check;

static void labels_plan_check_for(void *funcarg, void* arg)
{
	labels_plan_check *chk = funcarg;
	labels_container *labelscont = arg;

	if (chk->missing || !labelscont || !labelscont->name)
		return;

	uint32_t name_hash = ac->metrictree_hashfunc_get(labelscont->name);
	if (!alligator_ht_search(chk->sort_plan->check_collisions, check_collisions_compare, labelscont->name, name_hash))
		chk->missing = 1;
}

// returns 1 if the hash contains a label name that is not in the sort plan yet, so the plan has to be extended
static int labels_plan_needs_growth(sortplan *sort_plan, alligator_ht *hash)
{
	labels_plan_check chk = { sort_plan, 0 };
	alligator_ht_foreach_arg(hash, labels_plan_check_for, &chk);
	return chk.missing;
}

labels_t* labels_initiate(namespace_struct *ns, alligator_ht *hash, char *name, char *namespace, namespace_struct *arg_ns, uint8_t no_del)
{
	if (!hash)
	{
		hash = alligator_ht_init(NULL);
	}

	sortplan *sort_plan = ns->metrictree->sort_plan;

	/*
	 * The sort plan is shared between all threads and is append-only. The chain must be
	 * built against one consistent plan size, and growing the plan must be serialized.
	 * Fast path: all label names are already in the plan, entries [0, plan_size) are
	 * immutable, so no lock is needed.
	 * Slow path: new label names will extend the plan, hold sort_plan->lock from the size
	 * snapshot until the new names are appended.
	 */
	int plan_locked = 0;
	if (!no_del && labels_plan_needs_growth(sort_plan, hash))
	{
		pthread_mutex_lock(&sort_plan->lock);
		plan_locked = 1;
	}

	size_t plan_size = __atomic_load_n(&sort_plan->size, __ATOMIC_ACQUIRE);
	size_t chain_len = plan_size;
	if (chain_len == 0)
		chain_len = 1;

	labels_t *block = calloc(chain_len, sizeof(labels_t));
	if (!block)
	{
		if (plan_locked)
			pthread_mutex_unlock(&sort_plan->lock);
		return NULL;
	}

	labels_t *labels = block;
	labels->slab_alloc = block;
	labels->slab_nnodes = (uint32_t)chain_len;

	labels->name = MAIN_METRIC_NAME;
	labels->name_hash = MAIN_METRIC_HASH;
	labels->name_len = MAIN_METRIC_LEN;
	labels->key = name;
	if (name) {
		labels->key_len = strlen(name);
	}
	else {
		labels->key_len = 0;
	}

	labels->allocatedname = 0;
	labels->allocatedkey = 0;

	labels->sort_plan = sort_plan;

	labels_t *cur = labels;

	uint64_t i;
	for (i=1; i<plan_size; i++)
	{
		cur->next = cur + 1;
		cur = cur->next;
		cur->sort_plan = sort_plan;
		cur->name = sort_plan->plan[i];
		cur->name_len = sort_plan->len[i];
		cur->name_hash = sort_plan->hash[i];
		//printf ("ns %p, nskey %s, hash %p, sort_plan %p, sort_plan->size %zu, i %lu plan '%s'\n", ns, ns->key, hash, sort_plan, sort_plan->size, i, sort_plan->plan[i]);
		//printf ("\tsort_plan->plan '%s' %p\n", sort_plan->plan[i], &sort_plan->plan[i]);
		labels_container *labelscont = alligator_ht_search_nolock(hash, labels_hash_compare, sort_plan->plan[i], sort_plan->hash[i]);
		if (labelscont)
		{
			cur->key = labelscont->key;
			cur->key_len = strlen(cur->key);
			cur->allocatedname = labelscont->allocatedname;
			cur->allocatedkey = labelscont->allocatedkey;
			if (labelscont->allocatedname)
			{
				labelscont->allocatedname = 0;
				free(labelscont->name);
			}
			if (!no_del)
				alligator_ht_remove_existing(hash, &(labelscont->node));

			free(labelscont);
		}
		else
		{
			cur->allocatedname = 0;
			cur->allocatedkey = 0;
			cur->key = 0;
			cur->key_len = 0;
		}

	}

	cur->next = 0;
	if (!no_del)
	{
		// names that are still in the hash are new for the sort plan
		labels_plan_ctx ctx = { sort_plan, cur, plan_size ? plan_size : 1 };
		alligator_ht_foreach_arg(hash, labels_new_plan_node, &ctx);
		alligator_ht_done(hash);
		free(hash);
	}

	if (plan_locked)
		pthread_mutex_unlock(&sort_plan->lock);

	return labels;
}

void labels_free_node(void *funcarg, void* arg)
{
	labels_container *labelscont = arg;
	if (!labelscont)
		return;

	if (labelscont->allocatedkey)
	{
		free(labelscont->key);
	}
	if (labelscont->allocatedname)
		free(labelscont->name);

	free(labelscont);
}

void labels_hash_free(alligator_ht *hash)
{
	if (!hash)
		return;

	alligator_ht_foreach_arg(hash, labels_free_node, NULL);
	alligator_ht_done(hash);
	free(hash);
}

void labels_hash_insert(alligator_ht *hash, char *name, char *key)
{
	/* Match labels_hash_insert_nocache: a NULL value must not enter the HT —
	 * labels_new_plan_node() strdup's both name and key. */
	if (!name || !key)
		return;

	uint32_t name_hash = ac->metrictree_hashfunc_get(name);
	labels_container *labelscont = alligator_ht_search(hash, labels_hash_compare, name, name_hash);
	if (!labelscont)
	{
		labelscont = malloc(sizeof(*labelscont));
		labelscont->name = name;
		labelscont->key = key;
		labelscont->allocatedname = 0;
		labelscont->allocatedkey = 0;
		alligator_ht_insert(hash, &(labelscont->node), labelscont, name_hash);
	}
}

void labels_hash_insert_nocache(alligator_ht *hash, char *name, char *key)
{
	if (!hash || !name)
		return;

	uint32_t name_hash = ac->metrictree_hashfunc_get(name);
	labels_container *labelscont = alligator_ht_search(hash, labels_hash_compare, name, name_hash);
	if (!labelscont && name && key)
	{
		labelscont = calloc(1, sizeof(*labelscont));
		labelscont->name = strdup(name);
		labelscont->allocatedname = 1;
		labelscont->key = strdup(key);
		labelscont->allocatedkey = 1;
		alligator_ht_insert(hash, &(labelscont->node), labelscont, name_hash);
	}
}

void print_labels(labels_t *labels)
{
	while (labels)
	{
		glog(L_TRACE, "labels %p, labels->name: '%s' (%zu), labels->key: '%s' (%zu)\n", labels, labels->name, labels->name_len, labels->key, labels->key_len);
		labels = labels->next;
	}
}

namespace_struct *get_ns(char *namespace, namespace_struct *arg_ns)
{
	namespace_struct *ns;

	if ((!namespace) && !(arg_ns))
		ns = ac->nsdefault;
	else if(arg_ns)
		ns = arg_ns;
	else
		ns = get_namespace(namespace);

	return ns;
}

void labels_cache_free_foreach(void *funcarg, void* arg)
{
	labels_words_cache *labels_cache = arg;
	
	if (labels_cache->w)
		free(labels_cache->w);

	free(labels_cache);
}

void namespace_free(char *namespace, namespace_struct *arg_ns)
{
	namespace_struct *ns = get_ns(namespace, arg_ns);
	if (!ns)
		return;

	expire_purge(INT64_MAX, namespace, ns);

	alligator_ht_foreach_arg(ns->metrictree->labels_words_hash, labels_cache_free_foreach, NULL);
}

void labels_cache_print_foreach(void *funcarg, void* arg)
{
	labels_words_cache *labels_cache = arg;
	string *str = funcarg;
	
	if (labels_cache->w)
	{
		if (str->l > 2)
			string_cat(str, ",\n", 2);
		string_cat(str, "\"", 1);
		string_cat(str, labels_cache->w, labels_cache->l);
		string_cat(str, "\"", 1);
	}
}

string* namespace_print(char *namespace, namespace_struct *arg_ns)
{
	namespace_struct *ns = get_ns(namespace, arg_ns);
	if (!ns)
		return NULL;

	string *ret = string_new();
	string_cat(ret, "[\n", 2);

	alligator_ht_foreach_arg(ns->metrictree->labels_words_hash, labels_cache_print_foreach, ret);
	string_cat(ret, "]\n", 2);

	return ret;
}

void labels_cache_fill(labels_t *labels, metric_tree *metrictree)
{
	if (!labels)
		return;

	labels_words_cache *labels_cache;
	alligator_ht *labels_words_hash = metrictree->labels_words_hash;

	while (labels)
	{
		uint32_t name_hash = tommy_strhash_u32(0, labels->name);
		labels_cache = alligator_ht_search(labels_words_hash, labels_word_hash_compare, labels->name, name_hash);
		if (labels_cache)
		{
			++ac->metric_cache_hits;
			labels_cache->count++;
		}
		else
		{
			++ac->metric_allocates;
			labels_cache = malloc(sizeof(*labels_cache));
			labels_cache->w = strdup(labels->name);
			labels_cache->l = labels->name_len;
			labels_cache->count = 1;
			alligator_ht_insert(labels_words_hash, &(labels_cache->node), labels_cache, name_hash);
		}

		if (labels->allocatedname)
		{
			//free(labels->name);
		}

		labels->name = labels_cache->w;
		labels->name_len = labels_cache->l;

		if(!labels->key)
		{
			labels = labels->next;
			continue;
		}

		uint32_t key_hash = tommy_strhash_u32(0, labels->key);
		labels_cache = alligator_ht_search(labels_words_hash, labels_word_hash_compare, labels->key, key_hash);
		if (labels_cache)
		{
			++ac->metric_cache_hits;
			labels_cache->count++;
		}
		else
		{
			++ac->metric_allocates;
			labels_cache = malloc(sizeof(*labels_cache));
			labels_cache->w = strdup(labels->key);
			labels_cache->l = labels->key_len;
			labels_cache->count = 1;
			alligator_ht_insert(labels_words_hash, &(labels_cache->node), labels_cache, key_hash);
		}

		if (labels->allocatedkey)
		{
			free(labels->key);
		}

		labels->key = labels_cache->w;
		labels->key_len = labels_cache->l;

		labels = labels->next;
	}
}

void labels_to_json_for(void *funcarg, void* arg)
{
	labels_container *labelscont = arg;
	json_t *ret = funcarg;

	json_t *key = json_string(labelscont->key);
	json_array_object_insert(ret, labelscont->name, key);
}

json_t *labels_to_json(alligator_ht *labels)
{
	json_t *ret = json_object();
	if (!labels)
		return ret;

	alligator_ht_foreach_arg(labels, labels_to_json_for, ret);

	return ret;
}

void labels_dup_for(void *funcarg, void* arg)
{
	alligator_ht *dst = funcarg;
	labels_container *labelscont = arg;

	labels_hash_insert_nocache(dst, labelscont->name, labelscont->key);
}

alligator_ht *labels_dup(alligator_ht *labels)
{
	alligator_ht *rlbl = alligator_ht_init(NULL);

	alligator_ht_foreach_arg(labels, labels_dup_for, rlbl);

	return rlbl;
}

void metric_update(char *name, alligator_ht *labels, void* value, int8_t type, context_arg *carg)
{
	metric_update_ts(name, labels, value, type, carg, 0, 0);
}

void metric_update_ts(char *name, alligator_ht *labels, void* value, int8_t type, context_arg *carg, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	/* Ownership of `labels`: on success labels_initiate(..., no_del=0) consumes+frees
	 * the HT. On filter deny (before initiate) we must free it here — same as metric_add_labelsN. */
	if (!metric_filter_allow(carg, name, labels))
	{
		labels_hash_free(labels);
		return;
	}

	namespace_struct *ns = get_namespace_by_carg(carg);

	if (!labels)
	{
		labels = alligator_ht_init(NULL);
	}

	if (carg && carg->labels)
		labels_merge(labels, carg->labels);
	metric_apply_context_transform(name, labels, carg);

	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	labels_t *labels_list = labels_initiate(ns, labels, name, NULL, ns, 0);
	metric_node* mnode = metric_upsert_ts(tree, labels_list, type, value, expiretree, ttl, 1, ns, 0, sample_ts_ms, sample_ts_set);

	if (mnode)
		mapping_processing(carg, mnode, metric_get_double(value, type));
}

void metric_update_labels2(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 1, ns, 0);
}

void metric_update_labels3(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 1, ns, 0);
}

void metric_update_labels4(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 1, ns, 0);
}

void metric_update_labels7(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6, char *name7, char *key7)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);
	labels_hash_insert(hash, name7, key7);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 1, ns, 0);
}

void metric_add_ttl(char *name, alligator_ht *labels, void* value, int8_t type, context_arg *carg, namespace_struct *ns_override, int64_t ttl_override)
{
	metric_add_ttl_ts(name, labels, value, type, carg, ns_override, ttl_override, 0, 0);
}

void metric_add_ttl_ts(char *name, alligator_ht *labels, void* value, int8_t type, context_arg *carg, namespace_struct *ns_override, int64_t ttl_override, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	//r_time start = setrtime();

	/* Ownership of `labels`: success path → labels_initiate(..., no_del=0) consumes+frees.
	 * Early returns below must free a non-NULL HT (mirror metric_add_labelsN deny path). */
	if (numbercheck(name))
	{
		labels_hash_free(labels);
		return;
	}
	if (!metric_filter_allow(carg, name, labels))
	{
		labels_hash_free(labels);
		return;
	}

	namespace_struct *ns = ns_override ? ns_override : get_namespace_by_carg(carg);

	if (!labels)
	{
		labels = alligator_ht_init(NULL);
	}

	if (carg && carg->labels)
		labels_merge(labels, carg->labels);
	metric_apply_context_transform(name, labels, carg);

	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = ttl_override > 0 ? ttl_override : get_ttl(carg);

	labels_t *labels_list = labels_initiate(ns, labels, name, NULL, ns, 0); // TODO: nodel:0 can make many new allocations in json_query
	metric_node* mnode = metric_upsert_ts(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0, sample_ts_ms, sample_ts_set);

	if (mnode && carg && carg->mm && !strstr(name, "_quantile") && !strstr(name, "_le") && !strstr(name, "_bucket"))
	{
		mapping_processing(carg, mnode, metric_get_double(value, type));
	}
	//r_time end = setrtime();
	//getrtime(start, end);
}

void metric_add(char *name, alligator_ht *labels, void* value, int8_t type, context_arg *carg)
{
	metric_add_ttl(name, labels, value, type, carg, NULL, -1);
}
void metric_delete_ctx(char *name, alligator_ht *labels, context_arg *carg)
{
	if (!name)
	{
		labels_hash_free(labels);
		return;
	}
	if (numbercheck(name))
	{
		labels_hash_free(labels);
		return;
	}
	if (!metric_filter_allow(carg, name, labels))
	{
		labels_hash_free(labels);
		return;
	}

	namespace_struct *ns = get_namespace_by_carg(carg);
	if (!ns || !ns->metrictree)
	{
		labels_hash_free(labels);
		return;
	}

	if (!labels)
		labels = alligator_ht_init(NULL);

	if (carg && carg->labels)
		labels_merge(labels, carg->labels);
	metric_apply_context_transform(name, labels, carg);

	labels_t *labels_list = labels_initiate(ns, labels, name, NULL, ns, 0);
	if (!labels_list)
	{
		labels_hash_free(labels);
		return;
	}
	metric_delete(ns->metrictree, labels_list, ns->expiretree);
	labels_head_free(labels_list);
}


void metric_add_auto(char *name, void* value, int8_t type, context_arg *carg)
{
	if (numbercheck(name))
		return;
	if (!metric_filter_allow(carg, name, NULL))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *labels = alligator_ht_init(NULL);

	if (carg && carg->labels)
		labels_merge(labels, carg->labels);
	metric_apply_context_transform(name, labels, carg);

	labels_t *labels_list = labels_initiate(ns, labels, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels2(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels3(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels4(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels5(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels6(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels7(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6, char *name7, char *key7)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);
	labels_hash_insert(hash, name7, key7);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels8(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6, char *name7, char *key7, char *name8, char *key8)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);
	labels_hash_insert(hash, name7, key7);
	labels_hash_insert(hash, name8, key8);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels9(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6, char *name7, char *key7, char *name8, char *key8, char* name9, char* key9)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);
	labels_hash_insert(hash, name7, key7);
	labels_hash_insert(hash, name8, key8);
	labels_hash_insert(hash, name9, key9);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_add_labels10(char *name, void* value, int8_t type, context_arg *carg, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5, char *name6, char *key6, char *name7, char *key7, char *name8, char *key8, char* name9, char* key9, char* name10, char* key10)
{
	if (numbercheck(name))
		return;

	namespace_struct *ns = get_namespace_by_carg(carg);
	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;
	int64_t ttl = get_ttl(carg);

	alligator_ht *hash = alligator_ht_init(NULL);

	labels_hash_insert(hash, name1, key1);
	labels_hash_insert(hash, name2, key2);
	labels_hash_insert(hash, name3, key3);
	labels_hash_insert(hash, name4, key4);
	labels_hash_insert(hash, name5, key5);
	labels_hash_insert(hash, name6, key6);
	labels_hash_insert(hash, name7, key7);
	labels_hash_insert(hash, name8, key8);
	labels_hash_insert(hash, name9, key9);
	labels_hash_insert(hash, name10, key10);

	if (!metric_filter_allow(carg, name, hash))
	{
		labels_hash_free(hash);
		return;
	}

	if (carg && carg->labels)
		labels_merge(hash, carg->labels);
	metric_apply_context_transform(name, hash, carg);

	labels_t *labels_list = labels_initiate(ns, hash, name, 0, 0, 0);
	metric_upsert(tree, labels_list, type, value, expiretree, ttl, 0, ns, 0);
}

void metric_gen_foreach_avg(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, val: %lf, count: %"u64"\n", qs->key, qs->val, qs->count);

	double avg = qs->val / qs->count;
	metric_add(name, qs->lbl, &avg, DATATYPE_DOUBLE, ac->system_carg);

	free(qs->key);
	free(qs);
}

void metric_gen_foreach_free_res(void *funcarg, void* arg)
{
	query_struct *qs = arg;
	free(qs->key);
	free(qs);
}

uint8_t query_struct_check_expr(uint8_t op, double val, double opval)
{
	if (!op) {
		return 1;
	}

	if (op == QUERY_OPERATOR_EQ)
		return val == opval;
	else if (op == QUERY_OPERATOR_NE)
		return val != opval;
	else if (op == QUERY_OPERATOR_GT)
		return val > opval;
	else if (op == QUERY_OPERATOR_LT)
		return val < opval;
	else if (op == QUERY_OPERATOR_GE)
		return val >= opval;
	else if (op == QUERY_OPERATOR_LE)
		return val <= opval;

	glog(L_ERROR, "query_struct_check_expr: unknown operator %u (val=%lf, opval=%lf)\n", op, val, opval);
	return 0;
}

int query_struct_check_expr_none(metric_query_context *mqc, query_struct *qs)
{
	if (!mqc->op) {
		return 1;
	}

	if (mqc->op == QUERY_OPERATOR_EQ)
		return qs->equal_hits > 0;
	else if (mqc->op == QUERY_OPERATOR_NE)
		return qs->unequal_hits > 0;
	else if (mqc->op == QUERY_OPERATOR_GT)
		return qs->max > mqc->opval;
	else if (mqc->op == QUERY_OPERATOR_LT)
		return qs->min < mqc->opval;
	else if (mqc->op == QUERY_OPERATOR_GE)
		return qs->max >= mqc->opval;
	else if (mqc->op == QUERY_OPERATOR_LE)
		return qs->min < mqc->opval;

	glog(L_ERROR, "query_struct_check_expr_none: unknown operator %u for key '%s' (opval=%lf)\n", mqc->op, qs->key ? qs->key : "(null)", mqc->opval);
	return 0;
}


void metric_gen_foreach_min(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	metric_query_context *mqc = qp->mqc;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, min: %lf, op: %d, opval: %lf\n", qs->key, qs->min, mqc->op, mqc->opval);

	if (query_struct_check_expr(mqc->op, qs->min, mqc->opval))
	{
		metric_add(name, qs->lbl, &qs->min, DATATYPE_DOUBLE, ac->system_carg);
		action_query_foreach_process(qs, qp->an, &qs->min, DATATYPE_DOUBLE);
		qp->action_need_run = 1;
	}

	free(qs->key);
	free(qs);
}

void metric_gen_foreach_max(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	metric_query_context *mqc = qp->mqc;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, max: %lf, op: %d, opval: %lf\n", qs->key, qs->max, mqc->op, mqc->opval);

	if (query_struct_check_expr(mqc->op, qs->max, mqc->opval))
	{
		metric_add(name, qs->lbl, &qs->max, DATATYPE_DOUBLE, ac->system_carg);
		action_query_foreach_process(qs, qp->an, &qs->max, DATATYPE_DOUBLE);
		qp->action_need_run = 1;
	}

	free(qs->key);
	free(qs);
}

void metric_gen_foreach_sum(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	metric_query_context *mqc = qp->mqc;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, val: %lf, op: %d, opval: %lf\n", qs->key, qs->val, mqc->op, mqc->opval);

	if (query_struct_check_expr(mqc->op, qs->val, mqc->opval))
	{
		metric_add(name, qs->lbl, &qs->val, DATATYPE_DOUBLE, ac->system_carg);
		action_query_foreach_process(qs, qp->an, &qs->val, DATATYPE_DOUBLE);
		qp->action_need_run = 1;
	}

	free(qs->key);
	free(qs);
}

void metric_gen_foreach_count(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	metric_query_context *mqc = qp->mqc;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, count: %"u64", op: %d, opval: %lf\n", qs->key, qs->count, mqc->op, mqc->opval);

	if (query_struct_check_expr(mqc->op, qs->count, mqc->opval))
	{
		// Important! If count by(...) produced an empty label set (for zero matches),  preserve selector labels from the original query expression.
		if ((!qs->lbl || !alligator_ht_count(qs->lbl)) && mqc->lbl && alligator_ht_count(mqc->lbl))
		{
			if (!qs->lbl)
				qs->lbl = alligator_ht_init(NULL);
			labels_merge(qs->lbl, mqc->lbl);
		}
		metric_add(name, qs->lbl, &qs->count, DATATYPE_UINT, ac->system_carg);
		action_query_foreach_process(qs, qp->an, &qs->count, DATATYPE_UINT);
		qp->action_need_run = 1;
	}

	free(qs->key);
	free(qs);
}

void metric_gen_foreach_none(void *funcarg, void* arg)
{
	query_struct *qs = arg;

	query_pass *qp = funcarg;
	metric_query_context *mqc = qp->mqc;
	char *name = qp->new_name;
	glog(L_TRACE, "qs->key %s, count: %"u64", op: %d, min: %lf, max: %lf, equal: %"u64", unequal: %"u64", opval: %lf\n", qs->key, qs->count, mqc->op, qs->min, qs->max, qs->equal_hits, qs->unequal_hits, mqc->opval);

	if (query_struct_check_expr_none(mqc, qs))
	{
		metric_add(name, qs->lbl, &qs->count, DATATYPE_UINT, ac->system_carg);
		action_query_foreach_process(qs, qp->an, &qs->count, DATATYPE_UINT);
		qp->action_need_run = 1;
	}

	free(qs->key);
	free(qs);
}

void metric_query_gen (char *namespace, metric_query_context *mqc, char *new_name, char *action_name)
{
	namespace_struct *ns = get_namespace(namespace);

	metric_tree *tree = ns->metrictree;
	expire_tree *expiretree = ns->expiretree;

	//size_t labels_count = alligator_ht_count(mqc->lbl);
	//labels_t *labels_list = labels_initiate(ns, mqc->lbl, mqc->name, 0, 0, 0);
	// Important! labels_initiate() consumes and frees the input hash when no_del == 0. Keep mqc->lbl alive for later branches in this function.
	alligator_ht *hash_work = mqc->lbl ? labels_dup(mqc->lbl) : alligator_ht_init(NULL);
	size_t labels_count = alligator_ht_count(hash_work);
	labels_t *labels_list = labels_initiate(ns, hash_work, mqc->name, 0, 0, 0);

	if ( tree && tree->root)
	{
		alligator_ht *res_hash = alligator_ht_init(NULL);
		metrictree_gen(tree, labels_list, mqc->groupkey, res_hash, labels_count, mqc->opval, mqc);
		labels_list->key = new_name;
		labels_list->key_len = strlen(new_name);

		int64_t ttl = get_ttl(NULL);

		uint64_t value = 0;
		double dvalue = 0;
		int type = DATATYPE_UINT;
		uint64_t res_count = alligator_ht_count(res_hash);
		int func = mqc->func;

		action_node *an = NULL;
		if (res_count && action_name)
			an = action_get(action_name);

		if (res_count && (func == QUERY_FUNC_PRESENT))
		{
			value = res_count > 0 ? 1 : 0;
		}
		else if (res_count && (func == QUERY_FUNC_ABSENT))
		{
			value = res_count > 0 ? 0 : 1;
		}
		else if (res_count && (func == QUERY_FUNC_COUNT))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_count, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			return;
		}
		else if (res_count && (func == QUERY_FUNC_SUM))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_sum, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			return;
		}
		else if (res_count && (func == QUERY_FUNC_MIN))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_min, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			return;
		}
		else if (res_count && (func == QUERY_FUNC_MAX))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			//alligator_ht_foreach_arg(res_hash, metric_gen_foreach_max, new_name);
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_max, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			labels_head_free(labels_list);
			return;
		}
		else if (res_count && (func == QUERY_FUNC_AVG))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_avg, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			return;
		}
		else if (res_count && (func == QUERY_FUNC_NONE))
		{
			query_pass qp;
			qp.new_name = new_name;
			qp.an = an;
			qp.mqc = mqc;
			qp.action_need_run = 0;
			alligator_ht_foreach_arg(res_hash, metric_gen_foreach_none, &qp);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			if (qp.action_need_run && an)
				action_namespaced_run(action_name, an->name, NULL);
			return;
		}
		else if (!res_count && (func == QUERY_FUNC_COUNT))
		{
			// Important! For query{} internal count() requests we should still materialize the target metric with original selector labels when nothing matched.
			alligator_ht *duplabels = labels_dup(mqc->lbl);
			metric_add(new_name, duplabels, &value, DATATYPE_UINT, ac->system_carg);
			alligator_ht_done(res_hash);
			free(res_hash);
			labels_head_free(labels_list);
			return;
		}

		// check expr
		if (!query_struct_check_expr(mqc->op, value, mqc->opval))
		{
			alligator_ht_forfree(res_hash, metric_gen_foreach_free_res);
			labels_head_free(labels_list);
			return;
		}

		if (type == DATATYPE_UINT)
			metric_upsert(tree, labels_list, type, &value, expiretree, ttl, 0, ns, 0);
		else if (type == DATATYPE_DOUBLE)
			metric_upsert(tree, labels_list, type, &dvalue, expiretree, ttl, 0, ns, 0);
		else
			labels_head_free(labels_list);

		alligator_ht_forfree(res_hash, metric_gen_foreach_free_res);
	}
}
