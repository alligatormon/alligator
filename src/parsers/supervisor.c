#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <ctype.h>
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/selector.h"
#include "common/http.h"
#include "common/logs.h"
#include "common/url.h"
#include "main.h"

#define SUPERVISOR_HTTP_BODY_SIZE 512
#define SUPERVISOR_MAX_DEPTH 32

/* -------------------------------------------------------------------------
 * Minimal XML-RPC value parser.
 *
 * Supervisor's XML-RPC responses are small typed trees (struct/array/string/
 * int/boolean/double).  Only the subset emitted by Python's xmlrpc is needed,
 * but it is parsed recursively so process structs and system.multicall results
 * are handled without brittle string slicing.
 * ------------------------------------------------------------------------- */

enum {
	SUP_VALUE_NONE = 0,
	SUP_VALUE_STRING,
	SUP_VALUE_INT,
	SUP_VALUE_DOUBLE,
	SUP_VALUE_BOOL,
	SUP_VALUE_ARRAY,
	SUP_VALUE_STRUCT
};

typedef struct sup_value sup_value;
struct sup_value {
	int type;
	char *str;
	int64_t i;
	double d;
	int b;

	sup_value **items;
	size_t items_n;
	size_t items_cap;

	char **keys;
	sup_value **vals;
	size_t members_n;
	size_t members_cap;
};

static void sup_value_free(sup_value *v)
{
	size_t i;

	if (!v)
		return;
	if (v->str)
		free(v->str);
	for (i = 0; i < v->items_n; i++)
		sup_value_free(v->items[i]);
	free(v->items);
	for (i = 0; i < v->members_n; i++) {
		free(v->keys[i]);
		sup_value_free(v->vals[i]);
	}
	free(v->keys);
	free(v->vals);
	memset(v, 0, sizeof(*v));
	free(v);
}

static int sup_is_ws(unsigned char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static void sup_skip_ws(const char **pp, const char *end)
{
	const char *p = *pp;

	while (p < end && sup_is_ws((unsigned char)*p))
		p++;
	*pp = p;
}

static int sup_starts(const char *p, const char *end, const char *s)
{
	size_t n = strlen(s);

	return p && s && (size_t)(end - p) >= n && !memcmp(p, s, n);
}

static const char *sup_strnstr(const char *p, const char *end, const char *needle)
{
	size_t n = strlen(needle);
	const char *it;

	if (!n || !p || p >= end || (size_t)(end - p) < n)
		return NULL;
	for (it = p; it <= end - n; it++) {
		if (*it == needle[0] && !memcmp(it, needle, n))
			return it;
	}
	return NULL;
}

/* Skip XML declaration, comments and other non-element declarations. */
static int sup_skip_misc(const char **pp, const char *end)
{
	const char *p = *pp;

	for (;;) {
		sup_skip_ws(&p, end);
		if (sup_starts(p, end, "<?")) {
			const char *e = sup_strnstr(p + 2, end, "?>");
			if (!e)
				return 0;
			p = e + 2;
		} else if (sup_starts(p, end, "<!--")) {
			const char *e = sup_strnstr(p + 4, end, "-->");
			if (!e)
				return 0;
			p = e + 3;
		} else if (sup_starts(p, end, "<!")) {
			const char *e = sup_strnstr(p + 2, end, ">");
			if (!e)
				return 0;
			p = e + 1;
		} else {
			*pp = p;
			return 1;
		}
	}
}

static int sup_read_tag(const char **pp, const char *end, char *name, size_t namesz,
	int *is_close, int *self_close)
{
	const char *p = *pp;
	const char *s;
	size_t n;

	if (name && namesz)
		name[0] = 0;
	if (is_close)
		*is_close = 0;
	if (self_close)
		*self_close = 0;
	if (!sup_skip_misc(&p, end) || p >= end || *p != '<')
		return 0;
	p++;
	if (p < end && *p == '/') {
		if (is_close)
			*is_close = 1;
		p++;
	}
	s = p;
	while (p < end && !sup_is_ws((unsigned char)*p) && *p != '/' && *p != '>')
		p++;
	n = (size_t)(p - s);
	if (name && namesz) {
		if (n >= namesz)
			n = namesz - 1;
		memcpy(name, s, n);
		name[n] = 0;
	}
	while (p < end && *p != '>') {
		if (*p == '/' && p + 1 < end && p[1] == '>') {
			if (self_close)
				*self_close = 1;
			p++;
			break;
		}
		p++;
	}
	if (p >= end || *p != '>')
		return 0;
	*pp = p + 1;
	return 1;
}

static int sup_open_tag(const char **pp, const char *end, const char *expected, int *self_close)
{
	char name[64];
	int close = 0;
	int sc = 0;

	if (!sup_read_tag(pp, end, name, sizeof(name), &close, &sc) || close)
		return 0;
	if (expected && strcmp(name, expected))
		return 0;
	if (self_close)
		*self_close = sc;
	return 1;
}

static int sup_close_tag(const char **pp, const char *end, const char *expected)
{
	char name[64];
	int close = 0;
	int sc = 0;

	if (!sup_read_tag(pp, end, name, sizeof(name), &close, &sc) || !close)
		return 0;
	if (expected && strcmp(name, expected))
		return 0;
	return 1;
}

static int sup_peek_close(const char *p, const char *end, const char *tag)
{
	char needle[80];
	size_t n = strlen(tag);

	if (n + 3 >= sizeof(needle))
		return 0;
	needle[0] = '<';
	needle[1] = '/';
	memcpy(needle + 2, tag, n);
	needle[n + 2] = 0;
	return sup_starts(p, end, needle);
}

static int sup_utf8_put(char *out, uint32_t cp)
{
	if (cp <= 0x7F) {
		out[0] = (char)cp;
		return 1;
	}
	if (cp <= 0x7FF) {
		out[0] = (char)(0xC0 | (cp >> 6));
		out[1] = (char)(0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp <= 0xFFFF) {
		out[0] = (char)(0xE0 | (cp >> 12));
		out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		out[2] = (char)(0x80 | (cp & 0x3F));
		return 3;
	}
	out[0] = (char)(0xF0 | (cp >> 18));
	out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
	out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
	out[3] = (char)(0x80 | (cp & 0x3F));
	return 4;
}

static char *sup_unescape_dup(const char *s, size_t n)
{
	char *out;
	char *w;
	size_t i;

	out = malloc(n + 1);
	if (!out)
		return NULL;
	w = out;
	for (i = 0; i < n; i++) {
		if (s[i] == '&') {
			if (n - i >= 4 && s[i + 1] == '#') {
				size_t j = i + 2;
				int base = 10;
				uint32_t cp = 0;
				int digits = 0;
				int valid = 1;

				if (j < n && (s[j] == 'x' || s[j] == 'X')) {
					base = 16;
					j++;
				}
				while (j < n && s[j] != ';') {
					unsigned char c = (unsigned char)s[j];
					int d;
					if (c >= '0' && c <= '9')
						d = c - '0';
					else if (base == 16 && c >= 'a' && c <= 'f')
						d = c - 'a' + 10;
					else if (base == 16 && c >= 'A' && c <= 'F')
						d = c - 'A' + 10;
					else {
						valid = 0;
						break;
					}
					if (d >= base || cp > (0x10FFFFU - (uint32_t)d) / (uint32_t)base) {
						valid = 0;
						break;
					}
					cp = cp * (uint32_t)base + (uint32_t)d;
					digits++;
					j++;
				}
				if (valid && digits > 0 && j < n && s[j] == ';' &&
					cp > 0 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF)) {
					w += sup_utf8_put(w, cp);
					i = j;
					continue;
				}
			}
			if (n - i >= 4 && !memcmp(s + i, "&lt;", 4)) {
				*w++ = '<';
				i += 3;
				continue;
			}
			if (n - i >= 4 && !memcmp(s + i, "&gt;", 4)) {
				*w++ = '>';
				i += 3;
				continue;
			}
			if (n - i >= 5 && !memcmp(s + i, "&amp;", 5)) {
				*w++ = '&';
				i += 4;
				continue;
			}
			if (n - i >= 6 && !memcmp(s + i, "&quot;", 6)) {
				*w++ = '"';
				i += 5;
				continue;
			}
			if (n - i >= 6 && !memcmp(s + i, "&apos;", 6)) {
				*w++ = '\'';
				i += 5;
				continue;
			}
		}
		*w++ = s[i];
	}
	*w = 0;
	return out;
}

/* Read text up to the matching close tag. String values keep surrounding
 * whitespace; numeric callers trim through strtoll/strtod. */
static int sup_read_text_until_close(const char **pp, const char *end, const char *tag,
	char **out, size_t *out_len)
{
	char close[80];
	size_t n = strlen(tag);
	const char *p = *pp;
	const char *c;

	if (n + 4 > sizeof(close))
		return 0;
	close[0] = '<';
	close[1] = '/';
	memcpy(close + 2, tag, n);
	close[n + 2] = '>';
	close[n + 3] = 0;

	c = sup_strnstr(p, end, close);
	if (!c)
		return 0;
	*out = sup_unescape_dup(p, (size_t)(c - p));
	if (!*out)
		return 0;
	if (out_len)
		*out_len = strlen(*out);
	*pp = c + n + 3;
	return 1;
}

static int sup_value_append(sup_value *v, sup_value *item)
{
	sup_value **ni;

	if (v->items_n == v->items_cap) {
		size_t cap = v->items_cap ? v->items_cap * 2 : 8;
		ni = realloc(v->items, cap * sizeof(*ni));
		if (!ni)
			return 0;
		v->items = ni;
		v->items_cap = cap;
	}
	v->items[v->items_n++] = item;
	return 1;
}

static int sup_struct_add(sup_value *v, char *key, sup_value *val)
{
	char **nk;
	sup_value **nv;

	if (v->members_n == v->members_cap) {
		size_t cap = v->members_cap ? v->members_cap * 2 : 8;
		nk = malloc(cap * sizeof(*nk));
		nv = malloc(cap * sizeof(*nv));
		if (!nk || !nv) {
			free(nk);
			free(nv);
			return 0;
		}
		if (v->members_n) {
			memcpy(nk, v->keys, v->members_n * sizeof(*nk));
			memcpy(nv, v->vals, v->members_n * sizeof(*nv));
		}
		free(v->keys);
		free(v->vals);
		v->keys = nk;
		v->vals = nv;
		v->members_cap = cap;
	}
	v->keys[v->members_n] = key;
	v->vals[v->members_n] = val;
	v->members_n++;
	return 1;
}

static sup_value *sup_parse_value(const char **pp, const char *end, int depth);

static sup_value *sup_parse_value(const char **pp, const char *end, int depth)
{
	sup_value *v;
	int self_close = 0;
	char type[64];
	int type_close = 0;

	if (depth > SUPERVISOR_MAX_DEPTH)
		return NULL;
	if (!sup_open_tag(pp, end, "value", &self_close))
		return NULL;
	v = calloc(1, sizeof(*v));
	if (!v)
		return NULL;
	if (self_close)
		return v;

	sup_skip_ws(pp, end);
	if (sup_peek_close(*pp, end, "value")) {
		if (!sup_close_tag(pp, end, "value")) {
			sup_value_free(v);
			return NULL;
		}
		return v;
	}

	if (!sup_read_tag(pp, end, type, sizeof(type), &type_close, &self_close) || type_close) {
		sup_value_free(v);
		return NULL;
	}

	/* The type tag has already been consumed; container branches parse
	 * their children directly. */
	if (!strcmp(type, "string") || !strcmp(type, "base64") ||
		!strcmp(type, "dateTime.iso8601")) {
		char *s = NULL;
		if (self_close) {
			s = strdup("");
		} else if (!sup_read_text_until_close(pp, end, type, &s, NULL)) {
			sup_value_free(v);
			return NULL;
		}
		if (!s) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_STRING;
		v->str = s;
	} else if (!strcmp(type, "int") || !strcmp(type, "i4") || !strcmp(type, "i8")) {
		char *tmp = NULL;
		if (self_close) {
			tmp = strdup("0");
		} else if (!sup_read_text_until_close(pp, end, type, &tmp, NULL)) {
			sup_value_free(v);
			return NULL;
		}
		if (!tmp) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_INT;
		v->i = strtoll(tmp, NULL, 10);
		free(tmp);
	} else if (!strcmp(type, "double")) {
		char *tmp = NULL;
		if (self_close) {
			tmp = strdup("0");
		} else if (!sup_read_text_until_close(pp, end, type, &tmp, NULL)) {
			sup_value_free(v);
			return NULL;
		}
		if (!tmp) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_DOUBLE;
		v->d = strtod(tmp, NULL);
		free(tmp);
	} else if (!strcmp(type, "boolean")) {
		char *tmp = NULL;
		if (self_close) {
			tmp = strdup("0");
		} else if (!sup_read_text_until_close(pp, end, type, &tmp, NULL)) {
			sup_value_free(v);
			return NULL;
		}
		if (!tmp) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_BOOL;
		v->b = atoi(tmp) != 0;
		free(tmp);
	} else if (!strcmp(type, "nil")) {
		if (!self_close && !sup_close_tag(pp, end, "nil")) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_NONE;
	} else if (!strcmp(type, "array")) {
		/* The <array> tag was consumed by sup_read_tag above. Parse its
		 * <data> child and close tag without calling sup_open_tag again. */
		int data_sc = 0;
		v->type = SUP_VALUE_ARRAY;
		if (self_close) {
			/* empty array */
		} else {
			sup_skip_ws(pp, end);
			if (!sup_open_tag(pp, end, "data", &data_sc)) {
				sup_value_free(v);
				return NULL;
			}
			if (!data_sc) {
				for (;;) {
					sup_value *item;
					sup_skip_ws(pp, end);
					if (sup_peek_close(*pp, end, "data")) {
						if (!sup_close_tag(pp, end, "data")) {
							sup_value_free(v);
							return NULL;
						}
						break;
					}
					item = sup_parse_value(pp, end, depth + 1);
					if (!item || !sup_value_append(v, item)) {
						sup_value_free(item);
						sup_value_free(v);
						return NULL;
					}
				}
			}
			if (!sup_close_tag(pp, end, "array")) {
				sup_value_free(v);
				return NULL;
			}
		}
	} else if (!strcmp(type, "struct")) {
		int sc = 0;
		v->type = SUP_VALUE_STRUCT;
		if (!self_close) {
			for (;;) {
				char *key = NULL;
				sup_value *val = NULL;
				sup_skip_ws(pp, end);
				if (sup_peek_close(*pp, end, "struct")) {
					if (!sup_close_tag(pp, end, "struct")) {
						sup_value_free(v);
						return NULL;
					}
					break;
				}
				if (!sup_open_tag(pp, end, "member", &sc)) {
					sup_value_free(v);
					return NULL;
				}
				if (!sc) {
					sup_skip_ws(pp, end);
					if (!sup_open_tag(pp, end, "name", &sc) ||
						(!sc && !sup_read_text_until_close(pp, end, "name", &key, NULL))) {
						free(key);
						sup_value_free(v);
						return NULL;
					}
					if (!key)
						key = strdup("");
					sup_skip_ws(pp, end);
					val = sup_parse_value(pp, end, depth + 1);
					if (!val || !sup_close_tag(pp, end, "member")) {
						free(key);
						sup_value_free(val);
						sup_value_free(v);
						return NULL;
					}
				}
				if (!key)
					key = strdup("");
				if (!val)
					val = calloc(1, sizeof(*val));
				if (!key || !val || !sup_struct_add(v, key, val)) {
					free(key);
					sup_value_free(val);
					sup_value_free(v);
					return NULL;
				}
			}
		}
	} else {
		/* Unknown scalar type: keep payload as a string if present. */
		char *s = NULL;
		if (!self_close && !sup_read_text_until_close(pp, end, type, &s, NULL)) {
			sup_value_free(v);
			return NULL;
		}
		v->type = SUP_VALUE_STRING;
		v->str = s ? s : strdup("");
	}

	if (!sup_close_tag(pp, end, "value")) {
		sup_value_free(v);
		return NULL;
	}
	return v;
}

static sup_value *sup_parse_method_response(const char *xml, size_t len, int *is_fault)
{
	const char *p = xml;
	const char *end = xml + len;
	sup_value *v = NULL;
	char tag[64];
	int close = 0;
	int sc = 0;

	if (is_fault)
		*is_fault = 0;
	if (!xml || !len)
		return NULL;
	if (!sup_skip_misc(&p, end))
		return NULL;
	if (!sup_open_tag(&p, end, "methodResponse", &sc))
		return NULL;
	sup_skip_ws(&p, end);
	if (sup_starts(p, end, "<fault")) {
		if (is_fault)
			*is_fault = 1;
		/* Keep the parsed fault value so the caller can log faultCode/faultString. */
		if (!sup_read_tag(&p, end, tag, sizeof(tag), &close, &sc) || close || strcmp(tag, "fault"))
			return NULL;
		if (!sc) {
			v = sup_parse_value(&p, end, 0);
			if (!v || !sup_close_tag(&p, end, "fault")) {
				sup_value_free(v);
				return NULL;
			}
		}
		sup_skip_ws(&p, end);
		if (!sup_close_tag(&p, end, "methodResponse")) {
			sup_value_free(v);
			return NULL;
		}
		return v;
	}
	if (!sup_open_tag(&p, end, "params", &sc))
		return NULL;
	if (!sc) {
		if (!sup_open_tag(&p, end, "param", &sc)) {
			sup_close_tag(&p, end, "params");
			return NULL;
		}
		if (!sc) {
			v = sup_parse_value(&p, end, 0);
			if (!v || !sup_close_tag(&p, end, "param")) {
				sup_value_free(v);
				return NULL;
			}
		}
		if (!sup_close_tag(&p, end, "params")) {
			sup_value_free(v);
			return NULL;
		}
	}
	sup_skip_ws(&p, end);
	if (!sup_close_tag(&p, end, "methodResponse")) {
		sup_value_free(v);
		return NULL;
	}
	return v;
}

static sup_value *sup_struct_get(sup_value *v, const char *key)
{
	size_t i;

	if (!v || v->type != SUP_VALUE_STRUCT || !key)
		return NULL;
	for (i = 0; i < v->members_n; i++) {
		if (!strcmp(v->keys[i], key))
			return v->vals[i];
	}
	return NULL;
}

static const char *sup_value_string(sup_value *v)
{
	if (!v)
		return NULL;
	if (v->type == SUP_VALUE_STRING)
		return v->str;
	return NULL;
}

static int sup_value_i64(sup_value *v, int64_t *out)
{
	if (!v)
		return 0;
	if (v->type == SUP_VALUE_INT) {
		*out = v->i;
		return 1;
	}
	if (v->type == SUP_VALUE_BOOL) {
		*out = v->b ? 1 : 0;
		return 1;
	}
	if (v->type == SUP_VALUE_DOUBLE) {
		*out = (int64_t)v->d;
		return 1;
	}
	if (v->type == SUP_VALUE_STRING) {
		char *e = NULL;
		long long n = strtoll(v->str, &e, 10);
		if (e != v->str) {
			*out = (int64_t)n;
			return 1;
		}
	}
	return 0;
}

static const char *sup_member_string(sup_value *v, const char *key)
{
	const char *s = sup_value_string(sup_struct_get(v, key));
	return s ? s : "";
}

static int sup_member_i64(sup_value *v, const char *key, int64_t *out)
{
	return sup_value_i64(sup_struct_get(v, key), out);
}

/* -------------------------------------------------------------------------
 * Metric families and state helpers.
 * ------------------------------------------------------------------------- */

static const char *supervisor_states[] = {
	"STOPPED", "STARTING", "RUNNING", "BACKOFF", "STOPPING",
	"EXITED", "FATAL", "UNKNOWN"
};
#define SUPERVISOR_STATES_N (sizeof(supervisor_states) / sizeof(supervisor_states[0]))

static int supervisor_state_index(int64_t code)
{
	switch (code) {
	case 0: return 0;
	case 10: return 1;
	case 20: return 2;
	case 30: return 3;
	case 40: return 4;
	case 100: return 5;
	case 200: return 6;
	default: return 7;
	}
}

static void supervisor_rpc_families(context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "supervisor_up", METRIC_TYPE_GAUGE,
		"1 if the last supervisor XML-RPC scrape succeeded, 0 otherwise.");
	namespace_metric_family_set(NULL, carg, "supervisor_state_code", METRIC_TYPE_GAUGE,
		"supervisord state code (1=RUNNING, 0=RESTARTING, 2=FATAL, -1=SHUTDOWN).");
	namespace_metric_family_set(NULL, carg, "supervisor_pid", METRIC_TYPE_GAUGE,
		"PID of supervisord.");
	namespace_metric_family_set(NULL, carg, "supervisor_info", METRIC_TYPE_GAUGE,
		"Supervisor version and identification info.");
	namespace_metric_family_set(NULL, carg, "supervisor_processes_total", METRIC_TYPE_GAUGE,
		"Total number of supervisor processes.");
	namespace_metric_family_set(NULL, carg, "supervisor_processes", METRIC_TYPE_GAUGE,
		"Number of supervisor processes in a given state.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_state", METRIC_TYPE_GAUGE,
		"Supervisor process state code.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_running", METRIC_TYPE_GAUGE,
		"1 if the supervisor process is RUNNING, 0 otherwise.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_start_time_seconds", METRIC_TYPE_GAUGE,
		"Unix timestamp when the process was started.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_last_stop_time_seconds", METRIC_TYPE_GAUGE,
		"Unix timestamp when the process last stopped (0 if never stopped).");
	namespace_metric_family_set(NULL, carg, "supervisor_process_uptime_seconds", METRIC_TYPE_GAUGE,
		"Process uptime in seconds when RUNNING, otherwise 0.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_last_stop_age_seconds", METRIC_TYPE_GAUGE,
		"Seconds since the process last stopped (0 if never stopped).");
	namespace_metric_family_set(NULL, carg, "supervisor_process_pid", METRIC_TYPE_GAUGE,
		"PID of the supervisor process, 0 if not running.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_exit_status", METRIC_TYPE_GAUGE,
		"Exit status of the supervisor process.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_spawn_error", METRIC_TYPE_GAUGE,
		"1 if the last spawn attempt had an error, 0 otherwise.");
	namespace_metric_family_set(NULL, carg, "supervisor_group_processes", METRIC_TYPE_GAUGE,
		"Number of supervisor processes in a group and state.");
}

static void supervisor_log_families(context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "supervisor_process_starts_total", METRIC_TYPE_COUNTER,
		"Supervisor process spawn events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_restarts_total", METRIC_TYPE_COUNTER,
		"Supervisor process restart events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_exits_total", METRIC_TYPE_COUNTER,
		"Supervisor process exit events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_unexpected_exits_total", METRIC_TYPE_COUNTER,
		"Supervisor process unexpected exit events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_stops_total", METRIC_TYPE_COUNTER,
		"Supervisor process stop events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_stable_starts_total", METRIC_TYPE_COUNTER,
		"Supervisor process starts that reached RUNNING after startsecs.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_gave_up_total", METRIC_TYPE_COUNTER,
		"Supervisor process FATAL/gave-up events from supervisord.log.");
	namespace_metric_family_set(NULL, carg, "supervisor_process_last_exit_status", METRIC_TYPE_GAUGE,
		"Last exit status observed for a supervisor process in supervisord.log.");
}

static void supervisor_emit_up(context_arg *carg, uint64_t up)
{
	metric_add_auto("supervisor_up", &up, DATATYPE_UINT, carg);
}

/* -------------------------------------------------------------------------
 * RPC scrape parsing.
 * ------------------------------------------------------------------------- */

typedef struct sup_group_count {
	char *group;
	uint64_t counts[SUPERVISOR_STATES_N];
} sup_group_count;

static sup_group_count *supervisor_group_get(sup_group_count **groups, size_t *n, size_t *cap, const char *group)
{
	size_t i;
	sup_group_count *ng;

	for (i = 0; i < *n; i++) {
		if (!strcmp((*groups)[i].group, group))
			return &(*groups)[i];
	}
	if (*n == *cap) {
		size_t ncap = *cap ? *cap * 2 : 8;
		ng = realloc(*groups, ncap * sizeof(*ng));
		if (!ng)
			return NULL;
		*groups = ng;
		*cap = ncap;
	}
	(*groups)[*n].group = strdup(group);
	if (!(*groups)[*n].group)
		return NULL;
	memset((*groups)[*n].counts, 0, sizeof((*groups)[*n].counts));
	return &(*groups)[(*n)++];
}

static void supervisor_emit_process_list(context_arg *carg, sup_value *processes)
{
	sup_group_count *groups = NULL;
	size_t groups_n = 0;
	size_t groups_cap = 0;
	uint64_t state_counts[SUPERVISOR_STATES_N] = {0};
	uint64_t total = 0;
	size_t i;
	int64_t now_fallback = 0;

	if (!processes || processes->type != SUP_VALUE_ARRAY) {
		uint64_t zero = 0;
		metric_add_auto("supervisor_processes_total", &zero, DATATYPE_UINT, carg);
		for (i = 0; i < SUPERVISOR_STATES_N; i++) {
			uint64_t z = 0;
			metric_add_labels("supervisor_processes", &z, DATATYPE_UINT, carg,
				"state", (char *)supervisor_states[i]);
		}
		return;
	}

	/* Use the first process timestamp 'now' if available; each process carries
	 * the same server-side timestamp, which avoids local clock skew. */
	if (processes->items_n > 0) {
		sup_value *first = processes->items[0];
		if (first && first->type == SUP_VALUE_STRUCT) {
			int64_t n = 0;
			if (sup_member_i64(first, "now", &n))
				now_fallback = n;
		}
	}

	for (i = 0; i < processes->items_n; i++) {
		sup_value *proc = processes->items[i];
		const char *name;
		const char *group;
		const char *spawnerr;
		int64_t state = 0;
		int64_t start = 0;
		int64_t stop = 0;
		int64_t now = now_fallback;
		int64_t pid = 0;
		int64_t exitstatus = 0;
		int state_idx;
		int64_t uptime = 0;
		int64_t stop_age = 0;
		int64_t running = 0;
		int64_t spawn_error = 0;
		sup_group_count *gc;

		if (!proc || proc->type != SUP_VALUE_STRUCT)
			continue;

		name = sup_member_string(proc, "name");
		group = sup_member_string(proc, "group");
		spawnerr = sup_member_string(proc, "spawnerr");
		sup_member_i64(proc, "state", &state);
		sup_member_i64(proc, "start", &start);
		sup_member_i64(proc, "stop", &stop);
		sup_member_i64(proc, "now", &now);
		sup_member_i64(proc, "pid", &pid);
		sup_member_i64(proc, "exitstatus", &exitstatus);

		state_idx = supervisor_state_index(state);
		if (state == 20)
			running = 1;
		if (spawnerr && spawnerr[0])
			spawn_error = 1;

		if (state == 20 && start > 0 && now >= start)
			uptime = now - start;
		if (stop > 0 && now >= stop)
			stop_age = now - stop;

		total++;
		state_counts[state_idx]++;
		gc = supervisor_group_get(&groups, &groups_n, &groups_cap, group);
		if (gc)
			gc->counts[state_idx]++;

		metric_add_labels2("supervisor_process_state", &state, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_running", &running, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_start_time_seconds", &start, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_last_stop_time_seconds", &stop, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_uptime_seconds", &uptime, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_last_stop_age_seconds", &stop_age, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_pid", &pid, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_exit_status", &exitstatus, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
		metric_add_labels2("supervisor_process_spawn_error", &spawn_error, DATATYPE_INT, carg,
			"group", (char *)group, "process", (char *)name);
	}

	metric_add_auto("supervisor_processes_total", &total, DATATYPE_UINT, carg);
	for (i = 0; i < SUPERVISOR_STATES_N; i++) {
		metric_add_labels("supervisor_processes", &state_counts[i], DATATYPE_UINT, carg,
			"state", (char *)supervisor_states[i]);
	}
	for (i = 0; i < groups_n; i++) {
		size_t j;
		for (j = 0; j < SUPERVISOR_STATES_N; j++) {
			uint64_t cnt = groups[i].counts[j];
			metric_add_labels2("supervisor_group_processes", &cnt, DATATYPE_UINT, carg,
				"group", groups[i].group, "state", (char *)supervisor_states[j]);
		}
		free(groups[i].group);
	}
	free(groups);
}

/* Extract one system.multicall result.
 *
 * Real supervisord (4.x) returns the raw result for each call, e.g.
 * [ [proc, ...], {statecode: ...}, 4242, "3.0", ... ]. Older documentation and
 * some proxies describe each successful result as a single-item array
 * [ [proc, ...], [{statecode: ...}], [4242], ... ]; tolerate both forms.
 * A fault is a top-level struct with faultCode.
 */
static sup_value *supervisor_multicall_result(sup_value *item, size_t index)
{
	if (!item)
		return NULL;
	if (item->type == SUP_VALUE_STRUCT && sup_struct_get(item, "faultCode"))
		return NULL;
	if (item->type == SUP_VALUE_ARRAY) {
		if (index == 0) {
			/* Process list: raw is an array of structs, wrapped is [[...]]. */
			if (item->items_n == 1 && item->items[0] && item->items[0]->type == SUP_VALUE_ARRAY)
				item = item->items[0];
		} else if (item->items_n == 1 && item->items[0]) {
			item = item->items[0];
		}
		if (item->type == SUP_VALUE_STRUCT && sup_struct_get(item, "faultCode"))
			return NULL;
	}
	return item;
}

/* Parse a system.multicall response:
 *   0 getAllProcessInfo, 1 getState, 2 getPID,
 *   3 getAPIVersion, 4 getSupervisorVersion, 5 getIdentification
 */
static void supervisor_rpc_parse(char *metrics, size_t size, context_arg *carg)
{
	sup_value *root = NULL;
	sup_value *res[6] = {0};
	sup_value *processes = NULL;
	int is_fault = 0;
	int multicast = 0;
	size_t i;
	int64_t state_code = 0;
	int have_state = 0;
	int64_t supervisor_pid = 0;
	int have_pid = 0;
	const char *api_version = "";
	const char *version = "";
	const char *identifier = "";
	int have_info = 0;
	uint64_t up = 0;

	supervisor_rpc_families(carg);

	if (!metrics || !size) {
		supervisor_emit_up(carg, 0);
		carg->parser_status = 0;
		return;
	}

	root = sup_parse_method_response(metrics, size, &is_fault);
	if (is_fault) {
		if (root) {
			int64_t fcode = 0;
			int have_fcode = sup_member_i64(root, "faultCode", &fcode);
			const char *fstr = sup_member_string(root, "faultString");
			carglog(carg, L_ERROR, "supervisor: XML-RPC fault code=%lld message='%s'\n",
				have_fcode ? (long long)fcode : -1LL, fstr);
		} else {
			carglog(carg, L_ERROR, "supervisor: malformed XML-RPC fault response\n");
		}
		sup_value_free(root);
		supervisor_emit_up(carg, 0);
		carg->parser_status = 0;
		return;
	}
	if (!root) {
		carglog(carg, L_ERROR, "supervisor: invalid XML-RPC response\n");
		supervisor_emit_up(carg, 0);
		carg->parser_status = 0;
		return;
	}

	if (root->type == SUP_VALUE_ARRAY) {
		for (i = 0; i < root->items_n; i++) {
			sup_value *item = root->items[i];
			if (!item)
				continue;
			if (item->type == SUP_VALUE_ARRAY ||
				(item->type == SUP_VALUE_STRUCT && sup_struct_get(item, "faultCode"))) {
				multicast = 1;
				break;
			}
		}
	}

	if (multicast) {
		size_t n = root->items_n;
		if (n > 6)
			n = 6;
		for (i = 0; i < n; i++)
			res[i] = supervisor_multicall_result(root->items[i], i);
		processes = res[0];
		if (res[1] && res[1]->type == SUP_VALUE_STRUCT) {
			have_state = sup_value_i64(sup_struct_get(res[1], "statecode"), &state_code);
		}
		have_pid = sup_value_i64(res[2], &supervisor_pid);
		api_version = sup_value_string(res[3]);
		version = sup_value_string(res[4]);
		identifier = sup_value_string(res[5]);
		if (api_version || version || identifier)
			have_info = 1;
		if (!api_version)
			api_version = "";
		if (!version)
			version = "";
		if (!identifier)
			identifier = "";
	} else if (root->type == SUP_VALUE_ARRAY) {
		/* Direct getAllProcessInfo response (useful for file fixtures/tests). */
		processes = root;
	}

	if (processes && processes->type == SUP_VALUE_ARRAY)
		up = 1;

	supervisor_emit_up(carg, up);
	if (have_state) {
		int64_t sc = state_code;
		metric_add_auto("supervisor_state_code", &sc, DATATYPE_INT, carg);
	}
	if (have_pid) {
		int64_t p = supervisor_pid;
		metric_add_auto("supervisor_pid", &p, DATATYPE_INT, carg);
	}
	if (have_info) {
		uint64_t one = 1;
		metric_add_labels3("supervisor_info", &one, DATATYPE_UINT, carg,
			"version", (char *)version,
			"api_version", (char *)api_version,
			"identifier", (char *)identifier);
	}
	if (processes && processes->type == SUP_VALUE_ARRAY)
		supervisor_emit_process_list(carg, processes);
	else {
		uint64_t zero = 0;
		metric_add_auto("supervisor_processes_total", &zero, DATATYPE_UINT, carg);
		for (i = 0; i < SUPERVISOR_STATES_N; i++) {
			uint64_t z = 0;
			metric_add_labels("supervisor_processes", &z, DATATYPE_UINT, carg,
				"state", (char *)supervisor_states[i]);
		}
	}

	carg->parser_status = up ? 1 : 0;
	sup_value_free(root);
}

/* -------------------------------------------------------------------------
 * supervisord.log event counters.
 * ------------------------------------------------------------------------- */

typedef struct sup_log_proc {
	char *name;
	uint64_t starts;
	uint64_t restarts;
	uint64_t exits;
	uint64_t unexpected_exits;
	uint64_t stops;
	uint64_t stable_starts;
	uint64_t gave_up;
	int64_t exit_status;
	int have_exit_status;
} sup_log_proc;

typedef struct sup_log_state {
	char *line;
	size_t line_len;
	size_t line_cap;
	sup_log_proc *procs;
	size_t procs_n;
	size_t procs_cap;
} sup_log_state;

static void supervisor_log_state_free(sup_log_state *st)
{
	size_t i;

	if (!st)
		return;
	for (i = 0; i < st->procs_n; i++)
		free(st->procs[i].name);
	free(st->procs);
	free(st->line);
	free(st);
}

void supervisor_carg_cleanup(context_arg *carg)
{
	if (!carg)
		return;
	supervisor_log_state_free(carg->supervisor_log_state);
	carg->supervisor_log_state = NULL;
}

static sup_log_proc *supervisor_log_proc_get(sup_log_state *st, const char *name)
{
	size_t i;
	sup_log_proc *np;

	for (i = 0; i < st->procs_n; i++) {
		if (!strcmp(st->procs[i].name, name))
			return &st->procs[i];
	}
	if (st->procs_n == st->procs_cap) {
		size_t ncap = st->procs_cap ? st->procs_cap * 2 : 16;
		np = realloc(st->procs, ncap * sizeof(*np));
		if (!np)
			return NULL;
		st->procs = np;
		st->procs_cap = ncap;
	}
	memset(&st->procs[st->procs_n], 0, sizeof(st->procs[st->procs_n]));
	st->procs[st->procs_n].name = strdup(name);
	if (!st->procs[st->procs_n].name)
		return NULL;
	return &st->procs[st->procs_n++];
}

static void supervisor_log_emit_proc(context_arg *carg, sup_log_proc *p)
{
	if (!carg || !p || !p->name)
		return;
	metric_add_labels("supervisor_process_starts_total", &p->starts, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_restarts_total", &p->restarts, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_exits_total", &p->exits, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_unexpected_exits_total", &p->unexpected_exits, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_stops_total", &p->stops, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_stable_starts_total", &p->stable_starts, DATATYPE_UINT, carg, "process", p->name);
	metric_add_labels("supervisor_process_gave_up_total", &p->gave_up, DATATYPE_UINT, carg, "process", p->name);
	if (p->have_exit_status)
		metric_add_labels("supervisor_process_last_exit_status", &p->exit_status, DATATYPE_INT, carg, "process", p->name);
}

/* Locate the message part after the fixed supervisor log prefix
 * "YYYY-MM-DD HH:MM:SS,mmm LEVEL ". Without a recognized prefix, match only
 * at the start of the line so words in process names/messages cannot trigger
 * unrelated event counters. */
static const char *supervisor_log_message_start(const char *line)
{
	static const char *const levels[] = {
		" BLAT ", " TRAC ", " DEBG ", " INFO ", " WARN ", " ERRO ", " CRIT "
	};
	const char *best = NULL;
	size_t i;

	if (!line)
		return NULL;
	for (i = 0; i < sizeof(levels) / sizeof(levels[0]); i++) {
		const char *p = strstr(line, levels[i]);
		if (p && (!best || p < best))
			best = p + strlen(levels[i]);
	}
	if (best) {
		while (*best == ' ' || *best == '\t')
			best++;
		return best;
	}
	while (*line == ' ' || *line == '\t')
		line++;
	return line;
}

/* Extract a process name from the common supervisor log messages. */
static int supervisor_log_name_after(const char *p, char *out, size_t outsz)
{
	const char *s;
	size_t n = 0;

	if (!p || !out || !outsz)
		return 0;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '\'')
		p++;
	s = p;
	while (*p && *p != ' ' && *p != '\t' && *p != '\'' && *p != '(' && *p != '\n' && *p != '\r')
		p++;
	n = (size_t)(p - s);
	if (!n || n >= outsz)
		return 0;
	memcpy(out, s, n);
	out[n] = 0;
	return 1;
}

static int supervisor_parse_exit_status(const char *p, int64_t *status)
{
	const char *e;

	if (!p || !status)
		return 0;
	e = strstr(p, "exit status ");
	if (!e)
		return 0;
	e += strlen("exit status ");
	if (!isdigit((unsigned char)*e))
		return 0;
	*status = strtoll(e, NULL, 10);
	return 1;
}

static void supervisor_log_line(context_arg *carg, sup_log_state *st, char *line)
{
	char name[256];
	const char *msg;
	const char *p;
	sup_log_proc *proc = NULL;

	if (!line || !line[0])
		return;
	msg = supervisor_log_message_start(line);
	if (!msg || !msg[0])
		return;

	if (!strncmp(msg, "spawned: '", 10)) {
		p = msg + 10;
		if (!supervisor_log_name_after(p, name, sizeof(name)))
			return;
		proc = supervisor_log_proc_get(st, name);
		if (!proc)
			return;
		if (proc->starts > 0)
			proc->restarts++;
		proc->starts++;
		return;
	}
	if (!strncmp(msg, "exited: ", 8)) {
		p = msg + 8;
		if (!supervisor_log_name_after(p, name, sizeof(name)))
			return;
		proc = supervisor_log_proc_get(st, name);
		if (!proc)
			return;
		proc->exits++;
		if (strstr(p, "not expected"))
			proc->unexpected_exits++;
		{
			int64_t status = 0;
			if (supervisor_parse_exit_status(p, &status)) {
				proc->exit_status = status;
				proc->have_exit_status = 1;
			}
		}
		return;
	}
	if (!strncmp(msg, "stopped: ", 9)) {
		p = msg + 9;
		if (!supervisor_log_name_after(p, name, sizeof(name)))
			return;
		proc = supervisor_log_proc_get(st, name);
		if (!proc)
			return;
		proc->stops++;
		{
			int64_t status = 0;
			if (supervisor_parse_exit_status(p, &status)) {
				proc->exit_status = status;
				proc->have_exit_status = 1;
			}
		}
		return;
	}
	if (!strncmp(msg, "success: ", 9)) {
		p = msg + 9;
		if (!supervisor_log_name_after(p, name, sizeof(name)))
			return;
		proc = supervisor_log_proc_get(st, name);
		if (!proc)
			return;
		proc->stable_starts++;
		return;
	}
	if (!strncmp(msg, "gave up: ", 9)) {
		p = msg + 9;
		if (!supervisor_log_name_after(p, name, sizeof(name)))
			return;
		proc = supervisor_log_proc_get(st, name);
		if (!proc)
			return;
		proc->gave_up++;
		return;
	}
}

static sup_log_state *supervisor_log_state_get(context_arg *carg)
{
	sup_log_state *st;

	if (!carg)
		return NULL;
	if (carg->supervisor_log_state)
		return carg->supervisor_log_state;
	st = calloc(1, sizeof(*st));
	if (!st)
		return NULL;
	carg->supervisor_log_state = st;
	return st;
}

static int supervisor_log_append(sup_log_state *st, const char *data, size_t len)
{
	char *np;
	size_t need = st->line_len + len + 1;

	if (need > st->line_cap) {
		size_t cap = st->line_cap ? st->line_cap : 4096;
		while (cap < need)
			cap *= 2;
		np = realloc(st->line, cap);
		if (!np)
			return 0;
		st->line = np;
		st->line_cap = cap;
	}
	memcpy(st->line + st->line_len, data, len);
	st->line_len += len;
	st->line[st->line_len] = 0;
	return 1;
}

static void supervisor_log_parse(char *metrics, size_t size, context_arg *carg)
{
	sup_log_state *st;
	size_t i;
	size_t start = 0;

	supervisor_log_families(carg);
	if (!metrics || !size) {
		carg->parser_status = 1;
		return;
	}
	st = supervisor_log_state_get(carg);
	if (!st) {
		carg->parser_status = 0;
		return;
	}

	for (i = 0; i < size; i++) {
		if (metrics[i] == '\n') {
			size_t len = i - start;
			if (len && metrics[start + len - 1] == '\r')
				len--;
			if (len && !supervisor_log_append(st, metrics + start, len)) {
				carg->parser_status = 0;
				return;
			}
			/* Trim a trailing CR if it was part of the previous chunk. */
			if (st->line_len && st->line[st->line_len - 1] == '\r')
				st->line[--st->line_len] = 0;
			if (st->line_len)
				supervisor_log_line(carg, st, st->line);
			st->line_len = 0;
			if (st->line)
				st->line[0] = 0;
			start = i + 1;
		}
	}
	if (start < size) {
		size_t len = size - start;
		if (!supervisor_log_append(st, metrics + start, len)) {
			carg->parser_status = 0;
			return;
		}
	}
	/* Cap an unterminated line to avoid unbounded memory from a corrupt file. */
	if (st->line_len > 65536) {
		st->line_len = 0;
		if (st->line)
			st->line[0] = 0;
	}
	for (i = 0; i < st->procs_n; i++)
		supervisor_log_emit_proc(carg, &st->procs[i]);
	carg->parser_status = 1;
}

/* -------------------------------------------------------------------------
 * Request generation and parser registration.
 * ------------------------------------------------------------------------- */

static void supervisor_xml_escape_cat(string *s, const char *in)
{
	for (; in && *in; in++) {
		switch (*in) {
		case '&':
			string_cat(s, "&amp;", 5);
			break;
		case '<':
			string_cat(s, "&lt;", 4);
			break;
		case '>':
			string_cat(s, "&gt;", 4);
			break;
		case '"':
			string_cat(s, "&quot;", 6);
			break;
		default:
			string_cat(s, (char *)in, 1);
			break;
		}
	}
}

static void supervisor_multicall_entry(string *s, const char *method)
{
	const char *open = "<value><struct><member><name>methodName</name><value><string>";
	const char *close = "</string></value></member><member><name>params</name>"
		"<value><array><data></data></array></value></member></struct></value>";

	string_cat(s, (char *)open, strlen(open));
	supervisor_xml_escape_cat(s, method);
	string_cat(s, (char *)close, strlen(close));
}

static string *supervisor_rpc_body(void)
{
	const char *open = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		"<methodCall><methodName>system.multicall</methodName>"
		"<params><param><value><array><data>";
	const char *close = "</data></array></value></param></params></methodCall>";
	string *s = string_init(SUPERVISOR_HTTP_BODY_SIZE);

	string_cat(s, (char *)open, strlen(open));
	supervisor_multicall_entry(s, "supervisor.getAllProcessInfo");
	supervisor_multicall_entry(s, "supervisor.getState");
	supervisor_multicall_entry(s, "supervisor.getPID");
	supervisor_multicall_entry(s, "supervisor.getAPIVersion");
	supervisor_multicall_entry(s, "supervisor.getSupervisorVersion");
	supervisor_multicall_entry(s, "supervisor.getIdentification");
	string_cat(s, (char *)close, strlen(close));
	return s;
}

static void supervisor_env_overwrite(alligator_ht *hash, const char *key, const char *val)
{
	uint32_t kh;
	env_struct *old;

	if (!hash || !key || !val)
		return;
	kh = tommy_strhash_u32(0, (char *)key);
	old = alligator_ht_search(hash, env_struct_compare, (char *)key, kh);
	if (old) {
		alligator_ht_remove_existing(hash, &(old->node));
		free(old->k);
		free(old->v);
		free(old);
	}
	env_struct_push_alloc(hash, (char *)key, (char *)val);
}

string *supervisor_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	string *body;
	string *req;
	alligator_ht *hdrs;
	char cl[32];
	const char *append = "/RPC2";
	char *generated;

	(void)arg;
	if (!hi)
		return NULL;
	if (hi->proto == APROTO_FILE || hi->proto == APROTO_PROCESS)
		return NULL;
	if (hi->query && hi->query[0] && strcmp(hi->query, "/"))
		append = NULL;

	body = supervisor_rpc_body();
	hdrs = env_struct_duplicate(env);
	if (!hdrs)
		hdrs = alligator_ht_init(NULL);
	supervisor_env_overwrite(hdrs, "Content-Type", "text/xml");
	snprintf(cl, sizeof(cl), "%zu", body->l);
	supervisor_env_overwrite(hdrs, "Content-Length", cl);
	generated = gen_http_query(HTTP_POST, hi->query, (char *)append, hi->host, "alligator",
		hi->auth, "1.0", hdrs, proxy_settings, body);
	string_free(body);
	env_free(hdrs);
	if (!generated)
		return NULL;
	req = string_init_add_auto(generated);
	return req;
}

static int supervisor_looks_like_xml(const char *data, size_t size)
{
	size_t i = 0;

	if (!data || !size)
		return 0;
	while (i < size && sup_is_ws((unsigned char)data[i]))
		i++;
	if (i >= size)
		return 0;
	if (size - i >= 5 && !memcmp(data + i, "<?xml", 5))
		return 1;
	if (size - i >= 15 && !memcmp(data + i, "<methodResponse", 15))
		return 1;
	return 0;
}

void supervisor_handler(char *metrics, size_t size, context_arg *carg)
{
	int is_file = 0;

	if (!carg)
		return;
	is_file = (carg->transport == APROTO_FILE || carg->proto == APROTO_FILE);
	if (is_file && !supervisor_looks_like_xml(metrics, size)) {
		supervisor_log_parse(metrics, size, carg);
		return;
	}
	supervisor_rpc_parse(metrics, size, carg);
}

void supervisor_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("supervisor");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler) * actx->handlers);

	actx->handler[0].name = supervisor_handler;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = supervisor_mesg;
	strlcpy(actx->handler[0].key, "supervisor", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
