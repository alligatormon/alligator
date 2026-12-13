#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fnmatch.h>
#include <uv.h>
#include "common/file_stat.h"
#include "parsers/multiparser.h"
#include "common/crc32.h"
#include "common/murmurhash.h"
#include "events/context_arg.h"
#include "events/fs_read.h"
#include "main.h"
#include "common/logs.h"
#include "common/stop.h"
#include "common/aggregator.h"
#include "events/metrics.h"
#include "dstructures/ht.h"
#include "metric/labels.h"
extern aconf* ac;
void filetailer_on_read(uv_fs_t *req);
void file_on_open(uv_fs_t *req);
void on_file_change(uv_fs_event_t *handle, const char *filename, int events, int status);
void blackbox_null(char *metrics, size_t size, context_arg *carg);
void filetailer_start_chain(context_arg *carg, const char *pathname);

#define FILETAILER_MAX_READ_SIZE ((size_t)1000000)

static const char *filetailer_state_name(uint8_t state)
{
	switch (state) {
	case FILESTAT_STATE_STREAM: return "stream";
	case FILESTAT_STATE_BEGIN: return "begin";
	case FILESTAT_STATE_SAVE: return "save";
	case FILESTAT_STATE_FORGET: return "forget";
	default: return "unknown";
	}
}

static int filetailer_path_has_glob(const char *s)
{
	if (!s || !*s)
		return 0;
	return strchr(s, '*') || strchr(s, '?') || strchr(s, '[');
}

/* Parsers that walk a directory tree themselves (do not filetail contents). */
static int filetailer_parser_walks_root(context_arg *carg)
{
	if (!carg || !carg->parser_name)
		return 0;
	return !strcmp(carg->parser_name, "postfix")
	    || !strcmp(carg->parser_name, "openclaw");
}

/* Return 1 if basename should be processed for this carg. */
static int filetailer_basename_matches(context_arg *carg, const char *basename)
{
	if (!basename || !*basename)
		return 0;
	if (!carg || !carg->file_match || !carg->file_match[0])
		return 1;
	return fnmatch(carg->file_match, basename, 0) == 0;
}

/* Split URL path with a basename glob into directory + file_match, or ensure
 * directory mode when match= was set explicitly. Mutates carg->host (path). */
void filetailer_apply_path_glob(context_arg *carg)
{
	char *path;
	char *slash;
	size_t n;

	if (!carg || !carg->path || !carg->path[0])
		return;

	path = carg->path;

	if (filetailer_path_has_glob(path)) {
		slash = strrchr(path, '/');
		if (!slash) {
			/* Pattern only (no directory) — treat as cwd-relative. */
			if (!carg->file_match)
				carg->file_match = strdup(path);
			strlcpy(path, "./", HOSTHEADER_SIZE);
			carg->is_dir = 1;
			carglog(carg, L_DEBUG, "filetailer: glob pattern '%s' in cwd './'\n",
				carg->file_match ? carg->file_match : "?");
			return;
		}
		if (!carg->file_match)
			carg->file_match = strdup(slash + 1);
		slash[1] = '\0';
		carg->is_dir = 1;
		carglog(carg, L_DEBUG, "filetailer: glob dir='%s' match='%s'\n",
			path, carg->file_match ? carg->file_match : "?");
		return;
	}

	/* Explicit match=/glob= with a directory or file path: force dir crawl. */
	if (carg->file_match && carg->file_match[0]) {
		n = strlen(path);
		if (n && path[n - 1] != '/') {
			if (n + 1 < HOSTHEADER_SIZE) {
				path[n] = '/';
				path[n + 1] = '\0';
			}
		}
		carg->is_dir = 1;
		carglog(carg, L_DEBUG, "filetailer: dir='%s' match='%s'\n",
			path, carg->file_match);
	}
}

typedef struct file_handle {
	uv_fs_t open;
	uv_fs_t read;
	uv_fs_t close;
	char pathname[1024];
	uv_buf_t buffer;
	uint64_t read_offset;
	context_arg *carg;
} file_handle;

file_handle *file_handler_struct_init(context_arg *carg)
{
	file_handle *fh = calloc(1, sizeof(*fh));
	if (!fh)
		return NULL;

	char *base = calloc(1, FILETAILER_MAX_READ_SIZE);
	if (!base) {
		free(fh);
		return NULL;
	}
	fh->buffer = uv_buf_init(base, FILETAILER_MAX_READ_SIZE - 1);

	fh->carg = carg;
	fh->open.data = fh;
	fh->read.data = fh;
	fh->close.data = fh;

	return fh;
}

void file_handler_struct_free(file_handle *fh)
{
	free(fh->buffer.base);
	free(fh);
}

/* parser reads track a per-file offset, so only one read chain per file may
 * be in flight at a time: concurrent chains would read the same offset and
 * advance it several times, skipping data and triggering bogus truncation
 * resets. checksum/calc_lines reads are stateless and are not gated. */
/* NULL parser_handler is the default OpenMetrics path (prometheus_metrics).
 * Only blackbox_null means "probe, do not parse file contents". */
uint8_t filetailer_wants_content_read(context_arg *carg)
{
	if (!carg)
		return 0;
	if (carg->checksum || carg->calc_lines || carg->log_ch_raw_n)
		return 1;
	if (carg->parser_handler == blackbox_null)
		return 0;
	if (carg->parser_handler)
		return 1;
	return carg->parser_name && carg->parser_name[0];
}

static uint8_t filetailer_is_parser_read(context_arg *carg)
{
	return filetailer_wants_content_read(carg) && !carg->checksum && !carg->calc_lines;
}

/* returns 1 when the chain has to be restarted (new events arrived while it was running).
 * read_dirty stays set until filetailer_start_chain begins for that path. */
static uint8_t filetailer_gate_release(context_arg *carg, const char *pathname, uint8_t allow_restart)
{
	if (!filetailer_is_parser_read(carg))
		return 0;

	file_stat *fstat = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
	if (!fstat)
		return 0;

	fstat->read_inflight = 0;
	if (fstat->read_dirty && allow_restart)
		return 1;

	return 0;
}

typedef struct filetailer_pending_entry {
	char *path;
	alligator_ht_node node;
} filetailer_pending_entry;

static int filetailer_pending_compare(const void *arg, const void *obj)
{
	const char *s1 = (const char *)arg;
	const char *s2 = ((const filetailer_pending_entry *)obj)->path;
	return strcmp(s1, s2);
}

static void filetailer_pending_entry_free(void *arg)
{
	filetailer_pending_entry *e = arg;
	if (!e)
		return;
	free(e->path);
	free(e);
}

void filetailer_pending_free(context_arg *carg)
{
	if (!carg || !carg->filetailer_pending)
		return;
	alligator_ht_foreach(carg->filetailer_pending, filetailer_pending_entry_free);
	alligator_ht_done(carg->filetailer_pending);
	free(carg->filetailer_pending);
	carg->filetailer_pending = NULL;
	carg->filetailer_rr_after[0] = '\0';
}

size_t filetailer_pending_count(context_arg *carg)
{
	if (!carg || !carg->filetailer_pending)
		return 0;
	return alligator_ht_count(carg->filetailer_pending);
}

void filetailer_pending_add(context_arg *carg, const char *pathname)
{
	filetailer_pending_entry *e;
	uint32_t key_hash;

	if (!carg || !pathname || !pathname[0])
		return;

	if (!carg->filetailer_pending)
		carg->filetailer_pending = alligator_ht_init(NULL);
	if (!carg->filetailer_pending)
		return;

	key_hash = tommy_strhash_u32(0, pathname);
	e = alligator_ht_search(carg->filetailer_pending, filetailer_pending_compare, pathname, key_hash);
	if (e)
		return;

	e = calloc(1, sizeof(*e));
	if (!e)
		return;
	e->path = strdup(pathname);
	if (!e->path) {
		free(e);
		return;
	}
	alligator_ht_insert(carg->filetailer_pending, &e->node, e, key_hash);
}

typedef struct filetailer_pick_ctx {
	context_arg *carg;
	filetailer_pending_entry *first;
	filetailer_pending_entry *after;
	int seen_rr;
} filetailer_pick_ctx;

static void filetailer_pending_pick_foreach(void *funcarg, void *arg)
{
	filetailer_pick_ctx *ctx = funcarg;
	filetailer_pending_entry *e = arg;
	file_stat *fst;

	if (!ctx || !e || !e->path || !ctx->carg)
		return;

	fst = file_stat_get_or_create(ac->file_stat, e->path, ctx->carg->state);
	if (!fst || !fst->read_dirty || fst->read_inflight)
		return;

	if (!ctx->first)
		ctx->first = e;

	if (ctx->carg->filetailer_rr_after[0] &&
	    strcmp(e->path, ctx->carg->filetailer_rr_after) == 0) {
		ctx->seen_rr = 1;
		return;
	}

	if (ctx->carg->filetailer_rr_after[0] && !ctx->seen_rr)
		return;

	if (!ctx->after)
		ctx->after = e;
}

char *filetailer_pending_pick_next(context_arg *carg)
{
	filetailer_pick_ctx ctx = {0};
	filetailer_pending_entry *pick;

	if (!carg || !carg->filetailer_pending || !ac || !ac->file_stat)
		return NULL;

	ctx.carg = carg;
	alligator_ht_foreach_arg(carg->filetailer_pending, filetailer_pending_pick_foreach, &ctx);
	pick = ctx.after ? ctx.after : ctx.first;
	if (!pick || !pick->path)
		return NULL;

	strlcpy(carg->filetailer_rr_after, pick->path, sizeof(carg->filetailer_rr_after));
	return strdup(pick->path);
}

static void filetailer_pending_remove(context_arg *carg, const char *pathname)
{
	filetailer_pending_entry *e;
	uint32_t key_hash;

	if (!carg || !carg->filetailer_pending || !pathname || !pathname[0])
		return;

	key_hash = tommy_strhash_u32(0, pathname);
	e = alligator_ht_remove(carg->filetailer_pending, filetailer_pending_compare, pathname, key_hash);
	if (e)
		filetailer_pending_entry_free(e);
}

static int filetailer_pending_has_runnable(context_arg *carg)
{
	filetailer_pick_ctx ctx = {0};

	if (!carg || !carg->filetailer_pending || !ac || !ac->file_stat)
		return 0;

	ctx.carg = carg;
	alligator_ht_foreach_arg(carg->filetailer_pending, filetailer_pending_pick_foreach, &ctx);
	return ctx.first != NULL;
}

static void filetailer_release_open_fd(context_arg *carg, file_handle *fh, int fd)
{
	if (fd != -1)
		close(fd);
	if (carg)
		filetailer_gate_release(carg, fh->pathname, 0);
	file_handler_struct_free(fh);
}

/* True when crawl/notify should open: growth, shrink/truncate, or inode change.
 * Skip only true EOF (same size and same inode). Rotation reopen runs in
 * filetailer_sync_offset_from_fd after open — this gate must not block that. */
uint8_t filetailer_should_schedule_open(file_stat *fst, const char *pathname, uint64_t filesize)
{
	struct stat st;

	if (!fst)
		return 1;
	if (filesize > fst->offset)
		return 1;
	if (filesize < fst->offset)
		return 1;

	/* filesize == offset: reopen if the path points at a different inode */
	if (fst->ino && pathname && pathname[0] && lstat(pathname, &st) == 0) {
		if (fst->dev != (uint64_t)st.st_dev || fst->ino != (uint64_t)st.st_ino)
			return 1;
	}
	return 0;
}

/* Periodic crawl (file_aggregator_repeat) or inotify: read new bytes when present.
 * Offset-tracked reads chain via per-file read_dirty + fair idle drain (≤1 chain/turn). */
static void filetailer_schedule_content_read_sz(context_arg *carg, const char *pathname, uint64_t filesize)
{
	file_stat *fst;

	if (!carg || !pathname || !pathname[0])
		return;
	if (!filetailer_wants_content_read(carg))
		return;

	if (filetailer_is_parser_read(carg)) {
		fst = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
		if (fst) {
			if (fst->read_inflight) {
				fst->read_dirty = 1;
				filetailer_pending_add(carg, pathname);
				return;
			}
			file_stat_offset_for_read(fst, carg->state);
			carglog(carg, L_DEBUG, "schedule content read: %s size %"u64" offset %"u64" state %s\n",
				pathname, filesize, fst->offset, filetailer_state_name(carg->state));
			if (!filetailer_should_schedule_open(fst, pathname, filesize))
			{
				carglog(carg, L_DEBUG, "skip content read (no new bytes): %s\n", pathname);
				return;
			}
		}
	}

	filetailer_start_chain(carg, pathname);
}

static void filetailer_schedule_content_read(context_arg *carg, const char *pathname)
{
	filetailer_schedule_content_read_sz(carg, pathname, get_file_size(pathname));
}

static void filetailer_mark_more_data(context_arg *carg, const char *pathname)
{
	if (!filetailer_is_parser_read(carg))
		return;

	file_stat *fstat = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
	if (fstat)
		fstat->read_dirty = 1;
	filetailer_pending_add(carg, pathname);
}

static void filetailer_arm_restart_idle(context_arg *carg);

static void filetailer_restart_idle_cb(uv_idle_t *handle)
{
	context_arg *carg = handle->data;
	char *path;

	if (!carg || alligator_stop_requested() || carg->lock)
		return;

	carg->filetailer_restart_idle_active = 0;
	uv_idle_stop(handle);

	/* Fair budget: at most one open→read→close chain per idle turn. */
	path = filetailer_pending_pick_next(carg);
	if (path) {
		filetailer_start_chain(carg, path);
		free(path);
	}

	if (filetailer_pending_has_runnable(carg))
		filetailer_arm_restart_idle(carg);
}

static void filetailer_arm_restart_idle(context_arg *carg)
{
	if (!carg || alligator_stop_requested() || carg->lock)
		return;

	if (carg->filetailer_restart_idle_active)
		return;

	if (!carg->filetailer_restart_idle.loop)
		uv_idle_init(carg->loop, &carg->filetailer_restart_idle);

	carg->filetailer_restart_idle.data = carg;
	carg->filetailer_restart_idle_active = 1;
	uv_idle_start(&carg->filetailer_restart_idle, filetailer_restart_idle_cb);
}

static void filetailer_schedule_restart(context_arg *carg, const char *pathname)
{
	if (!carg || !pathname || !pathname[0] || alligator_stop_requested() || carg->lock)
		return;

	filetailer_pending_add(carg, pathname);
	filetailer_arm_restart_idle(carg);
}

static uint64_t filetailer_sync_offset_from_fd(context_arg *carg, const char *pathname, int fd)
{
	file_stat *fst = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
	if (!fst)
		return file_stat_get_offset(ac->file_stat, pathname, carg->state);

	struct stat st;
	if (fstat(fd, &st) != 0)
		return file_stat_offset_for_read(fst, carg->state);

	uint64_t filesize = (uint64_t)st.st_size;
	uint64_t dev = (uint64_t)st.st_dev;
	uint64_t ino = (uint64_t)st.st_ino;

	if (fst->ino && (fst->dev != dev || fst->ino != ino))
	{
		carglog(carg, L_DEBUG, "filetailer: inode changed on %s, reset offset (stream=%d, size %"u64")\n",
			pathname, carg->state == FILESTAT_STATE_STREAM, filesize);
		file_stat_reset_on_rotation(fst, carg, filesize);
	}
	else if (fst->offset > filesize)
	{
		carglog(carg, L_DEBUG, "filetailer: offset %"u64" past end of %s (size %"u64"), clamp\n",
			fst->offset, pathname, filesize);
		file_stat_reset_on_rotation(fst, carg, filesize);
	}

	fst->dev = dev;
	fst->ino = ino;
	return file_stat_offset_for_read(fst, carg->state);
}

void filetailer_start_chain(context_arg *carg, const char *pathname)
{
	file_stat *fstat = NULL;

	if (!carg || alligator_stop_requested() || carg->lock)
		return;

	if (filetailer_is_parser_read(carg))
	{
		fstat = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
		if (fstat)
		{
			if (fstat->read_inflight)
			{
				fstat->read_dirty = 1;
				filetailer_pending_add(carg, pathname);
				return;
			}
			fstat->read_inflight = 1;
			fstat->read_dirty = 0;
			filetailer_pending_remove(carg, pathname);
		}
	}

	file_handle *fh = file_handler_struct_init(carg);
	if (!fh)
	{
		if (fstat) {
			fstat->read_inflight = 0;
			fstat->read_dirty = 1;
			filetailer_pending_add(carg, pathname);
			filetailer_arm_restart_idle(carg);
		}
		return;
	}

	strlcpy(fh->pathname, pathname, 1024);
	uv_fs_open(carg->loop, &fh->open, fh->pathname, O_RDONLY, 0, file_on_open);
}

void filetailer_close(uv_fs_t *req) {
	file_handle *fh = req->data;
	uv_fs_req_cleanup(req);
	context_arg *carg = fh->carg;

	if (!carg || alligator_stop_requested() || carg->lock) {
		if (carg)
			filetailer_gate_release(carg, fh->pathname, 0);
		file_handler_struct_free(fh);
		return;
	}

	char pathname[1024];
	strlcpy(pathname, fh->pathname, sizeof(pathname));
	file_handler_struct_free(fh);

	(carg->close_counter)++;
	{
		file_stat *fst = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
		uint64_t filesize = get_file_size(pathname);
		uint64_t lag = 0;
		alligator_ht *lbl = alligator_event_labels(carg, "file", "aggregator", carg->host);
		alligator_event_metric("alligator_filetailer_opens_total", &carg->open_counter, DATATYPE_UINT, carg, lbl);
		alligator_event_metric("alligator_session_closes_total", &carg->close_counter, DATATYPE_UINT, carg, lbl);
		alligator_event_metric("alligator_session_reads_total", &carg->read_counter, DATATYPE_UINT, carg, lbl);
		alligator_event_metric("alligator_session_read_bytes_total", &carg->read_bytes_counter, DATATYPE_UINT, carg, lbl);
		if (fst && filesize > fst->offset)
			lag = filesize - fst->offset;
		{
			alligator_ht *plbl = alligator_event_labels(carg, "file", "aggregator", carg->host);
			if (plbl)
				labels_hash_insert_nocache(plbl, "path", (char *)pathname);
			alligator_event_metric("alligator_filetailer_lag_bytes", &lag, DATATYPE_UINT, carg, plbl);
			labels_hash_free(plbl);
		}
		labels_hash_free(lbl);
	}


	if (carg->period && carg->period_timer)
		uv_timer_set_repeat(carg->period_timer, carg->period);

	if (filetailer_gate_release(carg, pathname, 1))
		filetailer_schedule_restart(carg, pathname);
}

void file_stat_size_cb(uv_fs_t *req)
{
	context_arg *carg = req->data;

	if (req->result < 0)
	{
		carglog(carg, L_ERROR, "error file_stat_size_cb: %s\n", req->path);
		uv_fs_req_cleanup(req);
		free(req);
		return;
	}

	char pathname[1024];
	strlcpy(pathname, req->path, 1024);

	if (req->result >= 0 && (carg->file_stat || filetailer_wants_content_read(carg)))
	{
		uint64_t filesize = (uint64_t)req->statbuf.st_size;

		carglog(carg, L_DEBUG, "crawl file pathname: %s size %"u64"\n", pathname, filesize);

		if (carg->file_stat)
		{
			uv_fs_t* req_stat = calloc(1, sizeof(*req_stat));
			req_stat->data = carg;
			uv_fs_stat(carg->loop, req_stat, pathname, file_stat_cb);
		}

		filetailer_schedule_content_read_sz(carg, pathname, filesize);
	}

	uv_fs_req_cleanup(req);
	free(req);
}

void directory_crawl(void *arg)
{
	context_arg *carg = arg;
	char *path = carg->path;
	uv_fs_t readdir_req;
	memset(&readdir_req, 0, sizeof(readdir_req));

	uv_fs_opendir(NULL, &readdir_req, path, NULL);

	if (!readdir_req.ptr)
	{
		carglog(carg, L_ERROR, "open dir: %s, failed, result: %zd\n", path, readdir_req.result);
		return;
	}

	uv_dirent_t dirents[1024];
	uv_dir_t* rdir = readdir_req.ptr;
	rdir->dirents = dirents;
	rdir->nentries = 1024;

	uint64_t acc = 0;

	for(;;)
	{
		int r = uv_fs_readdir(carg->loop, &readdir_req, readdir_req.ptr, NULL);
		/* uv_fs_readdir() returns 0 once the directory is exhausted; only a
		 * negative value is an actual error (errno). */
		if (r == 0)
			break;

		if (r < 0)
		{
			carglog(carg, L_ERROR, "read dir: %s, failed, result: %d, error: %s\n", path, r, uv_strerror(r));
			break;
		}

		for (int i=0; i<r; i++)
		{
			if (dirents[i].type == UV_DIRENT_FILE && filetailer_wants_content_read(carg))
			{
				if (!filetailer_basename_matches(carg, dirents[i].name))
				{
					carglog(carg, L_DEBUG, "skip (glob): %s%s\n", carg->path, dirents[i].name);
					free((void*)dirents[i].name);
					continue;
				}
				++acc;
				uv_fs_t* req_stat = calloc(1, sizeof(*req_stat));
				req_stat->data = carg;
				char pathname[1024];
				snprintf(pathname, 1023, "%s%s", carg->path, dirents[i].name);

				carglog(carg, L_DEBUG, "stat open: %s\n", pathname);

				uv_fs_stat(carg->loop, req_stat, pathname, file_stat_size_cb);
			}
			free((void*)dirents[i].name);
		}
	}

	uv_fs_closedir(NULL, &readdir_req, readdir_req.ptr, NULL);
	++carg->close_counter;
	metric_add_labels("files_in_directory", &acc, DATATYPE_UINT, carg, "path", carg->path);
}

void file_crawl(void *arg)
{
	context_arg *carg = arg;

	uv_fs_t* req_stat = calloc(1, sizeof(*req_stat));
	req_stat->data = carg;
	uv_fs_stat(carg->loop, req_stat, carg->path, file_stat_size_cb);
}

void filetailer_directory_file_crawl_repeat_period(uv_timer_t *timer);
void filetailer_directory_file_crawl(void *arg)
{
	context_arg *carg = arg;

	if (carg->period && !carg->period_timer) {
		carg->period_timer = alligator_cache_get(ac->uv_cache_timer, sizeof(uv_timer_t));
		carg->period_timer->data = carg;
		uv_timer_init(carg->loop, carg->period_timer);
		uv_timer_start(carg->period_timer, filetailer_directory_file_crawl_repeat_period, carg->period, carg->period);
	}

	if (filetailer_parser_walks_root(carg)) {
		if (carg->parser_handler)
			alligator_multiparser(carg->host, strlen(carg->host), carg->parser_handler, NULL, carg);
		return;
	}

	if (carg->is_dir)
		directory_crawl(arg);
	else
		file_crawl(arg);
}

void filetailer_checksum(uv_fs_t *req) {
	file_handle *fh = req->data;
	context_arg *carg = fh->carg;
	ssize_t nread = req->result;
	uv_fs_req_cleanup(req);

	if (nread < 0) {
		carglog(carg, L_ERROR, "filetailer_checksum: Read error: %s\n", fh->pathname);
	}
	else if (nread == 0) {
		carglog(carg, L_ERROR, "filetailer_checksum: No result read: %s\n", fh->pathname);
	}
	else {
		uint64_t str_len = (uint64_t)nread;
		if (str_len >= fh->buffer.len)
			str_len = fh->buffer.len - 1;
		fh->buffer.base[str_len] = 0;
		if (carg->checksum)
		{
			if (!strcmp(carg->checksum, "crc32"))
			{
				uint64_t ret = xcrc32((unsigned char*)fh->buffer.base, str_len, 0);
				metric_add_labels2("file_checksum", &ret, DATATYPE_UINT, carg, "path", fh->pathname, "hash", "crc32");
			}
			else if (!strcmp(carg->checksum, "murmur3"))
			{
				uint64_t ret = murmurhash(fh->buffer.base, str_len, 0);
				metric_add_labels2("file_checksum", &ret, DATATYPE_UINT, carg, "path", fh->pathname, "hash", "murmur3");
			}
		}
		if (carg->calc_lines)
		{
			uint64_t k = 0;
			for (uint64_t i = 0; i < str_len - 1; i++, k++)
			{
				i += strcspn(fh->buffer.base+i, "\n");
			}
			metric_add_labels("file_lines", &k, DATATYPE_UINT, carg, "path", fh->pathname);
		}
	}
	uv_fs_close(carg->loop, &fh->close, fh->open.result, filetailer_close);
}

void file_on_open(uv_fs_t *req)
{
	file_handle *fh = req->data;
	int fd = (int)req->result;
	uv_fs_req_cleanup(req);
	context_arg *carg = fh->carg;

	if (!carg || alligator_stop_requested() || carg->lock) {
		if (fd != -1)
			close(fd);
		if (carg)
			filetailer_gate_release(carg, fh->pathname, 0);
		file_handler_struct_free(fh);
		return;
	}

	(carg->open_counter)++;
	if (fd != -1)
	{
		uint64_t offset;
		if (filetailer_is_parser_read(carg))
			offset = filetailer_sync_offset_from_fd(carg, fh->pathname, fd);
		else
			offset = file_stat_get_offset(ac->file_stat, fh->pathname, carg->state);

		if (carg->checksum || carg->calc_lines)
		{
			uv_fs_read(carg->loop, &fh->read, fd, &fh->buffer, 1, 0, filetailer_checksum);
			return;
		}
		if (filetailer_wants_content_read(carg))
		{
			carglog(carg, L_DEBUG, "read from file %s, offset %"u64"\n", fh->pathname, offset);
			fh->read_offset = offset;
			uv_fs_read(carg->loop, &fh->read, fd, &fh->buffer, 1, offset, filetailer_on_read);
			return;
		}

		filetailer_release_open_fd(carg, fh, fd);
		return;
	}
	else
	{
		carglog(carg, L_ERROR, "Error opening file: %s\n", fh->pathname);
		filetailer_gate_release(carg, fh->pathname, 0);
		file_handler_struct_free(fh);
	}
}

void filetailer_on_read(uv_fs_t *req) {
	file_handle *fh = req->data;
	context_arg *carg = fh->carg;
	ssize_t nread = req->result;
	uv_fs_req_cleanup(req);

	if (!carg || alligator_stop_requested() || carg->lock) {
		if (fh->open.result != -1)
			close((int)fh->open.result);
		if (carg)
			filetailer_gate_release(carg, fh->pathname, 0);
		file_handler_struct_free(fh);
		return;
	}

	(carg->read_counter)++;

	if (nread < 0) {
		carglog(carg, L_ERROR, "filetailer_on_read: Read error: %s\n", fh->pathname);
	}
	else if (nread == 0) {
		uint64_t filesize = get_file_size(fh->pathname);
		file_stat *fst = file_stat_get_or_create(ac->file_stat, fh->pathname, carg->state);
		if (fst && fh->read_offset > filesize) {
			carglog(carg, L_DEBUG, "filetailer_on_read: file shrunk %s, offset %"u64" > size %"u64", clamp (stream=%d)\n",
					fh->pathname, fh->read_offset, filesize, carg->state == FILESTAT_STATE_STREAM);
			file_stat_reset_on_rotation(fst, carg, filesize);
			fh->read_offset = fst->offset;
		} else {
			carglog(carg, L_DEBUG, "filetailer_on_read: EOF reached: %s, offset %"u64", size %"u64"\n",
					fh->pathname, fh->read_offset, filesize);
			if (fst && fh->read_offset < filesize)
				filetailer_mark_more_data(carg, fh->pathname);
		}
	}
	else {
		size_t buf_cap = fh->buffer.len;
		if (fh->buffer.base && buf_cap > 0 && nread > 0) {
			size_t str_len = (size_t)nread;
			if (str_len >= buf_cap)
				str_len = buf_cap - 1;
			carg->read_bytes_counter += str_len;
			fh->buffer.base[str_len] = '\0';

			carglog(carg, L_DEBUG, "filetailer_on_read: res OK: %s %"u64"\n", fh->pathname, (uint64_t)str_len);

			file_stat_add_offset(ac->file_stat, fh->pathname, carg, str_len);
			alligator_multiparser(fh->buffer.base, str_len, carg->parser_handler, NULL, carg);

			uint64_t new_offset = fh->read_offset + str_len;
			uint64_t filesize = get_file_size(fh->pathname);
			if (new_offset < filesize)
				filetailer_mark_more_data(carg, fh->pathname);
		}
	}
	uv_fs_close(carg->loop, &fh->close, fh->open.result, filetailer_close);

}

static void filetailer_fs_rearm_close_cb(uv_handle_t *handle)
{
	context_arg *carg;

	if (!handle)
		return;

	carg = handle->data;
	if (!carg || alligator_stop_requested() || carg->lock)
		return;

	uv_fs_event_init(carg->loop, (uv_fs_event_t *)handle);
	handle->data = carg;
	carg->fs_handle.data = carg;
	uv_fs_event_start((uv_fs_event_t *)handle, on_file_change, carg->path, UV_FS_EVENT_WATCH_ENTRY);
}

void on_file_change(uv_fs_event_t *handle, const char *filename, int events, int status)
{
	context_arg *carg = handle->data;
	carg->filename = filename;
	carglog(carg, L_DEBUG, "Change detected in '%s': %d\n", carg->filename, events);

	char pathname[1024];
	if (carg->is_dir)
		snprintf(pathname, 1023, "%s%s", carg->path, carg->filename);
	else
		snprintf(pathname, 1023, "%s", carg->path);

	if (carg->is_dir && !filetailer_basename_matches(carg, carg->filename)) {
		carglog(carg, L_DEBUG, "ignore change (glob): %s\n", pathname);
		return;
	}

	if (events & UV_RENAME) {
		struct stat st;
		file_stat *fst = file_stat_get_or_create(ac->file_stat, pathname, carg->state);
		if (fst) {
			if (stat(pathname, &st) == 0) {
				carglog(carg, L_DEBUG, "filetailer: rename on %s, reset offset (size %zu)\n",
					pathname, (size_t)st.st_size);
				file_stat_reset_on_rotation(fst, carg, (uint64_t)st.st_size);
				fst->dev = (uint64_t)st.st_dev;
				fst->ino = (uint64_t)st.st_ino;
			} else {
				file_stat_reset_on_rotation(fst, carg, 0);
			}
		}

		if (!carg->is_dir) {
			carglog(carg, L_DEBUG, "filetailer: re-arm watcher on rename for %s\n", carg->path);
			uv_fs_event_stop(&carg->fs_handle);
			if (!uv_is_closing((uv_handle_t *)&carg->fs_handle))
				uv_close((uv_handle_t *)&carg->fs_handle, filetailer_fs_rearm_close_cb);
		}
	}

	/* RENAME alone must schedule a read; do not wait for a separate UV_CHANGE. */
	if ((events & UV_RENAME) || (events & UV_CHANGE))
		filetailer_schedule_content_read(carg, pathname);

	if ((events & UV_CHANGE) && carg->file_stat)
	{
		uv_fs_t* req_stat = calloc(1, sizeof(*req_stat));
		req_stat->data = carg;
		uv_fs_stat(carg->loop, req_stat, pathname, file_stat_cb);
	}
}

char* filetailer_handler(context_arg *carg)
{
	uv_loop_t *loop = carg->loop;

	carg->path = carg->host;

	/* Key must stay unique per aggregate (include basename glob / match=). */
	if (carg->key)
		free(carg->key);
	if (carg->file_match && carg->file_match[0]) {
		size_t n = strlen(carg->host) + strlen(carg->file_match) + 1;
		carg->key = malloc(n);
		if (carg->key)
			snprintf(carg->key, n, "%s%s", carg->host, carg->file_match);
	} else {
		carg->key = strdup(carg->host);
	}

	filetailer_apply_path_glob(carg);

	if (carg->path[strlen(carg->path)-1] == '/')
		carg->is_dir = 1;
	/* postfix/openclaw walk the tree themselves; treat the URL as a directory root. */
	if (filetailer_parser_walks_root(carg))
		carg->is_dir = 1;

	carg->fs_handle.data = carg;

	if ((carg->file_stat || carg->calc_lines || carg->checksum || carg->parser_handler ||
	     carg->parser_name || carg->log_ch_raw_n) && carg->notify != 2)
	{
		carglog(carg, L_DEBUG, "create file handler with carg->path %s\n", carg->path);
		alligator_ht_insert(ac->file_aggregator, &(carg->node), carg, tommy_strhash_u32(0, carg->key));
	}

	if (carg->notify)
	{
		carglog(carg, L_DEBUG, "run notify %s\n", carg->path);
		uv_fs_event_init(loop, &carg->fs_handle);
		uv_fs_event_start(&carg->fs_handle, on_file_change, carg->path, UV_FS_EVENT_WATCH_ENTRY);
	}

	if (carg->state == FILESTAT_STATE_STREAM) {
		file_stat_get_offset(ac->file_stat, carg->path, carg->state);
	}

	return "file";
}

static void filetailer_drain_loop(uv_loop_t *loop, context_arg *carg)
{
	unsigned i;

	if (!loop || !carg)
		return;

	for (i = 0; i < 64; ++i) {
		int pending = 0;

		if (carg->filetailer_restart_idle.loop)
			pending = 1;
		if (carg->notify && carg->fs_handle.loop)
			pending = 1;
		if (!pending)
			break;
		uv_run(loop, UV_RUN_NOWAIT);
	}
}

void filetailer_shutdown(void)
{
	uv_loop_t *loop;
	unsigned i;

	if (!ac)
		return;

	loop = ac->loop;
	if (!loop)
		return;

	if (ac->filetailer_timer.loop && !uv_is_closing((uv_handle_t *)&ac->filetailer_timer)) {
		uv_timer_stop(&ac->filetailer_timer);
		uv_close((uv_handle_t *)&ac->filetailer_timer, NULL);
		for (i = 0; i < 64; ++i)
			uv_run(loop, UV_RUN_NOWAIT);
	}
}

static void filetailer_close_uv_handles(context_arg *carg)
{
	uv_loop_t *loop;

	if (!carg)
		return;

	loop = carg->loop;
	carg_uv_detach_timers(carg);

	if (carg->filetailer_restart_idle.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->filetailer_restart_idle)) {
		uv_idle_stop(&carg->filetailer_restart_idle);
		uv_close((uv_handle_t *)&carg->filetailer_restart_idle, NULL);
		carg->filetailer_restart_idle_active = 0;
	}

	if (carg->notify &&
	    carg->fs_handle.loop &&
	    !uv_is_closing((uv_handle_t *)&carg->fs_handle)) {
		uv_fs_event_stop(&carg->fs_handle);
		uv_close((uv_handle_t *)&carg->fs_handle, NULL);
	}

	filetailer_drain_loop(loop, carg);
}

void filetailer_handler_del(context_arg *carg)
{
	if (!carg)
		return;

	carg->lock = 1;

	/* Always unlink from aggregators before carg_free — leaving context_node
	 * inside a freed block corrupts tommy bucket lists on later remove/search
	 * (shutdown SIGSEGV in aggregators_free). */
	aggregators_ht_unlink(carg);

	if (ac && ac->file_aggregator)
		alligator_ht_remove_existing(ac->file_aggregator, &(carg->node));

	filetailer_close_uv_handles(carg);
	carg_free(carg);
}

void for_filetailer_directory_file_crawl(void *arg)
{
	filetailer_directory_file_crawl(arg);
}

void filetailer_directory_file_crawl_repeat_period(uv_timer_t *timer)
{
	context_arg *carg = timer->data;
	if (!carg->period)
		return;

	filetailer_directory_file_crawl((void*)carg);
}


void failtailer_crawl(uv_timer_t* handle) {
	(void)handle;
	alligator_ht_foreach(ac->file_aggregator, for_filetailer_directory_file_crawl);
}

void filetailer_crawl_handler()
{
	uv_loop_t *loop = ac->loop;

	uv_timer_init(loop, &ac->filetailer_timer);
	uv_timer_start(&ac->filetailer_timer, failtailer_crawl, ac->aggregator_startup, ac->file_aggregator_repeat);
}

void filetailer_write_state_foreach(void *funcarg, void *arg)
{
	file_stat *fstat = arg;
	string *str = funcarg;

	if (fstat->state != FILESTAT_STATE_SAVE)
		return;

	glog(L_DEBUG, "filetailer: save file_stat key=%s offset=%"u64" mtime=%"u64"\n", fstat->key, fstat->offset, fstat->modify);

	string_cat(str, "3", 1);
	string_cat(str, "key", 3);
	uint64_t key_len = strlen(fstat->key);
	string_uint(str, key_len);
	string_cat(str, fstat->key, key_len);
	string_cat(str, "\t", 1);
	
	string_cat(str, "6", 1);
	string_cat(str, "offset", 6);
	string_uint(str, fstat->offset);
	string_cat(str, "\t", 1);

	string_cat(str, "6", 1);
	string_cat(str, "modify", 6);
	string_uint(str, fstat->modify);
	string_cat(str, "\n", 1);
}

void filetailer_write_state(alligator_ht *hash)
{
	uint64_t hash_size = alligator_ht_count(hash);
	if (!hash_size)
		return;

	string *str = string_init(1024);
	string_cat(str, "/alligator/file_stat/v1/\n", 25);
	alligator_ht_foreach_arg(hash, filetailer_write_state_foreach, str);
	if (str->l > 25)
	{
		char dirtowrite[255];
		const char *dir = ac->persistence_dir ? ac->persistence_dir : "/var/lib/alligator";
		snprintf(dirtowrite, sizeof(dirtowrite), "%s/file_stat", dir);
		write_to_file(dirtowrite, str->s, str->l, free, str);
	}
	else
		string_free(str);

}

void filestat_restore_v1(char *buf, size_t len)
{
	const size_t FILETAILER_RESTORE_FIELD_MAX = 1024;
	buf += 25;
	len -= 25;

	uint64_t cur = 0;

	while (cur < len)
	{
		uint64_t n_end = strcspn(buf+cur, "\n") + cur;
		char key[255];
		uint64_t offset = 0;
		*key = 0;
		while (cur < n_end)
		{
			char *tmp = buf;
			uint64_t size = strtoull(buf+cur, &tmp, 10);
			uint64_t t_end = strcspn(buf+cur, "\t") + cur;

			char object[FILETAILER_RESTORE_FIELD_MAX];
			size_t object_copy = size < (sizeof(object) - 1) ? size : (sizeof(object) - 1);
			strlcpy(object, tmp, object_copy + 1);
			tmp += size;

			uint64_t valsize = strtoull(tmp, &tmp, 10);
			if (*tmp == '\t' || *tmp == '\n')
			{
				glog(L_DEBUG, "filetailer: restore v1 %s val=%"u64"\n", object, valsize);
				if (!strcmp(object, "offset"))
				{
					offset = valsize;
				}
			}
			else
			{
				char value[FILETAILER_RESTORE_FIELD_MAX];
				size_t value_copy = valsize < (sizeof(value) - 1) ? valsize : (sizeof(value) - 1);
				strlcpy(value, tmp, value_copy + 1);
				glog(L_DEBUG, "filetailer: restore v1 '%s'='%s'\n", object, value);

				if (!strcmp(object, "key"))
				{
					strlcpy(key, value, sizeof(key));
				}
			}

			cur = t_end;
			if (buf[t_end] == '\t')
				cur ++;
		}

		if (*key)
			file_stat_add_offset(ac->file_stat, key, NULL, offset);

		cur = n_end+1;
	}
}

void filestat_read_callback(char *buf, size_t len, void *data, char *filename)
{
	if (!strncmp(buf, "/alligator/file_stat/v1/\n", 25))
	{
		filestat_restore_v1(buf, len);
	}
}

void filestat_restore()
{
	char path[255];
	uv_fs_t req;
	const char *dir = ac->persistence_dir ? ac->persistence_dir : "/var/lib/alligator";
	int rc;

	snprintf(path, sizeof(path), "%s/file_stat", dir);

	/* Synchronous. An async uv_fs_stat is still queued when shutdown calls
	 * exit(0), so the callback that freed req->data never ran. libuv runs
	 * the request inline when the callback is NULL (loop may be NULL). */
	memset(&req, 0, sizeof(req));
	rc = uv_fs_stat(NULL, &req, path, NULL);
	uv_fs_req_cleanup(&req);
	if (rc < 0)
		return;

	read_from_file(strdup(path), 0, filestat_read_callback, NULL);
}
