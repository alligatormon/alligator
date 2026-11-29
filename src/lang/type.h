#pragma once
#include "dstructures/tommy.h"
#include "events/context_arg.h"
#include "modules/modules.h"
#include "metric/query.h"
#include "query/promql.h"
#include "uv.h"

typedef struct lang_options {
	char *lang;
	char *method;
	char *arg;
	uint8_t hidden_arg;
	char *script;
	size_t script_size;
	char *file;
	char *module;
	module_t *lib;
	void* (*func)(char *script, char *data, char *arg, char *metrics, char *conf, char *parser_data, char *response, char *queries);
	context_arg *carg;
	uint8_t carg_allocated;
	uv_thread_t *th;
	uint64_t log_level;
	uint8_t log_level_defined;
	int serializer;
	int conf;
	char *query;
	size_t query_len;
	uint8_t aggregate;
	string *response;

	uv_lib_t *func_lib;

	char *key;
	tommy_node node;
} lang_options;

int lang_push(json_t *lang);
void lang_push_options(lang_options *lo);
void lang_delete(json_t *lang);
char* so_run(lang_options *lo, char* script, char *file, char *data, char *arg, string* metrics, string *conf, string *data_parser, string *response, char *queries);
void lang_load_script(char *script, size_t script_size, void *data, char *filename);
void lang_run(char *key, string *body, string *parser_data, string *response);
void lang_stop();
int lang_compare(const void* arg, const void* obj);
lang_options* lang_get(char *key);
void langlog(lang_options *lo, int priority, const char *format, ...);
void lang_delete_key(char *key);
