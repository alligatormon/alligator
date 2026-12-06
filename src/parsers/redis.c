#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "common/selector.h"
#include "metric/namespace.h"
#include "events/context_arg.h"
#include "common/logs.h"
#include "common/aggregator.h"
#include "common/validator.h"
#include "parsers/multiparser.h"
#include "metric/metric_types.h"
#include "query/type.h"
#include "main.h"

#define REDIS_NAME_SIZE 100
#define REDIS_KEYSDUMP_MAX_KEYS 65536

static void redis_advance_line(char *metrics, size_t size, uint64_t *i)
{
	uint64_t before = *i;

	*i += strcspn(metrics + *i, "\r\n");
	*i += strspn(metrics + *i, "\r\n");
	if (*i == before && *i < size)
		(*i)++;
}

static uint64_t redis_keysdump_count_keys(char *metrics, size_t size)
{
	uint64_t n = 0;

	for (uint64_t i = 0; i < size;) {
		uint64_t endline = strcspn(metrics + i, "\r\n");
		char field[REDIS_NAME_SIZE];
		size_t field_copy = endline < (sizeof(field) - 1) ? endline : (sizeof(field) - 1);

		strlcpy(field, metrics + i, field_copy + 1);
		if ((*field != '$') && (*field != '*'))
			n++;
		redis_advance_line(metrics, size, &i);
	}
	return n;
}

void redis_keys_free(char **redis_keys)
{
	uint64_t i = 0;
	while (redis_keys[i])
	{
		free(redis_keys[i++]);
	}

	free(redis_keys);
}

void redis_query(char *metrics, size_t size, context_arg *carg)
{
	carglog(carg, L_TRACE, "redis query scrape payload size: %zu\n", size);

	char **redis_keys = carg->data;

	char metricvalue[REDIS_NAME_SIZE];
	uint64_t i = strcspn(metrics, "\r\n");
	i += strspn(metrics + i, "\r\n");
	for (uint64_t j = 0; i < size; i++, j++)
	{
		if (!redis_keys || !redis_keys[j])
			break;

		uint64_t endline = strcspn(metrics + i, "\r\n");
		uint64_t cur = i;
		cur += strcspn(metrics + cur, " \n");
		cur += strspn(metrics + cur, " \n");
		carglog(carg, L_DEBUG, "redis: metric name='%s'\n", redis_keys[j]);

		metric_name_normalizer(redis_keys[j], strlen(redis_keys[j]));

		i += endline;
		i += strspn(metrics + i, "\r\n");
		endline = strcspn(metrics + i, "\r\n");
		cur = i;

		uint64_t copysize = strcspn(metrics + cur, "\r");
		if (!copysize)
		{
			carglog(carg, L_WARN, "metric value size is 0, error\n");
			break;
		}
		//printf("cur = %d, copysize = %d\n", cur, copysize);
		size_t metricvalue_copy = copysize < (sizeof(metricvalue) - 1) ? copysize : (sizeof(metricvalue) - 1);
		strlcpy(metricvalue, metrics + cur, metricvalue_copy + 1);
		carglog(carg, L_DEBUG, "metric value is %s\n", metricvalue);

		if (metric_value_validator(metricvalue, copysize-1))
		{
			double mval = strtod(metricvalue, NULL);
			metric_add_auto(redis_keys[j], &mval, DATATYPE_DOUBLE, carg);
		}
		else
		{
			multicollector(NULL, metricvalue, copysize, carg);
		}

		i += endline;
		i += strspn(metrics + i, "\r\n");
	}

	redis_keys_free(redis_keys);
	carg->data = NULL;
	carg->parser_status = 1;
}

void redis_keysdump(char *metrics, size_t size, context_arg *carg)
{
	string *get_query = string_new();
	string_cat(get_query, "MGET", 4);
	query_node *qn = carg->data;
	uint64_t copysize;
	char field[REDIS_NAME_SIZE];

	if (size < 2 || metrics[0] != '*') {
		carglog(carg, L_WARN, "redis: KEYS dump missing array prefix\n");
		string_free(get_query);
		return;
	}
	char *num_end = NULL;
	uint64_t num_elements = strtoull(metrics + 1, &num_end, 10);
	if (num_end == metrics + 1) {
		carglog(carg, L_WARN, "redis: KEYS dump invalid array length\n");
		string_free(get_query);
		return;
	}
	uint64_t keys_in_buf = redis_keysdump_count_keys(metrics, size);
	uint64_t alloc_keys = keys_in_buf;
	if (alloc_keys > REDIS_KEYSDUMP_MAX_KEYS)
		alloc_keys = REDIS_KEYSDUMP_MAX_KEYS;
	if (!alloc_keys) {
		carglog(carg, L_WARN, "redis: KEYS dump empty key list (declared %"u64")\n", num_elements);
		string_free(get_query);
		return;
	}
	if (alloc_keys > SIZE_MAX / sizeof(char *) - 2) {
		carglog(carg, L_WARN, "redis: KEYS dump allocation overflow\n");
		string_free(get_query);
		return;
	}
	char **redis_keys = calloc((size_t)alloc_keys + 1, sizeof(char *));
	if (!redis_keys) {
		string_free(get_query);
		return;
	}
	uint64_t j = 0;

	for (uint64_t i = 0; i < size && j < alloc_keys;)
	{
		uint64_t endline = strcspn(metrics + i, "\r\n");
		uint64_t cur = i;

		size_t field_copy = endline < (sizeof(field) - 1) ? endline : (sizeof(field) - 1);
		strlcpy(field, metrics + cur, field_copy + 1);
		// ITEM third_metric
		if ((*field != '$') && (*field != '*'))
		{
			carglog(carg, L_TRACE, "redis: KEYS entry is an item name (not size prefix)\n");

			copysize = strcspn(field, " \t\n");
			string_cat(get_query, " ", 1);
			string_cat(get_query, field, copysize);
			redis_keys[j++] = strndup(field, copysize);
		}

		redis_keys[j] = 0;

		redis_advance_line(metrics, size, &i);
	}

	string_cat(get_query, "\r\n", 2);

	char *key = malloc(512);
	snprintf(key, 512, "redis_query(tcp://%s:%s)/%s", carg->host, carg->port, qn->expr);

	carglog(carg, L_DEBUG, "redis glob get query is\n'%s'\nkey '%s'\n", get_query->s, key);
	{
		char url[512];
		aggregator_await_res_t res;
		context_arg hint;
		char *mesg = get_query->s;
		size_t mesg_len = get_query->l;

		get_query->s = NULL;
		string_free(get_query);
		snprintf(url, sizeof(url), "tcp://%s:%s", carg->host, carg->port[0] ? carg->port : "6379");
		memset(&hint, 0, sizeof(hint));
		hint.timeout = carg->timeout;
		hint.log_level = carg->log_level;
		hint.log_level_defined = carg->log_level_defined;
		hint.log_ch = carg->log_ch;
		hint.log_ch_raw = carg->log_ch_raw;
		hint.log_ch_raw_n = carg->log_ch_raw_n;
		hint.log_ch_out = carg->log_ch_out;
		hint.log_ch_out_n = carg->log_ch_out_n;
		hint.labels = carg->labels;
		memset(&res, 0, sizeof(res));
		aggregator_oneshot_await(&hint, url, strlen(url), mesg, mesg_len,
			redis_query, "redis_query", NULL, key, 0, redis_keys,
			NULL, 0, NULL, NULL, &res);
		aggregator_await_res_free(&res);
	}
	carg->parser_status = 1;
}

void redis_queries_foreach(void *funcarg, void* arg)
{
	context_arg *carg = (context_arg*)funcarg;
	query_node *qn = arg;

	carglog(carg, L_DEBUG, "+-+-+-+-+-+-+-+\n");
	carglog(carg, L_DEBUG, "run datasource '%s', make '%s': '%s'\n", qn->datasource, qn->make, qn->expr);

	if (!strncmp(qn->expr, "glob", 4))
	{
		size_t expr_size = strlen(qn->expr);
		for (uint64_t i = 5; i < expr_size;)
		{
			string *pattern_query = string_new();
			string_cat(pattern_query, "KEYS", 4);

			i += strspn(qn->expr + i, " \t");
			uint64_t endfield = strcspn(qn->expr + i, " \t");
			string_cat(pattern_query, " ", 1);
			string_cat(pattern_query, qn->expr + i, endfield);

			i += endfield;
			i += strspn(qn->expr + i, " \t");

			string_cat(pattern_query, "\r\n", 2);

			char *key = malloc(512);
			snprintf(key, 511, "redis_keysdump(tcp://%s:%u)/%s", carg->host, htons(carg->remote_addr.sin_port), qn->expr);
			size_t key_len = strlen(key);
			if (key_len)
				key[key_len - 1] = 0;

			try_again(carg, pattern_query->s, pattern_query->l, redis_keysdump, "redis_keysdump", NULL, key, qn);
			free(pattern_query);
		}
	}
	else
	{
		size_t expr_size = strlen(qn->expr);
		size_t num_elements = selector_count_field(qn->expr, " \t", expr_size);
		if (!num_elements || num_elements > SIZE_MAX / sizeof(char *) - 2) {
			carglog(carg, L_WARN, "redis: query key list size invalid (%zu)\n", num_elements);
			return;
		}
		char **redis_keys = calloc(num_elements + 1, sizeof(char *));
		if (!redis_keys)
			return;
		uint64_t j = 0;
		for (uint64_t i = 5; i < expr_size; j++)
		{
			i += strspn(qn->expr + i, " \t");
			uint64_t endfield = strcspn(qn->expr + i, " \t");
			redis_keys[j] = strndup(qn->expr + i, endfield);

			i += endfield;
			i += strspn(qn->expr + i, " \t");
		}
		redis_keys[j] = 0;

		uint64_t writelen = strlen(qn->expr) + 2; // "MGET KEY1 KEY2 KEY3\r\n"
		char* write_comm = malloc(writelen + 1);
		strlcpy(write_comm, qn->expr, writelen - 1);
		strcat(write_comm, "\r\n");

		char *key = malloc(255);
		snprintf(key, 255, "(tcp://%s:%u)/%s", carg->host, htons(carg->remote_addr.sin_port), qn->expr);
		size_t key_len = strlen(key);
		if (key_len)
			key[key_len - 1] = 0;

		try_again(carg, write_comm, writelen, redis_query, "redis_query", NULL, key, redis_keys);
	}

}

void redis_queries(char *metrics, size_t size, context_arg *carg)
{
	if (carg->name)
	{
		query_ds *qds = query_get(carg->name);
		carglog(carg, L_DEBUG, "found queries for datasource: %s: %p\n", carg->name, qds);
		if (qds)
		{
			alligator_ht_foreach_arg(qds->hash, redis_queries_foreach, carg);
		}
	}

	if (metrics && strstr(metrics, "PONG"))
	{
		carg->parser_status = 1;
	}
}

void redis_handler(char *metrics, size_t size, context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "redis_used_memory_bytes", METRIC_TYPE_GAUGE, "Redis memory usage statistics.");
	namespace_metric_family_set(NULL, carg, "redis_total_system_memory_bytes", METRIC_TYPE_GAUGE, "Total system memory as reported by Redis.");
	namespace_metric_family_set(NULL, carg, "redis_maxmemory_bytes", METRIC_TYPE_GAUGE, "Configured Redis maxmemory.");
	namespace_metric_family_set(NULL, carg, "redis_mem_fragmentation_ratio", METRIC_TYPE_GAUGE, "Redis memory fragmentation ratio.");
	namespace_metric_family_set(NULL, carg, "redis_maxmemory_policy", METRIC_TYPE_GAUGE, "Redis maxmemory policy state.");
	namespace_metric_family_set(NULL, carg, "redis_cpu_seconds_total", METRIC_TYPE_COUNTER, "Redis consumed CPU time by source.");
	namespace_metric_family_set(NULL, carg, "redis_errors_total", METRIC_TYPE_COUNTER, "Redis error counters by stat label.");
	namespace_metric_family_set(NULL, carg, "redis_cmdstat_calls_total", METRIC_TYPE_COUNTER, "Redis command call counters.");
	namespace_metric_family_set(NULL, carg, "redis_cmdstat_duration_seconds_total", METRIC_TYPE_COUNTER, "Redis cumulative command execution time in seconds.");
	namespace_metric_family_set(NULL, carg, "redis_cmdstat_duration_seconds", METRIC_TYPE_GAUGE, "Redis average command execution time in seconds per call.");
	namespace_metric_family_set(NULL, carg, "redis_keys", METRIC_TYPE_GAUGE, "Redis keys per logical database.");
	namespace_metric_family_set(NULL, carg, "redis_expires", METRIC_TYPE_GAUGE, "Redis expiring keys per logical database.");
	namespace_metric_family_set(NULL, carg, "redis_avg_ttl_seconds", METRIC_TYPE_GAUGE, "Redis average TTL per logical database in seconds.");
	namespace_metric_family_set(NULL, carg, "redis_role", METRIC_TYPE_GAUGE, "Redis role state encoded as labels.");
	namespace_metric_family_set(NULL, carg, "redis_master_link_status", METRIC_TYPE_GAUGE, "Redis master link status encoded as labels.");

	char *tmp = strstr(metrics, "# Server");
	if (!tmp)
		return;

	tmp += 10;
	char *end = metrics + size;
	if (tmp >= end)
		return;
	size_t remain = (size_t)(end - tmp);

	uint64_t i, is, ys;
	char mval[REDIS_NAME_SIZE];
	int8_t type;

	int64_t nval = 0;
	int64_t val = 1;


	for (i = 0; i < remain; i++)
	{
		if (i + 7 <= remain && !strncmp(tmp + i, " Memory", 7))
		{
			i += 9;
			for (; i < remain && tmp[i] != '#'; i++)
			{
				if (!strncmp(tmp+i, "used_memory:", 12))
				{
					i += 12;
					uint64_t vl = atoll(tmp+i);
					metric_add_labels("redis_used_memory_bytes", &vl, DATATYPE_UINT, carg, "type", "total");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_memory_rss:", 16))
				{
					i += 16;
					uint64_t vl = atoll(tmp+i);
					metric_add_labels("redis_used_memory_bytes", &vl, DATATYPE_UINT, carg, "type", "rss");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_memory_peak:", 17))
				{
					i += 17;
					uint64_t vl = atoll(tmp+i);
					metric_add_labels("redis_used_memory_bytes", &vl, DATATYPE_UINT, carg, "type", "peak");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_memory_lua:", 16))
				{
					i += 16;
					uint64_t vl = atoll(tmp+i);
					metric_add_labels("redis_used_memory_bytes", &vl, DATATYPE_UINT, carg, "type", "lua");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "total_system_memory:", 20))
				{
					i += 20;
					uint64_t vl = atoll(tmp+i);
					metric_add_auto("redis_total_system_memory_bytes", &vl, DATATYPE_UINT, carg);
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "maxmemory:", 10))
				{
					i += 10;
					uint64_t vl = atoll(tmp+i);
					metric_add_auto("redis_maxmemory_bytes", &vl, DATATYPE_UINT, carg);
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "mem_fragmentation_ratio:", 24))
				{
					i += 24;
					double dl = atof(tmp+i);
					metric_add_auto("redis_mem_fragmentation_ratio", &dl, DATATYPE_DOUBLE, carg);
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "maxmemory_policy:", 17))
				{
					i += 17;
					char policy[64];
					size_t psize = strcspn(tmp+i, "\r\n");
					size_t policy_copy = psize < (sizeof(policy) - 1) ? psize : (sizeof(policy) - 1);
					strlcpy(policy, tmp+i, policy_copy + 1);
					uint64_t okval = 1;
					metric_add_labels("redis_maxmemory_policy", &okval, DATATYPE_UINT, carg, "policy", policy);
					i += strcspn(tmp+i, "\n");
				}
			}
		}
		else if (i + 4 <= remain && !strncmp(tmp + i, " CPU", 4))
		{
			i += 4;
			for (; i < remain && tmp[i] != '#'; i++)
			{
				if (!strncmp(tmp+i, "used_cpu_sys:", 13))
				{
					i += 13;
					double dl = atof(tmp+i);
					metric_add_labels("redis_cpu_seconds_total", &dl, DATATYPE_DOUBLE, carg, "type", "sys");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_cpu_user:", 14))
				{
					i += 14;
					double dl = atof(tmp+i);
					metric_add_labels("redis_cpu_seconds_total", &dl, DATATYPE_DOUBLE, carg, "type", "user");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_cpu_sys_children:", 22))
				{
					i += 22;
					double dl = atof(tmp+i);
					metric_add_labels("redis_cpu_seconds_total", &dl, DATATYPE_DOUBLE, carg, "type", "sys_children");
					i += strcspn(tmp+i, "\n");
				}
				else if (!strncmp(tmp+i, "used_cpu_user_children:", 23))
				{
					i += 23;
					double dl = atof(tmp+i);
					metric_add_labels("redis_cpu_seconds_total", &dl, DATATYPE_DOUBLE, carg, "type", "user_children");
					i += strcspn(tmp+i, "\n");
				}
			}
		}
		else if (i + 4 <= remain && !strncmp(tmp + i, " Errorstats", 4))
		{
//# Errorstats
//errorstat_CLUSTERDOWN:count=1653679
			i += 4;
			for (; i < remain && tmp[i] != '#'; i++)
			{
				if (!strncmp(tmp+i, "errorstat_", 10))
				{
					i += 10;
					uint64_t i_pre = i;
					char label[REDIS_NAME_SIZE];

					uint64_t size_counter = strcspn(tmp + i_pre, "=");
					i += size_counter + 1;
					size_t label_copy = size_counter < (sizeof(label) - 1) ? size_counter : (sizeof(label) - 1);
					strlcpy(label, tmp + i_pre, label_copy + 1);

					double dl = atof(tmp+i);
					metric_add_labels("redis_errors_total", &dl, DATATYPE_DOUBLE, carg, "stat", label);
					i += strcspn(tmp+i, "\n");
				}
			}
		}
		else if (i + 13 <= remain && !strncmp(tmp + i, " Commandstats", 13))
		{
			char cmdname[REDIS_NAME_SIZE];
			char *tmp2 = tmp+i+13;
			char *tmp3;
			while (tmp2 && *tmp2 != '#' && tmp2 < end)
			{
				tmp2 = strstr(tmp2, "cmdstat_");
				if (!tmp2)
					break;

				tmp2 += 8;
				tmp3 = strstr(tmp2, ":");
				if (!tmp3)
					break;
				size_t cmd_copy = (size_t)(tmp3 - tmp2);
				if (cmd_copy > sizeof(cmdname) - 1)
					cmd_copy = sizeof(cmdname) - 1;
				strlcpy(cmdname, tmp2, cmd_copy + 1);
				tmp2 = strstr(tmp2, "calls=");
				if(!tmp2)
					break;
				tmp2 = tmp2+6;
				uint64_t calls = atoll(tmp2);
				tmp2 = strstr(tmp2, "usec=");
				if (!tmp2)
					break;

				tmp2 += 5;
				uint64_t usec = atoll(tmp2);

				tmp2 = strstr(tmp2, "usec_per_call=");
				if (!tmp2)
					break;

				tmp2 += 14;
				double usec_per_call = atof(tmp2);

				tmp2 = strstr(tmp2, "\n");
				if (!tmp2)
					break;

				for (; tmp2 && ((*tmp2 == '\n')||(*tmp2 == '\r')); tmp2++);
				if (!tmp2 || tmp2 >= end)
					break;

				double duration_seconds = (double)usec / 1000000.0;
				double duration_per_call = usec_per_call / 1000000.0;
				metric_add_labels("redis_cmdstat_calls_total", &calls, DATATYPE_UINT, carg, "cmd", cmdname);
				metric_add_labels("redis_cmdstat_duration_seconds_total", &duration_seconds, DATATYPE_DOUBLE, carg, "cmd", cmdname);
				metric_add_labels("redis_cmdstat_duration_seconds", &duration_per_call, DATATYPE_DOUBLE, carg, "cmd", cmdname);
			}
			if (tmp2 && tmp2 < end)
				i = (uint64_t)(tmp2 - tmp);
			else
				break;
		}
		else if (i + 9 <= remain && !strncmp(tmp + i, " Keyspace", 9))
		{
			char dbname[REDIS_NAME_SIZE];
			char *tmp2 = tmp+i+9;
			char *tmp3;
			while (tmp2 && tmp2 < end)
			{
				tmp2 = strstr(tmp2, "db");
				if (!tmp2)
					break;

				tmp3 = strstr(tmp2, ":");
				if (!tmp3)
					break;
				size_t db_copy = (size_t)(tmp3 - tmp2);
				if (db_copy > sizeof(dbname) - 1)
					db_copy = sizeof(dbname) - 1;
				strlcpy(dbname, tmp2, db_copy + 1);

				tmp2 = strstr(tmp2, "keys=");
				if(!tmp2)
					break;
				tmp2 = tmp2+5;
				uint64_t keys = atoll(tmp2);

				tmp2 = strstr(tmp2, "expires=");
				if (!tmp2)
					break;
				tmp2 += 8;
				uint64_t expires = atoll(tmp2);

				tmp2 = strstr(tmp2, "avg_ttl=");
				if (!tmp2)
					break;
				tmp2 += 8;
				uint64_t avg_ttl = atoll(tmp2);
				double avg_ttl_seconds = avg_ttl / 1000.0;

				metric_add_labels("redis_keys", &keys, DATATYPE_UINT, carg, "db", dbname);
				metric_add_labels("redis_expires", &expires, DATATYPE_UINT, carg, "db", dbname);
				metric_add_labels("redis_avg_ttl_seconds", &avg_ttl_seconds, DATATYPE_DOUBLE, carg, "db", dbname);

				for (; tmp2 && ((*tmp2 == '\n')||(*tmp2 == '\r')); tmp2++);
				if (!tmp2 || tmp2 >= end)
					break;
			}
			if (tmp2 && tmp2 < end)
				i = (uint64_t)(tmp2 - tmp);
			else
				break;
		}
		else
		{
			char mname[REDIS_NAME_SIZE];
			strlcpy(mname, "redis_", 7);
			for (; i < remain && tmp[i] != '#'; i++)
			{
				is = strcspn(tmp+i, ":");
				if (!is)
					return;

				size_t metric_copy = is < (REDIS_NAME_SIZE - 7) ? is : (REDIS_NAME_SIZE - 7);
				strlcpy(mname+6, tmp+i, metric_copy + 1);
				if (!metric_name_validator(mname, is))
				{
					is = strcspn(tmp+i, "\n");
					i += is;
					continue;
				}
				i += is + 1;

				is = strcspn(tmp+i, "\r\n");
				size_t mval_copy = is < (sizeof(mval) - 1) ? is : (sizeof(mval) - 1);
				strlcpy(mval, tmp+i, mval_copy + 1);
				type = DATATYPE_UINT;
				
				for (ys=0; ys<is; ys++)
				{
					if (mval[ys] == '.' && type == DATATYPE_UINT)
						type = DATATYPE_DOUBLE;
					else if (mval[ys] == '.' && type != DATATYPE_UINT)
					{
						type = -1;
						break;
					}
					else if (!isdigit(mval[ys]))
					{
						type = -1;

						// character metric, check for master status
						if(!strncmp(mname, "redis_role", 10) && !strncmp(mval, "master", 6))
						{
							metric_add_labels("redis_role", &val, DATATYPE_INT, carg, "role", "master");
							metric_add_labels("redis_role", &nval, DATATYPE_INT, carg, "role", "slave");
						}
						else if (!strncmp(mname, "redis_role", 10) && !strncmp(mval, "slave", 5))
						{
							metric_add_labels("redis_role", &nval, DATATYPE_INT, carg, "role", "master");
							metric_add_labels("redis_role", &val, DATATYPE_INT, carg, "role", "slave");
						}

						// check for link status
						if(!strncmp(mname, "redis_master_link_status", 24) && !strncmp(mval, "up", 2))
						{
							metric_add_labels("redis_master_link_status", &val, DATATYPE_INT, carg, "status", "up");
							metric_add_labels("redis_master_link_status", &nval, DATATYPE_INT, carg, "status", "down");
						}
						else if (!strncmp(mname, "redis_master_link_status", 24) && strncmp(mval, "up", 2))
						{
							metric_add_labels("redis_master_link_status", &nval, DATATYPE_INT, carg, "status", "up");
							metric_add_labels("redis_master_link_status", &val, DATATYPE_INT, carg, "status", "down");
						}

						// check for signed
						if (mval[ys] == '-')
						{
							int64_t ivl = atoll(mval);
							metric_add_auto(mname, &ivl, DATATYPE_INT, carg);
						}

						break;
					}
				}

				i += is;
				size_t skip = strspn(tmp+i, "\r\n \t");
				if (skip)
					i += skip - 1;

				if (type == -1)
					continue;

				if (type == DATATYPE_UINT)
				{
					uint64_t vl = atoll(mval);
					namespace_metric_family_set(NULL, carg, mname, METRIC_TYPE_GAUGE, "Redis INFO field exported as a numeric value.");
					metric_add_auto(mname, &vl, DATATYPE_UINT, carg);
				}
				else if (type == DATATYPE_DOUBLE)
				{
					double dl = strtod(mval, NULL);
					namespace_metric_family_set(NULL, carg, mname, METRIC_TYPE_GAUGE, "Redis INFO field exported as a numeric value.");
					metric_add_auto(mname, &dl, DATATYPE_DOUBLE, carg);
				}
			}
		}
	}

	redis_queries(NULL, 0, carg);

	carg->parser_status = 1;
}

int8_t redis_validator(context_arg *carg, char *data, size_t size)
{
	char *ret = strstr(data, "Keyspace");
	if (ret)
		return 1;
	else
		return 0;
}

void redis_cluster_handler(char *metrics, size_t size, context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "redis_cluster_state", METRIC_TYPE_GAUGE, "Redis cluster state flag.");

	char *tmp;
	tmp = strstr(metrics, "cluster_state");
	if (!tmp)
		return;

	uint64_t ok = 1;
	uint64_t fail = 0;
	uint64_t msize;
	uint64_t fsize;
	int64_t mval;

	char mname[REDIS_NAME_SIZE];
	if (!strncmp(tmp, "cluster_state:ok", 16))
		metric_add_auto("redis_cluster_state", &ok, DATATYPE_UINT, carg);
	else
		metric_add_auto("redis_cluster_state", &fail, DATATYPE_UINT, carg);

	uint64_t i = 100;
	strlcpy(mname, "redis_", 7);
	while ((tmp - metrics < size-4) && (i--))
	{
		//printf("%zu <= %zu\n", tmp - metrics, size-4);
		tmp += strcspn(tmp, "\r\n");
		tmp += strspn(tmp, "\r\n");
		msize = strcspn(tmp, ":");
		fsize = msize+1 > REDIS_NAME_SIZE-6 ? REDIS_NAME_SIZE-6 : msize+1;
		strlcpy(mname+6, tmp, fsize);
		metric_name_normalizer(mname, 5+fsize);

		tmp += msize;
		tmp += strspn(tmp, ": ");
		mval = strtoll(tmp, &tmp, 10);

		namespace_metric_family_set(NULL, carg, mname, METRIC_TYPE_GAUGE, "Redis CLUSTER INFO field exported as a numeric value.");
		metric_add_auto(mname, &mval, DATATYPE_INT, carg);
		//printf("%s(%u),%s: %d\n", mname, fsize, mname, mval);
	}

	carg->parser_status = 1;
}

int8_t redis_cluster_validator(context_arg *carg, char *data, size_t size)
{
	if (strncmp(data, "+OK", 3))
	{
		return 0;
	}
	carg->parser_status = 1;

	uint64_t body_size;
	char *tmp;
	uint64_t expect_size = strtoull(data+6, &tmp, 10);

	tmp += strspn(tmp, "\r\n");

	body_size = size - (tmp - data);
	//printf("expect: %u, body: %u\n", expect_size, body_size);
	
	return body_size >= expect_size;
}

void redis_memory_stat_handler(char *metrics, size_t size, context_arg *carg)
{
	char field[REDIS_NAME_SIZE];
	char metric_name[REDIS_NAME_SIZE];
	strlcpy(metric_name, "redis_memory_", REDIS_NAME_SIZE);
	int64_t metric_data;

	char *tmp = strstr(metrics, "\r\n");
	if (!tmp)
		return;

	uint64_t i = tmp - metrics + 2;
	size -= i;

	for (; i < size; i++)
	{
		*field = 0;
		uint64_t field_size = str_get_next(tmp, field, REDIS_NAME_SIZE, "\r\n", &i);
		if (field[0] == '$')
			continue;
		if (field[0] == 0)
			continue;
		if (field[0] == ':')
		{
			metric_data = strtoll(field + 1, NULL, 10);
			//printf("metric: '%s', data: %u\n", metric_name, metric_data);
			namespace_metric_family_set(NULL, carg, metric_name, METRIC_TYPE_GAUGE, "Redis MEMORY STATS field exported as a numeric value.");
			metric_add_auto(metric_name, &metric_data, DATATYPE_INT, carg);
		}
		else
		{
			metric_name_normalizer(field, field_size);
			strlcpy(metric_name + 13, field, REDIS_NAME_SIZE - 13);
		}
		//printf("field:\n'%s', %u/%u\n", field, i, size);
	}

	carg->parser_status = 1;
}

int8_t redis_memory_stat_validator(context_arg *carg, char *data, size_t size)
{
	if (data[0] == '*')
		return 1;

	return 0;
}

void redis_latency_stat_handler(char *metrics, size_t size, context_arg *carg)
{
	namespace_metric_family_set(NULL, carg, "redis_latency_stat_seconds", METRIC_TYPE_GAUGE,
		"Redis LATENCY LATEST statistic (ms converted to seconds).");

	char field[REDIS_NAME_SIZE];
	char indicator[REDIS_NAME_SIZE];
	char metric_name[REDIS_NAME_SIZE];
	strlcpy(metric_name, "redis_latency_stat_seconds", REDIS_NAME_SIZE);
	uint64_t arg = 0;

	char *tmp = strstr(metrics, "\r\n");
	if (!tmp)
		return;

	uint64_t i = tmp - metrics + 2;
	size -= i;

	for (; i < size; i++)
	{
		*field = 0;
		str_get_next(tmp, field, REDIS_NAME_SIZE, "\r\n", &i);
		carglog(carg, L_DEBUG, "redis latency field:\n'%s', %"u64"\n", field, i);
		if (field[0] == '$')
			continue;
		if (field[0] == 0)
			continue;
		if (field[0] == '*')
			continue;
		if (field[0] == ':')
		{
			if (arg == 1)
			{
				double seconds = strtoll(field + 1, NULL, 10) / 1000.0;
				carglog(carg, L_DEBUG, "metric: '%s', indicator: '%s', data: %f\n", metric_name, indicator, seconds);
				metric_add_labels(metric_name, &seconds, DATATYPE_DOUBLE, carg, "operation", indicator);
			}
			++arg;
		}
		else
		{
			strlcpy(indicator, field, REDIS_NAME_SIZE);
			carglog(carg, L_DEBUG, "indicator: %s\n", indicator);
			arg = 0;
		}
	}

	carg->parser_status = 1;
}

int8_t redis_latency_stat_validator(context_arg *carg, char *data, size_t size)
{
	if (data[0] == '*')
		return 1;

	return 0;
}

string* redis_parser_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	char* query = malloc(1000);
	if (hi->pass)
		snprintf(query, 1000, "AUTH %s\r\nINFO ALL\r\n", hi->pass);
	else
		snprintf(query, 1000, "INFO ALL\r\n");

	return string_init_add_auto(query);
}

string* redis_parser_memory_stat_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	char* query = malloc(1000);
	if (hi->pass)
		snprintf(query, 1000, "AUTH %s\r\nMEMORY STATS\r\n", hi->pass);
	else
		snprintf(query, 1000, "MEMORY STATS\r\n");

	return string_init_add_auto(query);
}

string* redis_parser_latency_stat_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	char* query = malloc(1000);
	if (hi->pass)
		snprintf(query, 1000, "AUTH %s\r\nLATENCY LATEST\r\n", hi->pass);
	else
		snprintf(query, 1000, "LATENCY LATEST\r\n");

	return string_init_add_auto(query);
}

string* redis_parser_cluster_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	char* query = malloc(1000);
	if (hi->pass)
		snprintf(query, 1000, "AUTH %s\r\nCLUSTER INFO\r\n", hi->pass);
	else
		snprintf(query, 1000, "CLUSTER INFO\n");

	return string_init_add_auto(query);
}

string* redis_parser_ping_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	char* query = malloc(1000);
	if (hi->pass)
		snprintf(query, 1000, "AUTH %s\r\nPING\r\n", hi->pass);
	else
		snprintf(query, 1000, "PING\r\n");

	return string_init_add_auto(query);
}

void redis_parser_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("redis");
	actx->handlers = 4;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->handler[0].name = redis_handler;
	actx->handler[0].validator = redis_validator;
	actx->handler[0].mesg_func = redis_parser_mesg;
	strlcpy(actx->handler[0].key,"redis", 255);
	actx->handler[1].name = redis_cluster_handler;
	actx->handler[1].validator = redis_cluster_validator;
	actx->handler[1].mesg_func = redis_parser_cluster_mesg;
	strlcpy(actx->handler[1].key,"redis_cluster", 255);
	actx->handler[2].name = redis_memory_stat_handler;
	actx->handler[2].validator = redis_memory_stat_validator;
	actx->handler[2].mesg_func = redis_parser_memory_stat_mesg;
	strlcpy(actx->handler[2].key,"redis_memory_stat", 255);
	actx->handler[3].name = redis_latency_stat_handler;
	actx->handler[3].validator = redis_latency_stat_validator;
	actx->handler[3].mesg_func = redis_parser_latency_stat_mesg;
	strlcpy(actx->handler[3].key,"redis_latency_stat", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}

void redis_parser_ping_push()
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	actx->key = strdup("redis_ping");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler)*actx->handlers);
	actx->handler[0].name = redis_queries;
	actx->handler[0].validator = redis_validator;
	actx->handler[0].mesg_func = redis_parser_ping_mesg;
	strlcpy(actx->handler[0].key,"redis", 255);

	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
