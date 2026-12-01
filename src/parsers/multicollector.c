#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "main.h"
#include "parsers/pushgateway.h"
#include "parsers/pushgateway_proto.h"
#include "mapping/mapping.h"
#include "parsers/http_proto.h"
#include "events/context_arg.h"
#include "mapping/type.h"
#include "common/http.h"
#include "common/aggregator.h"
#include "common/validator.h"
#include "common/numeric.h"
#include "cluster/pass.h"
#include "metric/metric_types.h"
#include "common/logs.h"
#include "main.h"
#define METRIC_NAME_SIZE 255
#define MAX_LABEL_COUNT 10
#define MC_LINE_SNIPPET_MAX 120
/* Explicit upper bound for a single exposition line. Longer lines are
   reported as ingestion errors instead of being silently split/truncated. */
#define MC_MAX_LINE_LENGTH (1024 * 1024)

static void multicollector_warn_reject(context_arg *carg, const char *reason, const char *str)
{
	size_t len;

	if (!str)
		str = "";
	len = strlen(str);
	if (len > MC_LINE_SNIPPET_MAX)
		carg_or_glog(carg, L_WARN, "multicollector rejected line (%s): %.*s...\n",
		    reason, MC_LINE_SNIPPET_MAX, str);
	else
		carg_or_glog(carg, L_WARN, "multicollector rejected line (%s): %s\n", reason, str);
}

static uint8_t multicollector_is_http_header_line(const char *line)
{
	if (!line)
		return 0;

	const char *p = line + strspn(line, " \t");
	size_t key_len = strcspn(p, ":");
	if (!key_len || p[key_len] != ':')
		return 0;

	/* Header keys are token-like (letters/digits/dash). */
	for (size_t i = 0; i < key_len; ++i)
	{
		char c = p[i];
		if (!((c >= 'a' && c <= 'z') ||
		      (c >= 'A' && c <= 'Z') ||
		      (c >= '0' && c <= '9') ||
		       c == '-'))
			return 0;
	}

	const char *value = p + key_len + 1;
	value += strspn(value, " \t");
	if (!*value)
		return 1;

	/* StatsD-style lines usually contain type delimiter ("|"). */
	if (strchr(value, '|'))
		return 0;

	/* Prom/StatsD values are numeric at this position. */
	if ((*value >= '0' && *value <= '9') || *value == '+' || *value == '-' || *value == '.')
		return 0;

	return 1;
}

void metric_datatype_foreach(void *arg)
{
	metric_datatypes *dt = arg;
	free(dt->key);
	free(dt);
}

int metric_datatypes_compare(const void* arg, const void* obj)
{
	char* s1 = (char*)arg;
	char* s2 = ((metric_datatypes*)obj)->key;
	return strcmp(s1, s2);
}

/* Whole keyword only: avoids "histogram_foo" matching histogram and registering _bucket/_sum/_count. */
static int multicollector_type_keyword(const char *s, const char *kw, size_t n)
{
	if (strncmp(s, kw, n))
		return 0;
	char c = s[n];
	return c == 0 || c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#';
}

static uint8_t metric_type_from_string(const char *type)
{
	if (!type || !type[0])
		return METRIC_TYPE_UNTYPED;

	if (multicollector_type_keyword(type, "counter", 7))
		return METRIC_TYPE_COUNTER;
	if (multicollector_type_keyword(type, "histogram", 9))
		return METRIC_TYPE_HISTOGRAM;
	if (multicollector_type_keyword(type, "gauge", 5))
		return METRIC_TYPE_GAUGE;
	if (multicollector_type_keyword(type, "summary", 7))
		return METRIC_TYPE_SUMMARY;
	if (multicollector_type_keyword(type, "unknown", 7))
		return METRIC_TYPE_UNTYPED;
	if (multicollector_type_keyword(type, "untyped", 7))
		return METRIC_TYPE_UNTYPED;

	return METRIC_TYPE_UNTYPED;
}

static void register_histogram_aggregation_series(alligator_ht *counter_names, const char *series_name)
{
	uint32_t key_hash = tommy_strhash_u32(0, series_name);
	metric_datatypes *dt = alligator_ht_search(counter_names, metric_datatypes_compare, series_name, key_hash);
	if (!dt)
	{
		dt = calloc(1, sizeof(*dt));
		dt->key = strdup(series_name);
		dt->type = METRIC_TYPE_HISTOGRAM;
		alligator_ht_insert(counter_names, &(dt->node), dt, tommy_strhash_u32(0, dt->key));
	}
}


// metric name is a label value
int multicollector_get_metric_name(uint64_t *cur, const char *str, const size_t size, char *s2, int prom)
{
	if (!str || !s2 || *cur >= size) {
		if (s2)
			*s2 = 0;
		return 0;
	}
	uint64_t syms = 0;
	if (prom)
	{
		/* Prometheus names may contain ':'. Stop only at syntax delimiters. */
		syms = strcspn(str+*cur, "\t\r={} ");
	}
	else
	{
		char *ptr_to_start = strstr(str+*cur, "{");
		if (ptr_to_start)
			syms = strcspn(str+*cur, "\t\r={},# ");
		else
			syms = strcspn(str+*cur, "\t\r=:{},# ");
	}

	size_t copy_size = syms < (METRIC_NAME_SIZE - 1) ? syms : (METRIC_NAME_SIZE - 1);
	strlcpy(s2, str+*cur, copy_size + 1);
	*cur = *cur + syms;

	return syms;
}

// label name
uint64_t multicollector_get_name(uint64_t *cur, const char *str, const size_t size, char *s2)
{
	if (!str || !s2 || *cur >= size) {
		if (s2)
			*s2 = 0;
		return 0;
	}
	uint64_t syms = strcspn(str+*cur, "\t\r:={},# ");
	size_t copy_size = syms < (METRIC_NAME_SIZE - 1) ? syms : (METRIC_NAME_SIZE - 1);
	strlcpy(s2, str+*cur, copy_size + 1);
	*cur = *cur + syms;

	return syms;
}

// label value
int multicollector_get_value(uint64_t *cur, const char *str, const size_t size, char *s2)
{
	if (!str || !s2 || *cur >= size) {
		if (s2)
			*s2 = 0;
		return 0;
	}
	uint64_t syms = strcspn(str+*cur, "\t\r{},# ");
	size_t copy_size = syms < (METRIC_NAME_SIZE - 1) ? syms : (METRIC_NAME_SIZE - 1);
	strlcpy(s2, str+*cur, copy_size + 1);
	*cur = *cur + syms;

	return syms;
}

int multicollector_get_quotes(uint64_t *cur, const char *str, const size_t size, char *s2)
{
	if (s2)
		*s2 = 0;
	if (!str || !s2 || *cur >= size)
		return 0;
	if (str[*cur] != '"')
		return 0;

	++*cur;
	size_t copy = 0;
	int closed = 0;
	while (*cur < size && str[*cur] != 0)
	{
		char c = str[*cur];
		if (c == '"')
		{
			++*cur;
			closed = 1;
			break;
		}
		if (c == '\\' && (*cur + 1) < size)
		{
			char next = str[*cur + 1];
			if (next == 'n' || next == '\\' || next == '"')
			{
				if (copy < (METRIC_NAME_SIZE - 1))
					s2[copy++] = next == 'n' ? '\n' : next;
				*cur += 2;
				continue;
			}
		}
		if (copy < (METRIC_NAME_SIZE - 1))
			s2[copy++] = c;
		++*cur;
	}
	s2[copy] = 0;
	return closed ? 1 : 0;
}

int multicollector_skip_spaces(uint64_t *cur, const char *str, const size_t size)
{

	uint64_t syms = strspn(str+*cur, "\t\r ");
	*cur = *cur + syms;

	return syms;
}

/* Reject timestamps implausibly far in the future: one bad sample must not be
   able to freeze a series forever by making every later sample "older". */
#define MC_MAX_FUTURE_SKEW_MS (24LL * 3600LL * 1000LL)

/* Parse "<value>[ <timestamp>]" starting at *cur. The whole remainder of the
   line must be consumed (apart from trailing whitespace, comments and
   OpenMetrics exemplars). */
static int multicollector_parse_value_ts(const char *str, size_t size, uint64_t *cur, int allow_ts,
    metric_number *out, int64_t *ts_ms, uint8_t *ts_set)
{
	size_t i = (size_t)*cur;
	size_t len = strcspn(str + i, " \t\r\n");
	metric_number parsed;

	if (!len || !metric_number_parse(str + i, len, &parsed))
	{
		*cur = i + len;
		return 0;
	}
	i += len;
	*out = parsed;

	i += strspn(str + i, " \t\r");
	if (allow_ts && i < size && str[i] && str[i] != '\n' && str[i] != '#')
	{
		size_t tlen = strcspn(str + i, " \t\r\n");
		metric_number t;
		if (!metric_number_parse(str + i, tlen, &t) ||
		    (t.kind != METRIC_NUMBER_INT && t.kind != METRIC_NUMBER_UINT))
		{
			*cur = i + tlen;
			return 0;
		}
		if (t.kind == METRIC_NUMBER_UINT && t.u > (uint64_t)INT64_MAX)
		{
			*cur = i + tlen;
			return 0;
		}
		int64_t ts = t.kind == METRIC_NUMBER_INT ? t.i : (int64_t)t.u;
		r_time now = setrtime();
		int64_t now_ms = (int64_t)now.sec * 1000 + now.nsec / 1000000;
		if (ts > now_ms + MC_MAX_FUTURE_SKEW_MS)
		{
			*cur = i + tlen;
			return 0;
		}
		if (ts_ms)
			*ts_ms = ts;
		if (ts_set)
			*ts_set = 1;
		i += tlen;
		i += strspn(str + i, " \t\r");
	}
	/* Comments and OpenMetrics exemplars start with '#': ignore the tail. */
	if (i < size && str[i] == '#')
	{
		*cur = i;
		return 1;
	}
	if (i < size && str[i] && str[i] != '\n')
	{
		*cur = i;
		return 0;
	}
	*cur = i;
	return 1;
}

/* Read one bounded line, growing *buf when needed. Returns:
   0 = end of input, -1 = line exceeds max_line (consumed), 1 = line read. */
static int multicollector_read_line(const char *str, size_t len, int64_t *cnt,
    char **buf, size_t *cap, size_t max_line, size_t *out_len)
{
	int64_t pos;
	size_t line_len;
	size_t need;

	if (!str || !buf || !cap || !cnt || *cnt < 0 || *cnt >= (int64_t)len)
		return 0;

	pos = *cnt;
	line_len = 0;
	while (pos + (int64_t)line_len < (int64_t)len && str[pos + line_len] != '\n')
		line_len++;

	*cnt = pos + (int64_t)line_len + (pos + (int64_t)line_len < (int64_t)len ? 1 : 0);

	if (line_len > max_line)
		return -1;

	need = line_len + 1;
	if (need > *cap)
	{
		size_t newcap = *cap ? *cap : 4096;
		char *nb;
		while (newcap < need)
			newcap *= 2;
		nb = realloc(*buf, newcap);
		if (!nb)
			return -1;
		*buf = nb;
		*cap = newcap;
	}
	memcpy(*buf, str + pos, line_len);
	(*buf)[line_len] = 0;
	if (out_len)
		*out_len = line_len;
	return 1;
}

extern uint64_t fgets_counter;

int char_fgets(char *str, char *buf, size_t bufsize, int64_t *cnt, size_t len, context_arg *carg)
{
	if (!buf || bufsize == 0)
		return 0;
	if (*cnt < 0 || *cnt >= (int64_t)len)
	{
		buf[0] = '\0';
		return 0;
	}

	/* Bounded scan: str is not necessarily NUL-terminated within len. */
	int64_t line = 0;
	while (*cnt + line < (int64_t)len && str[*cnt + line] != '\n')
		line++;

	size_t copy = (size_t)line;
	if (copy >= bufsize)
		copy = bufsize - 1;

	r_time start_split_data = setrtime();

	memcpy(buf, str + *cnt, copy);
	buf[copy] = '\0';

	if (carg)
	{
		r_time end_split_data = setrtime();
		carg->push_split_data += getrtime_ns(start_split_data, end_split_data);
	}

	int has_nl = (*cnt + line < (int64_t)len && str[*cnt + line] == '\n');
	int64_t adv = line + (has_nl ? 1 : 0);
	*cnt += adv;
	return adv > 0 ? (int)adv : 0;
}

int8_t aglob(char *cmp1, char *cmp2)
{
	if (*cmp2 == '*')
		return 2;
	else if (!strcmp(cmp1, cmp2))
		return 1;
	else
		return 0;
}

uint8_t parse_statsd_labels(char *str, uint64_t *i, size_t size, alligator_ht **lbl, context_arg *carg)
{
	if (!str || !i || *i >= size)
		return 0;
	if ((str[*i] == '#') || (str[*i] == ','))
		++*i;

	char label_name[METRIC_NAME_SIZE];
	char label_key[METRIC_NAME_SIZE];

	int n=MAX_LABEL_COUNT;
	while (*i < size && (str[*i] != ':') && (str[*i] != '\0') && n--)
	{
		//printf("str[*i] != '%c'\n", str[*i]);
		if (*i < size && ((str[*i] == '#') || (str[*i] == ',')))
			++*i;

		//printf("1str+i '%s'\n", str+*i);
		uint64_t label_name_size = multicollector_get_name(i, str, size, label_name);
		//printf("2str+i '%s'\n", str+*i);
		multicollector_skip_spaces(i, str, size);
		if (*i >= size)
			break;

		++*i;

		//printf("3str+i '%s'\n", str+*i);
		multicollector_get_value(i, str, size, label_key);
		//printf("4str+i '%s'\n", str+*i);
		multicollector_skip_spaces(i, str, size);
		//printf("5str+i '%s'\n", str+*i);

		carglog(carg, L_TRACE, "label name: %s\n", label_name);
		carglog(carg, L_TRACE, "label key: %s\n", label_key);

		if (!*lbl)
		{
			*lbl = alligator_ht_init(NULL);
		}

		metric_label_value_validator_normalizer(label_key, strlen(label_key));

		if (metric_name_validator_promstatsd(label_name, label_name_size))
		{
			metric_name_normalizer(label_name, label_name_size);
			labels_hash_insert_nocache(*lbl, label_name, label_key);
		}
	}

	return 1;
}

uint8_t multicollector_field_get(char *str, size_t size, alligator_ht *lbl, context_arg *carg, alligator_ht *counter_names)
{
	carg_or_glog(carg, L_TRACE, "multicollector: parse metric string '%s'\n", str);
	r_time start_parsing = setrtime();
	metric_number value;
	value.kind = METRIC_NUMBER_INVALID;
	uint64_t i = 0;
	int is_prom = 0;
	int rc;
	int8_t increment = 0;
	int64_t sample_ts_ms = 0;
	uint8_t sample_ts_set = 0;
	char template_name[METRIC_NAME_SIZE];
	char metric_name[METRIC_NAME_SIZE];
	multicollector_skip_spaces(&i, str, size);
	/* Classify before scanning the name: StatsD tags use ':' directly after
	   the name, Prometheus names are allowed to contain ':'. */
	{
		size_t w = strcspn(str, " \t\r\n");
		const char *brace = memchr(str, '{', w);
		if (brace)
			is_prom = 1;
		else if (memchr(str, '|', w))
			is_prom = 0;
		else
		{
			const char *colon = memchr(str, ':', w);
			if (colon && (size_t)(colon - str) + 1 < w)
			{
				char c = colon[1];
				is_prom = !(isdigit((unsigned char)c) || c == '-' || c == '+' || c == '.');
			}
			else
				is_prom = 1;
		}
	}
	size_t metric_len = multicollector_get_metric_name(&i, str, size, template_name, is_prom);
	//printf("multicollector from '%s' to '%s'\n", str, template_name);

	/* The token must fit the fixed-size buffer; a longer name would otherwise
	   make the validator read past metric_name (and validate stale bytes after
	   a mapping rewrite). */
	if (metric_len + 1 > sizeof(metric_name))
	{
		labels_hash_free(lbl);
		multicollector_warn_reject(carg, "metric name too long", str);
		return 0;
	}

	// pass mapping
	mapping_metric *mm = NULL;
	strlcpy(metric_name, template_name, metric_len+1);
	size_t metric_copy_len = strnlen(metric_name, sizeof(metric_name));
	//printf("copy metric name %s from '%s' with size %zu\n", metric_name, template_name, metric_len);
	if (is_prom ? !prometheus_metric_name_valid(metric_name, metric_copy_len)
	            : !metric_name_validator_promstatsd(metric_name, metric_copy_len))
	{
		labels_hash_free(lbl);
		multicollector_warn_reject(carg, "invalid metric name", str);
		return 0;
	}

	if (carg)
		mm = carg->mm;

	for (; mm; mm = mm->next)
	{
		if (!mm)
			break;

		if (mm->metric_name)
		{
			char *fields[MAPPING_MAX_EXTRACT_FIELDS];
			int num_fields;

			if (!match_and_extract(mm->template, metric_name, fields, &num_fields))
			{
				carg_or_glog(carg, L_TRACE, "> mapping not matched: template %s, metric_name is %s, skip\n", mm->template, metric_name);
				continue;
			}

			carg_or_glog(carg, L_TRACE, "> mapping matched: mapping %p template %s, metric name is '%s'\n", mm, mm->template, metric_name);
			template_render(mm->metric_name, fields, num_fields, metric_name, METRIC_NAME_SIZE);


			mapping_label *ml = mm->label_head;
			carg_or_glog(carg, L_TRACE, "> mapping matched: mapping %p template %s, metric name updated to '%s'\n", mm, mm->template, metric_name);

			while (ml)
			{
				if (!lbl)
					lbl = alligator_ht_init(NULL);

				char label_name[METRIC_NAME_SIZE];
				char label_key[METRIC_NAME_SIZE];

				template_render(ml->name, fields, num_fields, label_name, METRIC_NAME_SIZE);
				template_render(ml->key, fields, num_fields, label_key, METRIC_NAME_SIZE);

				carg_or_glog(carg, L_TRACE, "\t> mapping %p for template '%s' generated label '%s'='%s'\n", mm, mm->template, label_name, label_key);
				labels_hash_insert_nocache(lbl, label_name, label_key);
				ml = ml->next;
			}

			free_extracted_fields(fields, num_fields);
		}

	}

	carg_or_glog(carg, L_TRACE, "> metric name = %s\n", metric_name);
	if (i == size)
	{
		carg_or_glog(carg, L_TRACE, "%s: increment\n", metric_name);
		labels_hash_free(lbl);
		return 0;
	}

	multicollector_skip_spaces(&i, str, size);
	if (i >= size)
	{
		labels_hash_free(lbl);
		return 0;
	}

	if (str[i] == '{')
	{
		if (!lbl)
		{
			lbl = alligator_ht_init(NULL);
		}
		is_prom = 1;

		// prometheus with labels
		char label_name[METRIC_NAME_SIZE];
		char label_key[METRIC_NAME_SIZE];
		++i;
		while (i<size)
		{
			//printf("metric name %s, i %d, size %d: %s\n", metric_name, i, size, str);
			// get label name
			multicollector_skip_spaces(&i, str, size);
			uint64_t label_name_size =  multicollector_get_name(&i, str, size, label_name);
			multicollector_skip_spaces(&i, str, size);
			if (i >= size) {
				labels_hash_free(lbl);
				return 0;
			}
			if (str[i] != '=')
			{
				labels_hash_free(lbl);
				return 0;
			}
			else
			{
				++i;
				//printf("1i=%"u64"\n", i);
			}

			// get label key
			multicollector_skip_spaces(&i, str, size);
			rc = multicollector_get_quotes(&i, str, size, label_key);
			//printf("trying for rc = 0: %d\n", rc);
			if (rc == 0)
			{
				labels_hash_free(lbl);
				multicollector_warn_reject(carg, "invalid label value quotes", str);
				return 0;
			}

			carg_or_glog(carg, L_TRACE, "> label_name = %s\n", label_name);
			carg_or_glog(carg, L_TRACE, "> label_key = %s\n", label_key);

			if (metric_name_validator(label_name, label_name_size))
			{
				/* Store the raw value; escaping happens once in the
				   exposition writers. Mutating here loses data and can
				   forge Prometheus syntax. */
				labels_hash_insert_nocache(lbl, label_name, label_key);
			}
			else
			{
				labels_hash_free(lbl);
				multicollector_warn_reject(carg, "invalid label name", str);
				return 0;
			}
			// go to next label or end '}'
			multicollector_skip_spaces(&i, str, size);
			if (i >= size)
			{
				labels_hash_free(lbl);
				return 0;
			}
			if (str[i] == ',')
			{
				++i;
				multicollector_skip_spaces(&i, str, size);
				if (i >= size)
				{
					labels_hash_free(lbl);
					return 0;
				}
				if (str[i] == '}')
					break;
				//printf("2i=%"u64"\n", i);
			}
			else if (str[i] == '}')
				break;
			else
			{
				labels_hash_free(lbl);
				return 0;
			}
		}

		i += strcspn(str+i, " \t");
		i += strspn(str+i, " \t");

		if (!multicollector_parse_value_ts(str, size, &i, is_prom, &value, &sample_ts_ms, &sample_ts_set))
		{
			labels_hash_free(lbl);
			multicollector_warn_reject(carg, "invalid sample value", str);
			return 0;
		}
		carg_or_glog(carg, L_TRACE, "> prometheus labels value: %lf (sym: %"u64"/%s)\n", metric_number_to_double(&value), i, str+i);
	}
	else if (str[i] == ':' || str[i] == '#' || str[i] == ',')
	{
		// don't need free labels
		if (!parse_statsd_labels(str, &i, size, &lbl, carg))
			return 0;
		// statsd
		++i;
		if (i >= size)
		{
			labels_hash_free(lbl);
			return 0;
		}
		//printf("3i=%"u64"\n", i);
		if ((str[i] == '+') || (str[i] == '-'))
		{
			increment = 1;
			size_t vlen = strcspn(str+i, "|# \t\r\n");
			if (!metric_number_parse(str+i, vlen, &value))
			{
				labels_hash_free(lbl);
				return 0;
			}
		}
		else
		{
			size_t vlen = strcspn(str+i, "|# \t\r\n");
			if (!metric_number_parse(str+i, vlen, &value))
			{
				labels_hash_free(lbl);
				multicollector_warn_reject(carg, "invalid statsd value", str);
				return 0;
			}
			carg_or_glog(carg, L_TRACE, "> statsd value: %lf (sym: %"u64"/%s)\n", metric_number_to_double(&value), i, str+i);
			if (strstr(str+i, "|c"))
			{
				increment = 1;
				carg_or_glog(carg, L_TRACE, "> statsd value increment: %lf (sym: %"u64"/%s)\n", metric_number_to_double(&value), i, str+i);
			}
		}

		i += strcspn(str+i, "#");
		//printf("> last parse: %s)\n", str+i);

		// don't need free labels
		parse_statsd_labels(str, &i, size, &lbl, carg);
	}
	else
	{
		/* Prometheus without labels (or a signed/special value). */
		if (!multicollector_parse_value_ts(str, size, &i, is_prom, &value, &sample_ts_ms, &sample_ts_set))
		{
			labels_hash_free(lbl);
			multicollector_warn_reject(carg, "invalid sample value", str);
			return 0;
		}
		carg_or_glog(carg, L_TRACE, "> prometheus value: %lf (sym: %"u64"/%s)\n", metric_number_to_double(&value), i, str+i);
	}

	// Reject names that are not valid Prometheus names instead of silently
	// rewriting characters (which would merge distinct series such as
	// a.b, a-b and a_b). Non-Prometheus (statsd/graphite) keeps the legacy
	// normalization for backward compatibility.
	if (is_prom)
	{
		size_t final_len = strnlen(metric_name, sizeof(metric_name));
		if (final_len >= sizeof(metric_name))
		{
			labels_hash_free(lbl);
			multicollector_warn_reject(carg, "mapped metric name too long", str);
			return 0;
		}
		if (!prometheus_metric_name_valid(metric_name, final_len))
		{
			labels_hash_free(lbl);
			multicollector_warn_reject(carg, "invalid metric name", str);
			return 0;
		}
	}
	else
		metric_name_normalizer(metric_name, strnlen(metric_name, sizeof(metric_name)));
	//metric_add_ret(metric_name, lbl, &value, DATATYPE_DOUBLE, mm);

	r_time end_parsing = setrtime();

	metric_datatypes *dt = NULL;
	uint8_t data_type = METRIC_TYPE_UNTYPED;
	if (carg && carg->metric_aggregation)
	{
		uint32_t key_hash = tommy_strhash_u32(0, metric_name);
		dt = alligator_ht_search(counter_names, metric_datatypes_compare, metric_name, key_hash);
		if (dt)
			data_type = dt->type;
	}

	int8_t datatype = metric_number_datatype(&value);
	void *value_ptr = datatype == DATATYPE_INT ? (void *)&value.i
	                : datatype == DATATYPE_UINT ? (void *)&value.u
	                : (void *)&value.d;

	if (cluster_pass(carg, metric_name, lbl, value_ptr, datatype, data_type, sample_ts_ms, sample_ts_set))
	{
		carg_or_glog(carg, L_TRACE, "metric went to the replication, don't need to make: %s\n", metric_name);
		labels_hash_free(lbl);
		return 1;
	}

	carg_or_glog(carg, L_TRACE, "multicollector result: %lu %lf '%s'\n", pthread_self(), metric_number_to_double(&value), str);
	if (increment)
		metric_update_ts(metric_name, lbl, value_ptr, datatype, carg, sample_ts_ms, sample_ts_set);
	else if (data_type == METRIC_TYPE_COUNTER || data_type == METRIC_TYPE_HISTOGRAM)
		metric_update_ts(metric_name, lbl, value_ptr, datatype, carg, sample_ts_ms, sample_ts_set);
	else
		metric_add_ttl_ts(metric_name, lbl, value_ptr, datatype, carg, NULL, -1, sample_ts_ms, sample_ts_set);

	r_time end_metrictree = setrtime();

	if (carg)
	{
		carg->push_parsing_time += getrtime_ns(start_parsing, end_parsing);
		carg->push_metric_time += getrtime_ns(end_parsing, end_metrictree);
	}

	return 1;
}

static void multicollector_text_parse(http_reply_data* http_data, char *str, size_t size, context_arg *carg)
{
	char *tmp = NULL;
	size_t tmp_cap = 0;
	int64_t cnt = 0;
	size_t tmp_len = 0;
	if (!str)
	{
		str = http_data->body;
		size = http_data->body_size;
	}

	alligator_ht *counter_names = alligator_ht_init(NULL);
	uint64_t fgets_counter = 0;
	uint64_t rejected_lines = 0;
	uint8_t skip_http_headers = 0;

	int line_rc;
	while ( (line_rc = multicollector_read_line(str, size, &cnt, &tmp, &tmp_cap, MC_MAX_LINE_LENGTH, &tmp_len)) )
	{
		if (line_rc < 0)
		{
			++rejected_lines;
			carglog(carg, L_ERROR, "multicollector: metric line exceeds %d bytes, rejected\n", MC_MAX_LINE_LENGTH);
			continue;
		}
		++fgets_counter;

		/* Generic HTTP preamble filter for handler paths where http_data is NULL. */
		if (!skip_http_headers)
		{
			char *line = tmp + strspn(tmp, " \t");
			if (!strncasecmp(line, "HTTP/", 5))
			{
				carglog(carg, L_DEBUG, "detected HTTP response preamble, skip headers\n");
				skip_http_headers = 1;
				continue;
			}
		}

		if (skip_http_headers)
		{
			char *line = tmp + strspn(tmp, " \t\r");
			if (!*line)
			{
				skip_http_headers = 0;
				carglog(carg, L_DEBUG, "HTTP header block skipped, continue with body\n");
			}
			continue;
		}

		if (tmp[0] == '#')
		{
			uint16_t cursor = 1;
			cursor += strspn(tmp + cursor, " \t");

			if (!strncmp(tmp + cursor, "TYPE", 4))
			{
				size_t metric_size;
				char metric_name[255];
				cursor += strcspn(tmp + cursor, " \t");
				cursor += strspn(tmp + cursor, " \t");
				metric_size = strcspn(tmp + cursor, " \t");
				if (metric_size >= sizeof(metric_name))
					continue;

				strlcpy(metric_name, tmp + cursor, metric_size + 1);
				if (!prometheus_metric_name_valid(metric_name, metric_size))
				{
					multicollector_warn_reject(carg, "invalid metric name in TYPE", tmp);
					continue;
				}
				cursor += metric_size;
				cursor += strspn(tmp + cursor, " \t");
				uint8_t metric_type = metric_type_from_string(tmp + cursor);

				namespace_metric_family_set_prom_type(carg, metric_name, metric_type);

				if (carg->metric_aggregation)
				{
					if (metric_type == METRIC_TYPE_COUNTER)
					{
						uint32_t key_hash = tommy_strhash_u32(0, metric_name);
						metric_datatypes *dt = alligator_ht_search(counter_names, metric_datatypes_compare, metric_name, key_hash);
						if (!dt)
						{
							dt = calloc(1, sizeof(*dt));
							dt->key = strdup(metric_name);
							dt->type = METRIC_TYPE_COUNTER;
							alligator_ht_insert(counter_names, &(dt->node), dt, tommy_strhash_u32(0, dt->key));
						}
					}
					else if (metric_type == METRIC_TYPE_HISTOGRAM)
					{
						char base[1024];
						if (prom_family_strip_histogram_suffix(metric_name, base, sizeof(base)))
							register_histogram_aggregation_series(counter_names, metric_name);
						else
						{
							char bucket_name[1024];
							char sum_name[1024];
							char count_name[1024];

							snprintf(bucket_name, sizeof(bucket_name), "%s_bucket", metric_name);
							register_histogram_aggregation_series(counter_names, bucket_name);

							snprintf(sum_name, sizeof(sum_name), "%s_sum", metric_name);
							register_histogram_aggregation_series(counter_names, sum_name);

							snprintf(count_name, sizeof(count_name), "%s_count", metric_name);
							register_histogram_aggregation_series(counter_names, count_name);
						}
					}
				}
			}
			else if (!strncmp(tmp + cursor, "HELP", 4))
			{
				size_t metric_size;
				char metric_name[255];
				cursor += strcspn(tmp + cursor, " \t");
				cursor += strspn(tmp + cursor, " \t");
				metric_size = strcspn(tmp + cursor, " \t");
				if (metric_size >= sizeof(metric_name))
					continue;
				strlcpy(metric_name, tmp + cursor, metric_size + 1);
				if (!prometheus_metric_name_valid(metric_name, metric_size))
				{
					multicollector_warn_reject(carg, "invalid metric name in HELP", tmp);
					continue;
				}
				cursor += metric_size;
				cursor += strspn(tmp + cursor, " \t");

				size_t help_size = strcspn(tmp + cursor, "\r\n");
				char help[2048];
				if (help_size >= sizeof(help))
					help_size = sizeof(help) - 1;

				size_t help_out = 0;
				for (size_t hi = 0; hi < help_size; ++hi)
				{
					if (tmp[cursor + hi] == '\\' && (hi + 1) < help_size)
					{
						char next = tmp[cursor + hi + 1];
						if (next == 'n' || next == '\\' || next == '"')
						{
							help[help_out++] = next == 'n' ? '\n' : next;
							++hi;
							continue;
						}
					}
					help[help_out++] = tmp[cursor + hi];
				}
				help[help_out] = 0;

				namespace_metric_family_set_prom_help(carg, metric_name, help);
			}
			continue;
		}

		if (tmp[0] == 0)
			continue;


		if (http_data && multicollector_is_http_header_line(tmp))
		{
			carglog(carg, L_DEBUG, "skip header-like line in metrics payload: '%s'\n", tmp);
			continue;
		}

		alligator_ht *lbl = NULL;
		if (http_data)
			lbl = get_labels_from_url_pushgateway_format(http_data->uri, http_data->uri_size, carg);

		// carg is null if directory persistence read
		if (carg && http_data && http_data->expire != -1)
			carg->curr_ttl = http_data->expire;

		uint8_t rc = multicollector_field_get(tmp, tmp_len, lbl, carg, counter_names);
		if (carg) {
			if (!rc)
				rejected_lines++;
			carg->push_accepted_lines += rc;
			carg->parser_status = rc;
		}
	}

	if (carg)
		carglog(carg, L_DEBUG, "parsed metrics multicollector: %"u64", accepted %"u64", rejected %"u64", full size read: %zu; timers: parsing %lf, metric %lf, string-split %lf\n", fgets_counter, carg->push_accepted_lines, rejected_lines, size, carg->push_parsing_time / 1000000000.0, carg->push_metric_time / 1000000000.0, carg->push_split_data / 1000000000.0);

	if (carg && !carg->no_metric)
	{
		double push_parsing_seconds = (double)carg->push_parsing_time / 1000000000.0;
		double push_metrictree_seconds = (double)carg->push_metric_time / 1000000000.0;
		double push_split_seconds = (double)carg->push_split_data / 1000000000.0;

		if (carg->key)
		{
			metric_add_labels("alligator_push_parsing_duration_seconds", &push_parsing_seconds, DATATYPE_DOUBLE, carg, "key", carg->key);
			metric_add_labels("alligator_push_metrictree_duration_seconds", &push_metrictree_seconds, DATATYPE_DOUBLE, carg, "key", carg->key);
			metric_add_labels("alligator_push_split_duration_seconds", &push_split_seconds, DATATYPE_DOUBLE, carg, "key", carg->key);
			metric_add_labels("alligator_push_parsed_lines_count", &fgets_counter, DATATYPE_UINT, carg, "key", carg->key);
			metric_add_labels("alligator_push_accepted_lines_count", &carg->push_accepted_lines, DATATYPE_UINT, carg, "key", carg->key);
		}
		else
		{
			metric_add_auto("alligator_push_parsing_duration_seconds", &push_parsing_seconds, DATATYPE_DOUBLE, carg);
			metric_add_auto("alligator_push_metrictree_duration_seconds", &push_metrictree_seconds, DATATYPE_DOUBLE, carg);
			metric_add_auto("alligator_push_split_duration_seconds", &push_split_seconds, DATATYPE_DOUBLE, carg);
			metric_add_auto("alligator_push_parsed_lines_count", &fgets_counter, DATATYPE_UINT, carg);
			metric_add_auto("alligator_push_accepted_lines_count", &carg->push_accepted_lines, DATATYPE_UINT, carg);
		}
	}

	if (counter_names) {
		alligator_ht_foreach(counter_names, metric_datatype_foreach);
		alligator_ht_done(counter_names);
		free(counter_names);
	}
	if (tmp)
		free(tmp);
}

void multicollector(http_reply_data* http_data, char *str, size_t size, context_arg *carg)
{
	if (!str && http_data)
	{
		str = http_data->body;
		size = http_data->body_size;
	}

	if (carg)
		carg->pg_http_status = 0;

	if (http_data && carg && carg->parser_handler == NULL)
	{
		pg_body_format format = pushgateway_body_format(http_data->headers, http_data->headers_size);

		if (format == PG_BODY_PROTO_UNSUPPORTED)
		{
			carglog(carg, L_WARN, "pushgateway: unsupported protobuf encoding in Content-Type\n");
			carg->parser_status = 0;
			carg->pg_http_status = 415;
			return;
		}

		if (format == PG_BODY_PROTO_DELIM)
		{
			string *bridge = string_init(size / 2 + 512);
			uint64_t families = 0;
			uint64_t series = 0;
			uint64_t rejected = 0;

			int decoded = pushgateway_proto_delimited_to_text(str, size, bridge, &families, &series, &rejected);
			if (!decoded || (size && !series))
			{
				carglog(carg, L_WARN, "pushgateway protobuf: rejected body (decoded=%d families=%"u64" series=%"u64" rejected=%"u64")\n",
					decoded, families, series, rejected);
				carg->parser_status = 0;
				carg->pg_http_status = 400;
				string_free(bridge);
				return;
			}

			carglog(carg, L_DEBUG, "pushgateway protobuf: families=%"u64" series=%"u64" rejected=%"u64"\n",
				families, series, rejected);
			multicollector_text_parse(http_data, bridge->s, bridge->l, carg);
			carg->pg_http_status = 202;
			string_free(bridge);
			return;
		}
	}

	multicollector_text_parse(http_data, str, size, carg);
}

string* prometheus_metrics_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	if ((hi->proto == APROTO_HTTP) || (hi->proto == APROTO_HTTPS))
		return string_init_add_auto(gen_http_query(0, hi->query, NULL, hi->host, "alligator", hi->auth, "1.1", env, proxy_settings, NULL));
	else
		return NULL;
}

void prometheus_metrics_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("prometheus_metrics");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);

	actx->handler[0].name = NULL;
	actx->handler[0].validator = NULL;
	actx->handler[0].mesg_func = prometheus_metrics_mesg;
	strlcpy(actx->handler[0].key,"prometheus_metrics", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
