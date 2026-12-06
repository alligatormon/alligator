#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "common/http.h"
#include "main.h"

void env_struct_free_headers(void *funcarg, void* arg)
{
	env_struct *es = arg;

	free(es->k);
	free(es->v);
	free(es);
}

void env_struct_gen_http_headers(void *funcarg, void* arg)
{
	env_struct *es = arg;
	string *stemplate = funcarg;

	string_cat(stemplate, es->k, strlen(es->k));
	string_cat(stemplate, ": ", 2);
	string_cat(stemplate, es->v, strlen(es->v));
	string_cat(stemplate, "\r\n", 2);
}

// change to string*
char* gen_http_query(int http_type, char *method_query, char *append_query, char *host, char *useragent, char *auth, char *httpver, void *env_arg, void *proxy_settings, string *body)
{
	size_t method_query_size = 0;
	size_t append_query_size = 0;
	if (method_query)
		method_query_size = strlen(method_query);
	if (append_query)
		append_query_size = strlen(append_query);

	char *query = malloc(method_query_size + append_query_size + 2);
	*query = 0;
	if (method_query && method_query_size > 1)
		strlcat(query, method_query, method_query_size + append_query_size + 2);
	else if (method_query && method_query_size == 1 && append_query && *append_query != '/')
		strlcat(query, method_query, method_query_size + append_query_size + 2);
	if (append_query)
		strlcat(query, append_query, method_query_size + append_query_size + 2);

	size_t size_query = strlen(query);
	if ( !size_query )
	{
		strlcpy(query, "/", 2);
	}


	char method[8];
	switch (http_type)
	{
		case HTTP_POST:
			strlcpy(method, "POST", sizeof(method));
			break;
		case HTTP_HEAD:
			strlcpy(method, "HEAD", sizeof(method));
			break;
		case HTTP_PUT:
			strlcpy(method, "PUT", sizeof(method));
			break;
		case HTTP_DELETE:
			strlcpy(method, "DELETE", sizeof(method));
			break;
		case HTTP_PATCH:
			strlcpy(method, "PATCH", sizeof(method));
			break;
		default:
			strlcpy(method, "GET", sizeof(method));
			break;
	}

	char *version_http = httpver ? httpver : "1.0";

	// new template
	alligator_ht *env = env_arg;
	if (!env)
	{
		env = alligator_ht_init(NULL);
	}
	string *sret = string_init(method_query_size + append_query_size);
	string_cat(sret, method, strlen(method));
	string_cat(sret, " ", 1);
	string_cat(sret, query, strlen(query));
	string_cat(sret, " ", 1);
	string_cat(sret, "HTTP/", 5);
	string_cat(sret, version_http, strlen(version_http));
	string_cat(sret, "\r\n", 2);

	env_struct_push_alloc(env, "User-Agent", useragent);
	if (host && *host == '/')
		env_struct_push_alloc(env, "Host", "localhost");
	else
		env_struct_push_alloc(env, "Host", host ? host : "localhost");

	if (auth)
	{
		char auth_basic_str[255];
		snprintf(auth_basic_str, 254, "Basic %s", auth);
		env_struct_push_alloc(env, "Authorization", auth_basic_str);
	}

	alligator_ht_foreach_arg(env, env_struct_gen_http_headers, sret);

	// free internal initialized args hash
	if (!env_arg)
	{
		alligator_ht_foreach_arg(env, env_struct_free_headers, NULL);
		alligator_ht_done(env);
		free(env);
	}

	string_cat(sret, "\r\n", 2);

	if (body)
		string_string_cat(sret, body);

	// end
	char *buf = sret->s;
	free(sret);
	free(query);

	return buf;
}

size_t http_query_size_with_body(const char *http_data, size_t body_size)
{
	const char *headers_end;

	if (!http_data)
		return 0;

	headers_end = strstr(http_data, "\r\n\r\n");
	if (headers_end)
		return (size_t)(headers_end - http_data) + 4 + body_size;

	headers_end = strstr(http_data, "\n\n");
	if (headers_end)
		return (size_t)(headers_end - http_data) + 2 + body_size;

	return strlen(http_data);
}

uint64_t urlencode(char *dest, size_t dest_cap, char *src, size_t src_len)
{
	uint64_t out_len = 0;
	size_t pos = 0;

	if (!dest || dest_cap == 0)
		return 0;

	dest[0] = '\0';

	for (uint64_t i = 0; i < src_len; i++) {
		unsigned char c = (unsigned char)src[i];

		if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		    (c >= '0' && c <= '9') ||
		    c == '-' || c == '_' || c == '.' || c == '~') {
			if (pos + 2 > dest_cap)
				break;
			dest[pos++] = (char)c;
			dest[pos] = '\0';
			out_len++;
		} else {
			if (pos + 4 > dest_cap)
				break;
			snprintf(dest + pos, dest_cap - pos, "%%%02x", c);
			pos += 3;
			out_len += 3;
		}
	}

	return out_len;
}

uint64_t urldecode(char* dest, char *src, size_t len) {
    char ch;
    int ii;
    uint64_t j = 0;

    char substr[3];

    for (uint64_t i=0; i < len; i++) {
        if (src[i] != '%') {
            if(src[i] == '+')
            {
                dest[j++] = ' ';
            }
            else
            {
                dest[j++] = src[i];
            }
        } else {
            strlcpy(substr, src + i + 1, 3);
            sscanf(substr, "%x", &ii);
            ch = (char)ii;
            dest[j++] = ch;
            i = i + 2;
        }
    }
    dest[j] = 0;
    return j;
}

int http_arg_compare(const void* arg, const void* obj)
{
	char *s1 = (char*)arg;
	char *s2 = ((http_arg*)obj)->key;
	return strcmp(s1, s2);
}

alligator_ht* http_get_args(char *str, size_t size)
{
	alligator_ht *args = alligator_ht_init(NULL);

	if (!str)
		return args;

	char *start = strstr(str, "?");
	if (!start)
		return args;

	++start;

	uint64_t args_size = size - (start - str);
	if (!args_size)
		return args;

	char *token = malloc(args_size + 1);
	char *decodeurl = malloc(args_size + 1);
	if (!token || !decodeurl) {
		free(token);
		free(decodeurl);
		return args;
	}

	for (uint64_t i = 0; i < args_size; i++)
	{
	        uint64_t token_size = str_get_next(start, token, args_size + 1, "&", &i);
		if (!token_size)
			continue;
		//printf("token '%s'/%"u64" from '%s'\n", token, token_size, start);

		uint64_t j = 0;
		char *key = malloc(token_size + 1);
		char *value = malloc(token_size + 1);
		if (!key || !value) {
			free(key);
			free(value);
			continue;
		}

	        uint64_t key_size = str_get_next(token, key, token_size + 1, "=", &j);

		uint32_t key_hash = tommy_strhash_u32(0, key);
		if (!alligator_ht_search(args, http_arg_compare, key, key_hash))
		{
			http_arg *ha = malloc(sizeof(*ha));
			ha->key = strdup(key);

			if (key_size < token_size)
				strlcpy(value, token + key_size + 1, token_size - key_size + 1);
			else
				value[0] = 0;
			//urldecode(decodeurl, value, args_size);
			urldecode(decodeurl, value, strlen(value));
			//printf("decoded is '%s'\n", decodeurl);
			ha->value = strdup(decodeurl);

			alligator_ht_insert(args, &(ha->node), ha, key_hash);
			//printf("key '%s', value '%s'\n", ha->key, ha->value);
		}

		free(key);
		free(value);
	}
	free(token);
	free(decodeurl);

	return args;
}

void http_args_free_for(void *funcarg, void* arg)
{
	http_arg *harg = arg;
	if (!harg)
		return;

	free(harg->key);
	free(harg->value);
	free(harg);
}

void http_args_free(alligator_ht *arg)
{
	alligator_ht_foreach_arg(arg, http_args_free_for, NULL);
	alligator_ht_done(arg);
	free(arg);
}

char *http_get_param(alligator_ht *args, char *key)
{
	char *value = NULL;
	http_arg *harg = alligator_ht_search(args, http_arg_compare, key, tommy_strhash_u32(0, key));
	if (harg)
		value = harg->value;

	return value;
}
