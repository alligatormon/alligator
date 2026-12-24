#include "amtail/type.h"
#include "common/logs.h"
#include "external/amtail/compile.h"
#include "external/amtail/file.h"
#include "external/amtail/log.h"
#include "main.h"
#include <string.h>

extern aconf *ac;

int amtail_push(json_t *amtail)
{
	if (!amtail_init())
		return 0;

	json_t *jname = json_object_get(amtail, "name");
	if (!jname) {
		glog(L_ERROR, "amtail_push: not specified 'name' option\n");
		return 0;
	}
	char *name = (char*)json_string_value(jname);
	if (!name || !*name)
		return 0;

	json_t *jscript = json_object_get(amtail, "script");
	char *script_path = (char*)json_string_value(jscript);
	if (!script_path || !*script_path)
	{
		glog(L_ERROR, "amtail_push: not specified 'script' option in '%s'\n", name);
		return 0;
	}

	file *f = readfile(script_path);
	if (!f)
	{
		glog(L_ERROR, "amtail_push: cannot read script '%s'\n", script_path);
		return 0;
	}

	string *script_src = string_init_alloc(f->mem, f->size);
	releasefile(f);

	amtail_log_level amtail_ll = {
		.parser = 0,
		.lexer = 0,
		.generator = 0,
		.compiler = 0,
		.vm = 0,
		.pcre = 0,
	};
	{
		const char *keys[] = {
			"log_level_parser", "log_level_lexer", "log_level_generator",
			"log_level_compiler", "log_level_vm", "log_level_pcre"
		};
		uint8_t *dsts[] = {
			&amtail_ll.parser, &amtail_ll.lexer, &amtail_ll.generator,
			&amtail_ll.compiler, &amtail_ll.vm, &amtail_ll.pcre
		};
		size_t i;
		for (i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
			json_t *j = json_object_get(amtail, keys[i]);
			int parsed;
			if (!json_is_string(j))
				continue;
			if (!log_level_parse(json_string_value(j), json_string_length(j), &parsed)) {
				glog(L_ERROR, "amtail: invalid %s value=%.*s name=%s\n",
					keys[i], (int)json_string_length(j), json_string_value(j), name);
				continue;
			}
			*dsts[i] = (uint8_t)parsed;
		}
	}
    glog(L_INFO, "amtail: compile start name=%s\n", name);

    string *script = string_init_dup((char*)script_path);
    string_tokens *tokens = amtail_lex(script, (char*)script_path, amtail_ll);
    if (!tokens)
    {
        glog(L_ERROR, "[FAIL][RUN] lex failed: %s\n", script_path);
        string_free(script);
        return 1;
    }
    amtail_ast *ast = amtail_parser(tokens, (char*)script_path, amtail_ll);
    if (!ast)
    {
        glog(L_ERROR, "[FAIL][RUN] parser failed: %s\n", script_path);
        string_tokens_free(tokens);
        string_free(script);
        return 1;
    }
    amtail_bytecode *bytecode = amtail_code_generator(ast, amtail_ll);
    if (!bytecode)
    {
        glog(L_ERROR, "[FAIL][RUN] generator failed: %s\n", script_path);
        amtail_ast_free(ast);
        string_tokens_free(tokens);
        string_free(script);
        return 1;
    }

    glog(L_DEBUG, "amtail_push: compiled '%s'\n", name);
	string_free(script_src);
	if (!bytecode)
	{
		glog(L_ERROR, "amtail_push: compile failed for '%s'\n", name);
		return 0;
	}

	amtail_node *an = calloc(1, sizeof(*an));
	if (!an)
	{
		glog(L_ERROR, "amtail_push: out of memory for '%s'\n", name);
		return 0;
	}
	an->name = strdup(name);
	an->script = strdup(script_path);
	an->bytecode = bytecode;
	an->amtail_ll = amtail_ll;
	an->refs = 1; /* registry ownership */
	uv_mutex_init(&an->lock);

	json_t *jkey = json_object_get(amtail, "key");
	char *key = (char*)json_string_value(jkey);
	if (key && *key)
		an->key = strdup(key);

	if (!amtail_node_install(an))
	{
		amtail_node_free(an);
		return 0;
	}

	return 1;
}
