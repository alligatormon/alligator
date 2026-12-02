#pragma once
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <stdlib.h>
#include <ctype.h>
#include <pthread.h>
#include "metric/labels.h"
#include "metric/percentile_heap.h"
#include "common/selector.h"

#define	RED	1
#define	BLACK	0
#define	RIGHT	1
#define	LEFT	0

typedef struct sortplan_collision {
	uint64_t index;
	const char *name;
	tommy_node node;
} sortplan_collision;

typedef struct sort_order_node {
	char *name;
	tommy_node node;
	uint32_t hash;
} sort_order_node;

#define SORTPLAN_MAX 65535

/*
 * The sort plan is shared by all threads of a namespace and is append-only:
 * entries [0, size) are immutable once published. `size` must be read with
 * an acquire load and written (under `lock`) with a release store.
 * Growing the plan (labels_new_plan_node) requires holding `lock`.
 */
typedef struct sortplan
{
	char *plan[SORTPLAN_MAX];
	uint64_t hash[SORTPLAN_MAX];
	uint64_t len[SORTPLAN_MAX];
	alligator_ht* check_collisions;
	size_t size;
	pthread_mutex_t lock;
} sortplan;

typedef struct labels_t
{
	char *name;
	size_t name_len;
	uint64_t name_hash;
	char *key;
	size_t key_len;
	sortplan *sort_plan;
	uint8_t allocatedname;
	uint8_t allocatedkey;
	/* If set on the first node, the first slab_nnodes labels_t are one calloc; do not free() individually. */
	void *slab_alloc;
	uint32_t slab_nnodes;

	struct labels_t *next;
} labels_t;

typedef struct labels_container
{
	char *name;
	char *key;
	uint8_t allocatedname;
	uint8_t allocatedkey;

	tommy_node node;
} labels_container;

typedef struct labels_words_cache
{
	char *w;
	size_t l;
	size_t count;

	tommy_node node;
} labels_words_cache;

typedef struct metric_family_metadata
{
	char *key;
	char *help;
	uint8_t type;

	tommy_node node;
} metric_family_metadata;

struct expire_node;
struct expire_tree;

typedef struct metric_node 
{
	union
	{
		double d;
		uint64_t u;
		int64_t i;
	};
	int16_t list_len;
	int8_t type;
	/* Optional Prometheus/OpenMetrics sample timestamp (ms since epoch).
	   Independently of expire_node->key, which is the ingestion/expiry time. */
	int64_t sample_ts_ms;
	uint8_t sample_ts_set;
	percentile_buffer *percentile_buf;

	int8_t enabled;
	struct metric_node *child[2];
	//struct metric_tree *stree;
	labels_t *labels;
	int color;
	struct expire_node *expire_node;
	/* Sliding-window quantile sweep list (delete and zero policies). */
	struct metric_node *window_next;
	struct metric_node *window_prev;
	struct namespace_struct *window_ns;
	uint8_t window_registered;
	uint8_t window_sweeping;
} metric_node;

typedef struct expire_node 
{
	int64_t key;
	metric_node *metric;
	struct expire_node *next;
	struct expire_node *prev;
	/* Which wheel list this node is linked into. */
	uint8_t level;
	uint16_t slot;
} expire_node;

typedef struct metric_tree 
{
	struct metric_node *root;
	int64_t count;
	size_t str_size;
	sortplan *sort_plan;
	alligator_ht* labels_words_hash;
	pthread_rwlock_t *rwlock;
} metric_tree;

typedef struct mapping_label
{
	char *name;
	char *key;
	struct mapping_label *next;
} mapping_label;

typedef struct mapping_metric
{
	char *metric_name;
	char *template;
	size_t template_len;
	struct mapping_metric *next;
	uint64_t match;
	size_t glob_size;
	char **glob;

	int64_t *percentile;
	int64_t percentile_size;
	/* -1 = unset → fall back to global ac->percentile_*; 0+ = explicit */
	int64_t percentile_buffer_min;
	int64_t percentile_calc_every;
	/* -1 = unset → global. 0 = legacy sample ring. >0 = sliding window seconds. */
	int64_t quantile_window;
	/* -1 = unset → global. QUANTILE_WINDOW_EMPTY_DELETE or _ZERO. */
	int8_t quantile_window_empty;
	double *bucket;
	int64_t bucket_size;
	double *le;
	int64_t le_size;

	size_t wildcard;
	mapping_label *label_head;
	mapping_label *label_tail;
} mapping_metric;

typedef struct query_struct {
	char *metric_name;
	char *key;
	double val;
	double lastvar;
	uint64_t equal_hits;
	uint64_t unequal_hits;
	double min;
	double max;
	alligator_ht *lbl;
	uint64_t count;
	tommy_node node;
} query_struct;


//void metric_add_labels5(char *name, void* value, int8_t type, char *namespace, char *name1, char *key1, char *name2, char *key2, char *name3, char *key3, char *name4, char *key4, char *name5, char *key5);
/* Thread-local nest around tree->rwlock. ALL metrictree tree->rwlock
   acquire/release MUST go through metrictree_rdlock / wrlock / unlock so
   the TLS nest stays accurate. Direct pthread_rwlock_* on a metrictree
   desyncs the nest and breaks the deadlock guard: logging must not
   metric_update while this thread holds any metrictree lock (rdlock
   cannot upgrade to wrlock). metrictree_lock_held() is that nest. */
void metrictree_rdlock(metric_tree *tree);
void metrictree_wrlock(metric_tree *tree);
void metrictree_unlock(metric_tree *tree);
int metrictree_lock_held(void);

int metric_delete (metric_tree *tree, labels_t *labels, struct expire_tree *expiretree);
/* Caller holds both the metric tree and the expire tree write locks. */
int metric_delete_locked (metric_tree *tree, labels_t *labels, struct expire_tree *expiretree);
/* Find-or-insert under one write lock. add=1 accumulates (counter), add=0 replaces.
   On update, labels is freed. On insert, the tree takes ownership of labels.
   ns may be NULL (no series cap). When ns->max_series > 0, new series past the
   cap are refused (labels freed, NULL returned) unless bypass_max_series is set
   (internal flush only — never based on metric name). */
metric_node *metric_upsert(metric_tree *tree, labels_t *labels, int8_t type, void *value, struct expire_tree *expiretree, int64_t ttl, int add, struct namespace_struct *ns, int bypass_max_series);
/* Same as metric_upsert but carries an optional sample timestamp. A sample
   older than the stored one is rejected (mnode=NULL). */
metric_node *metric_upsert_ts(metric_tree *tree, labels_t *labels, int8_t type, void *value, struct expire_tree *expiretree, int64_t ttl, int add, struct namespace_struct *ns, int bypass_max_series, int64_t sample_ts_ms, uint8_t sample_ts_set);
metric_node* metric_find(metric_tree *tree, labels_t* labels);
int64_t metric_get_int(void *value, int8_t type);
double metric_get_double(void *value, int8_t type);

/* Timestamp-aware value updates (used by ingestion and persistence).
   Return 1 when the value was applied, 0 when an out-of-order sample was
   rejected (the stored value and timestamp are left untouched). */
int metric_gset_ts(metric_node *mnode, int8_t type, void *value, struct expire_tree *expiretree, int64_t ttl, int64_t sample_ts_ms, uint8_t sample_ts_set);
int metric_set_ts(metric_node *mnode, int8_t type, void *value, struct expire_tree *expiretree, int64_t ttl, int64_t sample_ts_ms, uint8_t sample_ts_set);
void metrictree_get(metric_node *x, labels_t* labels, string *str);
void labels_gen_string(labels_t *labels, int l, string *str, metric_node *x);
void labels_free(labels_t *labels, metric_tree *metrictree);
void metric_build (char *namespace, string *s);

void labels_cache_fill(labels_t *labels, metric_tree *metrictree);
int labels_cmp(sortplan *sort_plan, labels_t *labels1, labels_t *labels2);
void labels_print(labels_t *labels, int l);
void labels_cat(labels_t *labels, int l, string *s, int64_t ttl, int color);
int labels_match(sortplan* sort_plan, labels_t *labels1, labels_t *labels2, size_t labels_count);
/* 1 when node_labels matches the instant selector in mqc. 0 is not a match.
   Same name + labels_match test as metrictree_gen_scan / metrictree_serialize_query_node. */
int metric_selector_match(sortplan *sort_plan, labels_t *node_labels, labels_t *query_labels, size_t labels_count, metric_query_context *mqc);
void labels_gen_metric(labels_t *labels_list, int l, metric_node *x, string *groupkey, alligator_ht *res_hash, double opval);
int metric_name_match(labels_t *labels1, labels_t *labels2);
void labels_head_free(labels_t *labels);
