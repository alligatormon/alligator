#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include "common/selector.h"
#include "common/numeric.h"
#include "common/validator.h"
#include "metric/namespace.h"
#include "metric/labels.h"
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "query/type.h"
#include "common/logs.h"
#include "metric/metric_types.h"
#include "main.h"
#define ROW_LEN 8192
#define LABEL_LEN 4096
#define CLUSTER_HANDLER_REPLICATYPE 0
#define CLUSTER_HANDLER_SERVER 1
#define CLUSTER_HANDLER_DATA 2
#define MAX_METRIC_NAME_SIZE 1024

void cluster_sync_handler(char *metrics, size_t size, context_arg *carg)
{
	/* Never %s the payload: a full oplog ring is multi‑MB. */
	carglog(carg, L_DEBUG, "cluster_sync_handler: key=%s size=%zu\n",
		carg && carg->key ? carg->key : "-", size);

	char field[LABEL_LEN];
	char replica[LABEL_LEN];
	char data[LABEL_LEN];
	cluster_node* cn = carg ? carg->cluster_node : NULL;
	cluster_server_oplog *srvoplog = carg ? carg->data : NULL;
	r_time time_now = setrtime();
	uint64_t applied = 0;
	char namespacename[255];

	if (!carg || !cn || !metrics)
		return;
	carg->namespace = NULL;
	if (srvoplog)
		srvoplog->ttl = time_now.sec + 60;

	for (uint64_t i = 0; i < size; i++)
	{
		uint8_t cluster_type = CLUSTER_HANDLER_REPLICATYPE;
		uint64_t line_len = str_get_next(metrics, field, LABEL_LEN, "\n", &i);
		uint8_t is_primary = 0;
		char metric_name[MAX_METRIC_NAME_SIZE], label_name[MAX_METRIC_NAME_SIZE], label_key[MAX_METRIC_NAME_SIZE];
		*metric_name = 0;
		*replica = 0;
		uint8_t next_is_value = 0;
		uint8_t value_seen = 0;
		uint8_t lbl_consumed = 0;
		char value_token[128];
		*value_token = 0;
		uint8_t have_dt = 0;
		uint8_t dt_type = 0;
		uint8_t ts_stage = 0;
		uint8_t ts_ms_stage = 0;
		uint8_t datatype_stage = 0;
		uint8_t wire_datatype = 0;
		uint8_t sample_ts_set = 0;
		int64_t sample_ts_ms = 0;
		alligator_ht *lbl;

		/* Truncated copy cannot be parsed safely (type/value would be wrong). */
		if (line_len >= LABEL_LEN - 1) {
			carglog(carg, L_WARN,
				"cluster_sync_handler: skip oversized line (%" PRIu64 " bytes, limit %d)\n",
				line_len, LABEL_LEN - 1);
			continue;
		}
		if (!line_len)
			continue;

		lbl = alligator_ht_init(NULL);
		if (!lbl)
			continue;

		for (uint64_t j = 0; j < line_len; j++)
		{
			str_get_next(field, data, LABEL_LEN, "\t", &j);

			if (cluster_type == CLUSTER_HANDLER_REPLICATYPE)
			{
				if (!strcmp(data, "replica"))
				{
					cluster_type = CLUSTER_HANDLER_SERVER;
				}
				else
				{
					cluster_type = CLUSTER_HANDLER_DATA;
					is_primary = 1;
				}
			}
			else if (cluster_type == CLUSTER_HANDLER_SERVER)
			{
				strlcpy(replica, data, LABEL_LEN);
				cluster_type = CLUSTER_HANDLER_DATA;

				if (!is_primary && cn->name) {
					uint16_t cur = strlcpy(namespacename, cn->name, 255);
					size_t remain = cur < sizeof(namespacename) ? sizeof(namespacename) - cur : 0;
					if (remain > 0) {
						strlcpy(namespacename + cur, ":", remain);
						cur = strnlen(namespacename, sizeof(namespacename));
						remain = cur < sizeof(namespacename) ? sizeof(namespacename) - cur : 0;
						if (remain > 0)
							strlcpy(namespacename + cur, replica, remain);
					}
					carg->namespace = namespacename;
				}
			}
			else if (cluster_type == CLUSTER_HANDLER_DATA)
			{
				if (!*metric_name)
					strlcpy(metric_name, data, MAX_METRIC_NAME_SIZE);
				/* Labels only before the empty value separator. Once the
				   value is seen, later bare tokens are dt_type / ts_set /
				   ts_ms / wire_datatype — never labels. The old
				   `j != line_len` guard still let non-final trailing `0`
				   fields fall into the label branch, and str_get_next
				   leaves the previous value's bytes after the new NUL, so
				   a field "0" became label 0="<suffix of prior value>". */
				else if (!value_seen && !next_is_value) {
					if (!*data) {
						next_is_value = 1;
						continue; // two tabs before value
					}

					char *eq = strchr(data, '=');
					if (!eq) {
						carglog(carg, L_WARN,
							"cluster_sync_handler: skip non-label token '%s' before value for '%s'\n",
							data, metric_name[0] ? metric_name : "?");
						continue;
					}
					size_t sep = (size_t)(eq - data);
					if (sep >= MAX_METRIC_NAME_SIZE)
						sep = MAX_METRIC_NAME_SIZE - 1;
					strlcpy(label_name, data, sep + 1);
					strlcpy(label_key, eq + 1, MAX_METRIC_NAME_SIZE);
					if (!metric_name_validator(label_name, sep)) {
						carglog(carg, L_WARN,
							"cluster_sync_handler: skip invalid label name '%s' for '%s'\n",
							label_name, metric_name[0] ? metric_name : "?");
						continue;
					}
					labels_hash_insert_nocache(lbl, label_name, label_key);
				}
				else if (next_is_value) {
					next_is_value = 0;
					strlcpy(value_token, data, sizeof(value_token));
					value_seen = 1;
				}
				else if (!have_dt) {
					dt_type = (uint8_t)atoi(data);
					have_dt = 1;
				}
				else if (!ts_stage) {
					/* Optional trailing replicate fields: ts_set, ts_ms,
					   datatype. Legacy producers stop after dt_type. */
					sample_ts_set = atoi(data) ? 1 : 0;
					ts_stage = 1;
				}
				else if (!ts_ms_stage) {
					char *end = NULL;
					long long v = strtoll(data, &end, 10);
					if (end == data)
						continue;
					sample_ts_ms = (int64_t)v;
					ts_ms_stage = 1;
				}
				else if (!datatype_stage) {
					int dt = atoi(data);
					if (dt == DATATYPE_INT || dt == DATATYPE_UINT || dt == DATATYPE_DOUBLE)
					{
						wire_datatype = (uint8_t)dt;
						datatype_stage = 1;
					}
				}
			}
		}

		/* Apply once the full record has been read (legacy rows without the
		   trailing timestamp fields are applied here as well). */
		if (!lbl_consumed && value_seen && have_dt && *metric_name)
		{
			metric_number mn;
			if (!metric_number_parse(value_token, strlen(value_token), &mn))
			{
				carglog(carg, L_WARN,
					"cluster_sync_handler: invalid value '%s' for '%s', skip\n",
					value_token, metric_name);
			}
			else
			{
				int8_t datatype = metric_number_datatype(&mn);
				int64_t iv = 0;
				uint64_t uv = 0;
				double dv = 0.0;
				void *value_ptr = datatype == DATATYPE_INT ? (void *)&mn.i
				                : datatype == DATATYPE_UINT ? (void *)&mn.u
				                : (void *)&mn.d;
				/* Prefer the producer's datatype: "2" may have been a
				   DOUBLE 2.0 that formats without a fractional part. */
				if (datatype_stage)
				{
					if (wire_datatype == DATATYPE_DOUBLE)
					{
						dv = metric_number_to_double(&mn);
						datatype = DATATYPE_DOUBLE;
						value_ptr = &dv;
					}
					else if (wire_datatype == DATATYPE_UINT)
					{
						int ok = 0;
						uv = metric_number_to_uint64(&mn, &ok);
						if (ok)
						{
							datatype = DATATYPE_UINT;
							value_ptr = &uv;
						}
					}
					else if (wire_datatype == DATATYPE_INT)
					{
						int ok = 0;
						iv = metric_number_to_int64(&mn, &ok);
						if (ok)
						{
							datatype = DATATYPE_INT;
							value_ptr = &iv;
						}
					}
				}
				if (dt_type == METRIC_TYPE_COUNTER || dt_type == METRIC_TYPE_HISTOGRAM)
					metric_update_ts(metric_name, lbl, value_ptr, datatype, carg, sample_ts_ms, sample_ts_set);
				else
					metric_add_ttl_ts(metric_name, lbl, value_ptr, datatype, carg, NULL, -1, sample_ts_ms, sample_ts_set);
				lbl_consumed = 1;
				++applied;

				char vbuf[METRIC_NUMBER_MAX_TEXT];
				metric_number_format(vbuf, sizeof(vbuf), &mn);
				carglog(carg, L_DEBUG, "\t\t\treplication metric add/update(%u) %s:%s to namespace '%s'\n", dt_type, metric_name, vbuf, carg->namespace);
			}
		}
		if (!lbl_consumed)
			labels_hash_free(lbl);
		/* namespacename is stack-local; never leave it on the long-lived sync carg. */
		carg->namespace = NULL;
	}
	if (applied && srvoplog)
		__atomic_fetch_add(&srvoplog->stat_applied, applied, __ATOMIC_RELAXED);
	carg->namespace = NULL;
	carg->parser_status = 1;
}

void cluster_aggregate_sync_handler(char *metrics, size_t size, context_arg *carg)
{
	uint8_t locked = 0;
	char instance[ROW_LEN];
	uint64_t settime;
	uint64_t ttl;
	char *tmp = metrics;
	size_t instance_size;
	size_t copy_size;
	r_time time_now = setrtime();

	tmp = strstr(tmp, "locked:");
	if (!tmp)
		return;
	locked = strtod(tmp + 7, &tmp);

	tmp = strstr(tmp, "instance:");
	if (!tmp)
		return;
	instance_size = strcspn(tmp + 9, "\t");
	copy_size = instance_size < sizeof(instance) - 1 ? instance_size : sizeof(instance) - 1;
	memcpy(instance, tmp + 9, copy_size);
	instance[copy_size] = 0;
	tmp += 9 + instance_size;

	tmp = strstr(tmp, "settime:");
	if (!tmp)
		return;
	settime = strtoull(tmp + 8, &tmp, 10);

	tmp = strstr(tmp, "ttl:");
	if (!tmp)
		return;
	ttl = strtoull(tmp + 4, &tmp, 10);

	carglog(carg, L_DEBUG, "locked: %"PRIu8", instance: %s, settime: %"PRIu64", ttl: %"PRIu64"\n", locked, instance, settime, ttl);

	uint64_t okval = 1;
	cluster_node *cn = carg->data;

	if (ttl < time_now.sec)
	{
		okval = 0;
		metric_add_labels2("alligator_cluster_primary_server", &okval, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
		metric_add_labels2("alligator_cluster_primary_ttl", &ttl, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
		metric_add_labels2("alligator_cluster_primary_settime", &settime, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
		return;
	}

	if (!cn->shared_lock_instance)
		cn->shared_lock_instance = string_new();

	if (string_compare(cn->shared_lock_instance, instance, copy_size) || (settime < cn->shared_lock_set_time))
	{
		string_copy(cn->shared_lock_instance, instance, copy_size);
		carglog(carg, L_DEBUG, "handler set primary %s\n", cn->shared_lock_instance->s);
		cn->shared_lock_set_time = time_now.sec;
		cn->ttl = time_now.sec + 60;
	}
	else
		carglog(carg, L_DEBUG, "set old cluster primary %s to %s\n", cn->shared_lock_instance->s, instance);

	metric_add_labels2("alligator_cluster_primary_server", &okval, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
	metric_add_labels2("alligator_cluster_primary_ttl", &ttl, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
	metric_add_labels2("alligator_cluster_primary_settime", &settime, DATATYPE_UINT, carg, "primary", cn->shared_lock_instance->s, "cluster", cn->name);
	++cn->update_count;
}
