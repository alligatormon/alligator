#pragma once
#include "dstructures/tommy.h"
#include "events/context_arg.h"
#include "query/promql.h"
#include "common/pcre2_local.h"
#define ACTION_TYPE_SHELL 0

typedef struct action_node
{
	char *expr;
	size_t expr_len;
	char *name;
	char *ns;
	string *work_dir;
	int serializer;
	alligator_ht *af_hash;
	//char *datasource;
	context_arg *carg;
	alligator_ht *labels;
	alligator_ht *env;
	json_t *metricstransform;
	uint64_t follow_redirects;
	string *engine;
	string *index_template;
	uint8_t content_type_json;
	uint8_t content_type_protobuf;
	uint8_t content_type_plain;
	void *parser;
	char *parser_name;
	uint8_t dry_run;
	uint8_t log_level_defined;
	char *metric_name_transform_pattern;
	char *metric_name_transform_replacement;
	pcre2_code *metric_name_transform_compiled;
	/* Optional client TLS for HTTPS actions (OTLP mTLS, etc.). */
	char *tls_cert_file;
	char *tls_key_file;
	char *tls_ca_file;
	uint8_t tls_verify;
	uint8_t tls_verify_defined;
	int log_level;
	struct log_channel *log_ch;
	alligator_ht *dynatrace_counter_last;

	tommy_node node;
} action_node;

action_node* action_get(char *name);
char *action_aggregator_key(const char *scheduler_name, const char *url, size_t url_len, const char *parser_name, const char *base_override);
void action_run_process(char *name, char *namespace, metric_query_context *mqc, const char *scheduler_name);
void action_node_free(action_node *an);
void action_del(json_t *action);
void action_push(json_t *action);
void action_query_foreach_process(query_struct *qs, action_node *an, void *val, int type);
void action_namespaced_run(char *action_name, char *key, metric_query_context *mqc);
int action_compare(const void* arg, const void* obj);
