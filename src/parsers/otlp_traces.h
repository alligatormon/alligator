#pragma once

#include <jansson.h>
#include "common/selector.h"
#include "events/context_arg.h"
#include "parsers/http_proto.h"
#include "dstructures/tommy.h"

#define OTLP_TRACES_MAX_LIST 32
#define OTLP_TRACES_NAME_MAX 128

typedef struct otlp_traces_node {
	char *name;
	char *forward;
	uint8_t forward_enable;

	uint8_t metrics_enable;
	char *include_kind[OTLP_TRACES_MAX_LIST];
	size_t include_kind_n;
	char *exclude_kind[OTLP_TRACES_MAX_LIST];
	size_t exclude_kind_n;
	char *include_service[OTLP_TRACES_MAX_LIST];
	size_t include_service_n;
	char *exclude_service[OTLP_TRACES_MAX_LIST];
	size_t exclude_service_n;
	char *label[OTLP_TRACES_MAX_LIST];
	size_t label_n;
	double min_duration;
	char *histogram;
	char *counter_calls;
	char *counter_errors;

	uint8_t logs_enable;
	uint8_t emit_span;
	uint8_t emit_event;
	uint8_t logs_when_error;
	uint8_t logs_when_all;
	double slow_seconds;
	char *logs_include_service[OTLP_TRACES_MAX_LIST];
	size_t logs_include_service_n;
	char *logs_exclude_service[OTLP_TRACES_MAX_LIST];
	size_t logs_exclude_service_n;
	char *exclude_attr[OTLP_TRACES_MAX_LIST];
	size_t exclude_attr_n;

	tommy_node node;
} otlp_traces_node;

int otlp_traces_compare(const void *arg, const void *obj);
otlp_traces_node *otlp_traces_get(const char *name);
int otlp_traces_push(json_t *cfg);
int otlp_traces_del(json_t *cfg);
void otlp_traces_generate_conf(void *funcarg, void *arg);
void otlp_traces_free_all(void);

void otlp_traces_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg);

/* Protobuf ingest for gRPC. Forwards the (already inflated) payload, then
 * records RED metrics and optional span logs. Returns <0 on truncated protobuf,
 * 0 if the payload is not OTLP traces protobuf, >0 on success. */
int otlp_traces_ingest_protobuf(const char *body, size_t body_size, context_arg *carg, otlp_traces_node *cfg, uint64_t *ok, uint64_t *bad);
int otlp_traces_ingest_protobuf_rpc(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad);

/* Unit tests: forward concurrency accounting. */
uint64_t otlp_traces_forward_inflight_get(void);
uint64_t otlp_traces_forward_seq_get(void);

/* Oneshot teardown: release forward inflight when catch does not run. */
void otlp_traces_forward_oneshot_data_free(void *data);
