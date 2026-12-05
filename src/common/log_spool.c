#include "common/log_spool.h"
#include "common/logs.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "metric/metrictree.h"
#include "main.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern aconf *ac;

typedef struct log_spool_rec {
	struct log_spool_rec *next;
	struct log_spool_rec *prev;
	char *data;
	size_t len;
} log_spool_rec;

struct log_spool {
	log_channel *ch;
	pthread_mutex_t lock;
	log_spool_rec *mem_head;
	log_spool_rec *mem_tail;
	log_spool_rec *spill_head;
	log_spool_rec *spill_tail;
	uint64_t mem_bytes;
	uint64_t spill_bytes;
	uint64_t memory_cap;
	uint64_t disk_cap;
	uint64_t disk_bytes;
	uint64_t read_off;
	uint64_t write_off;
	unsigned threads;
	int fd;
	char *path;
	uint8_t disk_enabled;
	uint8_t need_migrate;
	uint8_t need_refill;
	uint8_t need_compact;
	uint8_t closing;
	uint8_t queued;
	uint8_t in_worker;
	uint8_t blocked_spill_large;
	unsigned pins;
	pthread_cond_t idle_cond;
	void (*drain_cb)(void *);
	void *drain_arg;
	struct log_spool *pool_next;
};

static pthread_mutex_t pool_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pool_cond = PTHREAD_COND_INITIALIZER;
static pthread_t *pool_threads;
static unsigned pool_nthreads;
static unsigned pool_wanted;
static int pool_stop;
static log_spool *pool_queue;

#define LOG_SPOOL_MAGIC "ALOGSP01"
#define LOG_SPOOL_HDR 32
#define LOG_SPOOL_DRAIN_MAX_ITERS 256

static void log_spool_pool_enqueue_locked(log_spool *sp);
static void log_spool_do_migrate(log_spool *sp);
static void log_spool_do_refill(log_spool *sp);
static void log_spool_do_compact(log_spool *sp);
static void log_spool_account_gauge(log_channel *ch, int64_t mem, int64_t disk);
static void log_spool_pin_locked(log_spool *sp);
static void log_spool_unpin(log_spool *sp);
static int log_spool_pwrite_all(int fd, const void *buf, size_t len, off_t off);
static ssize_t log_spool_pread_retry(int fd, void *buf, size_t len, off_t off);
static int log_spool_disk_append_rec_locked(log_spool *sp, log_spool_rec *r);
static uint64_t log_spool_file_size(int fd);
static uint64_t log_spool_disk_used_locked(const log_spool *sp);
static int log_spool_disk_active_locked(const log_spool *sp);

uint64_t log_spool_parse_size(const char *s)
{
	char *end = NULL;
	unsigned long long v;
	unsigned long long mul = 1;

	if (!s || !s[0])
		return 0;
	while (*s && isspace((unsigned char)*s))
		s++;
	if (!*s)
		return 0;
	v = strtoull(s, &end, 10);
	if (end == s)
		return 0;
	while (*end && isspace((unsigned char)*end))
		end++;
	if (*end == 'K' || *end == 'k')
		mul = 1024ULL;
	else if (*end == 'M' || *end == 'm')
		mul = 1024ULL * 1024ULL;
	else if (*end == 'G' || *end == 'g')
		mul = 1024ULL * 1024ULL * 1024ULL;
	else if (*end != '\0' && *end != 'B' && *end != 'b')
		return 0;
	if ((*end == 'K' || *end == 'k' || *end == 'M' || *end == 'm' ||
	     *end == 'G' || *end == 'g') && end[1]) {
		end++;
		if (*end == 'B' || *end == 'b')
			end++;
		while (*end && isspace((unsigned char)*end))
			end++;
		if (*end)
			return 0;
	}
	if (v > UINT64_MAX / mul)
		return UINT64_MAX;
	return (uint64_t)(v * mul);
}

static log_spool_rec *log_spool_rec_new(const char *data, size_t len)
{
	log_spool_rec *r = calloc(1, sizeof(*r));

	if (!r)
		return NULL;
	r->data = malloc(len);
	if (!r->data) {
		free(r);
		return NULL;
	}
	memcpy(r->data, data, len);
	r->len = len;
	return r;
}

static void log_spool_rec_free(log_spool_rec *r)
{
	if (!r)
		return;
	free(r->data);
	free(r);
}

static void log_spool_list_append(log_spool_rec **head, log_spool_rec **tail, log_spool_rec *r)
{
	r->next = NULL;
	r->prev = *tail;
	if (*tail)
		(*tail)->next = r;
	else
		*head = r;
	*tail = r;
}

static void log_spool_list_prepend(log_spool_rec **head, log_spool_rec **tail, log_spool_rec *r)
{
	r->prev = NULL;
	r->next = *head;
	if (*head)
		(*head)->prev = r;
	else
		*tail = r;
	*head = r;
}

static log_spool_rec *log_spool_list_pop_head(log_spool_rec **head, log_spool_rec **tail)
{
	log_spool_rec *r = *head;

	if (!r)
		return NULL;
	*head = r->next;
	if (*head)
		(*head)->prev = NULL;
	else
		*tail = NULL;
	r->next = NULL;
	r->prev = NULL;
	return r;
}

static void log_spool_list_free(log_spool_rec **head, log_spool_rec **tail)
{
	log_spool_rec *r;

	while ((r = log_spool_list_pop_head(head, tail)))
		log_spool_rec_free(r);
}

static int log_spool_hdr_write(log_spool *sp)
{
	unsigned char hdr[LOG_SPOOL_HDR];
	uint64_t ro = sp->read_off;
	uint64_t wo = sp->write_off;
	ssize_t n;

	memset(hdr, 0, sizeof(hdr));
	memcpy(hdr, LOG_SPOOL_MAGIC, 8);
	memcpy(hdr + 8, &ro, 8);
	memcpy(hdr + 16, &wo, 8);
	n = pwrite(sp->fd, hdr, sizeof(hdr), 0);
	return n == (ssize_t)sizeof(hdr) ? 0 : -1;
}

static uint64_t log_spool_file_size(int fd)
{
	struct stat st;

	if (fd < 0 || fstat(fd, &st) != 0 || st.st_size < 0)
		return 0;
	return (uint64_t)st.st_size;
}

static int log_spool_disk_truncate_at(log_spool *sp, uint64_t off)
{
	if (!sp || sp->fd < 0)
		return -1;
	if (off < LOG_SPOOL_HDR)
		off = LOG_SPOOL_HDR;
	if (ftruncate(sp->fd, (off_t)off) != 0)
		return -1;
	sp->write_off = off;
	if (sp->read_off > sp->write_off)
		sp->read_off = sp->write_off;
	sp->disk_bytes = sp->write_off > sp->read_off ? sp->write_off - sp->read_off : 0;
	return log_spool_hdr_write(sp);
}

/* 0 ok, -1 I/O or short read, -2 corrupt header (safe to reinit file). */
static int log_spool_hdr_read(log_spool *sp)
{
	unsigned char hdr[LOG_SPOOL_HDR];
	ssize_t n;
	uint64_t fsize;

	n = log_spool_pread_retry(sp->fd, hdr, sizeof(hdr), 0);
	if (n < 0)
		return -1;
	if (n != (ssize_t)sizeof(hdr))
		return -2;
	if (memcmp(hdr, LOG_SPOOL_MAGIC, 8) != 0)
		return -2;
	memcpy(&sp->read_off, hdr + 8, 8);
	memcpy(&sp->write_off, hdr + 16, 8);
	if (sp->write_off < LOG_SPOOL_HDR || sp->read_off < LOG_SPOOL_HDR)
		return -1;
	fsize = log_spool_file_size(sp->fd);
	if (fsize > 0 && sp->write_off > fsize) {
		glog(L_ERROR, "log_spool: clamp write_off %llu to file size %llu\n",
		    (unsigned long long)sp->write_off, (unsigned long long)fsize);
		sp->write_off = fsize;
	}
	if (sp->read_off > sp->write_off) {
		glog(L_ERROR, "log_spool: corrupt header read_off>write_off, truncating\n");
		sp->read_off = sp->write_off;
	}
	sp->disk_bytes = sp->write_off > sp->read_off ? sp->write_off - sp->read_off : 0;
	return 0;
}

static int log_spool_open_disk(log_spool *sp, const char *disk_dir, const char *name)
{
	char path[4096];
	int n;

	if (!disk_dir || !disk_dir[0] || !name || !name[0])
		return -1;
	if (mkdir(disk_dir, 0755) != 0 && errno != EEXIST) {
		glog(L_ERROR, "log_spool: mkdir %s failed: %s\n", disk_dir, strerror(errno));
		return -1;
	}
	n = snprintf(path, sizeof(path), "%s/%s.spool", disk_dir, name);
	if (n < 0 || (size_t)n >= sizeof(path))
		return -1;
	sp->path = strdup(path);
	if (!sp->path)
		return -1;
	sp->fd = open(path, O_RDWR | O_CREAT, 0644);
	if (sp->fd < 0) {
		glog(L_ERROR, "log_spool: open %s failed: %s\n", path, strerror(errno));
		free(sp->path);
		sp->path = NULL;
		return -1;
	}
	{
		int hrc = log_spool_hdr_read(sp);

		if (hrc == -2) {
			sp->read_off = LOG_SPOOL_HDR;
			sp->write_off = LOG_SPOOL_HDR;
			sp->disk_bytes = 0;
			if (ftruncate(sp->fd, LOG_SPOOL_HDR) != 0) {
				/* keep going; header write may still succeed */
			}
			if (log_spool_hdr_write(sp) != 0) {
				glog(L_ERROR, "log_spool: init header %s failed\n", path);
				close(sp->fd);
				sp->fd = -1;
				free(sp->path);
				sp->path = NULL;
				return -1;
			}
		} else if (hrc != 0) {
			glog(L_ERROR, "log_spool: read header %s failed: %s\n", path,
			    strerror(errno));
			close(sp->fd);
			sp->fd = -1;
			free(sp->path);
			sp->path = NULL;
			return -1;
		}
	}
	sp->disk_enabled = 1;
	return 0;
}

static void log_spool_call_drain(log_spool *sp)
{
	void (*cb)(void *);
	void *arg;

	pthread_mutex_lock(&sp->lock);
	cb = sp->drain_cb;
	arg = sp->drain_arg;
	pthread_mutex_unlock(&sp->lock);
	if (cb)
		cb(arg);
}

static void log_spool_pool_enqueue_locked(log_spool *sp)
{
	if (!sp || sp->closing || sp->queued || sp->in_worker)
		return;
	sp->queued = 1;
	sp->pool_next = pool_queue;
	pool_queue = sp;
	pthread_cond_signal(&pool_cond);
}

static void log_spool_request_work(log_spool *sp, int migrate, int refill, int compact)
{
	pthread_mutex_lock(&pool_lock);
	pthread_mutex_lock(&sp->lock);
	if (migrate)
		sp->need_migrate = 1;
	if (refill)
		sp->need_refill = 1;
	if (compact)
		sp->need_compact = 1;
	if (!sp->closing)
		log_spool_pool_enqueue_locked(sp);
	pthread_mutex_unlock(&sp->lock);
	pthread_mutex_unlock(&pool_lock);
}

static int log_spool_pwrite_all(int fd, const void *buf, size_t len, off_t off)
{
	const unsigned char *p = buf;
	size_t done = 0;

	while (done < len) {
		ssize_t n = pwrite(fd, p + done, len - done, off + (off_t)done);

		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return -1;
		done += (size_t)n;
	}
	return 0;
}

static ssize_t log_spool_pread_retry(int fd, void *buf, size_t len, off_t off)
{
	ssize_t n;

	for (;;) {
		n = pread(fd, buf, len, off);
		if (n >= 0 || errno != EINTR)
			return n;
	}
}

/* Like pwrite_all: read exactly len bytes or fail (0 at EOF is incomplete). */
static int log_spool_pread_all(int fd, void *buf, size_t len, off_t off)
{
	size_t done = 0;

	while (done < len) {
		ssize_t n;

		n = log_spool_pread_retry(fd, (char *)buf + done, len - done,
		    off + (off_t)done);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return -1;
		}
		if (n == 0)
			return done ? -1 : 0;
		done += (size_t)n;
	}
	return 0;
}

/* Caller must hold sp->lock. */
static int log_spool_disk_append_rec_locked(log_spool *sp, log_spool_rec *r)
{
	uint32_t len32;
	uint64_t cost;

	if (!sp->disk_enabled || sp->fd < 0 || !r)
		return -1;

	if (r->len > UINT32_MAX)
		return -1;
	len32 = (uint32_t)r->len;
	cost = sizeof(uint32_t) + r->len;
	if (len32 == 0 || cost > sp->disk_cap)
		return -1;
	if (log_spool_disk_used_locked(sp) + cost > sp->disk_cap)
		return -1;

	{
		uint64_t wo_before = sp->write_off;
		uint64_t db_before = sp->disk_bytes;

		if (log_spool_pwrite_all(sp->fd, &len32, sizeof(len32), (off_t)wo_before) != 0)
			return -1;
		if (log_spool_pwrite_all(sp->fd, r->data, r->len,
		    (off_t)(wo_before + sizeof(len32))) != 0) {
			(void)ftruncate(sp->fd, (off_t)wo_before);
			return -1;
		}
		sp->write_off = wo_before + cost;
		sp->disk_bytes = db_before + cost;
		if (log_spool_hdr_write(sp) != 0) {
			sp->write_off = wo_before;
			sp->disk_bytes = db_before;
			(void)ftruncate(sp->fd, (off_t)wo_before);
			return -1;
		}
	}
	return 0;
}

static void log_spool_do_migrate(log_spool *sp)
{
	log_channel *ch;
	int64_t mem_snap = 0;
	int64_t disk_snap = 0;
	int account = 0;

	for (;;) {
		log_spool_rec *r = NULL;
		uint64_t cost;
		int rc;

		pthread_mutex_lock(&sp->lock);
		sp->need_migrate = 0;
		if (!sp->spill_head || sp->closing || !sp->disk_enabled || sp->fd < 0) {
			ch = sp->ch;
			mem_snap = (int64_t)sp->mem_bytes;
			disk_snap = (int64_t)log_spool_disk_used_locked(sp);
			account = 1;
			pthread_mutex_unlock(&sp->lock);
			break;
		}
		r = log_spool_list_pop_head(&sp->spill_head, &sp->spill_tail);
		cost = sizeof(uint32_t) + r->len;
		sp->spill_bytes -= cost;
		if (cost > sp->disk_cap) {
			sp->blocked_spill_large = 1;
			log_channel_account(sp->ch, "diag", "dropped", "too_large");
			log_spool_rec_free(r);
			ch = sp->ch;
			mem_snap = (int64_t)sp->mem_bytes;
			disk_snap = (int64_t)log_spool_disk_used_locked(sp);
			account = 1;
			pthread_mutex_unlock(&sp->lock);
			break;
		}
		rc = log_spool_disk_append_rec_locked(sp, r);
		if (rc != 0) {
			log_spool_list_prepend(&sp->spill_head, &sp->spill_tail, r);
			sp->spill_bytes += cost;
			sp->need_migrate = 1;
			ch = sp->ch;
			mem_snap = (int64_t)sp->mem_bytes;
			disk_snap = (int64_t)log_spool_disk_used_locked(sp);
			account = 1;
			pthread_mutex_unlock(&sp->lock);
			log_channel_account(ch, "diag", "error", "write");
			usleep(10000);
			break;
		}
		sp->blocked_spill_large = 0;
		ch = sp->ch;
		mem_snap = (int64_t)sp->mem_bytes;
		disk_snap = (int64_t)log_spool_disk_used_locked(sp);
		account = 1;
		pthread_mutex_unlock(&sp->lock);
		log_spool_rec_free(r);
	}
	if (account)
		log_spool_account_gauge(ch, mem_snap, disk_snap);
	log_spool_call_drain(sp);
}

/*
 * Read one length-prefixed record from disk. Caller holds sp->lock.
 * Returns 1 record, 0 empty/transient retry, 2 skipped (advance read, retry),
 * -1 corrupt (truncate at read_off).
 */
static int log_spool_disk_read_one(log_spool *sp, log_spool_rec **out)
{
	uint32_t len32 = 0;
	char *buf;
	log_spool_rec *r;
	uint64_t rec_cost;
	int hdr_rc;

	*out = NULL;
	if (!sp->disk_enabled || sp->fd < 0 || sp->read_off >= sp->write_off)
		return 0;

	hdr_rc = log_spool_pread_all(sp->fd, &len32, sizeof(len32), (off_t)sp->read_off);
	if (hdr_rc != 0)
		return (sp->read_off < sp->write_off) ? 0 : -1;
	if (len32 == 0)
		return -1;
	rec_cost = sizeof(uint32_t) + (uint64_t)len32;
	if (sp->read_off + rec_cost > sp->write_off)
		return -1;

	if ((uint64_t)len32 > sp->disk_cap) {
		uint64_t ro_before = sp->read_off;
		uint64_t db_before = sp->disk_bytes;

		sp->read_off += rec_cost;
		if (sp->disk_bytes >= rec_cost)
			sp->disk_bytes -= rec_cost;
		else
			sp->disk_bytes = 0;
		if (log_spool_hdr_write(sp) != 0) {
			sp->read_off = ro_before;
			sp->disk_bytes = db_before;
			return 0;
		}
		glog(L_WARN, "log_spool: skip on-disk record %u bytes > disk cap %llu\n",
		    len32, (unsigned long long)sp->disk_cap);
		return 2;
	}

	buf = malloc(len32);
	if (!buf)
		return 0;
	if (log_spool_pread_all(sp->fd, buf, len32,
	    (off_t)(sp->read_off + sizeof(len32))) != 0) {
		free(buf);
		return 0;
	}
	r = calloc(1, sizeof(*r));
	if (!r) {
		free(buf);
		return 0;
	}
	r->data = buf;
	r->len = len32;
	{
		uint64_t ro_before = sp->read_off;
		uint64_t db_before = sp->disk_bytes;

		sp->read_off += rec_cost;
		if (sp->disk_bytes >= rec_cost)
			sp->disk_bytes -= rec_cost;
		else
			sp->disk_bytes = 0;
		if (log_spool_hdr_write(sp) != 0) {
			sp->read_off = ro_before;
			sp->disk_bytes = db_before;
			log_spool_rec_free(r);
			return 0;
		}
	}
	*out = r;
	return 1;
}

/* Caller must hold sp->lock. */
static void log_spool_refill_locked(log_spool *sp, uint64_t target, int spill_overflow)
{
	while (sp->disk_enabled && sp->fd >= 0 && sp->read_off < sp->write_off &&
	    (spill_overflow || !sp->closing)) {
		log_spool_rec *r = NULL;
		int rc;
		uint64_t cost;

		if (sp->mem_bytes < target) {
			rc = log_spool_disk_read_one(sp, &r);
			if (rc < 0) {
				log_spool_disk_truncate_at(sp, sp->read_off);
				if (r)
					log_spool_rec_free(r);
				break;
			}
			if (rc == 2) {
				log_channel *drop_ch = sp->ch;

				pthread_mutex_unlock(&sp->lock);
				log_channel_account(drop_ch, "diag", "dropped", "too_large");
				pthread_mutex_lock(&sp->lock);
				continue;
			}
			if (rc <= 0) {
				if (r)
					log_spool_rec_free(r);
				break;
			}
			log_spool_list_append(&sp->mem_head, &sp->mem_tail, r);
			sp->mem_bytes += r->len;
			if (sp->read_off >= LOG_SPOOL_COMPACT_PREFIX)
				sp->need_compact = 1;
			continue;
		}
		if (!spill_overflow)
			break;
		rc = log_spool_disk_read_one(sp, &r);
		if (rc < 0) {
			log_spool_disk_truncate_at(sp, sp->read_off);
			if (r)
				log_spool_rec_free(r);
			break;
		}
		if (rc == 2) {
			log_channel *drop_ch = sp->ch;

			pthread_mutex_unlock(&sp->lock);
			log_channel_account(drop_ch, "diag", "dropped", "too_large");
			pthread_mutex_lock(&sp->lock);
			continue;
		}
		if (rc <= 0) {
			if (r)
				log_spool_rec_free(r);
			break;
		}
		cost = sizeof(uint32_t) + r->len;
		log_spool_list_append(&sp->spill_head, &sp->spill_tail, r);
		sp->spill_bytes += cost;
	}
}

static void log_spool_do_refill(log_spool *sp)
{
	uint64_t target;
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;

	pthread_mutex_lock(&sp->lock);
	sp->need_refill = 0;
	target = sp->memory_cap / 2;
	if (target == 0)
		target = sp->memory_cap;
	log_spool_refill_locked(sp, target, 0);
	ch = sp->ch;
	mem_snap = (int64_t)sp->mem_bytes;
	disk_snap = (int64_t)log_spool_disk_used_locked(sp);
	pthread_mutex_unlock(&sp->lock);
	log_spool_account_gauge(ch, mem_snap, disk_snap);
	log_spool_call_drain(sp);
}

static void log_spool_do_compact(log_spool *sp)
{
	uint64_t remain;
	char *buf = NULL;
	uint64_t ro_before;
	uint64_t wo_before;
	uint64_t db_before;

	pthread_mutex_lock(&sp->lock);
	sp->need_compact = 0;
	if (!sp->disk_enabled || sp->fd < 0 || sp->read_off < LOG_SPOOL_COMPACT_PREFIX) {
		pthread_mutex_unlock(&sp->lock);
		return;
	}
	remain = sp->write_off - sp->read_off;
	if (remain > 0 && remain > sp->read_off - LOG_SPOOL_HDR) {
		/* Moving [read_off,write_off) to LOG_SPOOL_HDR would overwrite unread bytes. */
		pthread_mutex_unlock(&sp->lock);
		return;
	}
	if (remain > 0) {
		buf = malloc(remain);
		if (!buf) {
			pthread_mutex_unlock(&sp->lock);
			return;
		}
		if (log_spool_pread_all(sp->fd, buf, remain, (off_t)sp->read_off) != 0) {
			free(buf);
			pthread_mutex_unlock(&sp->lock);
			return;
		}
		ro_before = sp->read_off;
		wo_before = sp->write_off;
		db_before = sp->disk_bytes;
		if (log_spool_pwrite_all(sp->fd, buf, remain, LOG_SPOOL_HDR) != 0) {
			free(buf);
			pthread_mutex_unlock(&sp->lock);
			return;
		}
		sp->read_off = LOG_SPOOL_HDR;
		sp->write_off = LOG_SPOOL_HDR + remain;
		sp->disk_bytes = remain;
		if (log_spool_hdr_write(sp) != 0) {
			sp->read_off = ro_before;
			sp->write_off = wo_before;
			sp->disk_bytes = db_before;
			free(buf);
			pthread_mutex_unlock(&sp->lock);
			return;
		}
		(void)ftruncate(sp->fd, (off_t)sp->write_off);
		free(buf);
	} else {
		ro_before = sp->read_off;
		wo_before = sp->write_off;
		db_before = sp->disk_bytes;
		sp->read_off = LOG_SPOOL_HDR;
		sp->write_off = LOG_SPOOL_HDR;
		sp->disk_bytes = 0;
		if (log_spool_hdr_write(sp) != 0) {
			sp->read_off = ro_before;
			sp->write_off = wo_before;
			sp->disk_bytes = db_before;
			pthread_mutex_unlock(&sp->lock);
			return;
		}
		(void)ftruncate(sp->fd, LOG_SPOOL_HDR);
	}
	pthread_mutex_unlock(&sp->lock);
}

static void *log_spool_worker_main(void *arg)
{
	(void)arg;

	for (;;) {
		log_spool *sp = NULL;
		uint8_t migrate = 0;
		uint8_t refill = 0;
		uint8_t compact = 0;

		pthread_mutex_lock(&pool_lock);
		while (!pool_stop && !pool_queue)
			pthread_cond_wait(&pool_cond, &pool_lock);
		if (pool_stop && !pool_queue) {
			pthread_mutex_unlock(&pool_lock);
			break;
		}
		sp = pool_queue;
		if (sp) {
			pool_queue = sp->pool_next;
			sp->pool_next = NULL;
			pthread_mutex_lock(&sp->lock);
			if (sp->in_worker) {
				sp->pool_next = pool_queue;
				pool_queue = sp;
				pthread_mutex_unlock(&sp->lock);
				sp = NULL;
			} else {
				sp->queued = 0;
				sp->in_worker = 1;
				migrate = sp->need_migrate;
				refill = sp->need_refill;
				compact = sp->need_compact;
				sp->need_migrate = 0;
				sp->need_refill = 0;
				sp->need_compact = 0;
				if (sp->closing) {
					sp->in_worker = 0;
					pthread_cond_broadcast(&sp->idle_cond);
					pthread_mutex_unlock(&sp->lock);
					sp = NULL;
				} else {
					pthread_mutex_unlock(&sp->lock);
				}
			}
		}
		pthread_mutex_unlock(&pool_lock);

		if (!sp)
			continue;
		if (migrate)
			log_spool_do_migrate(sp);
		if (refill)
			log_spool_do_refill(sp);
		if (compact)
			log_spool_do_compact(sp);

		pthread_mutex_lock(&pool_lock);
		pthread_mutex_lock(&sp->lock);
		sp->in_worker = 0;
		pthread_cond_broadcast(&sp->idle_cond);
		if (!sp->closing && (sp->need_migrate || sp->need_refill || sp->need_compact ||
		    sp->spill_head))
			log_spool_pool_enqueue_locked(sp);
		pthread_mutex_unlock(&sp->lock);
		pthread_mutex_unlock(&pool_lock);
	}
	return NULL;
}

void log_spool_pool_ensure(unsigned nthreads)
{
	unsigned i;
	pthread_t *new_threads;

	if (nthreads < 1)
		nthreads = 1;
	if (nthreads > LOG_SPOOL_MAX_THREADS)
		nthreads = LOG_SPOOL_MAX_THREADS;

	pthread_mutex_lock(&pool_lock);
	if (nthreads <= pool_nthreads) {
		if (nthreads > pool_wanted)
			pool_wanted = nthreads;
		pthread_mutex_unlock(&pool_lock);
		return;
	}
	new_threads = realloc(pool_threads, nthreads * sizeof(*new_threads));
	if (!new_threads) {
		pthread_mutex_unlock(&pool_lock);
		return;
	}
	pool_threads = new_threads;
	for (i = pool_nthreads; i < nthreads; i++) {
		if (pthread_create(&pool_threads[i], NULL, log_spool_worker_main, NULL) != 0) {
			glog(L_ERROR, "log_spool: pthread_create worker %u failed\n", i);
			break;
		}
		pool_nthreads++;
	}
	if (nthreads > pool_wanted)
		pool_wanted = nthreads;
	pthread_mutex_unlock(&pool_lock);
}

void log_spool_pool_join(void)
{
	unsigned i;

	pthread_mutex_lock(&pool_lock);
	pool_stop = 1;
	pthread_cond_broadcast(&pool_cond);
	pthread_mutex_unlock(&pool_lock);

	for (i = 0; i < pool_nthreads; i++)
		pthread_join(pool_threads[i], NULL);

	free(pool_threads);
	pool_threads = NULL;
	pool_nthreads = 0;
	pool_wanted = 0;
	pool_queue = NULL;
	pool_stop = 0;
}

log_spool *log_spool_create(log_channel *ch, uint64_t memory_cap,
    const char *disk_dir, uint64_t disk_cap, unsigned threads)
{
	log_spool *sp;

	if (!ch || memory_cap == 0)
		return NULL;

	sp = calloc(1, sizeof(*sp));
	if (!sp)
		return NULL;
	pthread_mutex_init(&sp->lock, NULL);
	pthread_cond_init(&sp->idle_cond, NULL);
	sp->ch = ch;
	sp->memory_cap = memory_cap;
	sp->disk_cap = disk_cap ? disk_cap : LOG_SPOOL_DEFAULT_DISK;
	sp->threads = threads ? threads : LOG_SPOOL_DEFAULT_THREADS;
	if (sp->threads > LOG_SPOOL_MAX_THREADS)
		sp->threads = LOG_SPOOL_MAX_THREADS;
	sp->fd = -1;

	if (disk_dir && disk_dir[0]) {
		if (log_spool_open_disk(sp, disk_dir, ch->name ? ch->name : "default") != 0) {
			glog(L_ERROR, "log_spool: channel '%s' stays memory-only\n",
			    ch->name ? ch->name : "default");
		}
	}

	log_spool_pool_ensure(sp->threads);
	if (sp->disk_enabled) {
		pthread_mutex_lock(&pool_lock);
		if (pool_nthreads == 0) {
			pthread_mutex_unlock(&pool_lock);
			glog(L_ERROR, "log_spool: no disk workers; channel '%s' memory-only\n",
			    ch->name ? ch->name : "default");
			sp->disk_enabled = 0;
			if (sp->fd >= 0) {
				close(sp->fd);
				sp->fd = -1;
			}
		} else {
			pthread_mutex_unlock(&pool_lock);
		}
	}
	return sp;
}

void log_spool_destroy(log_spool *sp, int unlink_file)
{
	char *path = NULL;

	if (!sp)
		return;

	pthread_mutex_lock(&pool_lock);
	pthread_mutex_lock(&sp->lock);
	sp->closing = 1;
	sp->drain_cb = NULL;
	sp->drain_arg = NULL;
	if (sp->queued) {
		log_spool **pp = &pool_queue;
		while (*pp) {
			if (*pp == sp) {
				*pp = sp->pool_next;
				sp->pool_next = NULL;
				sp->queued = 0;
				break;
			}
			pp = &(*pp)->pool_next;
		}
	}
	pthread_mutex_unlock(&sp->lock);
	pthread_mutex_unlock(&pool_lock);

	pthread_mutex_lock(&sp->lock);
	while (sp->in_worker)
		pthread_cond_wait(&sp->idle_cond, &sp->lock);
	while (sp->pins > 0)
		pthread_cond_wait(&sp->idle_cond, &sp->lock);
	log_spool_list_free(&sp->mem_head, &sp->mem_tail);
	log_spool_list_free(&sp->spill_head, &sp->spill_tail);
	sp->mem_bytes = 0;
	sp->spill_bytes = 0;
	if (sp->fd >= 0) {
		close(sp->fd);
		sp->fd = -1;
	}
	if (unlink_file && sp->path)
		path = strdup(sp->path);
	free(sp->path);
	sp->path = NULL;
	pthread_mutex_unlock(&sp->lock);

	if (path) {
		unlink(path);
		free(path);
	}
	pthread_cond_destroy(&sp->idle_cond);
	pthread_mutex_destroy(&sp->lock);
	free(sp);
}

void log_spool_set_drain_cb(log_spool *sp, void (*cb)(void *), void *arg)
{
	if (!sp)
		return;
	pthread_mutex_lock(&sp->lock);
	sp->drain_cb = cb;
	sp->drain_arg = arg;
	pthread_mutex_unlock(&sp->lock);
}

static uint64_t log_spool_disk_used_locked(const log_spool *sp)
{
	return sp->disk_bytes + sp->spill_bytes;
}

static int log_spool_disk_active_locked(const log_spool *sp)
{
	return sp->disk_enabled && (sp->disk_bytes > 0 || sp->spill_bytes > 0 ||
	    sp->read_off < sp->write_off);
}

static void log_spool_pin_locked(log_spool *sp)
{
	sp->pins++;
}

static void log_spool_unpin(log_spool *sp)
{
	if (!sp)
		return;
	pthread_mutex_lock(&sp->lock);
	if (sp->pins > 0)
		sp->pins--;
	pthread_cond_broadcast(&sp->idle_cond);
	pthread_mutex_unlock(&sp->lock);
}

int log_spool_push(log_spool *sp, const char *data, size_t len, const char **reason_out)
{
	log_spool_rec *r;
	int wake_migrate = 0;
	void (*cb)(void *) = NULL;
	void *arg = NULL;
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;

	if (reason_out)
		*reason_out = NULL;
	if (!sp || !data || !len)
		return -1;

	if (len > sp->memory_cap && (!sp->disk_enabled || len + sizeof(uint32_t) > sp->disk_cap)) {
		if (reason_out)
			*reason_out = "too_large";
		return -1;
	}

	r = log_spool_rec_new(data, len);
	if (!r) {
		if (reason_out)
			*reason_out = "oom";
		return -1;
	}

	pthread_mutex_lock(&sp->lock);
	if (sp->closing) {
		pthread_mutex_unlock(&sp->lock);
		log_spool_rec_free(r);
		if (reason_out)
			*reason_out = "buffer_full";
		return -1;
	}

	if (sp->mem_bytes + len <= sp->memory_cap && !log_spool_disk_active_locked(sp)) {
		log_spool_list_append(&sp->mem_head, &sp->mem_tail, r);
		sp->mem_bytes += len;
	} else if (!sp->disk_enabled) {
		pthread_mutex_unlock(&sp->lock);
		log_spool_rec_free(r);
		if (reason_out)
			*reason_out = "buffer_full";
		return -1;
	} else {
		uint64_t cost = sizeof(uint32_t) + len;

		if (log_spool_disk_used_locked(sp) + cost > sp->disk_cap) {
			pthread_mutex_unlock(&sp->lock);
			log_spool_rec_free(r);
			if (reason_out)
				*reason_out = "buffer_full";
			return -1;
		}
		log_spool_list_append(&sp->spill_head, &sp->spill_tail, r);
		sp->spill_bytes += cost;
		wake_migrate = 1;
	}

	cb = sp->drain_cb;
	arg = sp->drain_arg;
	ch = sp->ch;
	mem_snap = (int64_t)sp->mem_bytes;
	disk_snap = (int64_t)log_spool_disk_used_locked(sp);
	if (sp->spill_head)
		wake_migrate = 1;
	pthread_mutex_unlock(&sp->lock);

	log_spool_account_gauge(ch, mem_snap, disk_snap);
	if (wake_migrate)
		log_spool_request_work(sp, 1, 0, 0);
	if (cb)
		cb(arg);
	return 0;
}

/* Caller holds sp->lock. */
static void log_spool_spill_into_mem_locked(log_spool *sp)
{
	log_spool_rec *r;
	uint64_t cost;

	while (sp->spill_head) {
		r = log_spool_list_pop_head(&sp->spill_head, &sp->spill_tail);
		cost = sizeof(uint32_t) + r->len;
		if (sp->spill_bytes >= cost)
			sp->spill_bytes -= cost;
		else
			sp->spill_bytes = 0;
		log_spool_list_append(&sp->mem_head, &sp->mem_tail, r);
		sp->mem_bytes += r->len;
	}
}

int log_spool_pop(log_spool *sp, char **data_out, size_t *len_out)
{
	log_spool_rec *r;
	int need_refill = 0;
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;

	if (data_out)
		*data_out = NULL;
	if (len_out)
		*len_out = 0;
	if (!sp || !data_out || !len_out)
		return 0;

	pthread_mutex_lock(&sp->lock);
	/*
	 * If nothing is on the disk file yet, deliver from spill without waiting
	 * for migrate (disk_active includes spill_bytes and would block otherwise).
	 */
	if (!sp->mem_head && sp->spill_head &&
	    !(sp->disk_enabled && sp->fd >= 0 && sp->read_off < sp->write_off))
		log_spool_spill_into_mem_locked(sp);
	r = log_spool_list_pop_head(&sp->mem_head, &sp->mem_tail);
	if (r) {
		sp->mem_bytes -= r->len;
		*data_out = r->data;
		*len_out = r->len;
		r->data = NULL;
		log_spool_rec_free(r);
		if (sp->mem_bytes < sp->memory_cap / 2 && log_spool_disk_active_locked(sp))
			need_refill = 1;
		ch = sp->ch;
		mem_snap = (int64_t)sp->mem_bytes;
		disk_snap = (int64_t)log_spool_disk_used_locked(sp);
		pthread_mutex_unlock(&sp->lock);
		log_spool_account_gauge(ch, mem_snap, disk_snap);
		if (need_refill)
			log_spool_request_work(sp, 0, 1, 0);
		return 1;
	}
	if (log_spool_disk_active_locked(sp))
		need_refill = 1;
	pthread_mutex_unlock(&sp->lock);
	if (need_refill)
		log_spool_request_work(sp, 0, 1, 0);
	return 0;
}

int log_spool_unpop(log_spool *sp, const char *data, size_t len)
{
	log_spool_rec *r;
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;
	int wake_migrate = 0;

	if (!sp || !data || !len)
		return -1;

	r = log_spool_rec_new(data, len);
	if (!r)
		return -1;

	pthread_mutex_lock(&sp->lock);
	if (sp->closing || len > sp->memory_cap) {
		pthread_mutex_unlock(&sp->lock);
		log_spool_rec_free(r);
		return -1;
	}
	log_spool_list_prepend(&sp->mem_head, &sp->mem_tail, r);
	sp->mem_bytes += len;
	if (sp->disk_enabled && sp->spill_head)
		wake_migrate = 1;
	ch = sp->ch;
	mem_snap = (int64_t)sp->mem_bytes;
	disk_snap = (int64_t)log_spool_disk_used_locked(sp);
	pthread_mutex_unlock(&sp->lock);

	log_spool_account_gauge(ch, mem_snap, disk_snap);
	if (wake_migrate)
		log_spool_request_work(sp, 1, 0, 0);
	return 0;
}

uint64_t log_spool_memory_bytes(log_spool *sp)
{
	uint64_t v;

	if (!sp)
		return 0;
	pthread_mutex_lock(&sp->lock);
	v = sp->mem_bytes;
	pthread_mutex_unlock(&sp->lock);
	return v;
}

uint64_t log_spool_disk_bytes(log_spool *sp)
{
	uint64_t v;

	if (!sp)
		return 0;
	pthread_mutex_lock(&sp->lock);
	v = log_spool_disk_used_locked(sp);
	pthread_mutex_unlock(&sp->lock);
	return v;
}

uint64_t log_spool_file_bytes(log_spool *sp)
{
	uint64_t v;

	if (!sp)
		return 0;
	pthread_mutex_lock(&sp->lock);
	v = sp->disk_bytes;
	pthread_mutex_unlock(&sp->lock);
	return v;
}

unsigned log_spool_threads(const log_spool *sp)
{
	return sp ? sp->threads : 0;
}

uint64_t log_spool_disk_cap(log_spool *sp)
{
	uint64_t v;

	if (!sp)
		return 0;
	pthread_mutex_lock(&sp->lock);
	v = sp->disk_cap;
	pthread_mutex_unlock(&sp->lock);
	return v;
}

static void log_spool_account_gauge(log_channel *ch, int64_t mem, int64_t disk)
{
	const char *cname;
	static __thread int busy;
	int saved_carg_level;
	int saved_ac_level;

	if (!ch || !ac || !ac->system_carg || busy || metrictree_lock_held())
		return;

	cname = (ch->name && ch->name[0]) ? ch->name : "default";

	busy = 1;
	saved_carg_level = ac->system_carg->log_level;
	saved_ac_level = ac->log_level;
	ac->system_carg->log_level = L_OFF;
	ac->log_level = L_OFF;

	namespace_metric_family_set_prom_type(ac->system_carg,
	    "alligator_log_channel_buffer_bytes", METRIC_TYPE_GAUGE);
	metric_add_labels2("alligator_log_channel_buffer_bytes", &mem, DATATYPE_INT,
	    ac->system_carg, "channel", (char *)cname, "tier", "memory");
	metric_add_labels2("alligator_log_channel_buffer_bytes", &disk, DATATYPE_INT,
	    ac->system_carg, "channel", (char *)cname, "tier", "disk");

	ac->system_carg->log_level = saved_carg_level;
	ac->log_level = saved_ac_level;
	busy = 0;
}

void log_spool_account_bytes(log_spool *sp)
{
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;

	if (!sp)
		return;
	pthread_mutex_lock(&sp->lock);
	ch = sp->ch;
	mem_snap = (int64_t)sp->mem_bytes;
	disk_snap = (int64_t)log_spool_disk_used_locked(sp);
	pthread_mutex_unlock(&sp->lock);
	log_spool_account_gauge(ch, mem_snap, disk_snap);
}

void log_spool_move_queues(log_spool *from_sp, log_spool *to_sp)
{
	if (!from_sp || !to_sp || from_sp == to_sp)
		return;

	pthread_mutex_lock(&from_sp->lock);
	pthread_mutex_lock(&to_sp->lock);

	if (from_sp->mem_tail) {
		if (to_sp->mem_tail) {
			to_sp->mem_tail->next = from_sp->mem_head;
			from_sp->mem_head->prev = to_sp->mem_tail;
			to_sp->mem_tail = from_sp->mem_tail;
		} else {
			to_sp->mem_head = from_sp->mem_head;
			to_sp->mem_tail = from_sp->mem_tail;
		}
		from_sp->mem_head = NULL;
		from_sp->mem_tail = NULL;
	}

	if (from_sp->spill_tail) {
		if (to_sp->spill_tail) {
			to_sp->spill_tail->next = from_sp->spill_head;
			from_sp->spill_head->prev = to_sp->spill_tail;
			to_sp->spill_tail = from_sp->spill_tail;
		} else {
			to_sp->spill_head = from_sp->spill_head;
			to_sp->spill_tail = from_sp->spill_tail;
		}
		from_sp->spill_head = NULL;
		from_sp->spill_tail = NULL;
	}

	to_sp->mem_bytes += from_sp->mem_bytes;
	to_sp->spill_bytes += from_sp->spill_bytes;
	from_sp->mem_bytes = 0;
	from_sp->spill_bytes = 0;

	pthread_mutex_unlock(&to_sp->lock);
	pthread_mutex_unlock(&from_sp->lock);
}

void log_spool_flush_queues_to_disk(log_spool *sp)
{
	log_spool_rec *r;
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;

	if (!sp)
		return;

	for (;;) {
		int progressed = 0;

		pthread_mutex_lock(&sp->lock);
		while (sp->mem_head && sp->disk_enabled && sp->fd >= 0) {
			r = log_spool_list_pop_head(&sp->mem_head, &sp->mem_tail);
			sp->mem_bytes -= r->len;
			if (log_spool_disk_append_rec_locked(sp, r) != 0) {
				sp->mem_bytes += r->len;
				log_spool_list_prepend(&sp->mem_head, &sp->mem_tail, r);
				break;
			}
			progressed = 1;
			log_spool_rec_free(r);
		}
		while (sp->spill_head && sp->disk_enabled && sp->fd >= 0) {
			r = log_spool_list_pop_head(&sp->spill_head, &sp->spill_tail);
			sp->spill_bytes -= sizeof(uint32_t) + r->len;
			if (log_spool_disk_append_rec_locked(sp, r) != 0) {
				sp->spill_bytes += sizeof(uint32_t) + r->len;
				log_spool_list_prepend(&sp->spill_head, &sp->spill_tail, r);
				break;
			}
			progressed = 1;
			log_spool_rec_free(r);
		}
		ch = sp->ch;
		mem_snap = (int64_t)sp->mem_bytes;
		disk_snap = (int64_t)log_spool_disk_used_locked(sp);
		pthread_mutex_unlock(&sp->lock);

		log_spool_account_gauge(ch, mem_snap, disk_snap);
		if (!progressed)
			break;
	}
}

void log_spool_drain_disk_to_mem(log_spool *sp)
{
	log_channel *ch;
	int64_t mem_snap;
	int64_t disk_snap;
	unsigned iter = 0;

	if (!sp)
		return;

	for (;;) {
		int done = 0;
		int no_progress = 0;

		if (++iter > LOG_SPOOL_DRAIN_MAX_ITERS) {
			glog(L_ERROR, "log_spool: drain_disk_to_mem hit iteration limit\n");
			break;
		}

		pthread_mutex_lock(&sp->lock);
		if (!sp->disk_enabled || sp->fd < 0 || sp->read_off >= sp->write_off) {
			pthread_mutex_unlock(&sp->lock);
			break;
		}
		{
			uint64_t ro_before = sp->read_off;

			log_spool_refill_locked(sp, sp->memory_cap, 1);
			if (sp->read_off >= sp->write_off)
				done = 1;
			else if (sp->read_off == ro_before)
				no_progress = 1;
		}
		ch = sp->ch;
		mem_snap = (int64_t)sp->mem_bytes;
		disk_snap = (int64_t)log_spool_disk_used_locked(sp);
		pthread_mutex_unlock(&sp->lock);

		log_spool_account_gauge(ch, mem_snap, disk_snap);
		if (done)
			break;
		if (no_progress) {
			glog(L_ERROR, "log_spool: drain_disk_to_mem made no progress\n");
			break;
		}
	}
}

void log_spool_kick_migrate(log_spool *sp)
{
	if (!sp)
		return;
	log_spool_request_work(sp, 1, 0, 0);
}

void log_spool_kick_compact(log_spool *sp)
{
	if (!sp)
		return;
	log_spool_request_work(sp, 0, 0, 1);
}

int log_spool_same_disk_tier(log_spool *sp, const char *disk_dir, uint64_t disk_cap)
{
	char expect[4096];
	const char *name;
	int want_disk;

	(void)disk_cap;
	if (!sp)
		return 0;
	want_disk = disk_dir && disk_dir[0];

	pthread_mutex_lock(&sp->lock);
	if (sp->disk_enabled != (uint8_t)want_disk) {
		pthread_mutex_unlock(&sp->lock);
		return 0;
	}
	if (!want_disk) {
		pthread_mutex_unlock(&sp->lock);
		return 1;
	}
	name = (sp->ch && sp->ch->name && sp->ch->name[0]) ? sp->ch->name : "default";
	snprintf(expect, sizeof(expect), "%s/%s.spool", disk_dir, name);
	if (!sp->path || strcmp(sp->path, expect) != 0) {
		pthread_mutex_unlock(&sp->lock);
		return 0;
	}
	pthread_mutex_unlock(&sp->lock);
	return 1;
}

void log_spool_begin_close(log_spool *sp)
{
	if (!sp)
		return;
	pthread_mutex_lock(&sp->lock);
	sp->closing = 1;
	sp->drain_cb = NULL;
	sp->drain_arg = NULL;
	pthread_mutex_unlock(&sp->lock);
}

void log_spool_wait_idle(log_spool *sp)
{
	if (!sp)
		return;
	pthread_mutex_lock(&sp->lock);
	while (sp->in_worker)
		pthread_cond_wait(&sp->idle_cond, &sp->lock);
	while (sp->pins > 0)
		pthread_cond_wait(&sp->idle_cond, &sp->lock);
	pthread_mutex_unlock(&sp->lock);
}

void log_spool_transfer_disk_cursors(log_spool *from, log_spool *to)
{
	if (!from || !to || from == to)
		return;

	pthread_mutex_lock(&from->lock);
	pthread_mutex_lock(&to->lock);
	if (from->path && to->path && !strcmp(from->path, to->path) && to->fd >= 0) {
		to->read_off = from->read_off;
		to->write_off = from->write_off;
		to->disk_bytes = from->disk_bytes;
		(void)log_spool_hdr_write(to);
		from->read_off = LOG_SPOOL_HDR;
		from->write_off = LOG_SPOOL_HDR;
		from->disk_bytes = 0;
	}
	pthread_mutex_unlock(&to->lock);
	pthread_mutex_unlock(&from->lock);
}

void log_spool_apply_config(log_spool *sp, uint64_t memory_cap, uint64_t disk_cap,
    unsigned threads)
{
	if (!sp || memory_cap == 0)
		return;
	if (!disk_cap)
		disk_cap = LOG_SPOOL_DEFAULT_DISK;
	if (!threads)
		threads = LOG_SPOOL_DEFAULT_THREADS;
	if (threads > LOG_SPOOL_MAX_THREADS)
		threads = LOG_SPOOL_MAX_THREADS;

	pthread_mutex_lock(&sp->lock);
	sp->memory_cap = memory_cap;
	sp->disk_cap = disk_cap;
	sp->threads = threads;
	pthread_mutex_unlock(&sp->lock);
	log_spool_pool_ensure(threads);
}

int log_spool_import_disk(log_spool *from_sp, log_spool *to_sp)
{
	int ok = 1;
	int imported = 0;

	if (!from_sp || !to_sp || from_sp == to_sp)
		return 0;

	log_spool_flush_queues_to_disk(from_sp);

	pthread_mutex_lock(&from_sp->lock);
	if (from_sp->path && to_sp->path && !strcmp(from_sp->path, to_sp->path)) {
		pthread_mutex_unlock(&from_sp->lock);
		return 0;
	}
	pthread_mutex_unlock(&from_sp->lock);

	for (;;) {
		log_spool_rec *r = NULL;
		int rc;

		pthread_mutex_lock(&from_sp->lock);
		if (!from_sp->disk_enabled || from_sp->fd < 0 ||
		    from_sp->read_off >= from_sp->write_off) {
			pthread_mutex_unlock(&from_sp->lock);
			break;
		}
		rc = log_spool_disk_read_one(from_sp, &r);
		if (rc < 0) {
			log_spool_disk_truncate_at(from_sp, from_sp->read_off);
			pthread_mutex_unlock(&from_sp->lock);
			break;
		}
		if (rc == 2) {
			log_channel *drop_ch = from_sp->ch;

			pthread_mutex_unlock(&from_sp->lock);
			log_channel_account(drop_ch, "diag", "dropped", "too_large");
			continue;
		}
		if (rc <= 0) {
			if (r)
				log_spool_rec_free(r);
			pthread_mutex_unlock(&from_sp->lock);
			break;
		}
		pthread_mutex_unlock(&from_sp->lock);

		pthread_mutex_lock(&to_sp->lock);
		rc = log_spool_disk_append_rec_locked(to_sp, r);
		pthread_mutex_unlock(&to_sp->lock);

		if (rc != 0) {
			pthread_mutex_lock(&from_sp->lock);
			log_spool_list_append(&from_sp->spill_head, &from_sp->spill_tail, r);
			from_sp->spill_bytes += sizeof(uint32_t) + r->len;
			pthread_mutex_unlock(&from_sp->lock);
			ok = 0;
			break;
		}
		imported = 1;
		log_spool_rec_free(r);
	}

	return (ok && (imported || log_spool_disk_bytes(from_sp) == 0)) ? 0 : -1;
}

int log_spool_same_file_path(const log_spool *a, const log_spool *b)
{
	log_spool *sa = (log_spool *)a;
	log_spool *sb = (log_spool *)b;
	const char *pa;
	const char *pb;

	if (!sa || !sb)
		return 0;
	pthread_mutex_lock(&sa->lock);
	pa = sa->path;
	pthread_mutex_unlock(&sa->lock);
	pthread_mutex_lock(&sb->lock);
	pb = sb->path;
	pthread_mutex_unlock(&sb->lock);
	if (!pa || !pb)
		return pa == pb;
	return !strcmp(pa, pb);
}

log_spool *log_spool_get(log_channel *ch)
{
	log_spool *sp;

	if (!ch)
		return NULL;
	pthread_mutex_lock(&ch->spool_lock);
	sp = ch->spool;
	if (sp) {
		pthread_mutex_lock(&sp->lock);
		log_spool_pin_locked(sp);
		pthread_mutex_unlock(&sp->lock);
	}
	pthread_mutex_unlock(&ch->spool_lock);
	return sp;
}

void log_spool_put(log_spool *sp)
{
	log_spool_unpin(sp);
}

int log_spool_matches_config(log_spool *sp, uint64_t memory_cap, const char *disk_dir,
    uint64_t disk_cap, unsigned threads)
{
	if (!sp)
		return 0;
	if (!disk_cap)
		disk_cap = LOG_SPOOL_DEFAULT_DISK;
	if (!threads)
		threads = LOG_SPOOL_DEFAULT_THREADS;
	if (threads > LOG_SPOOL_MAX_THREADS)
		threads = LOG_SPOOL_MAX_THREADS;

	if (!log_spool_same_disk_tier(sp, disk_dir, disk_cap))
		return 0;

	pthread_mutex_lock(&sp->lock);
	if (sp->memory_cap != memory_cap || sp->disk_cap != disk_cap || sp->threads != threads) {
		pthread_mutex_unlock(&sp->lock);
		return 0;
	}
	pthread_mutex_unlock(&sp->lock);
	return 1;
}
