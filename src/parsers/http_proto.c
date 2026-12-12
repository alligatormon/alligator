#define _GNU_SOURCE
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include "parsers/http_proto.h"
#include "common/http.h"
#include "common/url.h"
#include "events/context_arg.h"
#include "common/logs.h"
#include "metric/labels.h"
#include "main.h"
#include "probe/probe.h"
#include "parsers/multiparser.h"
#include "common/selector.h"
#include "common/json_query.h"
#include "common/units.h"
#include "common/rtime.h"
#include "api/api.h"
#include "events/metrics.h"

void http_reply_data_free(http_reply_data* http)
{
	if (http->uri)
		free(http->uri);
	if (http->mesg)
		free(http->mesg);
	if (http->headers)
		free(http->headers);
	if (http->auth_bearer)
		free(http->auth_bearer);
	if (http->auth_other)
		free(http->auth_other);
	if (http->clear_http)
		string_free(http->clear_http);
	if (http->auth_basic)
		free(http->auth_basic);
	if (http->authorize_cookie)
		free(http->authorize_cookie);
	if (http->authorize_header)
		free(http->authorize_header);
	if (http->location)
		free(http->location);

	free(http);
}

//http_reply_data* http_reply_data_clone(http_reply_data* http)
//{
//	http_reply_data* ret = malloc(sizeof(*ret));
//	memcpy(ret, http, sizeof(*ret));
//	if (ret->uri)
//		ret->uri = strdup(http->uri);
//	if (ret->mesg)
//		ret->mesg = strdup(http->mesg);
//	if (ret->headers)
//		ret->headers = strdup(http->headers);
//	if (ret->auth_bearer)
//		ret->auth_bearer = strdup(http->auth_bearer);
//	if (ret->auth_other)
//		ret->auth_other = strdup(http->auth_other);
//	if (ret->clear_http)
//		ret->clear_http = string_string_init_dup(http->clear_http);
//	if (ret->auth_basic)
//		ret->auth_basic = strdup(http->auth_basic);
//	if (ret->location)
//		ret->location = strdup(http->location);
//
//	return ret;
//}


http_reply_data* http_reply_parser(char *http, ssize_t n)
{
	if (!http || n <= 0)
		return NULL;

	//printf("============== parse body(%zd) ==============\n'%s'\n", n, http);
	int http_version;
	int http_code;
	int old_style_newline = 2;
	char *mesg;
	char *headers;
	char *body;
	size_t sz;

	if (!(strncasecmp(http, "HTTP/1.0", 8)))
		http_version = 10;
	else if (!(strncasecmp(http, "HTTP/1.1", 8)))
		http_version = 11;
	else if (!(strncasecmp(http, "HTTP/2.0", 8)))
		http_version = 20;
	else
	{
		/* Binary HTTP/2 (OTLP/gRPC, h2) is expected here — do not imply HTTP/1 failure. */
		char preview[96];
		log_printable_preview(preview, sizeof(preview), http, (size_t)n);
		if (!strncmp(preview, "[binary HTTP/2", 14))
			glog(L_TRACE, "http_reply_parser: binary HTTP/2 response (%zd bytes); skipping HTTP/1.x text parse (normal for otlp_grpc/h2)\n", n);
		else
			glog(L_TRACE, "http_reply_parser: not HTTP/1.x text response preview=%s\n", preview);
		return NULL;
	}

	char *cur = http +8;
	while ( cur && ((*cur == ' ') || (*cur == '\t')) )
		cur++;

	http_code = atoi(cur);
	if (!http_code || http_code > 599)
	{
		char preview[96];
		log_printable_preview(preview, sizeof(preview), http, (size_t)n);
		glog(L_TRACE, "http_reply_parser: not HTTP/1.x text response (bad status code) preview=%s\n", preview);
		return NULL;
	}

	while (cur && (isdigit(*cur)))
		cur++;
	while ( cur && ((*cur == ' ') || (*cur == '\t')) )
		cur++;

	size_t rem = (size_t)n - (size_t)(cur - http);
	char *line_end = memchr(cur, '\n', rem);
	sz = line_end ? (size_t)(line_end - cur) : rem;
	if (sz && cur[sz - 1] == '\r')
		sz--;
	mesg = strndup(cur, sz);

	cur += sz;
	if (cur < http + n && *cur == '\r')
		cur++;
	if (cur && *cur == '\n')
		cur++;

	char *tmp;
	rem = (size_t)n - (size_t)(cur - http);
	tmp = memmem(cur, rem, "\r\n\r\n", 4);
	old_style_newline = 4;
	if (!tmp)
	{
		tmp = memmem(cur, rem, "\n\n", 2);
		old_style_newline = 2;
		if (!tmp)
		{
			tmp = http + n;
			old_style_newline = 0;
		}
	}

	// check a negative number
	if (cur > tmp)
		return NULL;
	size_t headers_len = tmp - cur;
	headers = strndup(cur, headers_len);

	http_reply_data *hrdata = calloc(1, sizeof(*hrdata));
	int64_t i;
	for (i=0; i<headers_len; ++i)
	{
		if(!strncasecmp(headers+i, "Content-Length:", 15))
		{
			hrdata->content_length = atoll(headers+i+15+1);
		}
		else if(!strncasecmp(headers+i, "Transfer-Encoding:", 18))
		{
			if (strstr(headers+i+18, "chunked"))
				hrdata->chunked_expect = 1;
		}
		else if((http_code == 301 || http_code == 302 || http_code == 307 || http_code == 308) && !strncasecmp(headers+i, "Location:", 9))
		{
			char *loc_start = headers+i+9 + strcspn(headers+i+9, " ");
			loc_start += strspn(loc_start, " ");
			uint64_t location_size = strcspn(loc_start, "\r\n");
			hrdata->location = strndup(loc_start, location_size);
		}
	}

	cur = tmp + old_style_newline;
	body = cur;
	hrdata->headers_size = body - http;

	hrdata->http_version = http_version;
	hrdata->http_code = http_code;
	hrdata->mesg = mesg;
	hrdata->headers = headers;
	hrdata->auth_bearer = 0;
	hrdata->auth_basic = 0;

	hrdata->clear_http = string_init(n);
	//printf("init %zd, inited %zu\n", n, hrdata->clear_http->l);
	//printf("headers size: %zu\n", hrdata->headers_size);
	string_cat(hrdata->clear_http, http, hrdata->headers_size);
	//printf("cated %zu\n", hrdata->clear_http->l);
	//printf("clear headers:\n'%s'\n", hrdata->clear_http->s);
	//puts("===================================================");
	uint64_t offset = 0;
	hrdata->body = body;
	hrdata->body_offset = body - http;

	hrdata->body_size = n - hrdata->headers_size - offset;
	//size_t hrdata_body_size = strlen(hrdata->body);
	size_t hrdata_body_size = n - (hrdata->body - http);

	//printf("2string_cat clear htt %"d64"\n", hrdata->chunked_size);
	string_cat(hrdata->clear_http, hrdata->body, hrdata_body_size);
	//printf("cated2 %zu, body_size %zu\n", hrdata->clear_http->l, hrdata_body_size);
	//puts("+++++++++++++++++++++++++++++++++++++++++++++++++++");
	//printf("SAVED (chunked expect %d) body is\n'%s'\n", hrdata->chunked_expect, hrdata->body);
	//puts("===================================================");
	//puts("");
	//printf("\t2BODY is=====\n%s\n\t======\n", body);
	return hrdata;
}

void http_null_metrics(context_arg *carg)
{
	alligator_ht *lbl;
	uint64_t count = 1;
	uint64_t status = 0;
	uint64_t http_code = 0;
	char code[2];
	strlcpy(code, "0", 2);
	lbl = alligator_event_labels(carg, "tcp", "aggregator", carg->host);
	{
		alligator_ht *req = labels_dup(lbl);
		labels_hash_insert(req, "code", code);
		metric_update("alligator_http_requests_total", req, &count, DATATYPE_UINT, carg);
	}
	alligator_event_metric("alligator_http_response_status_code", &http_code, DATATYPE_UINT, carg, lbl);
	alligator_event_metric("alligator_http_response_header_bytes", &status, DATATYPE_UINT, carg, lbl);
	alligator_event_metric("alligator_http_response_body_bytes", &status, DATATYPE_UINT, carg, lbl);
	labels_hash_free(lbl);
}

void http_hrdata_metrics(context_arg *carg, http_reply_data *hrdata)
{
	if (!hrdata)
		return;

	alligator_ht *lbl;
	uint64_t count = 1;
	//printf("version=%d\ncode=%d\nmesg='%s'\nheaders='%p'\nbody='%p', content-length: %d, chunked: %d, headers size: %zu, body size: %zu\n", hrdata->http_version, hrdata->http_code, hrdata->mesg, hrdata->headers, hrdata->body, hrdata->content_length, hrdata->chunked_expect, hrdata->headers_size, hrdata->body_size);

	char code[7];
	snprintf(code, 6, "%"PRId16, hrdata->http_code);
	uint64_t http_code = hrdata->http_code;

	lbl = alligator_event_labels(carg, "tcp", "aggregator", carg->host);
	{
		alligator_ht *req = labels_dup(lbl);
		labels_hash_insert(req, "code", code);
		metric_update("alligator_http_requests_total", req, &count, DATATYPE_UINT, carg);
	}
	alligator_event_metric("alligator_http_response_status_code", &http_code, DATATYPE_UINT, carg, lbl);
	alligator_event_metric("alligator_http_response_header_bytes", &hrdata->headers_size, DATATYPE_UINT, carg, lbl);
	alligator_event_metric("alligator_http_response_body_bytes", &hrdata->body_size, DATATYPE_UINT, carg, lbl);
	labels_hash_free(lbl);

	if (carg->parser_handler == blackbox_null)
	{
		probe_node *pn = probe_from_carg(carg);
		if (pn)
		{
			uint64_t val = 1;
			if (pn->valid_status_codes)
			{
				val = 0;
				uint64_t valid_status_codes_size = pn->valid_status_codes_size;
				for (uint64_t i = 0; i < valid_status_codes_size; i++)
				{
					if (!strncmp(code, pn->valid_status_codes[i], strspn(pn->valid_status_codes[i], "0123456789")))
						val = 1;
				}
			}
			if (val)
				probe_http_eval_ssl(pn, carg->tls, &val);
			if (val)
				probe_http_eval_headers(pn, hrdata->headers, &val);
			if (val && hrdata->body && (pn->fail_if_body_matches_regexp_size || pn->fail_if_body_not_matches_regexp_size)) {
				if (probe_http_eval_body(pn, hrdata->body, hrdata->body_size, &val))
					carg->probe_regex_fail = 1;
			}
			if (val)
				probe_json_validate(pn, hrdata->body, hrdata->body_size, &val);
			{
				uint64_t connect_us = getrtime_mcs(carg->connect_time, carg->connect_time_finish, 0);
				uint64_t tls_us = getrtime_mcs(carg->tls_connect_time, carg->tls_connect_time_finish, 0);
				uint64_t read_us = getrtime_mcs(carg->read_time, carg->read_time_finish, 0);
				double lat = (connect_us + tls_us + read_us) / 1000000.0;
				probe_histogram_observe(carg, "alligator_http_request_duration_seconds", NULL, lat);
			}
			probe_metric_success(carg, val);
		}
	}
}

static char *http_header_value_dup(const char *line)
{
	const char *p;
	size_t n;

	if (!line)
		return NULL;
	p = strchr(line, ':');
	if (!p)
		return NULL;
	p++;
	while (*p == ' ' || *p == '\t')
		p++;
	n = strcspn(p, "\r\n");
	while (n && (p[n - 1] == ' ' || p[n - 1] == '\t'))
		n--;
	if (!n)
		return NULL;
	return strndup(p, n);
}

static char *http_cookie_named(const char *cookie, const char *name)
{
	size_t nlen;
	const char *p;

	if (!cookie || !name || !name[0])
		return NULL;
	nlen = strlen(name);
	p = cookie;
	while (*p)
	{
		const char *v;
		size_t vlen;

		while (*p == ' ' || *p == '\t' || *p == ';')
			p++;
		if (!*p)
			break;
		if (!strncmp(p, name, nlen) && p[nlen] == '=')
		{
			v = p + nlen + 1;
			vlen = strcspn(v, ";\r\n");
			while (vlen && (v[vlen - 1] == ' ' || v[vlen - 1] == '\t'))
				vlen--;
			if (!vlen)
				return NULL;
			return strndup(v, vlen);
		}
		p += strcspn(p, ";");
	}
	return NULL;
}

static int http_line_is_header(const char *line, size_t line_len, const char *name)
{
	size_t nlen;

	if (!line || !name || !name[0])
		return 0;
	nlen = strlen(name);
	if (line_len <= nlen || line[nlen] != ':')
		return 0;
	return !strncasecmp(line, name, nlen);
}

char *http_header_get(http_reply_data *hr, const char *name)
{
	size_t i;
	char *found = NULL;

	if (!hr || !hr->headers || !name || !name[0])
		return NULL;

	i = 0;
	while (i < hr->headers_size)
	{
		size_t line = strcspn(hr->headers + i, "\n");

		if (http_line_is_header(hr->headers + i, line, name))
		{
			if (found)
			{
				free(found);
				return NULL;
			}
			found = http_header_value_dup(hr->headers + i);
			if (!found)
				return NULL;
		}
		if (i + line >= hr->headers_size)
			break;
		i += line + 1;
	}
	return found;
}

/* 0 missing, 1 one value stored in *found, 2 a second value. */
static int http_cookie_take(const char *cookie, const char *name, char **found)
{
	size_t nlen;
	const char *p;

	if (!cookie || !name || !name[0] || !found)
		return 0;
	nlen = strlen(name);
	p = cookie;
	while (*p)
	{
		const char *v;
		size_t vlen;

		while (*p == ' ' || *p == '\t' || *p == ';')
			p++;
		if (!*p)
			break;
		if (!strncmp(p, name, nlen) && p[nlen] == '=')
		{
			if (*found)
				return 2;
			v = p + nlen + 1;
			vlen = strcspn(v, ";\r\n");
			while (vlen && (v[vlen - 1] == ' ' || v[vlen - 1] == '\t'))
				vlen--;
			if (!vlen)
				return 3;
			*found = strndup(v, vlen);
			if (!*found)
				return 3;
		}
		p += strcspn(p, ";");
	}
	return *found ? 1 : 0;
}

char *http_cookie_get(http_reply_data *hr, const char *name)
{
	size_t i;
	char *found = NULL;

	if (!hr || !hr->headers || !name || !name[0])
		return NULL;

	i = 0;
	while (i < hr->headers_size)
	{
		size_t line = strcspn(hr->headers + i, "\n");

		if (http_line_is_header(hr->headers + i, line, "Cookie"))
		{
			char *raw = http_header_value_dup(hr->headers + i);
			int rc = 0;

			if (!raw)
			{
				free(found);
				return NULL;
			}
			rc = http_cookie_take(raw, name, &found);
			free(raw);
			if (rc == 2 || rc == 3)
			{
				free(found);
				return NULL;
			}
		}
		if (i + line >= hr->headers_size)
			break;
		i += line + 1;
	}
	return found;
}

void http_reply_authorize_extract(http_reply_data *hr, char *authorize_header, char *authorize_cookie)
{
	size_t i;
	size_t hlen;
	size_t clen;

	if (!hr)
		return;

	free(hr->authorize_cookie);
	hr->authorize_cookie = NULL;
	free(hr->authorize_header);
	hr->authorize_header = NULL;

	if (!hr->headers)
		return;

	hlen = authorize_header ? strlen(authorize_header) : 0;
	clen = authorize_cookie ? strlen(authorize_cookie) : 0;
	if (!hlen && !clen)
		return;

	for (i = 0; i < hr->headers_size; i++)
	{
		if (hlen && i + hlen < hr->headers_size &&
		    hr->headers[i + hlen] == ':' &&
		    !strncasecmp(hr->headers + i, authorize_header, hlen))
		{
			if (!hr->authorize_header)
				hr->authorize_header = http_header_value_dup(hr->headers + i);
		}
		if (clen && i + 7 <= hr->headers_size &&
		    !strncasecmp(hr->headers + i, "Cookie:", 7))
		{
			char *raw = http_header_value_dup(hr->headers + i);
			if (raw)
			{
				if (!hr->authorize_cookie)
					hr->authorize_cookie = http_cookie_named(raw, authorize_cookie);
				free(raw);
			}
		}
		i += strcspn(hr->headers + i, "\n");
	}
}

void http_get_auth_data(http_reply_data *hr_data, char *auth_header)
{
	hr_data->auth_bearer = 0;
	hr_data->auth_basic = 0;
	hr_data->auth_other = 0;
	char *ptr = strcasestr(hr_data->headers, auth_header);
	if (ptr)
	{
		ptr += strcspn(ptr, ": \t");
		ptr += strspn(ptr, ": \t");
		if (!strncasecmp(ptr, "Basic", 5))
		{
			ptr += strcspn(ptr, " \t");
			ptr += strspn(ptr, " \t");
			size_t size = strcspn(ptr, "\r\n");
			hr_data->auth_basic = strndup(ptr, size);
		}
		else if (!strncasecmp(ptr, "Bearer", 6))
		{
			ptr += strcspn(ptr, " \t");
			ptr += strspn(ptr, " \t");
			size_t size = strcspn(ptr, "\r\n");
			hr_data->auth_bearer = strndup(ptr, size);
		}
		else
		{
			size_t size = strcspn(ptr, "\r\n");
			hr_data->auth_other = strndup(ptr, size);
		}
	}
}

static void http_follow_redirect_copy_tls(json_t *obj, context_arg *carg)
{
	if (!obj || !carg)
		return;
	/* Client cert, key, and CA. Omit tls_verify unless it was set: a CA with
	   no explicit flag must stay unset so CA-implies-verify is not invented
	   for aggregates. Do not copy tls_server_name; SNI stays the redirect host. */
	if (carg->tls_cert_file)
		json_array_object_insert(obj, "tls_certificate", json_string(carg->tls_cert_file));
	if (carg->tls_key_file)
		json_array_object_insert(obj, "tls_key", json_string(carg->tls_key_file));
	if (carg->tls_ca_file)
		json_array_object_insert(obj, "tls_ca", json_string(carg->tls_ca_file));
	if (carg->tls_verify_defined)
		json_array_object_insert(obj, "tls_verify", json_string(carg->tls_verify ? "on" : "off"));
}

json_t *http_follow_redirect_aggregate(context_arg *carg, http_reply_data *hrdata)
{
	char *location = NULL;
	json_t *aggregate_root;
	json_t *aggregate_arr;
	json_t *aggregate_obj;

	if (!hrdata || !carg)
		return NULL;
	if (!carg->follow_redirects)
		return NULL;
	if (hrdata->http_code != 301 && hrdata->http_code != 302 && hrdata->http_code != 307 && hrdata->http_code != 308)
		return NULL;
	if (!hrdata->location)
		return NULL;

	if (*hrdata->location == '/')
	{
		char *tmp = strstr(carg->url, "://");
		if (!tmp)
			return NULL;
		tmp += strspn(tmp, "/");
		tmp += strcspn(tmp, "/");
		size_t url_len = tmp - carg->url;
		size_t location_len = url_len + strlen(hrdata->location) + 1;
		location = malloc(location_len);
		strlcpy(location, carg->host, url_len + 1);
		strlcpy(location + url_len, hrdata->location, location_len - url_len);
	}
	else
	{
		/* Absolute Location: only http(s) — blocks exec:// and other sinks. */
		if (!url_scheme_is_http_family(hrdata->location))
		{
			carglog(carg, L_ERROR, "http follow_redirect: reject Location scheme '%s'\n",
				hrdata->location);
			return NULL;
		}
		if (strstr(hrdata->location, "://unix:") || strstr(hrdata->location, "://unixgram:"))
		{
			carglog(carg, L_ERROR, "http follow_redirect: reject unix transport in Location '%s'\n",
				hrdata->location);
			return NULL;
		}
		location = strdup(hrdata->location);
	}
	carglog(carg, L_DEBUG, "http follow_redirect: resolved next URL '%s'\n", location);

	aggregate_root = json_object();
	aggregate_arr = json_array();
	aggregate_obj = json_object();
	json_array_object_insert(aggregate_root, "aggregate", aggregate_arr);
	json_array_object_insert(aggregate_arr, "", aggregate_obj);
	json_array_object_insert(aggregate_obj, "handler", json_string(carg->parser_name));
	json_array_object_insert(aggregate_obj, "url", json_string(location));
	json_array_object_insert(aggregate_obj, "follow_redirects", json_integer(carg->follow_redirects-1));
	json_array_object_insert(aggregate_obj, "timeout", json_integer(carg->timeout));
	if (carg->log_level_defined)
		json_array_object_insert(aggregate_obj, "log_level", json_integer(carg->log_level));
	json_array_object_insert(aggregate_obj, "add_label", labels_to_json(carg->labels));
	if (carg->proxy && carg->proxy->url)
		json_array_object_insert(aggregate_obj, "proxy", json_string(carg->proxy->url));
	http_follow_redirect_copy_tls(aggregate_obj, carg);
	free(location);
	return aggregate_root;
}

void http_follow_redirect(context_arg *carg, http_reply_data *hrdata)
{
	json_t *aggregate_root;
	char *dvalue;

	carglog(carg, L_DEBUG, "http follow_redirect: Location='%s'\n", hrdata->location);
	aggregate_root = http_follow_redirect_aggregate(carg, hrdata);
	if (!aggregate_root)
		return;

	dvalue = json_dumps(aggregate_root, JSON_INDENT(2));
	carglog(carg, L_DEBUG, "http follow_redirect: re-aggregate config:\n%s\n", dvalue);
	http_api_v1(NULL, NULL, dvalue);
	free(dvalue);
	json_decref(aggregate_root);
}

http_reply_data* http_proto_get_request_data(char *buf, size_t size, char *auth_header)
{
	uint64_t i;
	int8_t skip = 0;
	uint8_t method;

	if ( !strncmp(buf, "POST", 4) )
	{
		skip = 4;
		method = HTTP_METHOD_POST;
	}
	else if ( !strncmp(buf, "HTTP/", 5) )
	{
		http_reply_data* ret = calloc(1, sizeof(*ret));
		ret->method = HTTP_METHOD_RESPONSE;
		return ret;
	}
	else if ( !strncmp(buf, "GET", 3) )
	{
		skip = 3;
		method = HTTP_METHOD_GET;
	}
	else if ( !strncmp(buf, "PUT", 3) )
	{
		skip = 3;
		method = HTTP_METHOD_PUT;
	}
	else if ( !strncmp(buf, "DELETE", 6) )
	{
		skip = 6;
		method = HTTP_METHOD_DELETE;
	}
	else if ( !strncmp(buf, "OPTIONS", 7) )
	{
		skip = 7;
		method = HTTP_METHOD_OPTIONS;
	}
	else if ( !strncmp(buf, "HEAD", 4) )
	{
		skip = 4;
		method = HTTP_METHOD_HEAD;
	}
	else if ( !strncmp(buf, "CONNECT", 7) )
	{
		skip = 7;
		method = HTTP_METHOD_CONNECT;
	}
	else if ( !strncmp(buf, "TRACE", 5) )
	{
		skip = 5;
		method = HTTP_METHOD_TRACE;
	}
	else if ( !strncmp(buf, "PATCH", 5) )
	{
		skip = 5;
		method = HTTP_METHOD_PATCH;
	}
	else	return 0;


	http_reply_data* ret = calloc(1, sizeof(*ret));
	ret->method = method;
	ret->expire = -1;

	for (i=skip; i<size && buf[i]==' '; i++); // skip spaces after GET

	size_t uri_size = 0;
	while ((i + uri_size) < size && buf[i + uri_size] != ' ' && buf[i + uri_size] != '\t' &&
	       buf[i + uri_size] != '\r' && buf[i + uri_size] != '\n')
		uri_size++;
	ret->uri_size = uri_size;
	ret->uri = strndup(buf+i, uri_size);

	for (i = i + uri_size + 1; i<size && buf[i]==' '; i++); // skip spaces after URI

	skip = 8;
	if (!(strncasecmp(buf+i, "HTTP/1.0", 8)))
		ret->http_version = 10;
	else if (!(strncasecmp(buf+i, "HTTP/1.1", 8)))
		ret->http_version = 11;
	else if (!(strncasecmp(buf+i, "HTTP/2.0", 8)))
		ret->http_version = 20;
	else
	{
		skip = 0;
		ret->http_version = 0;
	}

	i+= skip;
	uint8_t nn_size = 4;
	size_t hdr_rem = (size_t)(size - i);
	ret->body = memmem(buf + i, hdr_rem, "\r\n\r\n", 4);
	if (!ret->body)
	{
		nn_size = 2;
		ret->body = memmem(buf + i, hdr_rem, "\n\n", 2);
	}

	if (!ret->body)
		return ret;

	ret->body_size = 0;
	ret->headers_size = ret->body - (buf + i);
	ret->headers = strndup(buf + i, ret->headers_size);

	if (ret->body)
	{
		ret->body += nn_size;
		ret->body_size = size - (ret->body - buf);
	}

	for (i=0; i<ret->headers_size; i++)
	{
		if(!strncasecmp(ret->headers+i, "X-Expire-Time", 13))
		{
			ret->expire = get_sec_from_human_range(ret->headers+i+13+1, strlen(ret->headers+i+13+1));
		}
		else if(!strncasecmp(ret->headers+i, "Content-Length:", 15))
		{
			ret->content_length = atoll(ret->headers+i+15+1);
		}
		else if (!strncasecmp(ret->headers + i, "Connection:", 11))
		{
			const char *v = ret->headers + i + 11;
			while (*v == ' ' || *v == '\t')
				v++;
			if (!strncasecmp(v, "close", 5))
				ret->connection_close = 1;
			else if (!strncasecmp(v, "keep-alive", 10))
				ret->connection_keepalive = 1;
		}

		i += strcspn(ret->headers+i, "\n");
	}

	/* Cap the body to Content-Length when present. Callers may pass a
	 * buffer that still holds the next pipelined request; without this
	 * those bytes become part of the metrics payload. */
	if (ret->content_length > 0 && (size_t)ret->content_length < ret->body_size)
		ret->body_size = (size_t)ret->content_length;

	http_get_auth_data(ret, auth_header);

	return ret;
}

void env_serialize_http_answer(void *funcarg, void* arg)
{
	env_struct *es = arg;
	string *stemplate = funcarg;

	string_cat(stemplate, es->k, strlen(es->k));
	string_cat(stemplate, ": ", 2);
	string_cat(stemplate, es->v, strlen(es->v));
	string_cat(stemplate, "\r\n", 2);
}
