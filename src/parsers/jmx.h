#pragma once

#include "events/context_arg.h"

int jmx_parse_url(const char *url, char *host, size_t hostlen, int *port, char *name, size_t namelen, char *object, size_t objectlen, char *err, size_t errsz);
void jmx_parser_push(void);
int jmx_client_prepare_connect(context_arg *carg);
int jmx_client_hold(context_arg *carg);
void jmx_client_closed(context_arg *carg);
void jmx_client_connect_failed(context_arg *carg);
void jmx_client_abort(context_arg *carg, const char *why);
void jmx_client_release(context_arg *carg);
