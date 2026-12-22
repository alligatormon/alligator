#pragma once

#include <stddef.h>
#include <stdint.h>
#include "common/selector.h"
#include "dstructures/tommy.h"
#include "dstructures/ht.h"

struct context_arg;

/* HTTP/2 gRPC client (no nghttp2): prior-knowledge preface, HPACK decoder
 * with a small dynamic table, SETTINGS/PING ACK, unary MetricsService/Export,
 * and send/receive flow-control (WINDOW_UPDATE + SETTINGS_INITIAL_WINDOW_SIZE).
 *
 * Remaining MVP limits: metrics only; no gzip; oneshot per export (no pooling);
 * no CONTINUATION on the request; decoder dtable capped (oversized incremental
 * entries skipped); cleartext is prior-knowledge only (no h2c upgrade). */

#define OTLP_GRPC_METRICS_PATH "/opentelemetry.proto.collector.metrics.v1.MetricsService/Export"
#define OTLP_GRPC_LOGS_PATH "/opentelemetry.proto.collector.logs.v1.LogsService/Export"
#define OTLP_GRPC_TRACES_PATH "/opentelemetry.proto.collector.trace.v1.TraceService/Export"
#define H2_DEFAULT_WINDOW_SIZE 65535u
#define H2_DEFAULT_MAX_FRAME_SIZE 16384u

#define H2_FRAME_DATA 0x0
#define H2_FRAME_HEADERS 0x1
#define H2_FRAME_PRIORITY 0x2
#define H2_FRAME_RST_STREAM 0x3
#define H2_FRAME_SETTINGS 0x4
#define H2_FRAME_PUSH_PROMISE 0x5
#define H2_FRAME_PING 0x6
#define H2_FRAME_GOAWAY 0x7
#define H2_FRAME_WINDOW_UPDATE 0x8
#define H2_FRAME_CONTINUATION 0x9

#define H2_FLAG_END_STREAM 0x1
#define H2_FLAG_ACK 0x1
#define H2_FLAG_END_HEADERS 0x4
#define H2_FLAG_PADDED 0x8
#define H2_FLAG_PRIORITY 0x20

#define H2_CLIENT_PREFACE "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"
#define H2_CLIENT_PREFACE_LEN 24

/* RFC 7541: an entry costs 32 + name + value. 4096/32 = 128 entries max. */
#define HPACK_DYN_MAX 128
#define HPACK_STATIC_ENTRIES 61
#define HPACK_TABLE_SIZE_DEFAULT 4096u

/* Inclusive max stored/decoded value bytes (NUL follows in buffers). */
#define H2_HDR_NAME_MAX 255
#define H2_HDR_VALUE_MAX 8192

typedef void (*hpack_header_cb)(void *arg, const char *name, size_t nlen, const char *value, size_t vlen);

typedef struct {
	char name[H2_HDR_NAME_MAX + 1];
	char value[H2_HDR_VALUE_MAX + 1];
	size_t nlen;
	size_t vlen;
} hpack_dyn_entry;

typedef struct {
	hpack_dyn_entry e[HPACK_DYN_MAX];
	size_t n;
	size_t bytes;
	size_t max;
	uint8_t ready; /* 0: max not set yet, use HPACK_TABLE_SIZE_DEFAULT */
} hpack_dtable;

void h2_append_frame(string *out, uint8_t type, uint8_t flags, uint32_t stream_id, const void *payload, size_t payload_len);
uint32_t h2_get_u24(const uint8_t *p);
uint32_t h2_get_u32(const uint8_t *p);
void h2_put_u32(uint8_t *p, uint32_t v);
void hpack_indexed(string *out, uint32_t index);
void hpack_literal_new_name(string *out, const char *name, size_t nlen, const char *value, size_t vlen);
int hpack_decode_block(const uint8_t *block, size_t block_len, hpack_header_cb cb, void *arg, hpack_dtable *dt);

/* Wrap ExportMetricsServiceRequest protobuf as a gRPC data frame
 * (1 byte compress=0 + 4-byte BE length + body). Caller frees with string_free. */
string *otlp_grpc_frame_wrap(const char *protobuf, size_t protobuf_len);

/* Unwrap a single gRPC data frame. Returns pointer into *frame and length via
 * out_len, or NULL on error. Compressed frames (flag != 0) are rejected. */
const char *otlp_grpc_frame_unwrap(const char *frame, size_t frame_len, size_t *out_len);

/* Split one gRPC frame. compressed is 0 or 1. Returns 1 on success. */
int otlp_grpc_frame_split(const char *frame, size_t frame_len, int *compressed,
	const char **payload, size_t *payload_len);

/* Build a oneshot HTTP/2 prior-knowledge request: connection preface + SETTINGS
 * + HEADERS + DATA within the default send window (65535). path may be NULL/"/"
 * to use OTLP_GRPC_METRICS_PATH. scheme_https selects :scheme. Optional env
 * supplies extra request headers (Authorization, …).
 *
 * If the framed body exceeds the default window, only the first window is
 * included (without END_STREAM) and the remainder is returned via *pending_out
 * (malloc'd; caller must attach with otlp_grpc_http2_flow_attach or free).
 * If pending_out is NULL and the body does not fit, returns NULL.
 * Returns malloc'd wire buffer; *out_len set. Caller frees. */
char *otlp_grpc_http2_request_build(const char *authority, const char *path,
	int scheme_https, const char *grpc_framed, size_t grpc_framed_len,
	alligator_ht *env, size_t *out_len,
	char **pending_out, size_t *pending_len_out);

/* Transfer ownership of a pending DATA body onto carg and init send windows
 * after already_sent bytes were included in the initial wire buffer. */
void otlp_grpc_http2_flow_attach(struct context_arg *carg,
	char *pending, size_t pending_len, size_t already_sent);

/* expect_function for oneshot: ACK peer SETTINGS/PING, apply WINDOW_UPDATE /
 * SETTINGS to send windows, flush pending DATA, return 1 when stream 1 has
 * ended (trailers END_STREAM) so the catcher can run without waiting EOF. */
int8_t otlp_grpc_expect_complete(struct context_arg *carg, char *buf, size_t nread);

/* Parse accumulated HTTP/2 response bytes. Sets *grpc_status (-1 if missing),
 * optionally copies *status_msg, and returns malloc'd unwrapped protobuf body
 * (may be NULL/0 for empty success). Caller frees *protobuf_out. Returns 0 on
 * hard parse failure, 1 when a complete unary response was understood. */
int otlp_grpc_http2_response_parse(const char *buf, size_t len,
	int *grpc_status, char *status_msg, size_t status_msg_size,
	char **protobuf_out, size_t *protobuf_len);
