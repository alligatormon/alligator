#pragma once
#include "common/selector.h"
#include "dstructures/tommy.h"

typedef struct http_headers
{
	char *key;
	char *value;
} http_headers;

typedef struct http_arg
{
	char *key;
	char *value;

	alligator_ht_node node;
} http_arg;

char* gen_http_query(int http_type, char *method_query, char *append_query, char *host, char *useragent, char *auth, char *httpver, void *env_arg, void *proxy_settings, string *body);
/* Full wire size of gen_http_query() output: header bytes through \r\n\r\n plus body_size.
 * Needed when the body may contain embedded NULs (strlen would truncate). */
size_t http_query_size_with_body(const char *http_data, size_t body_size);
alligator_ht* http_get_args(char *str, size_t size);
int http_arg_compare(const void* arg, const void* obj);
char *http_get_param(alligator_ht *args, char *key);
/* Worst case: each source byte becomes "%XX" (3 chars) plus trailing NUL. */
#define URLENCODE_SIZE(src_len) ((size_t)(src_len) * 3u + 1u)

uint64_t urlencode(char *dest, size_t dest_cap, char *src, size_t src_len);
void http_args_free(alligator_ht *arg);
#define HTTP_GET 0
#define HTTP_POST 1
#define HTTP_HEAD 2
#define HTTP_PUT 3
#define HTTP_DELETE 4
#define HTTP_PATCH 5
