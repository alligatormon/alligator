#pragma once

#include <stddef.h>

#include "common/selector.h"
#include "events/context_arg.h"

#define H2_SERVER_MAX_STREAMS 32
#define H2_SERVER_INIT_WINDOW (4u * 1024u * 1024u)

/* Max carg->full_body length on gRPC listeners (same formula as http2_server_feed). */
size_t http2_server_grpc_full_body_limit(const context_arg *carg);

/* Non-zero when len exceeds http2_server_grpc_full_body_limit. */
int http2_server_grpc_full_body_overlimit(const context_arg *carg, size_t len);

/* Process bytes already appended to carg->full_body. Append outbound HTTP/2
 * frames to out. Consumes the parsed prefix. Returns 0 to keep the connection,
 * -1 when the connection must close after flushing out. */
int http2_server_feed(context_arg *carg, string *out);

/* Build a GOAWAY for idle shutdown. */
void http2_server_goaway(context_arg *carg, string *out);

void http2_server_free(context_arg *carg);
