#pragma once
#include <inttypes.h>
#include <stddef.h>
#include <stdarg.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <jansson.h>
#include "dstructures/tommy.h"

struct context_arg;

enum log_dest_kind {
	LOG_DEST_FD = 0,
	LOG_DEST_UDP,
	LOG_DEST_TCP,
	LOG_DEST_HTTP,
	LOG_DEST_KAFKA,
};

enum log_format_kind {
	LOG_FORMAT_INHERIT = -1,
	LOG_FORMAT_PLAIN = 0,
	LOG_FORMAT_ELASTIC,
	LOG_FORMAT_JSON,
};

typedef struct log_channel {
	char *name;
	char *dest;
	char *kafka_key;
	int socket;
	int form;
	int time;
	char *time_format;
	char *log_index;
	char *host;
	int port;
	struct sockaddr_in soaddr;
	uint8_t dest_kind;
	int8_t log_format;
	uint8_t is_default;
	/* Optional client TLS for https:// log destinations (ES mTLS, etc.). */
	char *tls_cert_file;
	char *tls_key_file;
	char *tls_ca_file;
	uint8_t tls_verify;
	uint8_t tls_verify_defined;
	void *tcp_sink;
	void *http_sink;
	void *kafka_sink;
	json_t *kafka_options;
	/* Temporary send buffer (TCP/HTTP). buffer_configured=0 applies defaults on open. */
	uint8_t buffer_configured;
	uint64_t buffer_memory;
	char *buffer_disk;
	uint64_t buffer_disk_size;
	unsigned buffer_threads;
	void *spool;
	pthread_mutex_t spool_lock;
	tommy_node node;
} log_channel;

char* get_log_level_by_id(uint64_t id);
uint64_t get_log_level_by_name(const char *val, size_t len);
/* Exact name/number parse. Returns 1 and sets *out on success, else 0. */
int log_level_parse(const char *val, size_t len, int *out);
/* Effective diagnostic level for carg (respects log_level_defined; else ac->log_level). */
int carg_effective_log_level(const struct context_arg *carg);
/* Set context level and mark it as explicitly configured (including L_OFF). */
void carg_set_log_level(struct context_arg *carg, int level);
void log_channels_init(void);
void log_channels_free(void);
log_channel *log_channel_default(void);
log_channel *log_channel_get(const char *name);
/* Like log_channel_get but returns NULL when the name is unknown (no default fallback).
 * Explicit name "default" (or empty) still returns the default channel. */
log_channel *log_channel_find(const char *name);
/* Duplicate a list of channel pointers (shallow; channels stay owned by ac->log_channels). */
log_channel **log_channel_list_dup(log_channel **src, size_t n);
/* Resolve JSON string or array-of-strings into a new pointer list.
 * Comma-separated names and surrounding whitespace are accepted (same as plain).
 * Unknown names / non-string array elements / wrong types: warn+skip.
 * Returns count; *out is NULL when count is 0. Caller frees *out with free(). */
size_t log_channel_list_resolve(json_t *node, log_channel ***out, const char *what);
log_channel *log_channel_for_context(struct context_arg *carg);
log_channel *log_channel_upsert(const char *name, const char *dest, int form, int time,
    const char *time_format, int log_format, const char *log_index);
int log_channel_format_elastic(const log_channel *ch);
int log_channel_format_json(const log_channel *ch);
void log_channel_open(log_channel *ch);
void log_channels_reopen(void);
void log_init();
void log_default();
void wrlog(log_channel *ch, struct context_arg *carg, int level, int priority, const char *format, va_list args);
void log_channel_write_raw(log_channel *ch, struct context_arg *carg, const char *data, size_t len);
/* kind: "raw" | "out" | "diag" — for alligator_log_channel_*_total metrics */
void log_channel_write_raw_kind(log_channel *ch, struct context_arg *carg, const char *data, size_t len, const char *kind);
/* Write a flat JSON object as one log document (json/elastic/plain). Does not nest under "message". */
void log_channel_write_document(log_channel *ch, struct context_arg *carg, json_t *doc);
void log_channel_write_document_kind(log_channel *ch, struct context_arg *carg, json_t *doc, const char *kind);
void log_channel_account(const log_channel *ch, const char *kind, const char *result, const char *reason);
/* Flush batched alligator_log_channel_sent_total deltas into the metric tree. */
void log_channel_account_flush(void);
int context_allows_raw_log(const struct context_arg *carg);
/* Copy src into dst for diagnostic logs. Printable ASCII (plus tab) is kept;
 * CR/LF are collapsed to spaces so a preview cannot split a log line. If any
 * other byte is present dst is "[binary N bytes]", or "[binary HTTP/2 N bytes]"
 * when the buffer looks like an HTTP/2 frame stream (avoids empty '' previews
 * from NUL length octets). */
const char *log_printable_preview(char *dst, size_t dstsz, const char *src, size_t srclen);

/*
 * Diagnostic logging entry points (all funnel into wrlog() in logs.c):
 *
 * glog         — startup, config, and global subsystems without a context_arg.
 * carglog      — entrypoint/aggregate-scoped; uses carg->log_level and log channel.
 * carg_or_glog — shared helpers that may run with carg == NULL (falls back to glog).
 * langlog      — lang_options subsystem; uses lo->log_level (see lang/type.h).
 * cslog        — Chrome CDP subsystem; uses chromecdp log_level (see chromecdp.h).
 */
void glog(int priority, const char *format, ...);
/* Like glog but always emits (gate level == priority). For dry-run / forced diagnostics. */
void glog_force(int priority, const char *format, ...);
void log_channels_config_json(json_t *value);
void log_channels_generate_conf(json_t *dst);
void log_channel_set_kafka(log_channel *ch, const char *kafka_key, json_t *kafka_options);
void log_channel_set_tls(log_channel *ch, const char *tls_cert, const char *tls_key,
    const char *tls_ca, int tls_verify, int tls_verify_defined);
/* Apply buffer_* settings (marks buffer_configured). Pass NULL disk to clear. */
void log_channel_set_buffer(log_channel *ch, uint64_t memory, const char *disk_dir,
    uint64_t disk_size, unsigned threads);

enum {
	FORM_SIMPLE,
	FORM_SYSLOG,
};

enum {
	L_OFF,
	L_FATAL,
	L_ERROR,
	L_WARN,
	L_INFO,
	L_DEBUG,
	L_TRACE,
};
