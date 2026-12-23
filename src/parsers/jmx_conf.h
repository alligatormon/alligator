#pragma once

#include <jansson.h>
#include <stddef.h>

#define JMX_TLS_AUTO (-1)
#define JMX_TLS_OFF 0
#define JMX_TLS_ON 1

typedef struct jmx_label {
	char *name;
	char *value;
} jmx_label;

typedef struct jmx_rule {
	char *pattern;
	char *name;
	char *help;
	char *type;
	char *value;
	double value_factor;
	int has_factor;
	jmx_label *labels;
	int nlabels;
	void *compiled;
} jmx_rule;

typedef struct jmx_obj_attr {
	char *object;
	char *attribute;
	int exclude;
} jmx_obj_attr;

typedef struct jmx_target_cfg {
	char *username;
	char *password;
	int registry_tls;
	int connector_tls;
	char **include_objects;
	int ninclude_objects;
	char **exclude_objects;
	int nexclude_objects;
	char **include_attrs;
	int ninclude_attrs;
	char **exclude_attrs;
	int nexclude_attrs;
	jmx_obj_attr *object_attrs;
	int nobject_attrs;
	jmx_rule *rules;
	int nrules;
	int exporter_names;
	int lowercase_output_name;
} jmx_target_cfg;

#define JMX_EXPORTER_LABELS 32

jmx_target_cfg *jmx_cfg_from_json(json_t *root, char *err, size_t errsz);
jmx_target_cfg *jmx_cfg_clone(const jmx_target_cfg *src);
void jmx_cfg_free(jmx_target_cfg *cfg);

int jmx_cfg_auth_enabled(const jmx_target_cfg *cfg);
int jmx_object_allowed(const jmx_target_cfg *cfg, const char *legacy_glob, const char *name);
int jmx_attr_allowed(const jmx_target_cfg *cfg, const char *object, const char *attr);
int jmx_object_pattern_match(const char *pattern, const char *name);
int jmx_glob_match(const char *pat, const char *text);

/* Returns the first matching rule, or NULL when rules are configured and none match.
 * When no rules are configured, returns NULL and *use_default is 1.
 * caps, when non-NULL, receives capture groups 0..ncaps-1. */
const jmx_rule *jmx_rule_match(const jmx_target_cfg *cfg, const char *input, int *use_default);
const jmx_rule *jmx_rule_match_caps(const jmx_target_cfg *cfg, const char *input, int *use_default,
	char caps[][256], int capn, int *ncaps);
void jmx_rule_expand(const char *tmpl, char caps[][256], int ncaps, char *out, size_t outlen);
/* Prometheus JMX Exporter default format. labels[i][0] is the name, labels[i][1] the value. */
/* name must hold the sanitized result. Returns 0 when the name does not fit. */
int jmx_exporter_format(const char *object, const char *attribute, const char *item, int lowercase,
	char *name, size_t namelen, char labels[][2][256], int *nlabels);
