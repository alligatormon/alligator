#pragma once

#include <stddef.h>
#include <stdint.h>
#include "common/selector.h"
#include "events/context_arg.h"

#define GRPC_STATUS_OK 0
#define GRPC_STATUS_INVALID_ARGUMENT 3
#define GRPC_STATUS_PERMISSION_DENIED 7
#define GRPC_STATUS_RESOURCE_EXHAUSTED 8
#define GRPC_STATUS_UNIMPLEMENTED 12
#define GRPC_STATUS_UNAVAILABLE 14
#define GRPC_STATUS_UNAUTHENTICATED 16
/* Rejected limit { } config on the entrypoint (HTTP ingest returns 500). */
#define GRPC_STATUS_FAILED_PRECONDITION 9

typedef struct otlp_grpc_call {
	const char *method;
	const char *path;
	const char *content_type;
	const char *grpc_encoding;
	const char *authorization;
	const char *cookie;
	const char *authorize_header;
	/* Extra HTTP/1-style header lines for authorize binds and limit keys (CRLF). */
	const char *policy_headers;
	size_t policy_headers_size;
	const char *body;
	size_t body_len;
	int compressed;
} otlp_grpc_call;

/* Handle one unary Export. Fills *grpc_status and optional protobuf response
 * in *resp (caller string_free). Always succeeds at producing a status. */
void otlp_grpc_export(context_arg *carg, const otlp_grpc_call *call, int *grpc_status,
	char *status_msg, size_t status_msg_size, string **resp);
