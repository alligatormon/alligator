#include "main.h"
#include "cluster/type.h"
#include "events/context_arg.h"
#include "common/selector.h"
#include "metric/metrictree.h"
#include "metric/labels.h"
#include "common/logs.h"
#include "metric/metric_types.h"
#include "common/numeric.h"
#include "cluster/get.h"
#include "cluster/type.h"
#include <inttypes.h>
#include <string.h>
void cluster_replica_handler(char *data, size_t size, context_arg *carg);

void cluster_generate_labels(void *funcarg, void* arg)
{
	labels_container *labelscont = arg;
	if (!labelscont)
		return;

	string *res = funcarg;

	string_cat(res, labelscont->key, strlen(labelscont->key));
	string_cat(res, labelscont->key, strlen(labelscont->key));
}

void alligator_labels_serialize_to_replication(void *funcarg, void *arg)
{
	labels_container *labelscont = arg;
	string *str = funcarg;

	if (labelscont && labelscont->name && labelscont->key)
	{
		string_cat(str, labelscont->name, strlen(labelscont->name));
		string_cat(str, "=", 1);
		string_cat(str, labelscont->key, strlen(labelscont->key));
		string_cat(str, "\t", 1);
	}
}

uint8_t cluster_pass(context_arg *carg, char *name, alligator_ht *lbl, void* value, int8_t type, uint64_t dt_type, int64_t sample_ts_ms, uint8_t sample_ts_set)
{
	if (!carg)
		return 0;

	if (!carg->cluster)
		return 0;

	if (!carg->instance)
		return 0;

	cluster_node* cn = get_cluster_node_from_carg(carg);
	if (!cn)
	{
		carglog(carg, L_ERROR, "No cluster with name %s\n", carg->cluster);
		return 0;
	}

	if (cn->type == CLUSER_TYPE_SHAREDLOCK)
		return 0;

	if (!cn->servers_size)
		return 0;

	string *hash_str = maglev_key_make(cn, name, lbl);
	cluster_server_oplog *srvoplog = maglev_lookup_node(&cn->m_maglev_hash, hash_str->s, hash_str->l);
	if (!srvoplog)
	{
		string_free(hash_str);
		return 0;
	}

	carglog(carg, L_DEBUG, "cluster_pass metric name '%s', hash '%s', rf %"PRIu64", isme: %d\n", name, hash_str->s, cn->replica_factor, srvoplog->is_me);

	string_free(hash_str);

	uint8_t retcode = 1;
	uint64_t i = 0;
	char namespacename[255];
	if (srvoplog->is_me)
	{
		retcode = 0;
		i = 1;
	}
	string *oplog = string_new();

	for (; i < cn->replica_factor; i++)
	{
		string_null(oplog);
		uint64_t current_index = (srvoplog->index + i) % cn->servers_size;
		if (i) // replica
		{
			string_cat(oplog, "replica", 7);
			string_cat(oplog, "\t", 1);
			string_cat(oplog, srvoplog->name, strlen(srvoplog->name));
			string_cat(oplog, "\t", 1);
			carglog(carg, L_DEBUG, "\tcluster_pass pass metric to replica:%s with master:%s\n", cn->servers[current_index].name, srvoplog->name);
		}
		else
		{
			carglog(carg, L_DEBUG, "\tcluster_pass pass metric to primary:%s\n", cn->servers[current_index].name);
			string_cat(oplog, "primary", 7);
			string_cat(oplog, "\t", 1);
		}


		if (cn->servers[current_index].is_me) {
			if (i) {
				size_t cur = strlcpy(namespacename, cn->name, sizeof(namespacename));
				size_t remain = cur < sizeof(namespacename) ? sizeof(namespacename) - cur : 0;
				if (remain > 0) {
					strlcpy(namespacename + cur, ":", remain);
					cur = strnlen(namespacename, sizeof(namespacename));
					remain = cur < sizeof(namespacename) ? sizeof(namespacename) - cur : 0;
					if (remain > 0)
						strlcpy(namespacename + cur, srvoplog->name, remain);
				}

				carg->namespace = namespacename;
			}

			carglog(carg, L_DEBUG, "cluster: this instance owns namespace '%s'\n", carg->namespace);

			alligator_ht *hash = labels_dup(lbl);
			if (dt_type == METRIC_TYPE_COUNTER || dt_type == METRIC_TYPE_HISTOGRAM)
				metric_update_ts(name, hash, value, type, carg, sample_ts_ms, sample_ts_set);
			else
				metric_add_ttl_ts(name, hash, value, type, carg, NULL, -1, sample_ts_ms, sample_ts_set);

			metric_number mn;
			if (type == DATATYPE_INT)
			{
				mn.kind = METRIC_NUMBER_INT;
				mn.i = *(int64_t *)value;
			}
			else if (type == DATATYPE_UINT)
			{
				mn.kind = METRIC_NUMBER_UINT;
				mn.u = *(uint64_t *)value;
			}
			else
			{
				mn.kind = METRIC_NUMBER_DOUBLE;
				mn.d = *(double *)value;
			}
			char value_buf[METRIC_NUMBER_MAX_TEXT];
			metric_number_format(value_buf, sizeof(value_buf), &mn);
			carglog(carg, L_DEBUG, "\t\tcluster_pass metric add %s:%s:%d to namespace '%s'\n", name, value_buf, type, carg->namespace);
			carg->namespace = NULL;
		}
		else {
			string_cat(oplog, name, strlen(name));
			string_cat(oplog, "\t", 1);
			alligator_ht_foreach_arg(lbl, alligator_labels_serialize_to_replication, oplog);
			string_cat(oplog, "\t", 1);
			string_number(oplog, value, type);
			string_cat(oplog, "\t", 1);
			string_number(oplog, &dt_type, DATATYPE_UINT);
			/* Optional trailing sample timestamp fields. Older readers stop
			   after dt_type and therefore safely ignore them. */
			string_cat(oplog, "\t", 1);
			uint64_t ts_set = sample_ts_set ? 1 : 0;
			string_number(oplog, &ts_set, DATATYPE_UINT);
			string_cat(oplog, "\t", 1);
			string_number(oplog, &sample_ts_ms, DATATYPE_INT);
			/* Trailing datatype keeps DOUBLE 2.0 from arriving as INT on the
			   peer. Older readers stop after dt_type and ignore all of this. */
			string_cat(oplog, "\t", 1);
			uint64_t wire_datatype = (uint64_t)(uint8_t)type;
			string_number(oplog, &wire_datatype, DATATYPE_UINT);
			string_cat(oplog, "\n", 1);
			{
				cluster_server_oplog *peer = &cn->servers[current_index];
				int inserted;

				carglog(carg, L_DEBUG, "\t\tcluster_pass pass metric '%s' to [%"PRIu64"]: %s\n",
					oplog->s, current_index, peer->name);
				inserted = oplog_record_insert(peer->oprec, oplog);
				if (inserted >= 0) {
					__atomic_fetch_add(&peer->stat_enqueued, 1, __ATOMIC_RELAXED);
					if (inserted > 0) {
						__atomic_fetch_add(&peer->stat_overflow, 1, __ATOMIC_RELAXED);
						carglog(carg, L_DEBUG, "cluster oplog overflow cluster=%s peer=%s (dropped 1 oldest entry)\n",
							cn->name, peer->name);
					}
				}
			}
		}
	}
	string_free(oplog);

	return retcode;
}
