#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common/logs.h"
#include "common/selector.h"
#include "common/strlcpy.h"
#include "common/url.h"
#include "common/aggregator.h"
#include "common/validator.h"
#include "events/context_arg.h"
#include "events/client.h"
#include "events/metrics.h"
#include "main.h"
#include "metric/labels.h"
#include "metric/namespace.h"
#include "metric/metric_types.h"
#include "parsers/jmx.h"
#include "parsers/jmx_conf.h"
#include "parsers/jmx_rmi.h"

extern aconf *ac;

static int copy_token(const char *src, size_t n, char *dst, size_t dstlen)
{
	if (!dst || dstlen == 0 || n == 0 || n >= dstlen)
		return 0;
	memcpy(dst, src, n);
	dst[n] = 0;
	return 1;
}

static int parse_hostport(const char *s, char *host, size_t hostlen, int *port, const char **rest)
{
	const char *p = s;
	const char *colon;
	const char *slash;
	size_t hlen;

	if (!s || !*s)
		return 0;
	if (*p == '[') {
		const char *end = strchr(p, ']');
		if (!end)
			return 0;
		hlen = (size_t)(end - (p + 1));
		if (!copy_token(p + 1, hlen, host, hostlen))
			return 0;
		p = end + 1;
		if (*p != ':')
			return 0;
		p++;
	} else {
		colon = strchr(p, ':');
		slash = strchr(p, '/');
		if (!colon || (slash && colon > slash))
			return 0;
		hlen = (size_t)(colon - p);
		if (!copy_token(p, hlen, host, hostlen))
			return 0;
		p = colon + 1;
	}
	if (*p < '0' || *p > '9')
		return 0;
	*port = atoi(p);
	if (*port <= 0 || *port > 65535)
		return 0;
	while (*p >= '0' && *p <= '9')
		p++;
	if (rest)
		*rest = p;
	return host[0] != 0;
}

int jmx_parse_url(const char *url, char *host, size_t hostlen, int *port, char *name, size_t namelen,
	char *object, size_t objectlen, char *err, size_t errsz)
{
	const char *p;
	const char *q;
	const char *slash;

	if (err && errsz)
		err[0] = 0;
	if (!url || !host || !port || !name || !object)
		return 0;
	host[0] = 0;
	name[0] = 0;
	object[0] = 0;
	*port = 0;
	strlcpy(name, "jmxrmi", namelen);
	strlcpy(object, "*", objectlen);

	q = strstr(url, "?object=");
	if (q)
		strlcpy(object, q + 8, objectlen);

	if (!strncmp(url, "jmx://", 6) || !strncmp(url, "tcp://", 6) || !strncmp(url, "tls://", 6)) {
		const char *rest = NULL;
		const char *base = url + 6;
		if (!parse_hostport(base, host, hostlen, port, &rest)) {
			if (err && errsz)
				strlcpy(err, "jmx url needs host:port", errsz);
			return 0;
		}
		if (rest && rest[0] == '/' && rest[1] && rest[1] != '?') {
			slash = rest + 1;
			p = strchr(slash, '?');
			if (!copy_token(slash, p ? (size_t)(p - slash) : strlen(slash), name, namelen)) {
				if (err && errsz)
					strlcpy(err, "jmx registry name too long", errsz);
				return 0;
			}
		}
		return 1;
	}

	if (!strncmp(url, "service:jmx:rmi:", 16)) {
		p = strstr(url, "/jndi/rmi://");
		if (!p) {
			if (err && errsz)
				strlcpy(err, "jmx rmi url needs /jndi/rmi://host:port/name", errsz);
			return 0;
		}
		p += strlen("/jndi/rmi://");
		{
			const char *rest = NULL;
			if (!parse_hostport(p, host, hostlen, port, &rest)) {
				if (err && errsz)
					strlcpy(err, "jmx rmi registry host:port missing", errsz);
				return 0;
			}
			if (rest && rest[0] == '/' && rest[1]) {
				slash = rest + 1;
				p = strchr(slash, '?');
				if (!copy_token(slash, p ? (size_t)(p - slash) : strlen(slash), name, namelen)) {
					if (err && errsz)
						strlcpy(err, "jmx registry name too long", errsz);
					return 0;
				}
			}
		}
		return 1;
	}

	if (!strncmp(url, "service:jmx:iiop:", 17) || !strncmp(url, "service:jmx:jmxmp:", 18)) {
		if (err && errsz)
			strlcpy(err, "only the JMX RMI connector is supported", errsz);
		return 0;
	}
	if (err && errsz)
		strlcpy(err, "unsupported jmx url", errsz);
	return 0;
}

static void label_sanitize(char *s)
{
	size_t i;

	if (!s)
		return;
	for (i = 0; s[i]; i++) {
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'))
			s[i] = '_';
	}
	if (s[0] >= '0' && s[0] <= '9')
		s[0] = '_';
}

static void add_object_labels(alligator_ht *labels, const char *object)
{
	const char *colon;
	const char *p;
	char domain[256];

	colon = strchr(object, ':');
	if (!colon)
		return;
	if ((size_t)(colon - object) >= sizeof(domain))
		return;
	memcpy(domain, object, (size_t)(colon - object));
	domain[colon - object] = 0;
	labels_hash_insert_nocache(labels, "domain", domain);

	p = colon + 1;
	while (*p) {
		const char *eq = strchr(p, '=');
		const char *comma;
		char key[128];
		char *val;
		size_t klen, vlen;

		if (!eq)
			break;
		klen = (size_t)(eq - p);
		comma = strchr(eq + 1, ',');
		vlen = comma ? (size_t)(comma - (eq + 1)) : strlen(eq + 1);
		if (klen > 0 && klen < sizeof(key) && vlen > 0 && vlen < 512) {
			memcpy(key, p, klen);
			key[klen] = 0;
			label_sanitize(key);
			if (key[0] && strcmp(key, "object") && strcmp(key, "attribute") &&
			    strcmp(key, "item") && strcmp(key, "domain")) {
				val = malloc(vlen + 1);
				if (val) {
					memcpy(val, eq + 1, vlen);
					val[vlen] = 0;
					metric_label_value_validator_normalizer(val, vlen);
					labels_hash_insert_nocache(labels, key, val);
					free(val);
				}
			}
		}
		if (!comma)
			break;
		p = comma + 1;
	}
}

typedef struct {
	context_arg *carg;
} jmx_emit_ctx;

static void metric_name_sanitize(char *s)
{
	size_t i;

	if (!s)
		return;
	for (i = 0; s[i]; i++) {
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == ':'))
			s[i] = '_';
	}
	if (s[0] >= '0' && s[0] <= '9')
		s[0] = '_';
}

static void jmx_rule_input(char *dst, size_t dstlen, const char *object, const char *attribute,
	const char *item, int is_int, int64_t ival, double dval)
{
	const char *colon = object ? strchr(object, ':') : NULL;
	char value[64];

	if (is_int)
		snprintf(value, sizeof(value), "%lld", (long long)ival);
	else
		snprintf(value, sizeof(value), "%.17g", dval);
	if (colon) {
		if (item && item[0])
			snprintf(dst, dstlen, "%.*s<%s><%s>%s: %s",
				(int)(colon - object), object, colon + 1, item,
				attribute ? attribute : "", value);
		else
			snprintf(dst, dstlen, "%.*s<%s>%s: %s",
				(int)(colon - object), object, colon + 1,
				attribute ? attribute : "", value);
	} else {
		snprintf(dst, dstlen, "%s%s%s%s: %s",
			object ? object : "",
			item && item[0] ? "<" : "",
			item && item[0] ? item : "",
			item && item[0] ? ">" : "",
			value);
	}
}

static uint8_t jmx_metric_type(const char *type)
{
	if (!type || !type[0])
		return METRIC_TYPE_UNTYPED;
	if (!strcasecmp(type, "counter"))
		return METRIC_TYPE_COUNTER;
	if (!strcasecmp(type, "gauge"))
		return METRIC_TYPE_GAUGE;
	return METRIC_TYPE_UNTYPED;
}

static void jmx_add_label(alligator_ht *labels, const char *name, const char *value)
{
	char *lv;

	if (!labels || !name || !name[0] || !value)
		return;
	lv = strdup(value);
	if (!lv)
		return;
	metric_label_value_validator_normalizer(lv, strlen(lv));
	labels_hash_insert_nocache(labels, (char *)name, lv);
	free(lv);
}

static int jmx_label_used(char used[][128], int n, const char *name)
{
	int i;

	for (i = 0; i < n; i++) {
		if (!strcmp(used[i], name))
			return 1;
	}
	return 0;
}

static void jmx_emit(void *arg, const char *object, const char *attribute, const char *item,
	int is_int, int64_t ival, double dval, const char *text,
	const jmx_sample_label *extra, int nextra)
{
	jmx_emit_ctx *ctx = arg;
	jmx_target_cfg *cfg;
	const jmx_rule *rule = NULL;
	int use_default = 1;
	char caps[10][256];
	int ncaps = 0;
	char input[2048];
	char metric[512];
	char exporter_labels[JMX_EXPORTER_LABELS][2][256];
	int nexporter = 0;
	char used[JMX_EXPORTER_LABELS + JMX_SAMPLE_LABELS + 1][128];
	int nused = 0;
	alligator_ht *labels;
	char *obj;
	char *attr;
	char *itm = NULL;
	double scaled;
	int exporter;
	int named = 0;
	int j;

	if (!ctx || !ctx->carg)
		return;
	if (is_int < 0) {
		carglog(ctx->carg, L_DEBUG, "jmx skip %s %s%s%s: %s\n",
			object ? object : "", attribute ? attribute : "",
			item && item[0] ? " " : "", item && item[0] ? item : "",
			text ? text : "unsupported");
		return;
	}
	cfg = ctx->carg->jmx_cfg;
	exporter = cfg && cfg->exporter_names;
	strlcpy(metric, "jmx_value", sizeof(metric));
	if (cfg && cfg->nrules) {
		jmx_rule_input(input, sizeof(input), object, attribute, item, is_int, ival, dval);
		rule = jmx_rule_match_caps(cfg, input, &use_default, caps, 10, &ncaps);
		if (!rule)
			return;
		if (rule->name && rule->name[0]) {
			jmx_rule_expand(rule->name, caps, ncaps, metric, sizeof(metric));
			metric_name_sanitize(metric);
			named = 1;
		}
		if (rule->value && rule->value[0]) {
			char raw[256];
			char *end = NULL;
			jmx_rule_expand(rule->value, caps, ncaps, raw, sizeof(raw));
			dval = strtod(raw, &end);
			ival = (int64_t)dval;
			is_int = 0;
		}
		if (rule->has_factor) {
			scaled = (is_int ? (double)ival : dval) * rule->value_factor;
			dval = scaled;
			is_int = 0;
		}
	}
	if (exporter && !named) {
		if (!jmx_exporter_format(object, attribute, item, cfg->lowercase_output_name,
				metric, sizeof(metric), exporter_labels, &nexporter)) {
			carglog(ctx->carg, L_DEBUG, "jmx skip %s %s: exporter name does not fit\n",
				object ? object : "", attribute ? attribute : "");
			return;
		}
	}
	if (rule && (rule->help || rule->type))
		namespace_metric_family_set(NULL, ctx->carg, metric, jmx_metric_type(rule->type),
			rule->help);

	labels = alligator_ht_init(NULL);
	if (!labels)
		return;
	if (!exporter) {
		obj = strdup(object ? object : "");
		attr = strdup(attribute ? attribute : "");
		if (!obj || !attr) {
			free(obj);
			free(attr);
			labels_hash_free(labels);
			return;
		}
		metric_label_value_validator_normalizer(obj, strlen(obj));
		metric_label_value_validator_normalizer(attr, strlen(attr));
		labels_hash_insert_nocache(labels, "object", obj);
		labels_hash_insert_nocache(labels, "attribute", attr);
		free(obj);
		free(attr);
		if (item && item[0]) {
			itm = strdup(item);
			if (itm) {
				metric_label_value_validator_normalizer(itm, strlen(itm));
				labels_hash_insert_nocache(labels, "item", itm);
				free(itm);
			}
		}
	}
	if (text && text[0]) {
		char *en = strdup(text);
		if (en) {
			metric_label_value_validator_normalizer(en, strlen(en));
			labels_hash_insert_nocache(labels, "jmx_enum", en);
			free(en);
			if (nused < (int)(sizeof(used) / sizeof(used[0])))
				strlcpy(used[nused++], "jmx_enum", sizeof(used[0]));
		}
	}
	if (exporter) {
		char formatted[512];
		if (!jmx_exporter_format(object, attribute, item, named ? 0 : cfg->lowercase_output_name,
				formatted, sizeof(formatted), exporter_labels, &nexporter)) {
			if (!named) {
				labels_hash_free(labels);
				return;
			}
			nexporter = 0;
		} else if (!named) {
			strlcpy(metric, formatted, sizeof(metric));
		}
		for (j = 0; j < nexporter; j++) {
			if (nused < (int)(sizeof(used) / sizeof(used[0])))
				strlcpy(used[nused++], exporter_labels[j][0], sizeof(used[0]));
			jmx_add_label(labels, exporter_labels[j][0], exporter_labels[j][1]);
		}
		for (j = 0; extra && j < nextra; j++) {
			char lname[128];
			int suffix = 0;
			strlcpy(lname, extra[j].name, sizeof(lname));
			while (jmx_label_used(used, nused, lname) && suffix < 1000) {
				size_t n = strlen(lname);
				if (n + 1 >= sizeof(lname))
					break;
				lname[n] = '_';
				lname[n + 1] = 0;
				suffix++;
			}
			if (nused < (int)(sizeof(used) / sizeof(used[0])))
				strlcpy(used[nused++], lname, sizeof(used[0]));
			jmx_add_label(labels, lname, extra[j].value);
		}
	} else {
		add_object_labels(labels, object ? object : "");
	}
	if (rule) {
		for (j = 0; j < rule->nlabels; j++) {
			char expanded[256];
			if (!rule->labels[j].name || !rule->labels[j].value)
				continue;
			jmx_rule_expand(rule->labels[j].value, caps, ncaps, expanded, sizeof(expanded));
			jmx_add_label(labels, rule->labels[j].name, expanded);
		}
	}
	if (is_int)
		metric_add(metric, labels, &ival, DATATYPE_INT, ctx->carg);
	else
		metric_add(metric, labels, &dval, DATATYPE_DOUBLE, ctx->carg);
	/* metric_add consumes and frees the label hash. */
}


static jmx_session *jmx_carg_session(context_arg *carg)
{
	return carg ? (jmx_session *)carg->data : NULL;
}

static int jmx_url_registry_tls(const char *url)
{
	return url && !strncmp(url, "tls://", 6);
}

static int jmx_registry_tls_wanted(context_arg *carg, char *err, size_t errsz)
{
	jmx_target_cfg *cfg = carg ? carg->jmx_cfg : NULL;
	int url_tls = carg && jmx_url_registry_tls(carg->url);

	if (cfg && cfg->registry_tls == JMX_TLS_OFF && url_tls) {
		if (err && errsz)
			strlcpy(err, "jmx_registry_tls=off conflicts with tls://", errsz);
		return -1;
	}
	if (cfg && cfg->registry_tls == JMX_TLS_ON)
		return 1;
	return url_tls;
}

static int jmx_credentials_fit(const jmx_target_cfg *cfg)
{
	if (!cfg)
		return 1;
	if (cfg->username && strlen(cfg->username) >= 256)
		return 0;
	if (cfg->password && strlen(cfg->password) >= 256)
		return 0;
	return 1;
}

static void jmx_apply_hop(context_arg *carg, jmx_session *s)
{
	const char *host = jmx_session_host(s);
	int port = jmx_session_port(s);

	if (!carg || !host || !host[0] || port <= 0)
		return;
	strlcpy(carg->host, host, sizeof(carg->host));
	snprintf(carg->port, sizeof(carg->port), "%d", port);
	carg->numport = (uint16_t)port;
	carg->tls = jmx_session_tls(s) ? 1 : 0;
	if (carg->tls && !carg->tls_verify_defined)
		carg->tls_verify = 1;
	else if (!carg->tls_verify_defined)
		carg->tls_verify = 0;
}

static void jmx_finish(context_arg *carg, int ok)
{
	jmx_session *s = jmx_carg_session(carg);
	uint64_t up = ok ? 1 : 0;
	char *host = carg ? carg->host : NULL;

	if (!carg)
		return;
	carg->data_lock = 0;
	if (!ok) {
		carglog(carg, L_ERROR, "jmx scrape %s failed: %s\n",
			carg->url ? carg->url : "",
			s ? jmx_session_error(s) : "no session");
		metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
		carg->parser_status = 0;
		aggregator_events_metric_add(carg, carg, NULL, "jmx", "aggregator", host);
		return;
	}
	metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
	{
		int64_t mb = s ? jmx_session_mbeans(s) : 0;
		int64_t sm = s ? jmx_session_samples(s) : 0;
		metric_add_auto("jmx_mbeans", &mb, DATATYPE_INT, carg);
		metric_add_auto("jmx_samples", &sm, DATATYPE_INT, carg);
	}
	carg->parser_status = 1;
	aggregator_events_metric_add(carg, carg, NULL, "jmx", "aggregator", host);
	carglog(carg, L_INFO, "jmx scrape %s mbeans=%d samples=%d\n",
		carg->url ? carg->url : "",
		s ? jmx_session_mbeans(s) : 0,
		s ? jmx_session_samples(s) : 0);
	if (s && jmx_session_names_truncated(s))
		carglog(carg, L_WARN, "jmx scrape %s stopped at the MBean limit %d\n",
			carg->url ? carg->url : "", JMX_MAX_MBEANS);
	if (s && jmx_session_samples(s) >= JMX_MAX_SAMPLES)
		carglog(carg, L_WARN, "jmx scrape %s stopped at the sample limit %d\n",
			carg->url ? carg->url : "", JMX_MAX_SAMPLES);
	if (s && jmx_session_attrs_truncated(s))
		carglog(carg, L_WARN, "jmx scrape %s stopped at the attribute limit %d per MBean\n",
			carg->url ? carg->url : "", JMX_MAX_ATTRS);
}

void jmx_client_abort(context_arg *carg, const char *why)
{
	jmx_session *s = jmx_carg_session(carg);

	if (!carg || !carg->data_lock)
		return;
	if (s)
		jmx_session_abort(s, why ? why : "jmx scrape aborted");
	jmx_finish(carg, 0);
}

int jmx_client_prepare_connect(context_arg *carg)
{
	char host[256];
	char name[128];
	char object[256];
	char err[256];
	int port = 0;
	jmx_session *s;

	if (!carg || !carg->url)
		return 0;
	err[0] = 0;
	if (carg->jmx_cfg_bad) {
		uint64_t up = 0;
		carglog(carg, L_ERROR, "jmx: invalid configuration (%s)\n", carg->url);
		metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
		carg->parser_status = 0;
		return 0;
	}
	if (!jmx_credentials_fit(carg->jmx_cfg)) {
		uint64_t up = 0;
		carglog(carg, L_ERROR, "jmx: username or password is longer than 255 bytes\n");
		metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
		carg->parser_status = 0;
		return 0;
	}
	if (!jmx_parse_url(carg->url, host, sizeof(host), &port, name, sizeof(name), object, sizeof(object),
			   err, sizeof(err))) {
		uint64_t up = 0;
		carglog(carg, L_ERROR, "jmx: %s (%s)\n", err, carg->url);
		metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
		carg->parser_status = 0;
		return 0;
	}
	if (jmx_registry_tls_wanted(carg, err, sizeof(err)) < 0) {
		uint64_t up = 0;
		carglog(carg, L_ERROR, "jmx: %s (%s)\n", err, carg->url);
		metric_add_auto("jmx_up", &up, DATATYPE_INT, carg);
		carg->parser_status = 0;
		return 0;
	}
	s = jmx_carg_session(carg);
	if (!s) {
		s = jmx_session_create();
		if (!s)
			return 0;
		carg->data = s;
		carg->data_allocated = 0;
	}
	if (!jmx_session_active(s)) {
		jmx_session_configure(s, carg->jmx_cfg);
		if (!jmx_session_start(s, host, port, jmx_registry_tls_wanted(carg, err, sizeof(err)), name, object)) {
			jmx_session_abort(s, "jmx scrape arguments missing");
			carg->data_lock = 1;
			jmx_finish(carg, 0);
			return 0;
		}
		carg->data_lock = 1;
	} else {
		jmx_session_connection_open(s);
	}
	jmx_apply_hop(carg, s);
	return carg->host[0] && carg->numport;
}

int jmx_client_hold(context_arg *carg)
{
	jmx_session *s = jmx_carg_session(carg);

	return carg && carg->data_lock && s && jmx_session_active(s) && !jmx_session_wants_reconnect(s);
}

void jmx_client_connect_failed(context_arg *carg)
{
	jmx_session *s = jmx_carg_session(carg);

	if (!carg || !carg->data_lock || !s || !jmx_session_active(s))
		return;
	if (jmx_session_retry_registry_host(s)) {
		carglog(carg, L_INFO, "jmx: stub host %s unreachable, retrying registry host %s\n",
			carg->host, jmx_session_host(s));
		return;
	}
	jmx_client_abort(carg, "jmx tcp connect failed");
}

void jmx_client_closed(context_arg *carg)
{
	jmx_session *s = jmx_carg_session(carg);

	if (!carg || carg->remove_from_hash)
		return;
	if (s && jmx_session_wants_reconnect(s)) {
		jmx_session_clear_reconnect(s);
		jmx_apply_hop(carg, s);
		tcp_client_connect(carg);
		return;
	}
	if (carg->data_lock) {
		const char *why = "jmx connection closed";
		if (carg->tls && !carg->tls_handshake_done)
			why = "jmx TLS handshake failed";
		jmx_client_abort(carg, why);
	}
}

void jmx_client_release(context_arg *carg)
{
	jmx_session *s = jmx_carg_session(carg);

	if (!carg)
		return;
	if (s) {
		jmx_session_destroy(s);
		carg->data = NULL;
	}
	carg->data_lock = 0;
}

static void jmx_keep_tail(context_arg *carg, size_t consumed, size_t size)
{
	if (!carg || !carg->full_body)
		return;
	if (consumed >= size)
		string_null(carg->full_body);
	else
		string_break(carg->full_body, consumed, size);
}

string *jmx_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings)
{
	uint8_t *msg;

	(void)arg;
	(void)env;
	(void)proxy_settings;
	if (!hi)
		return NULL;
	msg = malloc(8);
	if (!msg)
		return NULL;
	if (!jmx_handshake_message(msg, 7)) {
		free(msg);
		return NULL;
	}
	msg[7] = 0;
	return string_init_add((char *)msg, 7, 7);
}

int8_t jmx_validator(context_arg *carg, char *data, size_t size)
{
	jmx_session *s = jmx_carg_session(carg);

	if (!s || !data)
		return 0;
	return jmx_session_ready(s, (const uint8_t *)data, size) ? 1 : 0;
}

void jmx_handler(char *metrics, size_t size, context_arg *carg)
{
	jmx_session *s = jmx_carg_session(carg);
	jmx_emit_ctx ctx;
	size_t off = 0;

	if (!carg)
		return;
	if (!s || !carg->data_lock || !jmx_session_active(s)) {
		if (carg->data_lock)
			jmx_client_abort(carg, "jmx session is not active");
		return;
	}
	if (!metrics || !size) {
		jmx_client_abort(carg, "jmx empty response");
		return;
	}

	ctx.carg = carg;
	while (off < size && jmx_session_active(s) && !jmx_session_wants_reconnect(s)) {
		uint8_t *out = NULL;
		size_t outlen = 0;
		size_t consumed = 0;
		int step = jmx_session_feed(s, (const uint8_t *)metrics + off, size - off, &consumed,
			jmx_emit, &ctx, &out, &outlen);

		if (step == JMX_STEP_MORE) {
			free(out);
			jmx_keep_tail(carg, off, size);
			return;
		}
		if (consumed == 0 && step != JMX_STEP_WRITE)
			consumed = size - off;
		off += consumed;
		if (step == JMX_STEP_WRITE) {
			int wrote = out && outlen && tcp_client_write(carg, out, outlen);
			free(out);
			if (!wrote) {
				jmx_client_abort(carg, "jmx write failed");
				jmx_keep_tail(carg, size, size);
				return;
			}
			continue;
		}
		free(out);
		if (step == JMX_STEP_RECONNECT) {
			jmx_keep_tail(carg, size, size);
			return;
		}
		if (step == JMX_STEP_DONE) {
			jmx_finish(carg, 1);
			jmx_keep_tail(carg, size, size);
			return;
		}
		jmx_finish(carg, 0);
		jmx_keep_tail(carg, size, size);
		return;
	}
	jmx_keep_tail(carg, off, size);
}

void jmx_parser_push(void)
{
	aggregate_context *actx = calloc(1, sizeof(*actx));

	if (!actx)
		return;
	actx->key = strdup("jmx");
	actx->handlers = 1;
	actx->handler = calloc(1, sizeof(*actx->handler) * actx->handlers);
	if (!actx->key || !actx->handler) {
		free(actx->handler);
		free(actx->key);
		free(actx);
		return;
	}
	actx->handler[0].name = jmx_handler;
	actx->handler[0].validator = jmx_validator;
	actx->handler[0].mesg_func = jmx_mesg;
	strlcpy(actx->handler[0].key, "jmx", 255);
	alligator_ht_insert(ac->aggregate_ctx, &(actx->node), actx, tommy_strhash_u32(0, actx->key));
}
