#include "main.h"
#include "metric/metric_types.h"
#include "metric/metrictree.h"
#include "metric/expiretree.h"
#include "metric/labels.h"
#include "metric/namespace.h"
#include "query/promql.h"
#include "common/logs.h"
#include "common/numeric.h"
#include <inttypes.h>
#include <limits.h>
#include <stdlib.h>
#include <math.h>
#include "common/pcre2_local.h"
//#define EXPIRE_DEFAULT_SECONDS 300

/* Nest covers every metrictree rwlock hold on this thread. log_channel_account
   skips metric_update while nest > 0 so serialize cannot wrlock the same tree. */
static __thread int metrictree_lock_nest;

void metrictree_rdlock(metric_tree *tree)
{
	++metrictree_lock_nest;
	pthread_rwlock_rdlock(tree->rwlock);
}

void metrictree_wrlock(metric_tree *tree)
{
	++metrictree_lock_nest;
	pthread_rwlock_wrlock(tree->rwlock);
}

void metrictree_unlock(metric_tree *tree)
{
	pthread_rwlock_unlock(tree->rwlock);
	if (metrictree_lock_nest > 0)
		--metrictree_lock_nest;
}

int metrictree_lock_held(void)
{
	return metrictree_lock_nest > 0;
}

int is_red ( metric_node *node )
{
	return node != NULL && node->color == RED;
}

metric_node *metric_single ( metric_node *root, int dir )
{
	metric_node *save = root->child[!dir];
 
	root->child[!dir] = save->child[dir];
	save->child[dir] = root;
 
	root->color = RED;
	save->color = BLACK;
 
	return save;
}
 
metric_node *metric_double ( metric_node *root, int dir )
{
	root->child[!dir] = metric_single ( root->child[!dir], !dir );
	return metric_single ( root, dir );
}

metric_node *make_node (metric_tree *tree, labels_t *labels, int8_t type, void *value, expire_tree *expiretree, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	metric_node *rn = calloc(1, sizeof *rn);

	if ( rn != NULL )
	{
		labels_cache_fill(labels, tree);
		rn->labels = labels;
		rn->color = RED;
		rn->type = type;
		rn->sample_ts_ms = sample_ts_ms;
		rn->sample_ts_set = sample_ts_set;

		if (type == DATATYPE_INT)
			rn->i = *(int64_t*)value;
		else if (type == DATATYPE_UINT)
			rn->u = *(uint64_t*)value;
		else if (type == DATATYPE_DOUBLE)
			/* NaN and infinities are valid Prometheus values. */
			rn->d = *(double*)value;
	}
	return rn;
}


static metric_node *metric_find_locked(metric_tree *tree, labels_t *labels)
{
	if (!tree || !tree->root)
		return NULL;

	metric_node *x = tree->root;
	while (x)
	{
		int rc1 = labels_cmp(tree->sort_plan, x->labels, labels);
		if (rc1 > 0)
			x = x->child[LEFT];
		else if (rc1 < 0)
			x = x->child[RIGHT];
		else
			return x;
	}
	return NULL;
}

/* Caller holds tree->rwlock. */
static metric_node *metric_insert_locked(metric_tree *tree, labels_t *labels, int8_t type, void *value, expire_tree *expiretree, int64_t ttl, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	metric_node *ret = NULL;
	if ( tree->root == NULL )
	{
		tree->root = ret = make_node(tree, labels, type, value, expiretree, sample_ts_ms, sample_ts_set);
		tree->count++;
		if (tree->root == NULL)
			return NULL;
	}
	else
	{
		/* RB sentinel: heap avoids stack faults when caller stack is already deep (e.g. unit tests). */
		metric_node *head = calloc(1, sizeof(*head));
		if (!head)
			return NULL;
		metric_node *g, *t;
		metric_node *p, *q;
		int dir = 0, last = 0;
	
		t = head;
		g = p = NULL;
		q = t->child[RIGHT] = tree->root;
		int flag = 0;
	
		for (;;) 
		{
			if ( q == NULL )
			{
				p->child[dir] = q = ret = make_node(tree, labels, type, value, expiretree, sample_ts_ms, sample_ts_set);
				tree->count++;
				flag = 1;
				if ( q == NULL ) {
					free(head);
					return NULL;
				}
			}
			else if ( is_red ( q->child[LEFT] ) && is_red ( q->child[RIGHT] ) ) 
			{
				q->color = RED;
				q->child[LEFT]->color = BLACK;
				q->child[RIGHT]->color = BLACK;
			}
			else
			{
			}
			if ( is_red ( q ) && is_red ( p ) ) 
			{
				int dir2 = t->child[RIGHT] == g;
	
				if ( q == p->child[last] )
					t->child[dir2] = metric_single ( g, !last );
				else
					t->child[dir2] = metric_double ( g, !last );
			}
			if (flag)
				break;
	
			last = dir;
			dir = labels_cmp(tree->sort_plan, labels, q->labels) > 0;
	
			if ( g != NULL )
				t = g;
			g = p, p = q;
			q = q->child[dir];
		}
		tree->root = head->child[RIGHT];
		free(head);
	}
	tree->root->color = BLACK;

	r_time time = setrtime();

	expire_arm(expiretree, time.sec+ttl, ret);
	return ret;
}

metric_node* metric_insert (metric_tree *tree, labels_t *labels, int8_t type, void* value, expire_tree *expiretree, int64_t ttl)
{
	metrictree_wrlock(tree);
	metric_node *ret = metric_insert_locked(tree, labels, type, value, expiretree, ttl, 0, 0);
	metrictree_unlock(tree);
	return ret;
}

metric_node *metric_upsert_ts(metric_tree *tree, labels_t *labels, int8_t type, void *value, expire_tree *expiretree, int64_t ttl, int add, namespace_struct *ns, int bypass_max_series, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	/* Hold the write lock from the lookup through the value/expire update.
	   expire_purge frees the node; a find that drops the lock first leaves
	   metric_set/metric_gset writing a freed metric back into the expire tree. */
	metrictree_wrlock(tree);
	metric_node *mnode = metric_find_locked(tree, labels);
	if (mnode)
	{
		int applied = add
			? metric_gset_ts(mnode, type, value, expiretree, ttl, sample_ts_ms, sample_ts_set)
			: metric_set_ts(mnode, type, value, expiretree, ttl, sample_ts_ms, sample_ts_set);
		metrictree_unlock(tree);
		labels_head_free(labels);
		/* Out-of-order sample: value not applied, report rejection. */
		return applied ? mnode : NULL;
	}

	if (!bypass_max_series && ns && ns->max_series > 0 && tree->count >= (int64_t)ns->max_series) {
		__atomic_fetch_add(&ns->series_dropped, 1, __ATOMIC_RELAXED);
		metrictree_unlock(tree);
		labels_head_free(labels);
		return NULL;
	}

	mnode = metric_insert_locked(tree, labels, type, value, expiretree, ttl, sample_ts_ms, sample_ts_set);
	metrictree_unlock(tree);
	return mnode;
}

metric_node *metric_upsert(metric_tree *tree, labels_t *labels, int8_t type, void *value, expire_tree *expiretree, int64_t ttl, int add, namespace_struct *ns, int bypass_max_series)
{
	return metric_upsert_ts(tree, labels, type, value, expiretree, ttl, add, ns, bypass_max_series, 0, 0);
}

/* expire_locked: caller already holds expiretree->rwlock (the purge does). */
static int metric_delete_inner (metric_tree *tree, labels_t *labels, expire_tree *expiretree, int expire_locked)
{
	int ret = 0;
	if ( tree->root != NULL ) 
	{
		metric_node *head = calloc(1, sizeof(*head));
		if (!head)
			return 0;
		metric_node *q, *p, *g;
		metric_node *f = NULL;
		int dir = 1;
 
		q = head;
		g = p = NULL;
		q->child[RIGHT] = tree->root;
 
		while ( q->child[dir] != NULL )
		{
			int last = dir;
 
			g = p, p = q;
			q = q->child[dir];
			dir = labels_cmp(tree->sort_plan, labels, q->labels) > 0;

			if ( !labels_cmp(tree->sort_plan, q->labels, labels) )
				f = q;
 
			if ( !is_red ( q ) && !is_red ( q->child[dir] ) ) {
				if ( is_red ( q->child[!dir] ) )
					p = p->child[last] = metric_single ( q, dir );
				else if ( !is_red ( q->child[!dir] ) ) {
					metric_node *s = p->child[!last];
 

					if ( s != NULL ) {
						if ( !is_red ( s->child[!last] ) && !is_red ( s->child[last] ) ) {
							p->color = BLACK;
							s->color = RED;
							q->color = RED;
						}
						else {
							int dir2 = g->child[RIGHT] == p;
 
							if ( is_red ( s->child[last] ) )
								g->child[dir2] = metric_double ( p, last );
							else if ( is_red ( s->child[!last] ) )
								g->child[dir2] = metric_single ( p, last );
 
							q->color = g->child[dir2]->color = RED;
							g->child[dir2]->child[LEFT]->color = BLACK;
							g->child[dir2]->child[RIGHT]->color = BLACK;
						}
					}
				}
			}
		}
 
		if ( f != NULL )
		{

			if ( f == q )
			{
				/* Matched node is the node physically removed: drop its single
				   expire entry and free it. No reinsert (would dangle onto freed memory). */
				if (expire_locked)
					expire_forget_locked(expiretree, q);
				else
					expire_forget(expiretree, q);
				tree->count--;
				/* Detach before labels_free: a sweep may be reading this node. */
				quantile_window_detach(q);
				labels_free(q->labels, tree);
				if (q->percentile_buf)
					free_percentile_buffer(q->percentile_buf);
				p->child[p->child[RIGHT] == q] = q->child[q->child[LEFT] == NULL];
				free ( q );
				ret = 1;
			}
			else
			{
				/* q's content moves into f (RB delete: found node f, physical
				   removal of successor/leaf q). Expire tree keys are tied to the
				   metric pointer, so delete both entries and reinsert f with q's
				   key. Labels alone are not enough — value/type must move too,
				   otherwise the surviving metric keeps the deleted node's sample. */
				int64_t q_key = q->expire_node ? q->expire_node->key : 0;
				if (expire_locked)
				{
					expire_forget_locked(expiretree, q);
					expire_arm_locked(expiretree, q_key, f);
				}
				else
				{
					expire_forget(expiretree, q);
					expire_arm(expiretree, q_key, f);
				}
				tree->count--;
				/* Detach before labels_free: a sweep may be reading either node. */
				quantile_window_detach(f);
				quantile_window_detach(q);
				labels_free(f->labels, tree);
				if (f->percentile_buf)
					free_percentile_buffer(f->percentile_buf);
				f->labels = q->labels;
				f->type = q->type;
				f->list_len = q->list_len;
				f->enabled = q->enabled;
				f->percentile_buf = q->percentile_buf;
				f->u = q->u; /* bit-exact union copy (d/i/s/list share storage) */
				f->sample_ts_ms = q->sample_ts_ms;
				f->sample_ts_set = q->sample_ts_set;
				q->percentile_buf = NULL;
				if (f->percentile_buf && f->percentile_buf->window_sec > 0 &&
					f->percentile_buf->ns)
					quantile_window_register(f->percentile_buf->ns, f);
				//q->s = NULL;
				//q->list = NULL;
				p->child[p->child[RIGHT] == q] = q->child[q->child[LEFT] == NULL];
				free ( q );
				ret = 1;
			}
		}
 
		tree->root = head->child[RIGHT];
		free(head);
		if ( tree->root != NULL )
			tree->root->color = BLACK;
	}

	return ret;
}

int metric_delete (metric_tree *tree, labels_t *labels, expire_tree *expiretree)
{
	metrictree_wrlock(tree);
	int ret = metric_delete_inner(tree, labels, expiretree, 0);
	metrictree_unlock(tree);
	return ret;
}

int metric_delete_locked (metric_tree *tree, labels_t *labels, expire_tree *expiretree)
{
	return metric_delete_inner(tree, labels, expiretree, 1);
}

static void metric_refresh_expire(metric_node *mnode, expire_tree *expiretree, int64_t ttl)
{
	r_time time = setrtime();
	int64_t new_key = (int64_t)time.sec + ttl;
	/* Expiry uses second resolution; re-arming is redundant if the key is unchanged. */
	if (mnode->expire_node && mnode->expire_node->key == new_key)
		return;
	/*
	 * Never-expire sentinel (INT64_MAX-UINT32_MAX): key still advances by 1s on
	 * every write, which churns the far list for hot flush paths (oplog counters).
	 * Keep the existing far key while it remains in the future.
	 */
	if (ttl >= (INT64_MAX - (int64_t)UINT32_MAX) && mnode->expire_node &&
	    mnode->expire_node->key > (int64_t)time.sec)
		return;
	expire_arm(expiretree, new_key, mnode);
}

static int metric_sample_ts_accept(metric_node *mnode, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	/* No timestamp supplied: the new sample is timestamp-less, so drop any
	   previously stored sample timestamp. Keeping it would re-export a stale
	   timestamp for every later native/statsd update. */
	if (!sample_ts_set)
	{
		mnode->sample_ts_ms = 0;
		mnode->sample_ts_set = 0;
		return 1;
	}
	/* Older samples never overwrite a newer sample for the same series. */
	if (mnode->sample_ts_set && sample_ts_ms < mnode->sample_ts_ms)
		return 0;
	mnode->sample_ts_ms = sample_ts_ms;
	mnode->sample_ts_set = 1;
	return 1;
}

static double metric_node_as_double(metric_node *mnode)
{
	if (mnode->type == DATATYPE_INT)
		return (double)mnode->i;
	if (mnode->type == DATATYPE_UINT)
		return (double)mnode->u;
	if (mnode->type == DATATYPE_DOUBLE)
		return mnode->d;
	return 0.0;
}

/* Accumulate `value` into `mnode` with explicit promotion rules. Integral
   values stay integral while the result is representable; otherwise the
   series is promoted to double (documented precision loss beyond 2^53). */
static void metric_node_accumulate(metric_node *mnode, int8_t type, void *value)
{
	if (type == DATATYPE_INT)
	{
		int64_t add = *(int64_t *)value;
		if (mnode->type == DATATYPE_INT)
		{
			int64_t sum;
			if (!metric_add_overflow_i64(mnode->i, add, &sum))
			{
				mnode->i = sum;
				return;
			}
			mnode->type = DATATYPE_DOUBLE;
			mnode->d = (double)mnode->i + (double)add;
			return;
		}
		if (mnode->type == DATATYPE_UINT)
		{
			if (add >= 0)
			{
				uint64_t sum;
				if (!metric_add_overflow_u64(mnode->u, (uint64_t)add, &sum))
				{
					mnode->u = sum;
					return;
				}
			}
			mnode->type = DATATYPE_DOUBLE;
			mnode->d = (double)mnode->u + (double)add;
			return;
		}
		mnode->type = DATATYPE_DOUBLE;
		mnode->d = metric_node_as_double(mnode) + (double)add;
		return;
	}
	if (type == DATATYPE_UINT)
	{
		uint64_t add = *(uint64_t *)value;
		if (mnode->type == DATATYPE_UINT)
		{
			uint64_t sum;
			if (!metric_add_overflow_u64(mnode->u, add, &sum))
			{
				mnode->u = sum;
				return;
			}
			mnode->type = DATATYPE_DOUBLE;
			mnode->d = (double)mnode->u + (double)add;
			return;
		}
		if (mnode->type == DATATYPE_INT)
		{
			if (mnode->i >= 0 && add <= (uint64_t)INT64_MAX)
			{
				int64_t sum;
				if (!metric_add_overflow_i64(mnode->i, (int64_t)add, &sum))
				{
					mnode->i = sum;
					return;
				}
			}
			mnode->type = DATATYPE_DOUBLE;
			mnode->d = (double)mnode->i + (double)add;
			return;
		}
		mnode->type = DATATYPE_DOUBLE;
		mnode->d = metric_node_as_double(mnode) + (double)add;
		return;
	}
	if (type == DATATYPE_DOUBLE)
	{
		double add = *(double *)value;
		mnode->d = metric_node_as_double(mnode) + add;
		mnode->type = DATATYPE_DOUBLE;
		return;
	}
}

int metric_gset_ts(metric_node *mnode, int8_t type, void* value, expire_tree *expiretree, int64_t ttl, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	if (!metric_sample_ts_accept(mnode, sample_ts_ms, sample_ts_set))
		return 0;

	metric_node_accumulate(mnode, type, value);
	metric_refresh_expire(mnode, expiretree, ttl);
	return 1;
}

int metric_set_ts(metric_node *mnode, int8_t type, void* value, expire_tree *expiretree, int64_t ttl, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	if (!metric_sample_ts_accept(mnode, sample_ts_ms, sample_ts_set))
		return 0;

	mnode->type = type;
	if (type == DATATYPE_INT)
		mnode->i = *(int64_t*)value;
	else if (type == DATATYPE_UINT)
		mnode->u = *(uint64_t*)value;
	else if (type == DATATYPE_DOUBLE)
		mnode->d = *(double*)value;

	metric_refresh_expire(mnode, expiretree, ttl);
	return 1;
}

void metric_gset(metric_node *mnode, int8_t type, void* value, expire_tree *expiretree, int64_t ttl)
{
	metric_gset_ts(mnode, type, value, expiretree, ttl, 0, 0);
}

void metric_set(metric_node *mnode, int8_t type, void* value, expire_tree *expiretree, int64_t ttl)
{
	metric_set_ts(mnode, type, value, expiretree, ttl, 0, 0);
}

void metrictree_show(metric_node *x)
{
	labels_print(x->labels, 0);
	glog(L_TRACE, "\n");
	if ( x->child[LEFT] )
		metrictree_show(x->child[LEFT]);
	if ( x->child[RIGHT] )
		metrictree_show(x->child[RIGHT]);
}

void metric_show ( metric_tree *tree )
{
	metrictree_rdlock(tree);
	if ( tree && tree->root )
		metrictree_show(tree->root);
	metrictree_unlock(tree);
}


uint64_t metrictree_build(metric_node *x, uint64_t l, string *s)
{
	l++;

	if ( x->child[LEFT] )
		l = metrictree_build(x->child[LEFT], l++, s);

	//labels_print(x->labels, l);
	labels_cat(x->labels, l, s, x->expire_node->key, x->color);

	if ( x->child[RIGHT] )
		l = metrictree_build(x->child[RIGHT], l++, s);
	l--;

	return l;
}

void metric_build (char *namespace, string *s)
{
	extern aconf *ac;
	metric_tree *tree = ac->nsdefault->metrictree;
	if (!namespace)
		tree = ac->nsdefault->metrictree;
	else
		return;

	if ( tree && tree->root )
	{
		metrictree_rdlock(tree);
		metrictree_build(tree->root, -1, s);
		metrictree_unlock(tree);
	}
}

typedef struct metrictree_family_seen
{
	tommy_node node;
	char *key;
} metrictree_family_seen;

static int metrictree_family_seen_compare(const void *arg, const void *obj)
{
	return strcmp((const char *)arg, ((const metrictree_family_seen *)obj)->key);
}

static int metrictree_family_seen_add(alligator_ht *seen, const char *family)
{
	metrictree_family_seen *node;
	uint32_t hash;

	if (!seen || !family)
		return 1;
	hash = tommy_strhash_u32(0, family);
	if (alligator_ht_search(seen, metrictree_family_seen_compare, family, hash))
		return 0;
	node = calloc(1, sizeof(*node));
	if (!node)
		return 1;
	node->key = strdup(family);
	if (!node->key)
	{
		free(node);
		return 1;
	}
	alligator_ht_insert(seen, &node->node, node, hash);
	return 1;
}

static void metrictree_family_seen_free_foreach(void *funcarg, void *arg)
{
	(void)funcarg;
	metrictree_family_seen *node = arg;
	free(node->key);
	free(node);
}

void metrictree_str_build(metric_node *x, string *str, namespace_struct *ns, char *last_family, size_t last_family_size, alligator_ht *emitted_families, int openmetrics)
{
	if ( x->child[LEFT] )
		metrictree_str_build(x->child[LEFT], str, ns, last_family, last_family_size, emitted_families, openmetrics);

	labels_t *labels = x->labels;
	char family_buf[256];
	metric_family_metadata *meta = NULL;
	const char *family_name = prom_family_exposition_resolve(ns, labels->key, &meta, family_buf, sizeof(family_buf));
	size_t family_name_len = strlen(family_name);

	int emit_headers = (!last_family[0] || strcmp(last_family, family_name)) &&
	                   metrictree_family_seen_add(emitted_families, family_name);
	if (emit_headers)
	{
		string_cat(str, "# HELP ", 7);
		string_cat(str, (char *)family_name, family_name_len);
		string_cat(str, " ", 1);
		if (meta && meta->help)
			prom_help_escape_and_cat(str, meta->help);
		else
			string_cat(str, (char *)family_name, family_name_len);
		string_cat(str, "\n", 1);

		string_cat(str, "# TYPE ", 7);
		string_cat(str, (char *)family_name, family_name_len);
		string_cat(str, " ", 1);
		const char *metric_type = prom_type_exposition_keyword(meta ? meta->type : METRIC_TYPE_UNTYPED, openmetrics);
		string_cat(str, (char *)metric_type, strlen(metric_type));
		string_cat(str, "\n", 1);

		strlcpy(last_family, family_name, last_family_size);
	}

	string_cat(str, labels->key, labels->key_len);

	int quotes_open = 0;
	int quotes_close = 0;
	labels = labels->next;
	while (labels)
	{
		if (!labels->key)
		{
			labels = labels->next;
			continue;
		}

		if (!quotes_open)
		{
			string_cat(str, "{", 1);
			quotes_open = 1;
		}
		else
			string_cat(str, ",", 1);
		string_cat(str, labels->name, labels->name_len);
		string_cat(str, "=\"", 2);
		string_cat_label_value(str, labels->key, labels->key_len);
		string_cat(str, "\"", 1);

		labels = labels->next;
	}

	if (quotes_open && !quotes_close)
		string_cat(str, "}", 1);

	string_cat(str, " ", 1);

	int8_t type = x->type;
	if (type == DATATYPE_INT)
		string_int(str, x->i);
	else if (type == DATATYPE_UINT)
		string_uint(str, x->u);
	else if (type == DATATYPE_DOUBLE)
		string_double(str, x->d);
	if (x->sample_ts_set)
	{
		char ts[METRIC_NUMBER_MAX_TEXT];
		string_cat(str, " ", 1);
		string_cat(str, ts, metric_timestamp_format(ts, sizeof(ts), x->sample_ts_ms, openmetrics));
	}
	string_cat(str, "\n", 1);

	if ( x->child[RIGHT] )
		metrictree_str_build(x->child[RIGHT], str, ns, last_family, last_family_size, emitted_families, openmetrics);
}

static int carg_has_scrape_transforms(context_arg *carg)
{
	if (!carg)
		return 0;
	if (carg->labels && alligator_ht_count(carg->labels))
		return 1;
	if (carg->metricstransform)
		return 1;
	if (carg->metric_name_transform_pattern && carg->metric_name_transform_replacement)
		return 1;
	return 0;
}

static void metrictree_str_build_serialize(metric_node *x, serializer_context *sc)
{
	if (x->child[LEFT])
		metrictree_str_build_serialize(x->child[LEFT], sc);
	metric_node_serialize(x, sc);
	if (x->child[RIGHT])
		metrictree_str_build_serialize(x->child[RIGHT], sc);
}

void metric_str_build (char *namespace, string *str, int openmetrics, context_arg *carg)
{
	extern aconf *ac;

	namespace_struct *ns = get_namespace_or_null(namespace);
	if (!ns)
		return;
	metric_tree *tree = ns->metrictree;

	if (tree && tree->root)
	{
		metrictree_rdlock(tree);
		if (carg_has_scrape_transforms(carg))
		{
			action_node an_stack;
			action_node_bind_carg_transforms(&an_stack, carg);
			serializer_context *sc = serializer_init(METRIC_SERIALIZER_OPENMETRICS, str, 0, NULL, NULL, &an_stack, ns);
			if (sc)
			{
				sc->openmetrics = openmetrics;
				metrictree_str_build_serialize(tree->root, sc);
				serializer_free(sc);
			}
			if (carg)
				carg->metric_name_transform_compiled = an_stack.metric_name_transform_compiled;
		}
		else
		{
			char last_family[256] = "";
			alligator_ht *emitted_families = alligator_ht_init(NULL);
			metrictree_str_build(tree->root, str, ns, last_family, sizeof(last_family), emitted_families, openmetrics);
			if (emitted_families)
			{
				alligator_ht_foreach_arg(emitted_families, metrictree_family_seen_free_foreach, NULL);
				alligator_ht_done(emitted_families);
				free(emitted_families);
			}
		}
		static const char exposed_help[] = "# HELP alligator_metrics_exposed_total Number of metric series exposed by this endpoint.\n";
		static const char exposed_type[] = "# TYPE alligator_metrics_exposed_total gauge\n";
		string_cat(str, (char *)exposed_help, sizeof(exposed_help) - 1);
		string_cat(str, (char *)exposed_type, sizeof(exposed_type) - 1);
		string_cat(str, "alligator_metrics_exposed_total ", 32);
		string_int(str, (tree->count + 1));
		string_cat(str, "\n", 1);
		metrictree_unlock(tree);
	}
}

/* Name is the primary BST key. After the first exact-name hit, descendants may
 * still include other metric names. Re-check the name on every node; when a
 * name filter is set, prune branches that cannot contain the target name.
 * __name__=~ / !~ cannot use the BST: walk the whole tree and test each name. */
static int metrictree_query_name_ok(labels_t *node_labels, labels_t *query_labels, metric_query_context *mqc)
{
	if (mqc && mqc->name_re_invalid)
		return 0;
	if (mqc && mqc->name_re)
	{
		pcre2_code *re = mqc->name_re;
		const char *n = (node_labels && node_labels->key) ? node_labels->key : "";
		pcre2_match_data *md = pcre2_local_match_data(re);
		int rc = md ? pcre2_local_match(re, md, NULL, 0, n, strlen(n), 0, 0) : PCRE2_ERROR_NOMATCH;
		pcre2_local_match_data_free(md);
		int matched = rc >= 0;
		return mqc->name_re_neg ? !matched : matched;
	}
	if (!query_labels || !query_labels->key_len)
		return 1;
	return metric_name_match(node_labels, query_labels) == 0;
}

static int metrictree_query_uses_regex(metric_query_context *mqc)
{
	return mqc && (mqc->name_re || mqc->name_re_invalid);
}

int metric_selector_match(sortplan *sort_plan, labels_t *node_labels, labels_t *query_labels, size_t labels_count, metric_query_context *mqc)
{
	if (!sort_plan || !node_labels || !query_labels || !mqc)
		return 0;
	if (!metrictree_query_name_ok(node_labels, query_labels, mqc))
		return 0;
	return !labels_match(sort_plan, node_labels, query_labels, labels_count);
}

void metrictree_gen_scan(metric_node *x, sortplan* sort_plan, labels_t* labels, string *groupkey, alligator_ht *hash, size_t labels_count, double opval, metric_query_context *mqc)
{
	if (!x)
		return;

	if (metrictree_query_uses_regex(mqc))
	{
		if (metrictree_query_name_ok(x->labels, labels, mqc) && !labels_match(sort_plan, x->labels, labels, labels_count))
			labels_gen_metric(x->labels, 0, x, groupkey, hash, opval);
		metrictree_gen_scan(x->child[LEFT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		metrictree_gen_scan(x->child[RIGHT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		return;
	}

	int rc = (labels && labels->key_len) ? metric_name_match(x->labels, labels) : 0;

	if ((!labels || !labels->key_len || !rc) && !labels_match(sort_plan, x->labels, labels, labels_count))
		labels_gen_metric(x->labels, 0, x, groupkey, hash, opval);

	if (labels && labels->key_len)
	{
		if (rc > 0)
			metrictree_gen_scan(x->child[LEFT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		else if (rc < 0)
			metrictree_gen_scan(x->child[RIGHT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		else
		{
			metrictree_gen_scan(x->child[LEFT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
			metrictree_gen_scan(x->child[RIGHT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		}
		return;
	}

	metrictree_gen_scan(x->child[LEFT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
	metrictree_gen_scan(x->child[RIGHT], sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
}

void metrictree_gen(metric_tree *tree, labels_t* labels, string *groupkey, alligator_ht *hash, size_t labels_count, double opval, metric_query_context *mqc)
{
	metrictree_rdlock(tree);
	if (metrictree_query_uses_regex(mqc))
	{
		if (!mqc->name_re_invalid)
			metrictree_gen_scan(tree->root, tree->sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
		metrictree_unlock(tree);
		return;
	}

	metric_node *x = tree->root;
	while (x)
	{
		int rc1 = metric_name_match(x->labels, labels);
		if ( rc1 > 0 )
			x = x->child[LEFT];
		else if ( rc1 < 0 )
			x = x->child[RIGHT];
		else
		{
			if (!labels_match(tree->sort_plan, x->labels, labels, labels_count))
				labels_gen_metric(x->labels, 0, x, groupkey, hash, opval);
			metrictree_gen_scan(x->child[LEFT], tree->sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
			metrictree_gen_scan(x->child[RIGHT], tree->sort_plan, labels, groupkey, hash, labels_count, opval, mqc);
			break;
		}
	}
	metrictree_unlock(tree);
}

void metrictree_serialize_query_node(metric_node *x, sortplan *sort_plan, labels_t* labels, string *groupkey, serializer_context *sc, size_t labels_count, metric_query_context *mqc)
{
	if (!x)
		return;

	size_t cap = 32;
	size_t sp = 0;
	metric_node **stack = malloc(cap * sizeof(*stack));
	if (!stack)
		return;

	stack[sp++] = x;

	while (sp > 0) {
		metric_node *n = stack[--sp];
		int regex = metrictree_query_uses_regex(mqc);
		int rc = (!regex && labels && labels->key_len) ? metric_name_match(n->labels, labels) : 0;

		if (metrictree_query_name_ok(n->labels, labels, mqc) && !labels_match(sort_plan, n->labels, labels, labels_count))
			metric_node_serialize(n, sc);

		int visit_left = 1;
		int visit_right = 1;
		if (!regex && labels && labels->key_len)
		{
			if (rc > 0)
				visit_right = 0;
			else if (rc < 0)
				visit_left = 0;
		}

		if (visit_right && n->child[RIGHT]) {
			if (sp >= cap) {
				size_t ncap = cap * 2;
				metric_node **ns = realloc(stack, ncap * sizeof(*stack));
				if (!ns) {
					free(stack);
					return;
				}
				stack = ns;
				cap = ncap;
			}
			stack[sp++] = n->child[RIGHT];
		}
		if (visit_left && n->child[LEFT]) {
			if (sp >= cap) {
				size_t ncap = cap * 2;
				metric_node **ns = realloc(stack, ncap * sizeof(*stack));
				if (!ns) {
					free(stack);
					return;
				}
				stack = ns;
				cap = ncap;
			}
			stack[sp++] = n->child[LEFT];
		}
	}

	free(stack);
}

void metrictree_serialize_query(metric_tree *tree, labels_t* labels, string *groupkey, serializer_context *sc, size_t labels_count, metric_query_context *mqc)
{
	metrictree_rdlock(tree);
	if (metrictree_query_uses_regex(mqc))
	{
		if (!mqc->name_re_invalid)
			metrictree_serialize_query_node(tree->root, tree->sort_plan, labels, groupkey, sc, labels_count, mqc);
		metrictree_unlock(tree);
		return;
	}

	metric_node *x = tree->root;
	while (x)
	{
		int rc1 = metric_name_match(x->labels, labels);
		if ( rc1 > 0 )
			x = x->child[LEFT];
		else if ( rc1 < 0 )
			x = x->child[RIGHT];
		else
		{
			if (!labels_match(tree->sort_plan, x->labels, labels, labels_count))
				metric_node_serialize(x, sc);
			metrictree_serialize_query_node(x->child[LEFT], tree->sort_plan, labels, groupkey, sc, labels_count, mqc);
			metrictree_serialize_query_node(x->child[RIGHT], tree->sort_plan, labels, groupkey, sc, labels_count, mqc);
			break;
		}
	}
	metrictree_unlock(tree);
}

metric_node* metric_find ( metric_tree *tree, labels_t* labels )
{
	if ( !tree || !(tree->root) )
		return NULL;

	metrictree_rdlock(tree);
	metric_node *x = tree->root;
	while ( x )
	{
		int rc1 = labels_cmp(tree->sort_plan, x->labels, labels);
		if ( rc1 > 0 )
			x = x->child[LEFT];
		else if ( rc1 < 0 )
			x = x->child[RIGHT];
		else if ( !rc1 )
		{
			metrictree_unlock(tree);
			return x;
		}
		else
		{
			metrictree_unlock(tree);
			return NULL;
		}
	}
	metrictree_unlock(tree);
	return NULL;
}

void metrictree_free(metric_node *x)
{
	if ( x->child[LEFT] )
		metrictree_free(x->child[LEFT]);
	if ( x->child[RIGHT] )
		metrictree_free(x->child[RIGHT]);
	quantile_window_detach(x);
	if ( x->percentile_buf ) {
        free_percentile_buffer(x->percentile_buf);
    }
	free (x);
}

void metric_free ( metric_tree *tree )
{
	metrictree_wrlock(tree);
	if ( tree && tree->root )
		metrictree_free(tree->root);
	metrictree_unlock(tree);
}

int64_t metric_get_int(void *value, int8_t type)
{
	int64_t ret;
	if (type == DATATYPE_INT)
		ret = *(int64_t*)value;
	else if (type == DATATYPE_UINT)
		ret = *(uint64_t*)value >= (uint64_t)INT64_MAX ? INT64_MAX : (int64_t)*(uint64_t*)value;
	else if (type == DATATYPE_DOUBLE)
	{
		double d = *(double*)value;
		if (isnan(d))
			ret = 0;
		else if (d >= (double)INT64_MAX)
			ret = INT64_MAX;
		else if (d <= (double)INT64_MIN)
			ret = INT64_MIN;
		else
			ret = (int64_t)d;
	}
	else
		ret = 0;

	return ret;
}

double metric_get_double(void *value, int8_t type)
{
	if (type == DATATYPE_INT)
		return (double)*(int64_t*)value;
	if (type == DATATYPE_UINT)
		return (double)*(uint64_t*)value;
	if (type == DATATYPE_DOUBLE)
		return *(double*)value;
	return 0.0;
}

// examples for use
///	sort_plan = malloc(sizeof(*sort_plan));
///	sort_plan->plan[0] = "__name__";
///	sort_plan->size = 1;
///	tree = calloc(1, sizeof(*tree));
///	expiretree = calloc(1, sizeof(*tree));
///	
///	labels_words_hash = alligator_ht_init(NULL);
///
///	expire_purge(expiretree, 100000000000000);
///	//metric_build(tree);
///	//metric_free(tree);
///	//expire_insert(expiretree, 1, 0);
///	//expire_build(expiretree);
///	//metric_build(tree);
///
///	string *str = string_init(10000000);
///	metric_str_build(tree, str);
///	printf("%s\n", str->s);
///
///	expire_purge(expiretree, 100000000);
///	expire_free(expiretree);
