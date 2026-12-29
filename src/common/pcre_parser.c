#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "pcre_parser.h"
#include "common/logs.h"
#include "main.h"

regex_match* regex_match_init(char *regexstring, regex_metric *metrics)
{
	regex_match *rematch = calloc(1, sizeof(*rematch));
	rematch->pattern = strdup(regexstring ? regexstring : "");

	/* 2nd arg is the PCRE2 compile options (PCRE2_UTF8 etc.). A NULL pattern
	 * is normalized to the empty pattern; callers that treat an empty pattern
	 * as invalid reject it before compiling. JIT is optional: when the pattern
	 * cannot be JIT-compiled it stays usable through the interpreter. */
	char errbuf[256];
	rematch->regex_compiled = pcre2_local_compile(regexstring ? regexstring : "", 0, 1,
	                                              errbuf, sizeof(errbuf), NULL,
	                                              &rematch->jit);

	if(rematch->regex_compiled == NULL) {
		glog(L_ERROR, "ERROR: Could not compile '%s': %s\n", regexstring, errbuf);
		free(rematch->pattern);
		free(rematch);
		return 0;
	}

	rematch->match_context = pcre2_local_match_context();

	rematch->metrics = metrics;

	/* The name table has the same layout PCRE1's pcre_fullinfo returned: per
	 * entry, a big-endian group number followed by the NUL-terminated name,
	 * padded to pcre_name_entry_size. */
	uint32_t name_count = 0;
	uint32_t entry_size = 0;
	const void *name_table = NULL;
	if (pcre2_pattern_info(rematch->regex_compiled, PCRE2_INFO_NAMECOUNT, &name_count) == 0 &&
	    pcre2_pattern_info(rematch->regex_compiled, PCRE2_INFO_NAMEENTRYSIZE, &entry_size) == 0 &&
	    pcre2_pattern_info(rematch->regex_compiled, PCRE2_INFO_NAMETABLE, &name_table) == 0 &&
	    name_count > 0 && entry_size > 0 && name_table != NULL)
	{
		rematch->pcre_name_count = (int)name_count;
		rematch->pcre_name_entry_size = (int)entry_size;
		rematch->pcre_name_table = (const unsigned char *)name_table;
	}

	return rematch;
}

void regex_match_free(regex_match *rematch)
{
	if (!rematch)
		return;
	if (rematch->pattern)
		free(rematch->pattern);
	pcre2_local_code_free(rematch->regex_compiled);
	pcre2_local_match_context_free(rematch->match_context);
	if (rematch->jstack)
		pcre2_jit_stack_free(rematch->jstack);
	free(rematch);
}

/* Append up to `srclen` bytes of `src` (stopping at the first NUL, like
 * strlcat) to the NUL-terminated `key` buffer of size `keysize`, truncating
 * at keysize - 1. */
static void key_append(char *key, size_t keysize, const char *src, size_t srclen)
{
	size_t used = strlen(key);
	if (used + 1 >= keysize)
		return;
	size_t avail = keysize - 1 - used;
	size_t n = strnlen(src, srclen);
	if (n > avail)
		n = avail;
	memcpy(key + used, src, n);
	key[used + n] = '\0';
}

static char *regex_get(const pcre2_code *code, pcre2_match_data *md, int rc,
                       const char *subject, const char *pre_key, const char *fallback)
{
	int64_t i;
	char *key = malloc(255);
	key[0] = 0;
	for (i = 0; pre_key && pre_key[i]; ++i)
	{
		if(pre_key[i] == '$')
		{
			char match[255];
			size_t match_len = strcspn(pre_key + i + 1, "}");
			size_t match_copy = match_len < (sizeof(match) - 1) ? match_len : (sizeof(match) - 1);
			strlcpy(match, pre_key + i + 1, match_copy + 1);
			int num = pcre2_local_name_to_number(code, match);
			if (num < 1) {
				strlcpy(key, fallback ? fallback : "", 255);
				return key;
			}

			PCRE2_SIZE cap_start = 0, cap_end = 0;
			int cap = pcre2_local_capture(md, rc, (unsigned)num, &cap_start, &cap_end);
			if (cap < 0) {
				/* Group number outside the returned pairs; PCRE1's
				 * pcre_get_substring failed here (PCRE_ERROR_NOSUBSTRING),
				 * so keep the fallback. */
				strlcat(key, fallback ? fallback : "", 255);
			}
			else if (cap == 1) {
				key_append(key, 255, subject + cap_start, cap_end - cap_start);
			}
			/* cap == 0: unset group; PCRE1 substituted an empty string. */
		}
		else
		{
			char c[2] = {pre_key[i], 0};
			strlcat(key, c, 255);
		}
	}

	return key;
}

void pcre_match(regex_match *rematch, const char *regex_match_string)
{
	pcre2_code *regex_compiled = rematch->regex_compiled;

	/* Match data belongs to the calling thread; the compiled pattern and the
	 * match context are read-only and safe to share, so concurrent matches of
	 * the same pattern from several libuv threads do not interfere. */
	pcre2_match_data *md = pcre2_local_match_data(regex_compiled);
	if (!md)
	{
		++rematch->nomemory;
		return;
	}

	int rc = pcre2_local_match(regex_compiled, md, rematch->match_context,
	                           rematch->jit, regex_match_string,
	                           strlen(regex_match_string), 0, 0);

	if(rc < 0)
	{
		switch(rc)
		{
			case PCRE2_ERROR_NOMATCH: ++rematch->nomatch ;break;
			case PCRE2_ERROR_NULL: ++rematch->null; break;
			case PCRE2_ERROR_BADOPTION: ++rematch->badoption; break;
			case PCRE2_ERROR_BADMAGIC: ++rematch->badmagic; break;
			case PCRE2_ERROR_NOMEMORY: ++rematch->nomemory; break;
			default: ++rematch->unknown_error; break;
		}
	}
	else
	{
		/* rc > 0 captured pairs. (rc == 0, "output buffer too small", cannot
		 * happen: the match data is sized from the pattern.) */
		regex_metric_node *metrics = rematch->metrics->head;
		for(; metrics; metrics = metrics->next)
		{
			char metric_v[255];
			strlcpy(metric_v, metrics->metric_name, sizeof(metric_v));

			regex_labels_node *label = metrics->labels->head;
			strlcat(metric_v, " {", sizeof(metric_v));
			for(; label; label = label->next)
			{
				char *key = regex_get(regex_compiled, md, rc, regex_match_string, label->name, label->name);
				strlcat(metric_v, key, sizeof(metric_v));
				strlcat(metric_v, "=\"", sizeof(metric_v));
				free(key);
				key = regex_get(regex_compiled, md, rc, regex_match_string, label->key, label->key);
				strlcat(metric_v, key, sizeof(metric_v));
				free(key);

				if (label->next)
					strlcat(metric_v, "\", ", sizeof(metric_v));
				else
					strlcat(metric_v, "\"", sizeof(metric_v));
			}
			strlcat(metric_v, "} ", sizeof(metric_v));

			char *val;
			if (metrics->from)
				val = regex_get(regex_compiled, md, rc, regex_match_string, metrics->from, "0");
			else
				val = strdup("1");

			strlcat(metric_v, val, sizeof(metric_v));
			glog(L_DEBUG, "pcre: metric='%s'\n", metric_v);
			free(val);
		}
	}

	pcre2_local_match_data_free(md);
}

void pcre_match_multi(regex_match **rematch, size_t rematch_size, const char *regex_match_string)
{
	uint64_t i;
	for (i=0; i<rematch_size; ++i)
		pcre_match(rematch[i], regex_match_string);
}

int ____main(int argc, char **argv) {
	char *testStrings[] = { "This should match... hello",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 write new buf t:1 f:0 000056324EA354D8, pos 000056324EA354D8, size: 239 file: 0, size: 0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http write filter: l:0 f:0 s:239",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http output filter \"/index.html?",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http copy filter: \"/index.html?",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 image filter",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 xslt filter body",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http postpone filter \"/index.html?\"",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 write old buf t:1 f:0 000056324EA354D8, pos 000056324EA354D8, size: 239 file: 0, size: 0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 write new buf t:0 f:1 0000000000000000, pos 0000000000000000, size: 0 file: 0, size: 3700",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http write filter: l:1 f:0 s:3939",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http write filter limit 0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 tcp_nopush",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 writev: 239 of 239",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 sendfile: @0 3700",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 sendfile: 3700 of 3700 @0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http write filter 0000000000000000",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http copy filter: 0 \"/index.html?",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http finalize request: 0, \"/index.html?\" a:1, c:2",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http request count:2 blk:0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 http keepalive handler",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 malloc: 000056324E9D8090:1024",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 recv: eof:1, avail:1",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 recv: fd:8 0 of 1024",
				"<190>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [info] 17896#0: *210608 client 127.0.0.1 closed keepalive connection",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 close http connection: 8",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 event timer del: 8: 1560114397586",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 reusable connection: 0",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 free: 000056324E9D8090",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: *210608 free: 000056324EA34C90, unused: 136",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: timer delta: 7",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: worker cycle",
				"<191>Jun	9 21:05:32 5e7d8b1f4e81 nginx: 2019/06/09 21:05:32 [debug] 17896#0: epoll timer: -1",
				"This could match... hello!",
				"More than one hello.. hello",
				"No chance of a match...",
				NULL};

	regex_match **rematch = malloc(sizeof(void*) * 2);

	regex_metric *metrics;
	regex_metric_node *metric;
	regex_labels *labels;
	regex_labels_node *label;

	metrics = malloc(sizeof(*metrics));
	metrics->size = 1;
	metric = metrics->head = metrics->tail = malloc(sizeof(*metric));
	metric->next = 0;
	metric->metric_name = "nginx_ad";
	metric->from = 0;
	metric->value = 1;
	labels = malloc(sizeof(*labels));
	metric->labels = labels;
	labels->size = 1;
	label = labels->head = labels->tail = malloc(sizeof(*label));
	label->next = 0;
	label->name = "severity";
	label->key = "aad_$severity";
	rematch[0] = regex_match_init(argv[1], metrics);

	metrics = malloc(sizeof(*metrics));
	metrics->size = 1;
	metric = metrics->head = metrics->tail = malloc(sizeof(*metric));
	metric->next = 0;
	metric->metric_name = "ef";
	metric->from = "$unused";
	metric->value = 0;
	labels = malloc(sizeof(*labels));
	metric->labels = labels;
	labels->size = 1;
	label = labels->head = labels->tail = malloc(sizeof(*label));
	label->next = 0;
	label->name = "eqf2398f";
	label->key = "efv234124wv";
	label->next = labels->tail = malloc(sizeof(*label));
	label = label->next;
	label->next = 0;
	label->name = "efr";
	label->key = "fv";
	rematch[1] = regex_match_init(argv[2], metrics);
	char **regex_match_string;


	for(regex_match_string=testStrings; *regex_match_string; ++regex_match_string)
		pcre_match_multi(rematch, 2, *regex_match_string);
	

	regex_match_free(rematch[0]);
	regex_match_free(rematch[1]);
	free(rematch);

	return 0;

}
