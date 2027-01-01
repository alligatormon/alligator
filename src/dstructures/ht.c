#ifdef __linux__
/* pthread_rwlockattr_setkind_np / PTHREAD_RWLOCK_PREFER_READER_NP are
 * glibc extensions; musl does not provide them. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#endif
#include "dstructures/ht.h"
#include <unistd.h>
#include "dstructures/tommy.h"

static void alligator_ht_rwlock_init(pthread_rwlock_t *rw)
{
#if defined(__linux__) && defined(__GLIBC__)
	pthread_rwlockattr_t attr;
	if (pthread_rwlockattr_init(&attr) == 0) {
		if (pthread_rwlockattr_setkind_np(&attr, PTHREAD_RWLOCK_PREFER_READER_NP) == 0
		    && pthread_rwlock_init(rw, &attr) == 0) {
			pthread_rwlockattr_destroy(&attr);
			return;
		}
		pthread_rwlockattr_destroy(&attr);
	}
#endif
	pthread_rwlock_init(rw, NULL);
}

void* alligator_ht_init(alligator_ht *h)
{
	if (!h)
		h = calloc(1, sizeof(alligator_ht));

	if (!h->ht)
		h->ht = calloc(1, sizeof(tommy_hashdyn));

	tommy_hashdyn_init(h->ht);
	alligator_ht_rwlock_init(&h->rwlock);

	return h;
}

void *alligator_ht_search(alligator_ht *h, int (*compare_func)(const void *arg, const void *arg2), const void *key, uint32_t sum)
{
	if (!h)
		return NULL;

	if (!h->ht)
		return NULL;

	void *ret = NULL;
	pthread_rwlock_rdlock(&h->rwlock);
	ret = tommy_hashdyn_search(h->ht, compare_func, key, sum);
	pthread_rwlock_unlock(&h->rwlock);
	return ret;
}

void *alligator_ht_search_nolock(alligator_ht *h, int (*compare_func)(const void *arg, const void *arg2), const void *key, uint32_t sum)
{
	if (!h || !h->ht)
		return NULL;
	return tommy_hashdyn_search(h->ht, compare_func, key, sum);
}

void alligator_ht_insert_nolock(alligator_ht *h, alligator_ht_node *node, void *data, uint32_t sum)
{
	if (!h || !h->ht)
		return;
	tommy_hashdyn_insert(h->ht, node, data, sum);
}

void *alligator_ht_remove(alligator_ht *h, int (*compare_func)(const void *arg, const void *arg2), const char *key, uint32_t sum)
{
	if (!h)
		return NULL;

	if (!h->ht)
		return NULL;

	void *ret = NULL;
	pthread_rwlock_wrlock(&h->rwlock);
	ret = tommy_hashdyn_remove(h->ht, compare_func, key, sum);
	pthread_rwlock_unlock(&h->rwlock);
	return ret;
}

void *alligator_ht_remove_existing(alligator_ht *h, alligator_ht_node* node)
{
	void *ret = NULL;
	tommy_hashdyn_node *cur;

	if (!h || !h->ht || !node || !h->ht->bucket)
		return NULL;

	pthread_rwlock_wrlock(&h->rwlock);
	/* tommy_list_remove_existing assumes node is on this bucket. A node from
	 * another table (unit tests swap ac->aggregators) or a double-unlink hits
	 * an empty bucket with node->next == NULL and stores through NULL->prev
	 * (offset 8). */
	cur = h->ht->bucket[node->index & h->ht->bucket_mask];
	while (cur && cur != node)
		cur = cur->next;
	if (cur == node)
		ret = tommy_hashdyn_remove_existing(h->ht, node);
	pthread_rwlock_unlock(&h->rwlock);

	return ret;
}

void alligator_ht_insert(alligator_ht *h, alligator_ht_node *node, void *data, uint32_t sum)
{
	if (!h)
		return;

	if (!h->ht)
		return;

	pthread_rwlock_wrlock(&h->rwlock);
	tommy_hashdyn_insert(h->ht, node, data, sum);
	pthread_rwlock_unlock(&h->rwlock);
}

void alligator_ht_done(alligator_ht *h)
{
	if (!h)
		return;

	pthread_rwlock_wrlock(&h->rwlock);
	if (h->ht)
		tommy_hashdyn_done(h->ht);
	pthread_rwlock_unlock(&h->rwlock);

	free(h->ht);
	h->ht = NULL;
}

void alligator_ht_clear(alligator_ht *h, tommy_foreach_func *func)
{
	if (!h || !h->ht)
		return;

	pthread_rwlock_wrlock(&h->rwlock);
	if (func)
		tommy_hashdyn_foreach(h->ht, func);
	tommy_hashdyn_done(h->ht);
	tommy_hashdyn_init(h->ht);
	pthread_rwlock_unlock(&h->rwlock);
}


size_t alligator_ht_count(alligator_ht *h)
{
	size_t ret = 0;

	if (!h || !h->ht)
		return 0;

	pthread_rwlock_rdlock(&h->rwlock);
	ret = tommy_hashdyn_count(h->ht);
	pthread_rwlock_unlock(&h->rwlock);

	return ret;
}

size_t alligator_ht_memory_usage(alligator_ht *h)
{
	if (!h)
		return 0;

	return tommy_hashdyn_memory_usage(h->ht);
}

// don't run write/remove inside callback!!!
void alligator_ht_foreach_arg(alligator_ht *h, tommy_foreach_arg_func *func, void *arg)
{
	if (!h)
		return;

	if (!h->ht)
		return;

	pthread_rwlock_rdlock(&h->rwlock);
	tommy_hashdyn_foreach_arg(h->ht, func, arg);
	pthread_rwlock_unlock(&h->rwlock);
}

// don't run write/remove inside callback!!!
void alligator_ht_foreach(alligator_ht *h, tommy_foreach_func *func)
{
	if (!h)
		return;

	if (!h->ht)
		return;

	pthread_rwlock_rdlock(&h->rwlock);
	tommy_hashdyn_foreach(h->ht, func);
	pthread_rwlock_unlock(&h->rwlock);
}

void alligator_ht_forfree(alligator_ht *h, void *funcfree)
{
	if (!h)
		return;

	if (!h->ht)
		return;

	pthread_rwlock_rdlock(&h->rwlock);
	tommy_hash_forfree(h->ht, funcfree);
	pthread_rwlock_unlock(&h->rwlock);
}

uint64_t alligator_ht_strhash(const char *buf, uint32_t len, uint32_t initial) {
	return tommy_strhash_u32(initial, buf);
}

uint64_t alligator_ht_strhash_get(const char *buf) {
	return tommy_strhash_u32(0, buf);
}
