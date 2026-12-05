#pragma once

#include "common/logs.h"

#define LOG_HTTP_RECONNECT_MS 3000
#define LOG_HTTP_HANDSHAKE_MS 10000
#define LOG_HTTP_FAIL_RETRY_MS 1000
/* Consecutive non-2xx responses for one logical send before drop (not requeue). */
#define LOG_HTTP_FAIL_STREAK_MAX 5

int log_http_fail_streak_should_drop(unsigned streak);

typedef struct log_http_sink log_http_sink;

void log_http_sink_open(log_channel *ch, const char *host, int port, const char *path,
    const char *auth_basic_b64, int use_tls);
void log_http_sink_close(log_channel *ch);
void log_http_sink_bind_spool(log_channel *ch);
int log_http_sink_write(log_channel *ch, const char *data, size_t len, const char *kind);
int log_channel_is_http(const log_channel *ch);

/*
 * HTTP/1.x client response completeness (status + headers + body).
 * Returns 1 on complete 2xx, 0 when more bytes are needed, -1 on complete failure
 * (non-2xx, truncated body, or unrecoverable junk).
 * at_eof completes close-delimited bodies when Content-Length is absent (not chunked).
 */
int log_http_response_complete(const char *buf, size_t len, int at_eof, size_t *need_out);
