#pragma once
#include "common/selector.h"
#include "parsers/http_proto.h"

void http_api_v1(string *response, http_reply_data* http_data, const char *configbody);
/* Same as http_api_v1 for local config, but enforces url_scheme_allow (etcd/consul). */
void http_api_v1_untrusted(const char *configbody);
void dynatrace_metrics_ingest_handler(string *response, http_reply_data* http_data, const char *configbody, context_arg *carg);
