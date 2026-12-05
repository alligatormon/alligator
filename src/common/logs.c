#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <common/selector.h>
#include <common/logs.h>
#include <common/log_spool.h>
#include <common/log_tcp.h>
#include <common/log_http.h>
#include <common/log_kafka.h>
#include <common/log_elastic.h>
#include <common/log_json.h>
#include <common/log_jansson.h>
#include <sys/types.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <jansson.h>
#include "events/context_arg.h"
#include "common/url.h"
#include "common/revocation.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "main.h"

extern aconf *ac;

static log_channel log_default_channel;
#define LOG_CHANNEL_INHERIT (-1)

static int log_channel_time_enabled(log_channel *ch)
{
	if (ch && !ch->is_default && ch->time != LOG_CHANNEL_INHERIT)
		return ch->time;
	return ac && ac->log_time;
}

static int log_channel_form(log_channel *ch)
{
	if (ch && !ch->is_default && ch->form != LOG_CHANNEL_INHERIT)
		return ch->form;
	return ac ? ac->log_form : FORM_SIMPLE;
}

static int log_syslog_pri(int priority)
{
	int sev;

	switch (priority) {
	case L_FATAL:
		sev = 2;
		break;
	case L_ERROR:
		sev = 3;
		break;
	case L_WARN:
		sev = 4;
		break;
	case L_INFO:
		sev = 6;
		break;
	case L_DEBUG:
	case L_TRACE:
		sev = 7;
		break;
	default:
		sev = 6;
		break;
	}

	/* RFC5424/RFC3164: facility USER (1) * 8 + severity */
	return 8 + sev;
}

static size_t log_append_syslog_prefix(log_channel *ch, char *buf, size_t bufsz, size_t off, int priority)
{
	struct timeval tv;
	time_t sec;
	struct tm tm_now;
	char hostname[256];
	int n;

	if (!buf || off >= bufsz)
		return off;

	if (gettimeofday(&tv, NULL) != 0)
		return off;

	sec = tv.tv_sec;
#if defined(_WIN32)
	localtime_s(&tm_now, &sec);
#else
	localtime_r(&sec, &tm_now);
#endif

	{
		static char hostname_cache[256];
		static int hostname_ready;

		if (!hostname_ready) {
			hostname_cache[0] = '\0';
#if !defined(_WIN32)
			if (gethostname(hostname_cache, sizeof(hostname_cache)) != 0)
				hostname_cache[0] = '\0';
#endif
			if (!hostname_cache[0])
				snprintf(hostname_cache, sizeof(hostname_cache), "localhost");
			hostname_ready = 1;
		}
		snprintf(hostname, sizeof(hostname), "%s", hostname_cache);
	}

	n = snprintf(buf + off, bufsz - off,
	    "<%d>%s %2d %02d:%02d:%02d %s alligator: ",
	    log_syslog_pri(priority),
	    (const char *[]){"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"}[tm_now.tm_mon],
	    tm_now.tm_mday, tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
	    hostname);
	(void)ch;

	if (n > 0 && (size_t)n < bufsz - off)
		off += (size_t)n;

	return off;
}

static const char *log_channel_time_format(log_channel *ch)
{
	if (ch && !ch->is_default && ch->time_format && ch->time_format[0])
		return ch->time_format;
	if (ac && ac->log_time_format && ac->log_time_format[0])
		return ac->log_time_format;
	return "%Y-%m-%d %H:%M:%S";
}

/* 1 = fully sent, 0 = dropped/short, -1 = hard error / bad fd */
static int log_channel_write(log_channel *ch, const char *data, size_t len)
{
	ssize_t n;
	size_t off = 0;
	int retries = 0;

	if (!ch || !data || !len)
		return -1;
	if (ch->socket < 0)
		return -1;

	while (off < len) {
		if (ch->dest_kind == LOG_DEST_UDP)
			n = send(ch->socket, data + off, len - off, MSG_NOSIGNAL);
		else
			n = write(ch->socket, data + off, len - off);

		if (n < 0) {
			if (errno == EINTR && retries < 3) {
				retries++;
				continue;
			}
			if (errno == EAGAIN || errno == EWOULDBLOCK)
				return off ? 0 : 0;
			return -1;
		}
		if (n == 0)
			return off ? 0 : -1;
		off += (size_t)n;
		retries = 0;
	}

	return 1;
}

static size_t log_append_timestamp_prefix(log_channel *ch, char *buf, size_t bufsz, size_t off)
{
	struct timeval tv;
	time_t sec;
	struct tm tm_now;
	char ts[128];
	const char *fmt;
	int n;

	if (!ch || !log_channel_time_enabled(ch) || off >= bufsz)
		return off;

	if (gettimeofday(&tv, NULL) != 0)
		return off;

	sec = tv.tv_sec;
#if defined(_WIN32)
	localtime_s(&tm_now, &sec);
#else
	localtime_r(&sec, &tm_now);
#endif

	fmt = log_channel_time_format(ch);
	if (!strftime(ts, sizeof(ts), fmt, &tm_now))
		return off;

	if ((ch && !ch->is_default && ch->time_format && ch->time_format[0]) ||
	    (ac && ac->log_time_format && ac->log_time_format[0]))
		n = snprintf(buf + off, bufsz - off, "%s ", ts);
	else
		n = snprintf(buf + off, bufsz - off, "%s.%03d ", ts, (int)(tv.tv_usec / 1000));

	if (n > 0 && (size_t)n < bufsz - off)
		off += (size_t)n;

	return off;
}

static size_t log_append_level_prefix(char *buf, size_t bufsz, size_t off, int priority)
{
	char *level;
	int n;

	if (off >= bufsz)
		return off;

	level = get_log_level_by_id((uint64_t)priority);
	if (!level)
		level = "unknown";

	n = snprintf(buf + off, bufsz - off, "level=%s ", level);
	if (n > 0 && (size_t)n < bufsz - off)
		off += (size_t)n;

	return off;
}

static size_t log_append_context_prefix(log_channel *ch, context_arg *carg, char *buf, size_t bufsz, size_t off)
{
	const char *ctx;
	int n;

	if (!ch || !carg || off >= bufsz)
		return off;

	ctx = carg->key ? carg->key : (carg->host[0] ? carg->host : NULL);
	if (!ctx)
		return off;

	if (ch->name && !ch->is_default)
		n = snprintf(buf + off, bufsz - off, "[%s/%s] ", ch->name, ctx);
	else
		n = snprintf(buf + off, bufsz - off, "[%s] ", ctx);

	if (n > 0 && (size_t)n < bufsz - off)
		off += (size_t)n;

	return off;
}

/* Collapse CR/LF inside a message body so one logical event stays one physical
 * line. Keeps a single trailing '\n' when present. */
static void log_sanitize_line_body(char *msg, size_t len)
{
	size_t end;
	size_t i;

	if (!msg || !len)
		return;

	end = len;
	if (msg[end - 1] == '\n')
		end--;

	for (i = 0; i < end; i++) {
		if (msg[i] == '\n' || msg[i] == '\r')
			msg[i] = ' ';
	}
}

#define LOG_LINE_STACK_SZ 2048

/*
 * Format a diagnostic line. Prefer caller-provided stack buffer; malloc only
 * when the formatted line does not fit. *heap_owned is 1 when the return value
 * must be freed by the caller.
 */
static char *log_format_line(log_channel *ch, context_arg *carg, int priority,
    const char *format, va_list args, char *stack, size_t stacksz,
    size_t *outlen, int *heap_owned)
{
	va_list args2;
	size_t off = 0;
	int msglen;
	char *buf;
	size_t cap;

	if (heap_owned)
		*heap_owned = 0;
	if (!stack || stacksz < 64)
		return NULL;

	if (log_channel_form(ch) == FORM_SYSLOG) {
		off = log_append_syslog_prefix(ch, stack, stacksz, off, priority);
		off = log_append_level_prefix(stack, stacksz, off, priority);
		off = log_append_context_prefix(ch, carg, stack, stacksz, off);
	} else {
		off = log_append_timestamp_prefix(ch, stack, stacksz, off);
		off = log_append_level_prefix(stack, stacksz, off, priority);
		off = log_append_context_prefix(ch, carg, stack, stacksz, off);
	}

	/* Prefix itself overflowed the stack probe — fall through to heap. */
	if (off + 1 >= stacksz)
		goto heap_path;

	va_copy(args2, args);
	msglen = vsnprintf(stack + off, stacksz - off, format, args2);
	va_end(args2);
	if (msglen < 0)
		return NULL;

	if ((size_t)msglen < stacksz - off) {
		log_sanitize_line_body(stack + off, (size_t)msglen);
		if (outlen)
			*outlen = off + (size_t)msglen;
		return stack;
	}

heap_path:
	/* Recompute prefix length into a temporary, then allocate exact size. */
	{
		char pfx[512];
		size_t poff = 0;

		if (log_channel_form(ch) == FORM_SYSLOG) {
			poff = log_append_syslog_prefix(ch, pfx, sizeof(pfx), poff, priority);
			poff = log_append_level_prefix(pfx, sizeof(pfx), poff, priority);
			poff = log_append_context_prefix(ch, carg, pfx, sizeof(pfx), poff);
		} else {
			poff = log_append_timestamp_prefix(ch, pfx, sizeof(pfx), poff);
			poff = log_append_level_prefix(pfx, sizeof(pfx), poff, priority);
			poff = log_append_context_prefix(ch, carg, pfx, sizeof(pfx), poff);
		}

		va_copy(args2, args);
		msglen = vsnprintf(NULL, 0, format, args2);
		va_end(args2);
		if (msglen < 0)
			return NULL;

		cap = poff + (size_t)msglen + 1;
		buf = malloc(cap);
		if (!buf)
			return NULL;

		if (poff)
			memcpy(buf, pfx, poff);
		off = poff;

		va_copy(args2, args);
		msglen = vsnprintf(buf + off, cap - off, format, args2);
		va_end(args2);
		if (msglen < 0) {
			free(buf);
			return NULL;
		}
		log_sanitize_line_body(buf + off, (size_t)msglen);
		off += (size_t)msglen;
		if (outlen)
			*outlen = off;
		if (heap_owned)
			*heap_owned = 1;
		return buf;
	}
}

static char *log_format_line_alloc(log_channel *ch, context_arg *carg, int priority,
    const char *format, va_list args, size_t *outlen)
{
	char stack[LOG_LINE_STACK_SZ];
	int owned = 0;
	size_t len = 0;
	char *line;
	char *copy;

	line = log_format_line(ch, carg, priority, format, args, stack, sizeof(stack), &len, &owned);
	if (!line)
		return NULL;
	if (outlen)
		*outlen = len;
	if (owned)
		return line;

	copy = malloc(len ? len : 1);
	if (!copy)
		return NULL;
	if (len)
		memcpy(copy, line, len);
	return copy;
}

static char *log_format_raw_plain_alloc(log_channel *ch, const char *data, size_t len, size_t *outlen)
{
	size_t off = 0;
	size_t cap = len + 128;
	char *buf;

	if (!data || !len)
		return NULL;

	buf = malloc(cap);
	if (!buf)
		return NULL;

	off = log_append_timestamp_prefix(ch, buf, cap, off);

	if (off + len >= cap)
	{
		cap = off + len + 1;
		{
			char *grown = realloc(buf, cap);
			if (!grown)
			{
				free(buf);
				return NULL;
			}
			buf = grown;
		}
	}

	memcpy(buf + off, data, len);
	off += len;

	if (outlen)
		*outlen = off;

	return buf;
}

static void log_channel_spool_destroy(log_channel *ch, int unlink_file)
{
	log_spool *sp;

	if (!ch)
		return;
	pthread_mutex_lock(&ch->spool_lock);
	sp = ch->spool;
	ch->spool = NULL;
	pthread_mutex_unlock(&ch->spool_lock);
	if (sp)
		log_spool_destroy(sp, unlink_file);
}

static void log_channel_spool_attach(log_channel *ch)
{
	uint64_t memory;
	uint64_t disk_size;
	unsigned threads;
	log_spool *old;
	log_spool *new_sp;
	int want_disk;
	int same_path;
	int import_ok = 1;
	int unlink_old = 0;

	if (!ch)
		return;
	if (ch->dest_kind != LOG_DEST_TCP && ch->dest_kind != LOG_DEST_HTTP)
		return;

	if (!ch->buffer_configured) {
		ch->buffer_memory = LOG_SPOOL_DEFAULT_MEMORY;
		ch->buffer_disk_size = LOG_SPOOL_DEFAULT_DISK;
		ch->buffer_threads = LOG_SPOOL_DEFAULT_THREADS;
	}

	memory = ch->buffer_memory;
	if (memory == 0) {
		log_channel_spool_destroy(ch, 0);
		return;
	}

	disk_size = ch->buffer_disk_size ? ch->buffer_disk_size : LOG_SPOOL_DEFAULT_DISK;
	threads = ch->buffer_threads ? ch->buffer_threads : LOG_SPOOL_DEFAULT_THREADS;
	if (threads > LOG_SPOOL_MAX_THREADS)
		threads = LOG_SPOOL_MAX_THREADS;
	ch->buffer_threads = threads;

	if (log_spool_matches_config(ch->spool, memory, ch->buffer_disk, disk_size, threads))
		return;

	if (ch->spool && log_spool_same_disk_tier(ch->spool, ch->buffer_disk, disk_size)) {
		log_spool_apply_config(ch->spool, memory, disk_size, threads);
		log_spool_account_bytes(ch->spool);
		return;
	}

	old = ch->spool;
	new_sp = log_spool_create(ch, memory, ch->buffer_disk, disk_size, threads);
	if (!new_sp)
		return;

	want_disk = ch->buffer_disk && ch->buffer_disk[0];
	same_path = old && log_spool_same_file_path(old, new_sp);

	if (old) {
		log_spool_begin_close(old);
		log_spool_wait_idle(old);

		if (want_disk) {
			log_spool_flush_queues_to_disk(old);
			if (same_path)
				log_spool_transfer_disk_cursors(old, new_sp);
			else if (log_spool_disk_bytes(old) > 0)
				import_ok = log_spool_import_disk(old, new_sp) == 0;
			log_spool_move_queues(old, new_sp);
		} else {
			int drain_pass;

			log_spool_flush_queues_to_disk(old);
			for (drain_pass = 0; drain_pass < 64; drain_pass++) {
				log_spool_drain_disk_to_mem(old);
				if (log_spool_file_bytes(old) == 0)
					break;
			}
			log_spool_move_queues(old, new_sp);
		}
	}

	pthread_mutex_lock(&ch->spool_lock);
	ch->spool = new_sp;
	pthread_mutex_unlock(&ch->spool_lock);

	if (old) {
		if (!same_path && import_ok && log_spool_disk_bytes(old) == 0 &&
		    log_spool_memory_bytes(old) == 0)
			unlink_old = 1;
		log_spool_destroy(old, unlink_old);
	}

	log_spool_account_bytes(new_sp);
	if (log_spool_disk_bytes(new_sp) > 0)
		log_spool_kick_migrate(new_sp);
}

void log_channel_set_buffer(log_channel *ch, uint64_t memory, const char *disk_dir,
    uint64_t disk_size, unsigned threads)
{
	if (!ch)
		return;

	ch->buffer_configured = 1;
	ch->buffer_memory = memory;
	if (ch->buffer_disk) {
		free(ch->buffer_disk);
		ch->buffer_disk = NULL;
	}
	if (disk_dir && disk_dir[0])
		ch->buffer_disk = strdup(disk_dir);
	ch->buffer_disk_size = disk_size;
	ch->buffer_threads = threads ? threads : LOG_SPOOL_DEFAULT_THREADS;
	if (ch->buffer_threads > LOG_SPOOL_MAX_THREADS)
		ch->buffer_threads = LOG_SPOOL_MAX_THREADS;
}

static void log_channel_close_socket(log_channel *ch)
{
	if (!ch)
		return;

	if (ch->dest_kind == LOG_DEST_TCP)
	{
		log_tcp_sink_close(ch);
		return;
	}

	if (ch->dest_kind == LOG_DEST_HTTP)
	{
		log_http_sink_close(ch);
		return;
	}

	if (ch->dest_kind == LOG_DEST_KAFKA)
	{
		log_kafka_sink_close(ch);
		return;
	}

	if (ch->socket <= 2)
		return;

	close(ch->socket);
	ch->socket = fileno(stdout);
	ch->dest_kind = LOG_DEST_FD;
	if (ch->host) {
		free(ch->host);
		ch->host = NULL;
	}
}

static void log_channel_sink_write(log_channel *ch, const char *data, size_t len, const char *kind)
{
	int rc;

	if (!ch || !data || !len)
		return;

	if (!kind || !kind[0])
		kind = "unknown";

	if (log_channel_is_kafka(ch)) {
		log_kafka_sink_write(ch, data, len, kind);
		return;
	}
	if (log_channel_is_http(ch)) {
		log_http_sink_write(ch, data, len, kind);
		return;
	}
	if (log_channel_is_tcp(ch)) {
		log_tcp_sink_write(ch, data, len, kind);
		return;
	}

	rc = log_channel_write(ch, data, len);
	if (rc > 0)
		log_channel_account(ch, kind, "sent", NULL);
	else if (rc == 0)
		log_channel_account(ch, kind, "dropped", "write");
	else
		log_channel_account(ch, kind, "error", "write");
}

static uint8_t log_acct_prom_sent;
static uint8_t log_acct_prom_dropped;
static uint8_t log_acct_prom_errors;

void log_channel_account_flush(void)
{
	/* Kept for API stability; accounting is immediate (no batch buffer). */
}

void log_channel_account(const log_channel *ch, const char *kind, const char *result, const char *reason)
{
	static __thread int busy;
	const char *cname;
	int64_t one = 1;
	int saved_carg_level;
	int saved_ac_level;

	/* busy: metric_update may carglog(TRACE); wrlog would account again.
	   metrictree_lock_held: serialize holds tree rdlock; accounting would
	   wrlock the same tree (rdlock→wrlock self-deadlock). The log line is
	   already written; only skip the metric_update_* side effect. */
	if (!ac || !ac->system_carg || !result || busy || metrictree_lock_held())
		return;
	if (!kind || !kind[0])
		kind = "unknown";
	cname = (ch && ch->name && ch->name[0]) ? ch->name : "default";

	busy = 1;
	saved_carg_level = ac->system_carg->log_level;
	saved_ac_level = ac->log_level;
	ac->system_carg->log_level = L_OFF;
	ac->log_level = L_OFF;

	if (!strcmp(result, "sent")) {
		if (!log_acct_prom_sent) {
			namespace_metric_family_set_prom_type(ac->system_carg,
				"alligator_log_channel_sent_total", METRIC_TYPE_COUNTER);
			log_acct_prom_sent = 1;
		}
		metric_update_labels2("alligator_log_channel_sent_total", &one, DATATYPE_INT,
			ac->system_carg, "channel", (char *)cname, "kind", (char *)kind);
	} else if (!strcmp(result, "dropped")) {
		if (!reason || !reason[0])
			reason = "unknown";
		if (!log_acct_prom_dropped) {
			namespace_metric_family_set_prom_type(ac->system_carg,
				"alligator_log_channel_dropped_total", METRIC_TYPE_COUNTER);
			log_acct_prom_dropped = 1;
		}
		metric_update_labels3("alligator_log_channel_dropped_total", &one, DATATYPE_INT,
			ac->system_carg, "channel", (char *)cname, "kind", (char *)kind, "reason", (char *)reason);
	} else if (!strcmp(result, "error")) {
		if (!reason || !reason[0])
			reason = "unknown";
		if (!log_acct_prom_errors) {
			namespace_metric_family_set_prom_type(ac->system_carg,
				"alligator_log_channel_errors_total", METRIC_TYPE_COUNTER);
			log_acct_prom_errors = 1;
		}
		metric_update_labels3("alligator_log_channel_errors_total", &one, DATATYPE_INT,
			ac->system_carg, "channel", (char *)cname, "kind", (char *)kind, "reason", (char *)reason);
	}

	ac->system_carg->log_level = saved_carg_level;
	ac->log_level = saved_ac_level;
	busy = 0;
}

static int log_channel_open_dest(log_channel *ch, char *dest)
{
	if (!ch)
		return -1;

	log_channel_close_socket(ch);

	if (!dest) {
		ch->socket = fileno(stdout);
		ch->dest_kind = LOG_DEST_FD;
	} else if (!strncmp(dest, "stdout", 6)) {
		ch->socket = fileno(stdout);
		ch->dest_kind = LOG_DEST_FD;
	} else if (!strncmp(dest, "stderr", 6)) {
		ch->socket = fileno(stderr);
		ch->dest_kind = LOG_DEST_FD;
	} else if (!strncmp(dest, "udp://", 6)) {
		host_aggregator_info *hi = parse_url(dest, strlen(dest));
		if (!hi) {
			ch->socket = fileno(stdout);
			ch->dest_kind = LOG_DEST_FD;
			return 0;
		}

		if (ch->host)
			free(ch->host);

		ch->host = strdup(hi->host);
		ch->port = (int)strtoull(hi->port, NULL, 10);
		bzero(&ch->soaddr, sizeof(ch->soaddr));
		ch->soaddr.sin_addr.s_addr = inet_addr(ch->host);
		ch->soaddr.sin_port = htons(ch->port);
		ch->soaddr.sin_family = AF_INET;
		ch->socket = socket(AF_INET, SOCK_DGRAM, 0);
		ch->dest_kind = LOG_DEST_UDP;

		if (connect(ch->socket, (struct sockaddr *)&ch->soaddr, sizeof(ch->soaddr)) < 0) {
			glog(L_ERROR, "log: udp_connect_failed host=%s port=%d error=%s\n",
				ch->host ? ch->host : "?", ch->port, strerror(errno));
			ch->socket = fileno(stdout);
			ch->dest_kind = LOG_DEST_FD;
		}

		url_free(hi);
	} else if (!strncmp(dest, "tcp://", 6)) {
		host_aggregator_info *hi = parse_url(dest, strlen(dest));
		if (!hi) {
			ch->socket = fileno(stdout);
			ch->dest_kind = LOG_DEST_FD;
			log_channel_spool_destroy(ch, 0);
			return 0;
		}

		if (ch->host)
			free(ch->host);

		ch->host = strdup(hi->host);
		ch->port = (int)strtoull(hi->port, NULL, 10);
		log_tcp_sink_open(ch, ch->host, ch->port);
		log_channel_spool_attach(ch);
		log_tcp_sink_bind_spool(ch);
		url_free(hi);
	} else if (!strncmp(dest, "http://", 7) || !strncmp(dest, "https://", 8)) {
		host_aggregator_info *hi = parse_url(dest, strlen(dest));
		int use_tls;

		if (!hi) {
			ch->socket = fileno(stdout);
			ch->dest_kind = LOG_DEST_FD;
			log_channel_spool_destroy(ch, 0);
			return 0;
		}

		if (ch->host)
			free(ch->host);

		ch->host = strdup(hi->host);
		ch->port = (int)strtoull(hi->port, NULL, 10);
		if (ch->log_format == LOG_FORMAT_INHERIT)
			ch->log_format = LOG_FORMAT_ELASTIC;
		use_tls = !strncmp(dest, "https://", 8) || hi->tls;
		log_http_sink_open(ch, ch->host, ch->port, hi->query, hi->auth, use_tls);
		log_channel_spool_attach(ch);
		log_http_sink_bind_spool(ch);
		url_free(hi);
	} else if (!strncmp(dest, "kafka://", 8)) {
		log_kafka_sink_open(ch, dest);
	} else if (!strncmp(dest, "file://", 7)) {
		host_aggregator_info *hi = parse_url(dest, strlen(dest));
		if (!hi) {
			ch->socket = fileno(stdout);
			ch->dest_kind = LOG_DEST_FD;
			return 0;
		}

		ch->socket = open(hi->host, O_WRONLY|O_APPEND|O_CREAT, S_IRUSR|S_IWUSR|S_IRGRP|S_IROTH);
		ch->dest_kind = LOG_DEST_FD;
		if (ch->socket < 0) {
			fprintf(stderr, "log file: open failed path=%s error=%s\n",
				hi->host ? hi->host : "?", strerror(errno));
			log_channel_account(ch, "diag", "error", "open");
			ch->socket = fileno(stderr);
			ch->dest_kind = LOG_DEST_FD;
		}
		url_free(hi);
	} else {
		ch->socket = fileno(stdout);
		ch->dest_kind = LOG_DEST_FD;
	}

	if (ch->dest_kind != LOG_DEST_TCP && ch->dest_kind != LOG_DEST_HTTP)
		log_channel_spool_destroy(ch, 0);

	return 0;
}

int log_channel_compare(const void *arg, const void *obj)
{
	const char *s1 = arg;
	const char *s2 = ((log_channel *)obj)->name;
	return strcmp(s1, s2);
}

static int log_channels_spool_lock_inited;

void log_channels_init(void)
{
	log_default_channel.name = (char *)"default";
	log_default_channel.is_default = 1;
	log_default_channel.form = LOG_CHANNEL_INHERIT;
	log_default_channel.time = LOG_CHANNEL_INHERIT;
	log_default_channel.socket = fileno(stdout);
	log_default_channel.kafka_key = NULL;
	log_default_channel.kafka_options = NULL;
	if (!log_channels_spool_lock_inited) {
		pthread_mutex_init(&log_default_channel.spool_lock, NULL);
		log_channels_spool_lock_inited = 1;
	}

	if (!ac->log_channels) {
		ac->log_channels = calloc(1, sizeof(alligator_ht));
		alligator_ht_init(ac->log_channels);
	}
}

static void log_channel_free_foreach(void *funcarg, void *arg)
{
	(void)funcarg;
	log_channel *ch = arg;

	if (!ch || ch->is_default)
		return;

	log_channel_close_socket(ch);
	log_channel_spool_destroy(ch, 1);
	free(ch->name);
	free(ch->dest);
	free(ch->kafka_key);
	if (ch->kafka_options)
		json_decref(ch->kafka_options);
	free(ch->time_format);
	free(ch->log_index);
	free(ch->tls_cert_file);
	free(ch->tls_key_file);
	free(ch->tls_ca_file);
	free(ch->buffer_disk);
	pthread_mutex_destroy(&ch->spool_lock);
	free(ch);
}

void log_channels_free(void)
{
	if (!ac || !ac->log_channels)
		return;

	log_tcp_sink_close(log_channel_default());
	log_http_sink_close(log_channel_default());
	log_kafka_sink_close(log_channel_default());
	log_channel_spool_destroy(log_channel_default(), 0);
	alligator_ht_foreach_arg(ac->log_channels, log_channel_free_foreach, NULL);
	alligator_ht_done(ac->log_channels);
	free(ac->log_channels);
	ac->log_channels = NULL;
	log_spool_pool_join();
}

log_channel *log_channel_default(void)
{
	log_default_channel.dest = ac ? ac->log_dest : NULL;
	log_default_channel.form = ac ? ac->log_form : FORM_SIMPLE;
	log_default_channel.time = ac ? ac->log_time : 0;
	log_default_channel.time_format = ac ? ac->log_time_format : NULL;
	log_default_channel.socket = ac ? ac->log_socket : fileno(stdout);
	return &log_default_channel;
}

log_channel *log_channel_get(const char *name)
{
	log_channel *ch;

	if (!name || !name[0] || !strcmp(name, "default"))
		return log_channel_default();

	if (!ac || !ac->log_channels)
		return log_channel_default();

	ch = alligator_ht_search(ac->log_channels, log_channel_compare, (char *)name,
	    tommy_strhash_u32(0, name));
	if (!ch)
		return log_channel_default();

	return ch;
}

log_channel *log_channel_find(const char *name)
{
	if (!name || !name[0] || !strcmp(name, "default"))
		return log_channel_default();

	if (!ac || !ac->log_channels)
		return NULL;

	return alligator_ht_search(ac->log_channels, log_channel_compare, (char *)name,
	    tommy_strhash_u32(0, name));
}

log_channel **log_channel_list_dup(log_channel **src, size_t n)
{
	log_channel **dst;

	if (!src || !n)
		return NULL;
	dst = malloc(sizeof(*dst) * n);
	if (!dst)
		return NULL;
	memcpy(dst, src, sizeof(*dst) * n);
	return dst;
}

static int log_channel_list_contains(log_channel **list, size_t n, log_channel *ch)
{
	size_t i;

	for (i = 0; i < n; ++i) {
		if (list[i] == ch)
			return 1;
	}
	return 0;
}

static void log_channel_list_append(log_channel ***list, size_t *n, size_t *cap, log_channel *ch)
{
	log_channel **nl;
	size_t ncap;

	if (!ch || log_channel_list_contains(*list, *n, ch))
		return;
	if (*n >= *cap) {
		ncap = *cap ? *cap * 2 : 4;
		nl = realloc(*list, ncap * sizeof(*nl));
		if (!nl) {
			glog(L_ERROR, "log: channel_list realloc failed channel=%s\n",
			    ch->name ? ch->name : "?");
			return;
		}
		*list = nl;
		*cap = ncap;
	}
	(*list)[(*n)++] = ch;
}

static void log_channel_list_add_one(log_channel ***list, size_t *n, size_t *cap,
    char *name, const char *what)
{
	log_channel *ch;
	char *tok;

	if (!name)
		return;
	tok = trim(name);
	if (!tok[0])
		return;
	ch = log_channel_find(tok);
	if (!ch) {
		glog(L_WARN, "%s: log channel '%s' not found, skipping\n",
		    what ? what : "log_channel", tok);
		return;
	}
	log_channel_list_append(list, n, cap, ch);
}

/* Split commas and trim whitespace so JSON/YAML "a, b" matches plain config. */
static void log_channel_list_add_name(log_channel ***list, size_t *n, size_t *cap,
    const char *name, const char *what)
{
	char *buf;
	char *p;
	char *save;

	if (!name || !name[0])
		return;
	buf = strdup(name);
	if (!buf) {
		glog(L_ERROR, "log: channel_list strdup failed what=%s\n",
		    what ? what : "log_channel");
		return;
	}
	for (p = strtok_r(buf, ",", &save); p; p = strtok_r(NULL, ",", &save))
		log_channel_list_add_one(list, n, cap, p, what);
	free(buf);
}

size_t log_channel_list_resolve(json_t *node, log_channel ***out, const char *what)
{
	log_channel **list = NULL;
	size_t n = 0;
	size_t cap = 0;
	size_t i;
	size_t sz;
	const char *label = what ? what : "log_channel";

	if (out)
		*out = NULL;
	if (!node || !out)
		return 0;

	if (json_typeof(node) == JSON_STRING) {
		log_channel_list_add_name(&list, &n, &cap, json_string_value(node), what);
	} else if (json_typeof(node) == JSON_ARRAY) {
		sz = json_array_size(node);
		for (i = 0; i < sz; ++i) {
			json_t *el = json_array_get(node, i);
			if (el && json_typeof(el) == JSON_STRING) {
				log_channel_list_add_name(&list, &n, &cap, json_string_value(el), what);
			} else {
				glog(L_WARN, "%s: array element %zu is not a string, skipping\n",
				    label, i);
			}
		}
	} else {
		glog(L_WARN, "%s: expected string or array of strings, got type %d\n",
		    label, (int)json_typeof(node));
	}

	if (!n) {
		free(list);
		*out = NULL;
		return 0;
	}
	*out = list;
	return n;
}

log_channel *log_channel_upsert(const char *name, const char *dest, int form, int time,
    const char *time_format, int log_format, const char *log_index)
{
	log_channel *ch;
	uint32_t key_hash;

	if (!name || !name[0] || !dest || !dest[0])
		return NULL;

	if (!strcmp(name, "default")) {
		if (ac->log_dest)
			free(ac->log_dest);
		ac->log_dest = strdup(dest);
		if (form != LOG_CHANNEL_INHERIT)
			ac->log_form = form;
		if (time != LOG_CHANNEL_INHERIT)
			ac->log_time = time;
		if (time_format) {
			if (ac->log_time_format)
				free(ac->log_time_format);
			ac->log_time_format = strdup(time_format);
		}
		log_channel_open(log_channel_default());
		return log_channel_default();
	}

	log_channels_init();
	key_hash = tommy_strhash_u32(0, name);
	ch = alligator_ht_search(ac->log_channels, log_channel_compare, (char *)name, key_hash);
	if (!ch) {
		ch = calloc(1, sizeof(*ch));
		ch->name = strdup(name);
		ch->form = LOG_CHANNEL_INHERIT;
		ch->time = LOG_CHANNEL_INHERIT;
		ch->log_format = LOG_FORMAT_INHERIT;
		pthread_mutex_init(&ch->spool_lock, NULL);
		alligator_ht_insert(ac->log_channels, &(ch->node), ch, key_hash);
	}

	if (ch->dest)
		free(ch->dest);
	ch->dest = strdup(dest);

	if (form != LOG_CHANNEL_INHERIT)
		ch->form = form;
	if (time != LOG_CHANNEL_INHERIT)
		ch->time = time;
	if (time_format) {
		if (ch->time_format)
			free(ch->time_format);
		ch->time_format = strdup(time_format);
	}
	if (log_format != LOG_FORMAT_INHERIT)
		ch->log_format = (int8_t)log_format;
	else
		ch->log_format = LOG_FORMAT_INHERIT;
	if (log_index) {
		if (ch->log_index)
			free(ch->log_index);
		ch->log_index = strdup(log_index);
	}

	log_channel_open(ch);
	return ch;
}

void log_channel_set_kafka(log_channel *ch, const char *kafka_key, json_t *kafka_options)
{
	if (!ch)
		return;

	if (ch->kafka_key) {
		free(ch->kafka_key);
		ch->kafka_key = NULL;
	}
	if (ch->kafka_options) {
		json_decref(ch->kafka_options);
		ch->kafka_options = NULL;
	}

	if (kafka_key && kafka_key[0])
		ch->kafka_key = strdup(kafka_key);
	if (kafka_options && json_is_object(kafka_options))
		ch->kafka_options = json_incref(kafka_options);
}

static log_channel *log_channel_ensure(const char *name)
{
	log_channel *ch;
	uint32_t key_hash;

	if (!name || !name[0])
		return NULL;
	if (!strcmp(name, "default"))
		return log_channel_default();

	log_channels_init();
	key_hash = tommy_strhash_u32(0, name);
	ch = alligator_ht_search(ac->log_channels, log_channel_compare, (char *)name, key_hash);
	if (ch)
		return ch;

	ch = calloc(1, sizeof(*ch));
	if (!ch)
		return NULL;
	ch->name = strdup(name);
	ch->form = LOG_CHANNEL_INHERIT;
	ch->time = LOG_CHANNEL_INHERIT;
	ch->log_format = LOG_FORMAT_INHERIT;
	alligator_ht_insert(ac->log_channels, &(ch->node), ch, key_hash);
	return ch;
}

void log_channel_set_tls(log_channel *ch, const char *tls_cert, const char *tls_key,
    const char *tls_ca, int tls_verify, int tls_verify_defined)
{
	if (!ch)
		return;

	if (ch->tls_cert_file) {
		free(ch->tls_cert_file);
		ch->tls_cert_file = NULL;
	}
	if (ch->tls_key_file) {
		free(ch->tls_key_file);
		ch->tls_key_file = NULL;
	}
	if (ch->tls_ca_file) {
		free(ch->tls_ca_file);
		ch->tls_ca_file = NULL;
	}

	if (tls_cert && tls_cert[0])
		ch->tls_cert_file = strdup(tls_cert);
	if (tls_key && tls_key[0])
		ch->tls_key_file = strdup(tls_key);
	if (tls_ca && tls_ca[0])
		ch->tls_ca_file = strdup(tls_ca);

	ch->tls_verify = tls_verify ? 1 : 0;
	ch->tls_verify_defined = tls_verify_defined ? 1 : 0;

	/* Refresh a live HTTPS sink so callers need not remember to reopen. */
	if (ch->dest_kind == LOG_DEST_HTTP && ch->dest && ch->dest[0])
		log_channel_open(ch);
}

int log_channel_format_elastic(const log_channel *ch)
{
	return ch && ch->log_format == LOG_FORMAT_ELASTIC;
}

int log_channel_format_json(const log_channel *ch)
{
	return ch && ch->log_format == LOG_FORMAT_JSON;
}

static int log_channel_parse_format(json_t *value)
{
	const char *fmt;

	if (!value || json_typeof(value) != JSON_STRING)
		return LOG_FORMAT_INHERIT;

	fmt = json_string_value(value);
	if (!fmt)
		return LOG_FORMAT_INHERIT;
	if (!strcmp(fmt, "plain"))
		return LOG_FORMAT_PLAIN;
	if (!strcmp(fmt, "json"))
		return LOG_FORMAT_JSON;
	if (!strcmp(fmt, "elastic") || !strcmp(fmt, "elasticsearch") || !strcmp(fmt, "ecs"))
		return LOG_FORMAT_ELASTIC;
	return LOG_FORMAT_INHERIT;
}

void log_channel_open(log_channel *ch)
{
	if (!ch)
		return;

	if (ch->is_default) {
		if (ac->log_host)
			free(ac->log_host);
		ac->log_host = NULL;
		log_channel_open_dest(ch, ac->log_dest);
		ac->log_socket = ch->socket;
		ac->logsoaddr = ch->soaddr;
		ac->log_port = ch->port;
		if (ch->host) {
			ac->log_host = strdup(ch->host);
			free(ch->host);
			ch->host = NULL;
		}
		return;
	}

	log_channel_open_dest(ch, ch->dest);
}

static void log_channels_reopen_foreach(void *funcarg, void *arg)
{
	(void)funcarg;
	log_channel_open(arg);
}

void log_channels_reopen(void)
{
	log_channel_open(log_channel_default());
	if (ac && ac->log_channels)
		alligator_ht_foreach_arg(ac->log_channels, log_channels_reopen_foreach, NULL);
}

static int log_channel_parse_bool(json_t *value)
{
	if (!value)
		return LOG_CHANNEL_INHERIT;
	if (json_is_true(value))
		return 1;
	if (json_is_false(value))
		return 0;
	if (json_typeof(value) == JSON_INTEGER)
		return json_integer_value(value) != 0;
	if (json_typeof(value) == JSON_STRING) {
		const char *v = json_string_value(value);
		return !strcasecmp(v, "on") || !strcasecmp(v, "true") ||
		    !strcasecmp(v, "yes") || !strcmp(v, "1");
	}
	return LOG_CHANNEL_INHERIT;
}

static int log_channel_parse_form(json_t *value)
{
	const char *form;

	if (!value || json_typeof(value) != JSON_STRING)
		return LOG_CHANNEL_INHERIT;

	form = json_string_value(value);
	if (!strcmp(form, "syslog"))
		return FORM_SYSLOG;
	return FORM_SIMPLE;
}

void log_channels_config_json(json_t *value)
{
	size_t i;
	size_t n;

	if (!value || !json_is_array(value))
		return;

	n = json_array_size(value);
	for (i = 0; i < n; i++) {
		json_t *item = json_array_get(value, i);
		json_t *jname = json_object_get(item, "name");
		json_t *jdest = json_object_get(item, "dest");
		const char *name;
		const char *dest;
		int form = LOG_CHANNEL_INHERIT;
		int time = LOG_CHANNEL_INHERIT;
		int log_format = LOG_FORMAT_INHERIT;
		const char *time_format = NULL;
		const char *log_index = NULL;
		const char *kafka_key = NULL;
		const char *tls_cert = NULL;
		const char *tls_key = NULL;
		const char *tls_ca = NULL;
		int tls_verify = 0;
		int tls_verify_defined = 0;
		int tls_cert_empty = 0;
		int tls_key_empty = 0;
		json_t *jform;
		json_t *jtime;
		json_t *jtime_format;
		json_t *jformat;
		json_t *jindex;
		json_t *jkafka_key;
		json_t *jkafka_options;
		json_t *jtls_cert;
		json_t *jtls_key;
		json_t *jtls_ca;
		json_t *jtls_verify;
		json_t *jbuf_mem;
		json_t *jbuf_disk;
		json_t *jbuf_disk_size;
		json_t *jbuf_threads;
		uint64_t buffer_memory = LOG_SPOOL_DEFAULT_MEMORY;
		uint64_t buffer_disk_size = LOG_SPOOL_DEFAULT_DISK;
		unsigned buffer_threads = LOG_SPOOL_DEFAULT_THREADS;
		const char *buffer_disk = NULL;
		int buffer_set = 0;

		if (!jdest)
			jdest = json_object_get(item, "log_dest");
		if (!jname || !jdest)
			continue;

		name = json_string_value(jname);
		dest = json_string_value(jdest);
		if (!name || !dest)
			continue;

		jform = json_object_get(item, "log_form");
		jtime = json_object_get(item, "log_time");
		jtime_format = json_object_get(item, "log_time_format");
		jformat = json_object_get(item, "log_format");
		jindex = json_object_get(item, "log_index");
		jkafka_key = json_object_get(item, "kafka_key");
		jkafka_options = json_object_get(item, "kafka_options");
		jtls_cert = json_object_get(item, "tls_certificate");
		jtls_key = json_object_get(item, "tls_key");
		jtls_ca = json_object_get(item, "tls_ca");
		jtls_verify = json_object_get(item, "tls_verify");
		jbuf_mem = json_object_get(item, "buffer_memory");
		jbuf_disk = json_object_get(item, "buffer_disk");
		jbuf_disk_size = json_object_get(item, "buffer_disk_size");
		jbuf_threads = json_object_get(item, "buffer_threads");
		form = log_channel_parse_form(jform);
		time = log_channel_parse_bool(jtime);
		if (jtime_format && json_typeof(jtime_format) == JSON_STRING)
			time_format = json_string_value(jtime_format);
		log_format = log_channel_parse_format(jformat);
		if (jindex && json_typeof(jindex) == JSON_STRING)
			log_index = json_string_value(jindex);
		if (jkafka_key && json_typeof(jkafka_key) == JSON_STRING)
			kafka_key = json_string_value(jkafka_key);
		if (jbuf_mem || jbuf_disk || jbuf_disk_size || jbuf_threads)
			buffer_set = 1;
		if (jbuf_mem) {
			if (json_is_integer(jbuf_mem)) {
				buffer_memory = (uint64_t)json_integer_value(jbuf_mem);
			} else if (json_is_string(jbuf_mem)) {
				const char *ms = json_string_value(jbuf_mem);

				if (ms && ms[0]) {
					uint64_t parsed = log_spool_parse_size(ms);

					if (parsed == 0 && strcmp(ms, "0") != 0 && strcasecmp(ms, "0B") != 0) {
						glog(L_ERROR,
						    "log_channel '%s': invalid buffer_memory '%s', keeping default\n",
						    name, ms);
						buffer_memory = LOG_SPOOL_DEFAULT_MEMORY;
					} else
						buffer_memory = parsed;
				}
			}
		}
		if (jbuf_disk && json_is_string(jbuf_disk))
			buffer_disk = json_string_value(jbuf_disk);
		if (jbuf_disk_size) {
			if (json_is_integer(jbuf_disk_size))
				buffer_disk_size = (uint64_t)json_integer_value(jbuf_disk_size);
			else if (json_is_string(jbuf_disk_size))
				buffer_disk_size = log_spool_parse_size(json_string_value(jbuf_disk_size));
		}
		if (jbuf_threads) {
			uint64_t th = get_threads_num(jbuf_threads);
			if (th > LOG_SPOOL_MAX_THREADS)
				th = LOG_SPOOL_MAX_THREADS;
			if (th == 0)
				th = LOG_SPOOL_DEFAULT_THREADS;
			buffer_threads = (unsigned)th;
		}

		if (jtls_cert && json_is_string(jtls_cert)) {
			tls_cert = json_string_value(jtls_cert);
			if (tls_cert && !tls_cert[0]) {
				tls_cert_empty = 1;
				tls_cert = NULL;
			}
		}
		if (jtls_key && json_is_string(jtls_key)) {
			tls_key = json_string_value(jtls_key);
			if (tls_key && !tls_key[0]) {
				tls_key_empty = 1;
				tls_key = NULL;
			}
		}
		if (jtls_ca && json_is_string(jtls_ca)) {
			tls_ca = json_string_value(jtls_ca);
			if (tls_ca && !tls_ca[0])
				tls_ca = NULL;
		}
		if (jtls_verify) {
			tls_verify_defined = 1;
			tls_verify = config_json_is_on(jtls_verify) ? 1 : 0;
		}

		if (tls_cert_empty || tls_key_empty ||
		    (tls_cert && !tls_key) || (!tls_cert && tls_key)) {
			glog(L_ERROR, "log_channel '%s': tls_certificate and tls_key must both be set for client TLS; channel not installed\n", name);
			continue;
		}

		/*
		 * https:// defaults to peer verify. CA alone also implies verify on
		 * (matches action TLS). Explicit tls_verify off still disables it.
		 */
		if (!tls_verify_defined && (tls_ca || !strncmp(dest, "https://", 8))) {
			tls_verify_defined = 1;
			tls_verify = 1;
		}

		{
			log_channel *ch;

			/* Apply TLS/buffer before first open so the sink copies final material. */
			ch = log_channel_ensure(name);
			log_channel_set_tls(ch, tls_cert, tls_key, tls_ca, tls_verify, tls_verify_defined);
			if (buffer_set)
				log_channel_set_buffer(ch, buffer_memory, buffer_disk, buffer_disk_size,
				    buffer_threads);
			ch = log_channel_upsert(name, dest, form, time, time_format, log_format, log_index);
			log_channel_set_kafka(ch, kafka_key, jkafka_options);
			if (ch && ch->dest_kind == LOG_DEST_KAFKA)
				log_channel_open(ch);
		}
	}
}

static void log_channels_generate_conf_foreach(void *funcarg, void *arg)
{
	json_t *arr = funcarg;
	log_channel *ch = arg;
	json_t *item;

	if (!arr || !ch || ch->is_default || !ch->name || !ch->dest)
		return;

	item = json_object();
	json_object_set_new(item, "name", json_string(ch->name));
	json_object_set_new(item, "dest", json_string(ch->dest));
	if (ch->log_format == LOG_FORMAT_ELASTIC)
		json_object_set_new(item, "log_format", json_string("elastic"));
	else if (ch->log_format == LOG_FORMAT_JSON)
		json_object_set_new(item, "log_format", json_string("json"));
	else if (ch->log_format == LOG_FORMAT_PLAIN)
		json_object_set_new(item, "log_format", json_string("plain"));
	if (ch->log_index && ch->log_index[0])
		json_object_set_new(item, "log_index", json_string(ch->log_index));
	if (ch->kafka_key && ch->kafka_key[0])
		json_object_set_new(item, "kafka_key", json_string(ch->kafka_key));
	if (ch->kafka_options)
		json_object_set(item, "kafka_options", ch->kafka_options);
	if (ch->tls_cert_file && ch->tls_cert_file[0])
		json_object_set_new(item, "tls_certificate", json_string(ch->tls_cert_file));
	if (ch->tls_key_file && ch->tls_key_file[0])
		json_object_set_new(item, "tls_key", json_string(ch->tls_key_file));
	if (ch->tls_ca_file && ch->tls_ca_file[0])
		json_object_set_new(item, "tls_ca", json_string(ch->tls_ca_file));
	if (ch->tls_verify_defined)
		json_object_set_new(item, "tls_verify", ch->tls_verify ? json_string("on") : json_string("off"));
	if (ch->form == FORM_SYSLOG)
		json_object_set_new(item, "log_form", json_string("syslog"));
	if (ch->time != LOG_CHANNEL_INHERIT)
		json_object_set_new(item, "log_time", ch->time ? json_true() : json_false());
	if (ch->time_format && ch->time_format[0])
		json_object_set_new(item, "log_time_format", json_string(ch->time_format));
	if (ch->buffer_configured) {
		json_object_set_new(item, "buffer_memory", json_integer((json_int_t)ch->buffer_memory));
		if (ch->buffer_disk && ch->buffer_disk[0])
			json_object_set_new(item, "buffer_disk", json_string(ch->buffer_disk));
		if (ch->buffer_disk_size)
			json_object_set_new(item, "buffer_disk_size",
			    json_integer((json_int_t)ch->buffer_disk_size));
		if (ch->buffer_threads)
			json_object_set_new(item, "buffer_threads",
			    json_integer((json_int_t)ch->buffer_threads));
	}
	json_array_append_new(arr, item);
}

void log_channels_generate_conf(json_t *dst)
{
	json_t *arr;

	if (!dst || !ac || !ac->log_channels)
		return;

	arr = json_array();
	alligator_ht_foreach_arg(ac->log_channels, log_channels_generate_conf_foreach, arr);
	if (json_array_size(arr) == 0)
	{
		json_decref(arr);
		return;
	}
	json_object_set_new(dst, "log_channel", arr);
}

static int log_level_name_eq(const char *val, size_t len, const char *name)
{
	size_t nlen;

	if (!val || !name)
		return 0;
	nlen = strlen(name);
	if (len != nlen)
		return 0;
	return !strncasecmp(val, name, nlen);
}

int log_level_parse(const char *val, size_t len, int *out)
{
	uint64_t level;

	if (!val || !out)
		return 0;
	if (!len)
		len = strlen(val);

	if (sisdigit(val)) {
		level = strtoull(val, NULL, 10);
		if (level > L_TRACE)
			return 0;
		*out = (int)level;
		return 1;
	}

	if (log_level_name_eq(val, len, "off")) {
		*out = L_OFF;
		return 1;
	}
	if (log_level_name_eq(val, len, "fatal")) {
		*out = L_FATAL;
		return 1;
	}
	if (log_level_name_eq(val, len, "error")) {
		*out = L_ERROR;
		return 1;
	}
	if (log_level_name_eq(val, len, "warn") || log_level_name_eq(val, len, "warning")) {
		*out = L_WARN;
		return 1;
	}
	if (log_level_name_eq(val, len, "info")) {
		*out = L_INFO;
		return 1;
	}
	if (log_level_name_eq(val, len, "debug")) {
		*out = L_DEBUG;
		return 1;
	}
	if (log_level_name_eq(val, len, "trace")) {
		*out = L_TRACE;
		return 1;
	}

	return 0;
}

uint64_t get_log_level_by_name(const char *val, size_t len) {
	int level;

	if (!log_level_parse(val, len, &level))
		return L_OFF;
	return (uint64_t)level;
}

int carg_effective_log_level(const context_arg *carg)
{
	int level;

	if (carg && carg->log_level_defined)
		level = carg->log_level;
	else
		level = ac ? ac->log_level : L_OFF;
	if (level < L_OFF)
		level = L_OFF;
	if (level > L_TRACE)
		level = L_TRACE;
	return level;
}

void carg_set_log_level(context_arg *carg, int level)
{
	if (!carg)
		return;
	if (level < L_OFF)
		level = L_OFF;
	if (level > L_TRACE)
		level = L_TRACE;
	carg->log_level = level;
	carg->log_level_defined = 1;
}

char* get_log_level_by_id(uint64_t id) {
	char *ret;
	if (id == L_OFF) {
		ret = "off";
	} else if (id == L_FATAL) {
		ret = "fatal";
	} else if (id == L_ERROR) {
		ret = "error";
	} else if (id == L_WARN) {
		ret = "warn";
	} else if (id == L_INFO) {
		ret = "info";
	} else if (id == L_DEBUG) {
		ret = "debug";
	} else if (id == L_TRACE) {
		ret = "trace";
	} else {
		ret = NULL;
	}

	return ret;
}

void log_default() {
	ac->log_socket = fileno(stdout);
	log_channels_init();
	log_default_channel.socket = ac->log_socket;
}

void log_init() {
	log_channels_reopen();
}

int context_allows_raw_log(const context_arg *carg)
{
	if (!carg)
		return 0;

	switch (carg->transport) {
	case APROTO_FILE:
	case APROTO_KMSG:
	case APROTO_TCP:
	case APROTO_UDP:
	case APROTO_UNIX:
	case APROTO_UNIXGRAM:
	case APROTO_TLS:
	case APROTO_DTLS:
		return 1;
	default:
		break;
	}

	if (carg->key) {
		if (!strncmp(carg->key, "tcp:", 4) ||
		    !strncmp(carg->key, "udp:", 4) ||
		    !strncmp(carg->key, "unix:", 5) ||
		    !strncmp(carg->key, "unixgram:", 9) ||
		    !strncmp(carg->key, "tls:", 4) ||
		    !strncmp(carg->key, "file://", 7) ||
		    !strncmp(carg->key, "kmsg://", 7))
			return 1;
	}

	if (carg->transport_string) {
		if (!strcmp(carg->transport_string, "file") ||
		    !strcmp(carg->transport_string, "kmsg") ||
		    !strcmp(carg->transport_string, "tcp") ||
		    !strcmp(carg->transport_string, "udp") ||
		    !strcmp(carg->transport_string, "unix") ||
		    !strcmp(carg->transport_string, "unixgram") ||
		    !strcmp(carg->transport_string, "tls"))
			return 1;
	}

	return 0;
}

void log_channel_write_raw(log_channel *ch, context_arg *carg, const char *data, size_t len)
{
	log_channel_write_raw_kind(ch, carg, data, len, "diag");
}

void log_channel_write_raw_kind(log_channel *ch, context_arg *carg, const char *data, size_t len, const char *kind)
{
	char *payload = NULL;
	size_t plen = 0;
	const char *out;
	size_t outlen;

	if (!ch || !data || !len)
		return;

	if (log_channel_format_elastic(ch))
	{
		if (log_channel_is_http(ch))
			payload = log_elastic_format_bulk_msg(ch, carg, L_INFO, data, len, &plen);
		else
			payload = log_elastic_format_doc_msg(ch, carg, L_INFO, data, len, &plen);
		if (!payload) {
			log_channel_account(ch, kind, "error", "serialize");
			return;
		}
	}
	else if (log_channel_format_json(ch)) {
		payload = log_json_format_doc_msg(ch, carg, L_INFO, data, len, &plen);
		if (!payload) {
			log_channel_account(ch, kind, "error", "serialize");
			return;
		}
	}
	else if (log_channel_time_enabled(ch))
		payload = log_format_raw_plain_alloc(ch, data, len, &plen);

	if (payload && plen)
	{
		out = payload;
		outlen = plen;
	}
	else
	{
		out = data;
		outlen = len;
	}

	log_channel_sink_write(ch, out, outlen, kind ? kind : "diag");
	free(payload);
}

void log_channel_write_document(log_channel *ch, context_arg *carg, json_t *doc)
{
	log_channel_write_document_kind(ch, carg, doc, "diag");
}

void log_channel_write_document_kind(log_channel *ch, context_arg *carg, json_t *doc, const char *kind)
{
	json_t *out_doc;
	char *payload = NULL;
	size_t plen = 0;
	char ts[64];

	(void)carg;
	if (!ch || !doc || !json_is_object(doc))
		return;
	if (!kind || !kind[0])
		kind = "diag";

	out_doc = json_deep_copy(doc);
	if (!out_doc) {
		log_channel_account(ch, kind, "error", "serialize");
		return;
	}

	if (log_channel_format_elastic(ch)) {
		if (!json_object_get(out_doc, "@timestamp")) {
			struct timeval tv;
			time_t sec;
			struct tm tm_now;
			if (gettimeofday(&tv, NULL) == 0) {
				sec = tv.tv_sec;
#if defined(_WIN32)
				gmtime_s(&tm_now, &sec);
#else
				gmtime_r(&sec, &tm_now);
#endif
				snprintf(ts, sizeof(ts), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
					tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
					tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec,
					(int)(tv.tv_usec / 1000));
				json_object_set_new(out_doc, "@timestamp", json_string(ts));
			}
		}
	}

	if (log_channel_format_elastic(ch) && log_channel_is_http(ch)) {
		char *index = log_elastic_index_name(ch);
		json_t *action = json_object();
		json_t *meta = json_object();
		char *action_json;
		char *doc_json;
		size_t action_len = 0;
		size_t doc_len = 0;
		size_t total;

		if (index)
			json_object_set_new(meta, "_index", json_string(index));
		free(index);
		/* create: required for OpenSearch/ES data streams; fine for plain indices without _id */
		json_object_set_new(action, "create", meta);
		action_json = log_jansson_dumps_compact(action, &action_len);
		doc_json = log_jansson_dumps_compact(out_doc, &doc_len);
		json_decref(action);
		json_decref(out_doc);
		if (!action_json || !doc_json) {
			free(action_json);
			free(doc_json);
			log_channel_account(ch, kind, "error", "serialize");
			return;
		}
		total = action_len + 1 + doc_len + 1;
		payload = malloc(total + 1);
		if (!payload) {
			free(action_json);
			free(doc_json);
			log_channel_account(ch, kind, "error", "serialize");
			return;
		}
		memcpy(payload, action_json, action_len);
		payload[action_len] = '\n';
		memcpy(payload + action_len + 1, doc_json, doc_len);
		payload[action_len + 1 + doc_len] = '\n';
		payload[total] = '\0';
		plen = total;
		free(action_json);
		free(doc_json);
	} else {
		payload = log_jansson_dumps_line(out_doc, &plen);
		json_decref(out_doc);
		if (!payload || !plen) {
			log_channel_account(ch, kind, "error", "serialize");
			return;
		}
	}

	log_channel_sink_write(ch, payload, plen, kind);
	free(payload);
}

void wrlog(log_channel *ch, context_arg *carg, int level, int priority, const char *format, va_list args)
{
	if (level < priority)
		return;

	if (!ch)
		ch = log_channel_for_context(carg);

	if (log_channel_is_tcp(ch) || log_channel_is_http(ch) || log_channel_is_kafka(ch))
	{
		char *payload = NULL;
		size_t len = 0;
		va_list args_copy;

		if (log_channel_format_elastic(ch))
		{
			va_copy(args_copy, args);
			if (log_channel_is_http(ch))
				payload = log_elastic_format_bulk(ch, carg, priority, format, args_copy, &len);
			else
				payload = log_elastic_format_doc(ch, carg, priority, format, args_copy, &len);
			va_end(args_copy);
		}
		else if (log_channel_format_json(ch))
		{
			va_copy(args_copy, args);
			payload = log_json_format_doc(ch, carg, priority, format, args_copy, &len);
			va_end(args_copy);
		}
		else
			payload = log_format_line_alloc(ch, carg, priority, format, args, &len);

		if (payload && len)
		{
			if (log_channel_is_http(ch))
				log_http_sink_write(ch, payload, len, "diag");
			else if (log_channel_is_kafka(ch))
				log_kafka_sink_write(ch, payload, len, "diag");
			else
				log_tcp_sink_write(ch, payload, len, "diag");
		}
		else if (!payload)
			log_channel_account(ch, "diag", "error", "serialize");
		free(payload);
		return;
	}

	{
		char stack[LOG_LINE_STACK_SZ];
		char *payload = NULL;
		size_t len = 0;
		int owned = 0;
		va_list args_copy;

		if (log_channel_format_json(ch))
		{
			va_copy(args_copy, args);
			payload = log_json_format_doc(ch, carg, priority, format, args_copy, &len);
			va_end(args_copy);
			owned = 1;
		}
		else
			payload = log_format_line(ch, carg, priority, format, args, stack, sizeof(stack), &len, &owned);

		if (payload && len) {
			int rc = log_channel_write(ch, payload, len);
			if (rc > 0)
				log_channel_account(ch, "diag", "sent", NULL);
			else if (rc == 0)
				log_channel_account(ch, "diag", "dropped", "write");
			else
				log_channel_account(ch, "diag", "error", "write");
		} else if (!payload)
			log_channel_account(ch, "diag", "error", "serialize");
		if (owned)
			free(payload);
	}
}

log_channel *log_channel_for_context(context_arg *carg)
{
	if (carg && carg->log_ch)
		return carg->log_ch;
	return log_channel_default();
}

void glog(int priority, const char *format, ...)
{
	int level = ac ? ac->log_level : L_OFF;
	va_list args;

	if (level > L_TRACE)
		level = L_TRACE;
	va_start(args, format);
	wrlog(NULL, NULL, level, priority, format, args);
	va_end(args);
}

void glog_force(int priority, const char *format, ...)
{
	va_list args;

	if (priority < L_FATAL)
		priority = L_FATAL;
	if (priority > L_TRACE)
		priority = L_TRACE;
	va_start(args, format);
	wrlog(NULL, NULL, priority, priority, format, args);
	va_end(args);
}

static int log_byte_is_printable(unsigned char c)
{
	return c == '\t' || c == '\n' || c == '\r' || (isprint(c) && c != '\0');
}

/* Heuristic: connection preface or a plausible first HTTP/2 control/headers frame.
 * Exclude DATA(0)/CONTINUATION(9) as first-frame guesses — they collide with DNS wire. */
static int log_looks_like_http2(const char *src, size_t srclen)
{
	static const char preface[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
	unsigned char type;

	if (srclen >= sizeof(preface) - 1 && !memcmp(src, preface, sizeof(preface) - 1))
		return 1;
	if (srclen < 9)
		return 0;
	type = (unsigned char)src[3];
	return type == 0x1 || type == 0x3 || type == 0x4
		|| type == 0x6 || type == 0x7 || type == 0x8;
}

const char *log_printable_preview(char *dst, size_t dstsz, const char *src, size_t srclen)
{
	size_t i;

	if (!dst || dstsz == 0)
		return "";

	dst[0] = '\0';
	if (!src)
		return dst;

	if (!srclen)
		srclen = strlen(src);

	for (i = 0; i < srclen; i++) {
		if (!log_byte_is_printable((unsigned char)src[i])) {
			if (log_looks_like_http2(src, srclen))
				snprintf(dst, dstsz, "[binary HTTP/2 %zu bytes]", srclen);
			else
				snprintf(dst, dstsz, "[binary %zu bytes]", srclen);
			return dst;
		}
	}

	if (srclen >= dstsz)
		srclen = dstsz - 1;
	for (i = 0; i < srclen; i++) {
		unsigned char c = (unsigned char)src[i];
		/* Keep one physical log line: collapse CR/LF in previews. */
		dst[i] = (c == '\n' || c == '\r') ? ' ' : (char)c;
	}
	dst[srclen] = '\0';
	return dst;
}
