#include "events/context_arg.h"
#include "common/aggregator.h"
#include "common/logs.h"
#include "common/selector.h"
#include "main.h"
#include "resolver/resolver.h"
#include "events/metrics.h"
#include "probe/probe.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

static char *dns_class_name(uint16_t rclass)
{
	if (rclass == DNS_CLASS_IN)
		return "IN";
	if (rclass == DNS_CLASS_CHAOS)
		return "CH";
	if (rclass == DNS_CLASS_HESIOD)
		return "HS";
	return "unknown";
}

// return ttl
uint64_t dns_handler(char *metrics, size_t size, context_arg *carg)
{
	dns_t resp;
	memset(&resp, 0, sizeof(resp));
	carg->parsed = 0;
	carg->dns_usable = 0;
	carg->dns_status_reported = 0;

	uint64_t rr_ttl = 3600;
	const char *dns_end = metrics + size;
	char *status_name = (carg->data && ((char *)carg->data)[0]) ? (char *)carg->data : carg->host;
	char *status_type = carg->rrtype ? carg->rrtype : "A";

	int nparse = dns_unpack(metrics, (int)size, &resp);
	if (nparse < 0 || (size_t)nparse != size) {
		carglog(carg, L_ERROR, "DNS response size mismatch for '%s': parsed %d bytes, expected %zu\n", carg->key, nparse, size);
		alligator_dns_resolution_status_set(carg, status_name, status_type, "IN", "malformed", 0);
		probe_metric_success(carg, 0);
		resolver_oneshot_mark(carg);
		return rr_ttl;
	}

	dns_rr_t* rr = resp.answers;
	uint64_t addr_cnt = 0; /* A/AAAA only: gate oneshot retry */
	uint64_t rr_cnt = 0;   /* successfully parsed RRs → alligator_dns_rr_count */
	if (resp.hdr.transaction_id != carg->packets_id ||
		resp.hdr.qr != DNS_RESPONSE ||
		!probe_rcode_is_valid(probe_from_carg(carg), resp.hdr.rcode)) {

		carglog(carg, L_ERROR, "DNS response header mismatch for '%s': txid=%u qr=%u rcode=%u (expected txid=%u qr=%u valid rcode)\n",
			carg->key, resp.hdr.transaction_id, resp.hdr.qr, resp.hdr.rcode,
			carg->packets_id, DNS_RESPONSE);
		alligator_dns_resolution_status_set(carg, status_name, status_type, "IN",
			resp.hdr.rcode == 3 ? "nxdomain" : (resp.hdr.rcode == 2 ? "servfail" : "invalid"), 0);
		dns_free(&resp);
		probe_metric_success(carg, 0);
		resolver_oneshot_mark(carg);
		return rr_ttl;
	}

	if (resp.hdr.nanswer == 0 && resp.hdr.rcode == 0)
	{
		carglog(carg, L_WARN, "resolve %s: empty answer (txid=%u rcode=%u)\n",
			carg->host, resp.hdr.transaction_id, resp.hdr.rcode);
		dns_free(&resp);
		alligator_dns_resolution_status_set(carg, status_name, status_type, "IN", "empty", 0);
		probe_metric_success(carg, 0);
		resolver_oneshot_mark(carg);
		return rr_ttl;
	}

	if (!resp.hdr.nquestion || !resp.questions[0].name[0]) {
		carglog(carg, L_ERROR, "dns parse '%s': missing question name in response\n", carg->key);
		dns_free(&resp);
		alligator_dns_resolution_status_set(carg, status_name, status_type, "IN", "malformed", 0);
		probe_metric_success(carg, 0);
		resolver_oneshot_mark(carg);
		return rr_ttl;
	}

	char *qname = resp.questions[0].name;
	char *qclass = dns_class_name(resp.questions[0].rclass);
	char *qtype = get_str_by_rrtype(resp.questions[0].rtype);
	if (!qtype)
		qtype = carg->rrtype ? carg->rrtype : "unknown";

	uint64_t val = 1;
	if (carg->resolver) {
		uint64_t period_sec = carg->period ? carg->period / 1000 : (RESOLVER_QUERY_PERIOD_MS / 1000);
		if (period_sec < 1)
			period_sec = 1;
		carg->curr_ttl = period_sec * 3;
	} else {
		carg->curr_ttl = rr_ttl;
	}
	carglog(carg, L_DEBUG, "dns resolved for key '%s', query '%s': %d entries\n", carg->key, qname, resp.hdr.nanswer);
	for (int i = 0; i < resp.hdr.nanswer; ++i, ++rr)
	{
		char *class = dns_class_name(rr->rclass);

		if (!carg->resolver && rr_ttl > rr->ttl) {
			rr_ttl = rr->ttl;
			carg->curr_ttl = rr_ttl;
		}

		carglog(carg, L_TRACE, "\tdns parse '%s', %d answer: class %s, ttl %"PRIu64", type: %d\n", carg->key, i, class, rr_ttl, rr->rtype);
		if (rr->rtype == DNS_TYPE_A) {
			if (rr->datalen == 4) {
				char ipAddress[20];
				uint8_t ipSize = snprintf(ipAddress, 19, "%hhu.%hhu.%hhu.%hhu", rr->data[0], rr->data[1], rr->data[2], rr->data[3]);
				dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, ipAddress, ipSize, rr->ttl);

				carglog(carg, L_TRACE, "\tadd resolved address '%s' with A type to %s->%s\n", carg->key, qname, ipAddress);
				metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", ipAddress, "type", "A", "class", class);
				++rr_cnt;
				++addr_cnt;
			}
		}
		else if (rr->rtype == DNS_TYPE_AAAA) {
			if (rr->datalen == 16) {
				uint8_t *data = (uint8_t*)rr->data;

				char ipAddress[41];
				uint8_t ipSize = snprintf(ipAddress, 40, "%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx", data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7], data[8], data[9], data[10], data[11], data[12], data[13], data[14], data[15]);
				dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, ipAddress, ipSize, rr->ttl);

				carglog(carg, L_TRACE, "\tadd resolved address '%s' with AAAA type to %s->%s\n", carg->key, qname, ipAddress);
				metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", ipAddress, "type", "AAAA", "class", class);
				++rr_cnt;
				++addr_cnt;
			}
		}
		else if (rr->rtype == DNS_TYPE_CNAME) {
			char name[DNS_NAME_MAXLEN];
			int rsize = dns_name_decode_ext(rr->data, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with CNAME type to %s->%s\n", carg->key, qname, name);
			metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "CNAME", "class", class);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_NS) {
			char name[DNS_NAME_MAXLEN];
			int rsize = dns_name_decode_ext(rr->data, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with NS type to %s->%s\n", carg->key, qname, name);
			metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "NS", "class", class);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_PTR) {
			char name[DNS_NAME_MAXLEN];
			int rsize = dns_name_decode_ext(rr->data, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with PTR type to %s->%s\n", carg->key, qname, name);
			metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "PTR", "class", class);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_MX) {
			char name[DNS_NAME_MAXLEN];
			if (rr->datalen < 2)
				continue;
			uint16_t priority_int = ntohs(*(uint16_t*)rr->data);
			char priority[8];
			snprintf(priority, sizeof(priority), "%hu", priority_int);
			int rsize = dns_name_decode_ext(rr->data + 2, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with MX type to %s->%s, priority %s\n", carg->key, qname, name, priority);
			metric_add_labels5("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "MX", "class", class, "priority", priority);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_SOA) {
			char nsname[DNS_NAME_MAXLEN];
			char mxname[DNS_NAME_MAXLEN];
			uint8_t *data = (uint8_t*)rr->data;
			int rsize = 0;
			int64_t serial = 0;
			int64_t refresh = 0;
			int64_t retry = 0;
			int64_t expire = 0;
			int64_t minimum = 0;

			rsize = dns_name_decode_ext((char*)data, metrics, dns_end, nsname);
			if (rsize < 0)
				continue;

			data = data + rsize;
			rsize = dns_name_decode_ext((char*)data, metrics, dns_end, mxname);
			if (rsize < 0)
				continue;

			data = data + rsize;
			if ((size_t)(data - (uint8_t *)rr->data) + 20 > (size_t)rr->datalen ||
			    data + 20 > (uint8_t *)dns_end)
				continue;

			serial = ((int64_t)data[0] << 24) | ((int64_t)data[1] << 16) | ((int64_t)data[2] << 8) | data[3];

			data = data + 4;
			refresh = ((int64_t)data[0] << 24) | ((int64_t)data[1] << 16) | ((int64_t)data[2] << 8) | data[3];

			data = data + 4;
			retry = ((int64_t)data[0] << 24) | ((int64_t)data[1] << 16) | ((int64_t)data[2] << 8) | data[3];

			data = data + 4;
			expire = ((int64_t)data[0] << 24) | ((int64_t)data[1] << 16) | ((int64_t)data[2] << 8) | data[3];

			data = data + 4;
			minimum = ((int64_t)data[0] << 24) | ((int64_t)data[1] << 16) | ((int64_t)data[2] << 8) | data[3];

			carglog(carg, L_TRACE, "\tadd resolved address '%s' with SOA '%s', nameserver '%s', mailserver '%s', serial %"PRId64", refresh %"PRId64", retry %"PRId64", expire %"PRId64", minimum %"PRId64"\n", carg->key, qname, nsname, mxname, serial, refresh, retry, expire, minimum);
			metric_add_labels5("alligator_dns_soa_serial", &serial, DATATYPE_INT, carg, "name", qname, "nameserver", nsname, "mailserver", mxname, "type", "SOA", "class", class);
			metric_add_labels5("alligator_dns_soa_refresh_seconds", &refresh, DATATYPE_INT, carg, "name", qname, "nameserver", nsname, "mailserver", mxname, "type", "SOA", "class", class);
			metric_add_labels5("alligator_dns_soa_retry_seconds", &retry, DATATYPE_INT, carg, "name", qname, "nameserver", nsname, "mailserver", mxname, "type", "SOA", "class", class);
			metric_add_labels5("alligator_dns_soa_expire_seconds", &expire, DATATYPE_INT, carg, "name", qname, "nameserver", nsname, "mailserver", mxname, "type", "SOA", "class", class);
			metric_add_labels5("alligator_dns_soa_minimum_seconds", &minimum, DATATYPE_INT, carg, "name", qname, "nameserver", nsname, "mailserver", mxname, "type", "SOA", "class", class);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_TXT) {
			char name[DNS_NAME_MAXLEN];
			int rsize = dns_name_decode_ext(rr->data, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with TXT type to %s->%s\n", carg->key, qname, name);
			metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "TXT", "class", class);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
		else if (rr->rtype == DNS_TYPE_SRV) {
			char name[DNS_NAME_MAXLEN];
			int rsize = dns_name_decode_ext(rr->data, metrics, dns_end, name);
			if (rsize < 0)
				continue;
			carglog(carg, L_TRACE, "\tadd resolved address '%s' with SRV type to %s->%s\n", carg->key, qname, name);
			metric_add_labels4("alligator_dns_rr_info", &val, DATATYPE_UINT, carg, "name", qname, "data", name, "type", "SRV", "class", class);
			dns_record_rule_push(qname, rr->rtype, rr->data, rr->datalen, name, strlen(name), rr->ttl);
			++rr_cnt;
		}
        else
			carglog(carg, L_ERROR, "\tadd resolved address '%s' error %s: unknown type %d\n", carg->key, qname, rr->rtype);
	}

	metric_add_labels3("alligator_dns_rr_count", &rr_cnt, DATATYPE_UINT, carg, "name", qname, "class", qclass, "type", qtype);

	if (addr_cnt)
		aggregator_oneshot_retry_host(qname);
	carg->dns_usable = addr_cnt ? 1 : 0;
	alligator_dns_resolution_status_set(carg, qname, qtype, qclass,
		rr_cnt ? "success" : "empty", rr_cnt ? 1 : 0);

	if (carg->curr_ttl < RESOLVER_METRIC_MIN_TTL_SEC)
		carg->curr_ttl = RESOLVER_METRIC_MIN_TTL_SEC;

	if (carg->resolver)
		carglog(carg, L_DEBUG, "dns probe '%s': metric ttl %"PRIu64" sec\n", carg->key, carg->curr_ttl);

	{
		probe_node *pn = probe_from_carg(carg);
		uint64_t probe_val = 1;
		if (pn && (pn->fail_if_answer_matches_regexp_size || pn->fail_if_answer_not_matches_regexp_size)) {
			string *ans = string_init(2048);
			dns_rr_t *rr2 = resp.answers;
			int i;
			if (ans) {
				for (i = 0; i < resp.hdr.nanswer; ++i, ++rr2) {
					char *type = get_str_by_rrtype(rr2->rtype);
					char data[DNS_NAME_MAXLEN];
					const char *rrname = rr2->name[0] ? rr2->name : qname;
					data[0] = 0;
					if (rr2->rtype == DNS_TYPE_A && rr2->datalen == 4) {
						snprintf(data, sizeof(data), "%hhu.%hhu.%hhu.%hhu",
							(unsigned char)rr2->data[0], (unsigned char)rr2->data[1],
							(unsigned char)rr2->data[2], (unsigned char)rr2->data[3]);
					} else if (rr2->rtype == DNS_TYPE_AAAA && rr2->datalen == 16) {
						uint8_t *d = (uint8_t *)rr2->data;
						snprintf(data, sizeof(data),
							"%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx:%02hhx%02hhx",
							d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7],
							d[8], d[9], d[10], d[11], d[12], d[13], d[14], d[15]);
					} else if (rr2->rtype == DNS_TYPE_MX && rr2->datalen >= 2) {
						if (dns_name_decode_ext(rr2->data + 2, metrics, dns_end, data) < 0)
							data[0] = 0;
					} else if (rr2->rtype == DNS_TYPE_CNAME || rr2->rtype == DNS_TYPE_NS ||
					           rr2->rtype == DNS_TYPE_PTR || rr2->rtype == DNS_TYPE_TXT ||
					           rr2->rtype == DNS_TYPE_SRV) {
						if (dns_name_decode_ext(rr2->data, metrics, dns_end, data) < 0)
							data[0] = 0;
					}
					string_sprintf(ans, "%s %s %s\n", rrname, type ? type : "?", data);
				}
				if (probe_dns_eval_answers(pn, ans->s ? ans->s : "", ans->l, &probe_val))
					carg->probe_regex_fail = 1;
				string_free(ans);
			}
		}
		dns_free(&resp);
		carg->parsed = 1;
		probe_metric_success(carg, probe_val);
		resolver_oneshot_mark(carg);
		return rr_ttl;
	}
}
