#pragma once

#include <stddef.h>
#include <stdint.h>
#include "events/context_arg.h"

/* Protobuf ingest used by HTTP and gRPC. Returns non-zero when the payload
 * parsed as OTLP. ok/bad count accepted and invalid items. */
int otlp_ingest_resource_metrics_protobuf(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad);
int otlp_ingest_resource_logs_protobuf(const char *body, size_t body_size, context_arg *carg, uint64_t *ok, uint64_t *bad);
