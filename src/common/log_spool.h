#pragma once

#include <stddef.h>
#include <stdint.h>

struct log_channel;

typedef struct log_spool log_spool;

#define LOG_SPOOL_DEFAULT_MEMORY   (8ULL * 1024ULL * 1024ULL)
#define LOG_SPOOL_DEFAULT_DISK     (256ULL * 1024ULL * 1024ULL)
#define LOG_SPOOL_DEFAULT_THREADS  1U
#define LOG_SPOOL_MAX_THREADS      16U
#define LOG_SPOOL_COMPACT_PREFIX   (64ULL * 1024ULL * 1024ULL)

/* Parse integer bytes or K/M/G suffix (1024). Returns 0 on empty/invalid. */
uint64_t log_spool_parse_size(const char *s);

/* Ensure the process-wide disk worker pool has at least nthreads workers. */
void log_spool_pool_ensure(unsigned nthreads);
void log_spool_pool_join(void);

/*
 * Create a spool for ch. memory_cap == 0 is invalid (caller should skip).
 * disk_dir NULL disables the disk tier. Returns NULL on OOM.
 */
log_spool *log_spool_create(struct log_channel *ch, uint64_t memory_cap,
    const char *disk_dir, uint64_t disk_cap, unsigned threads);

/* Destroy spool. unlink_file removes the on-disk file when present. */
void log_spool_destroy(log_spool *sp, int unlink_file);

/* Drain callback: called (without the spool lock) after push/refill when data may be sent. */
void log_spool_set_drain_cb(log_spool *sp, void (*cb)(void *), void *arg);

/*
 * Thread-safe push from any producer (entrypoint workers included).
 * Returns 0 on accept, -1 on drop. *reason_out is set on drop
 * ("buffer_full", "too_large", "oom").
 */
int log_spool_push(log_spool *sp, const char *data, size_t len, const char **reason_out);

/*
 * Pop the oldest memory record. Caller frees *data_out.
 * Returns 1 on success, 0 if empty (may wake refill).
 */
int log_spool_pop(log_spool *sp, char **data_out, size_t *len_out);

/*
 * Return a popped record to the front of the memory queue (e.g. after a failed
 * socket write). Returns 0 on success, -1 if the record is too large for memory.
 */
int log_spool_unpop(log_spool *sp, const char *data, size_t len);

/* Move in-memory queues from from_sp to to_sp (both must be idle). */
void log_spool_move_queues(log_spool *from_sp, log_spool *to_sp);

/* Sync: spill + memory tail to on-disk spool (no-op without disk tier). */
void log_spool_flush_queues_to_disk(log_spool *sp);

/* Sync: load all on-disk records into memory (for buffer shrink to memory-only). */
void log_spool_drain_disk_to_mem(log_spool *sp);

/* Wake the disk worker to migrate spill -> file. */
void log_spool_kick_migrate(log_spool *sp);

/* Wake the disk worker to compact the on-disk region (when read_off is high). */
void log_spool_kick_compact(log_spool *sp);

/* True when an existing spool matches create() parameters (for reopen). */
int log_spool_matches_config(log_spool *sp, uint64_t memory_cap, const char *disk_dir,
    uint64_t disk_cap, unsigned threads);

/*
 * Pin the channel's live spool (NULL if none). Caller must log_spool_put() when done.
 * Hold the pin from get() through pop/unpop/push on that spool, then put().
 */
log_spool *log_spool_get(struct log_channel *ch);
void log_spool_put(log_spool *sp);

/* Update memory_cap / disk_cap / threads without recreating the spool file. */
void log_spool_apply_config(log_spool *sp, uint64_t memory_cap, uint64_t disk_cap,
    unsigned threads);

/* True when disk tier path/enabled matches; memory/disk_cap/threads may differ. */
int log_spool_same_disk_tier(log_spool *sp, const char *disk_dir, uint64_t disk_cap);

/* Reject new pushes (used while handing queues to a replacement spool). */
void log_spool_begin_close(log_spool *sp);

/* Block until no worker or pin holds the spool (after begin_close). */
void log_spool_wait_idle(log_spool *sp);

/* After flush on from, sync on-disk cursors onto to when both share the same file. */
void log_spool_transfer_disk_cursors(log_spool *from, log_spool *to);

/* Copy remaining on-disk records from from_sp into to_sp (after flush). Returns 0 on ok. */
int log_spool_import_disk(log_spool *from_sp, log_spool *to_sp);

int log_spool_same_file_path(const log_spool *a, const log_spool *b);

uint64_t log_spool_memory_bytes(log_spool *sp);
uint64_t log_spool_disk_cap(log_spool *sp);
uint64_t log_spool_disk_bytes(log_spool *sp);
uint64_t log_spool_file_bytes(log_spool *sp);
unsigned log_spool_threads(const log_spool *sp);

/* Update alligator_log_channel_buffer_bytes gauges for this spool. */
void log_spool_account_bytes(log_spool *sp);
