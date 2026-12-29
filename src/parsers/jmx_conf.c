#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common/pcre2_local.h"

#include "common/strlcpy.h"
#include "parsers/jmx_conf.h"

#define JMX_PATTERN_MAX 512
#define JMX_RULE_INPUT_MAX 2048

static char *dup_or_null(const char *s)
{
	return s ? strdup(s) : NULL;
}

static int truthy(const char *s)
{
	if (!s || !s[0])
		return 0;
	return !strcasecmp(s, "on") || !strcasecmp(s, "true") || !strcasecmp(s, "yes") || !strcmp(s, "1");
}

static int falsy(const char *s)
{
	if (!s || !s[0])
		return 0;
	return !strcasecmp(s, "off") || !strcasecmp(s, "false") || !strcasecmp(s, "no") || !strcmp(s, "0");
}

static int tls_mode(json_t *v, int allow_auto)
{
	const char *s;

	if (!v)
		return JMX_TLS_AUTO;
	if (json_is_true(v))
		return JMX_TLS_ON;
	if (json_is_false(v))
		return JMX_TLS_OFF;
	if (json_is_integer(v))
		return json_integer_value(v) ? JMX_TLS_ON : JMX_TLS_OFF;
	s = json_string_value(v);
	if (!s)
		return JMX_TLS_AUTO;
	if (allow_auto && !strcasecmp(s, "auto"))
		return JMX_TLS_AUTO;
	if (truthy(s))
		return JMX_TLS_ON;
	if (falsy(s))
		return JMX_TLS_OFF;
	return JMX_TLS_AUTO;
}

int jmx_glob_match(const char *pat, const char *text)
{
	if (!pat || !pat[0] || !strcmp(pat, "*"))
		return 1;
	if (!text)
		return 0;
	while (*pat && *text) {
		if (*pat == '*') {
			while (pat[1] == '*')
				pat++;
			if (!pat[1])
				return 1;
			while (*text) {
				if (jmx_glob_match(pat + 1, text))
					return 1;
				text++;
			}
			return jmx_glob_match(pat + 1, text);
		}
		if (*pat != '?' && *pat != *text)
			return 0;
		pat++;
		text++;
	}
	while (*pat == '*')
		pat++;
	return !*pat && !*text;
}

static int split_object(const char *name, char *domain, size_t domain_len, const char **props)
{
	const char *colon;

	if (!name || !domain || !props)
		return 0;
	colon = strchr(name, ':');
	if (!colon || (size_t)(colon - name) >= domain_len)
		return 0;
	memcpy(domain, name, (size_t)(colon - name));
	domain[colon - name] = 0;
	*props = colon + 1;
	return 1;
}

static int prop_lookup(const char *props, const char *key, char *val, size_t val_len)
{
	const char *p = props;
	size_t klen = strlen(key);

	while (p && *p) {
		const char *eq = strchr(p, '=');
		const char *comma;
		if (!eq)
			return 0;
		comma = strchr(eq + 1, ',');
		if ((size_t)(eq - p) == klen && !strncmp(p, key, klen)) {
			size_t n = comma ? (size_t)(comma - (eq + 1)) : strlen(eq + 1);
			if (n >= val_len)
				return 0;
			memcpy(val, eq + 1, n);
			val[n] = 0;
			return 1;
		}
		if (!comma)
			break;
		p = comma + 1;
	}
	return 0;
}

int jmx_object_pattern_match(const char *pattern, const char *name)
{
	char pdomain[256];
	char ndomain[256];
	const char *pprops;
	const char *nprops;
	const char *p;
	int pattern_props = 0;
	int name_props = 0;
	int wildcard_props = 0;

	if (!pattern || !pattern[0] || !strcmp(pattern, "*"))
		return 1;
	if (!name)
		return 0;
	if (!strchr(pattern, ':'))
		return jmx_glob_match(pattern, name);
	if (!split_object(pattern, pdomain, sizeof(pdomain), &pprops) ||
	    !split_object(name, ndomain, sizeof(ndomain), &nprops))
		return 0;
	if (!jmx_glob_match(pdomain, ndomain))
		return 0;
	if (!strcmp(pprops, "*"))
		return 1;

	p = pprops;
	while (p && *p) {
		const char *eq = strchr(p, '=');
		const char *comma = strchr(p, ',');
		char key[128];
		char expect[512];
		char got[512];
		size_t klen, vlen;

		if (!strcmp(p, "*") || (comma && comma == p + 1 && p[0] == '*')) {
			wildcard_props = 1;
			break;
		}
		if (!eq)
			return 0;
		klen = (size_t)(eq - p);
		vlen = comma ? (size_t)(comma - (eq + 1)) : strlen(eq + 1);
		if (!klen || klen >= sizeof(key) || vlen >= sizeof(expect))
			return 0;
		memcpy(key, p, klen);
		key[klen] = 0;
		memcpy(expect, eq + 1, vlen);
		expect[vlen] = 0;
		if (!strcmp(key, "*")) {
			wildcard_props = 1;
		} else {
			pattern_props++;
			if (!prop_lookup(nprops, key, got, sizeof(got)) || !jmx_glob_match(expect, got))
				return 0;
		}
		if (!comma)
			break;
		p = comma + 1;
	}

	p = nprops;
	while (p && *p) {
		name_props++;
		p = strchr(p, ',');
		if (!p)
			break;
		p++;
	}
	if (!wildcard_props && name_props != pattern_props)
		return 0;
	return 1;
}

static int list_match_any(char **list, int n, const char *name, int object_pattern)
{
	int i;

	for (i = 0; i < n; i++) {
		if (!list[i])
			continue;
		if (object_pattern ? jmx_object_pattern_match(list[i], name) : jmx_glob_match(list[i], name))
			return 1;
	}
	return 0;
}

int jmx_object_allowed(const jmx_target_cfg *cfg, const char *legacy_glob, const char *name)
{
	if (!name)
		return 0;
	if (legacy_glob && legacy_glob[0] && !jmx_glob_match(legacy_glob, name))
		return 0;
	if (!cfg)
		return 1;
	if (cfg->nexclude_objects && list_match_any(cfg->exclude_objects, cfg->nexclude_objects, name, 1))
		return 0;
	if (cfg->ninclude_objects && !list_match_any(cfg->include_objects, cfg->ninclude_objects, name, 1))
		return 0;
	return 1;
}

int jmx_attr_allowed(const jmx_target_cfg *cfg, const char *object, const char *attr)
{
	int i;
	int have_include = 0;
	int included = 0;

	if (!attr)
		return 0;
	if (!cfg)
		return 1;
	if (cfg->nexclude_attrs && list_match_any(cfg->exclude_attrs, cfg->nexclude_attrs, attr, 0))
		return 0;
	for (i = 0; i < cfg->nobject_attrs; i++) {
		if (!cfg->object_attrs[i].exclude)
			continue;
		if (jmx_object_pattern_match(cfg->object_attrs[i].object, object) &&
		    jmx_glob_match(cfg->object_attrs[i].attribute, attr))
			return 0;
	}
	if (cfg->ninclude_attrs) {
		have_include = 1;
		if (list_match_any(cfg->include_attrs, cfg->ninclude_attrs, attr, 0))
			included = 1;
	}
	for (i = 0; i < cfg->nobject_attrs; i++) {
		if (cfg->object_attrs[i].exclude)
			continue;
		have_include = 1;
		if (jmx_object_pattern_match(cfg->object_attrs[i].object, object) &&
		    jmx_glob_match(cfg->object_attrs[i].attribute, attr))
			included = 1;
	}
	if (have_include && !included)
		return 0;
	return 1;
}

static int append_string(char ***list, int *n, const char *s)
{
	char **next;
	char *copy;

	if (!s || !s[0])
		return 1;
	copy = strdup(s);
	if (!copy)
		return 0;
	next = realloc(*list, (size_t)(*n + 1) * sizeof(**list));
	if (!next) {
		free(copy);
		return 0;
	}
	*list = next;
	(*list)[*n] = copy;
	(*n)++;
	return 1;
}

static int load_string_list(json_t *v, char ***list, int *n, char *err, size_t errsz)
{
	if (!v)
		return 1;
	if (json_is_string(v))
		return append_string(list, n, json_string_value(v));
	if (json_is_array(v)) {
		size_t i;
		for (i = 0; i < json_array_size(v); i++) {
			const char *s = json_string_value(json_array_get(v, i));
			if (!s) {
				if (err && errsz)
					strlcpy(err, "jmx list entry must be a string", errsz);
				return 0;
			}
			if (!append_string(list, n, s))
				return 0;
		}
		return 1;
	}
	if (err && errsz)
		strlcpy(err, "jmx list must be a string or array", errsz);
	return 0;
}

static int load_object_attr_map(json_t *v, jmx_target_cfg *cfg, int exclude, char *err, size_t errsz)
{
	const char *object;
	json_t *attrs;

	if (!v)
		return 1;
	if (!json_is_object(v)) {
		if (err && errsz)
			strlcpy(err, "jmx object attribute filter must be an object", errsz);
		return 0;
	}
	json_object_foreach(v, object, attrs) {
		size_t i, n;
		if (!json_is_array(attrs)) {
			if (err && errsz)
				strlcpy(err, "jmx object attribute filter values must be arrays", errsz);
			return 0;
		}
		n = json_array_size(attrs);
		for (i = 0; i < n; i++) {
			const char *attr = json_string_value(json_array_get(attrs, i));
			jmx_obj_attr *next;
			if (!attr)
				return 0;
			next = realloc(cfg->object_attrs, (size_t)(cfg->nobject_attrs + 1) * sizeof(*next));
			if (!next)
				return 0;
			cfg->object_attrs = next;
			cfg->object_attrs[cfg->nobject_attrs].object = strdup(object);
			cfg->object_attrs[cfg->nobject_attrs].attribute = strdup(attr);
			cfg->object_attrs[cfg->nobject_attrs].exclude = exclude;
			if (!cfg->object_attrs[cfg->nobject_attrs].object ||
			    !cfg->object_attrs[cfg->nobject_attrs].attribute)
				return 0;
			cfg->nobject_attrs++;
		}
	}
	return 1;
}

static int compile_rule(jmx_rule *rule, char *err, size_t errsz)
{
	if (!rule->pattern || !rule->pattern[0] || strlen(rule->pattern) > JMX_PATTERN_MAX) {
		if (err && errsz)
			strlcpy(err, "jmx rule pattern missing or too long", errsz);
		return 0;
	}
	rule->compiled = pcre2_local_compile(rule->pattern, 0, 0, NULL, 0, NULL, NULL);
	if (!rule->compiled) {
		if (err && errsz)
			strlcpy(err, "jmx rule pattern is not a valid regex", errsz);
		return 0;
	}
	return 1;
}

static int load_rule(json_t *obj, jmx_target_cfg *cfg, char *err, size_t errsz)
{
	jmx_rule *next;
	jmx_rule *rule;
	json_t *labels;
	const char *key;
	json_t *val;

	if (!json_is_object(obj)) {
		if (err && errsz)
			strlcpy(err, "jmx rule must be an object", errsz);
		return 0;
	}
	next = realloc(cfg->rules, (size_t)(cfg->nrules + 1) * sizeof(*next));
	if (!next)
		return 0;
	cfg->rules = next;
	rule = &cfg->rules[cfg->nrules];
	memset(rule, 0, sizeof(*rule));
	rule->value_factor = 1.0;
	rule->pattern = dup_or_null(json_string_value(json_object_get(obj, "pattern")));
	rule->name = dup_or_null(json_string_value(json_object_get(obj, "name")));
	rule->help = dup_or_null(json_string_value(json_object_get(obj, "help")));
	rule->type = dup_or_null(json_string_value(json_object_get(obj, "type")));
	rule->value = dup_or_null(json_string_value(json_object_get(obj, "value")));
	if (!rule->value && json_is_number(json_object_get(obj, "value"))) {
		char num[64];
		snprintf(num, sizeof(num), "%.17g", json_number_value(json_object_get(obj, "value")));
		rule->value = strdup(num);
	}
	if (json_object_get(obj, "valueFactor")) {
		json_t *vf = json_object_get(obj, "valueFactor");
		rule->has_factor = 1;
		if (json_is_number(vf))
			rule->value_factor = json_number_value(vf);
		else if (json_is_string(vf))
			rule->value_factor = strtod(json_string_value(vf), NULL);
		else {
			if (err && errsz)
				strlcpy(err, "jmx rule valueFactor must be a number", errsz);
			return 0;
		}
	}
	if (rule->name && !rule->pattern) {
		if (err && errsz)
			strlcpy(err, "jmx rule name requires pattern", errsz);
		return 0;
	}
	if ((rule->help || json_object_get(obj, "labels")) && !rule->name) {
		if (err && errsz)
			strlcpy(err, "jmx rule help and labels require name", errsz);
		return 0;
	}
	labels = json_object_get(obj, "labels");
	if (labels) {
		if (!json_is_object(labels)) {
			if (err && errsz)
				strlcpy(err, "jmx rule labels must be an object", errsz);
			return 0;
		}
		json_object_foreach(labels, key, val) {
			jmx_label *nl;
			const char *lv = json_string_value(val);
			if (!lv)
				return 0;
			nl = realloc(rule->labels, (size_t)(rule->nlabels + 1) * sizeof(*nl));
			if (!nl)
				return 0;
			rule->labels = nl;
			rule->labels[rule->nlabels].name = strdup(key);
			rule->labels[rule->nlabels].value = strdup(lv);
			rule->nlabels++;
		}
	}
	if (!compile_rule(rule, err, errsz))
		return 0;
	cfg->nrules++;
	return 1;
}

static int load_rules(json_t *v, jmx_target_cfg *cfg, char *err, size_t errsz)
{
	if (!v)
		return 1;
	if (json_is_string(v)) {
		json_error_t jerr;
		json_t *parsed = json_loads(json_string_value(v), 0, &jerr);
		int ok;
		if (!parsed) {
			if (err && errsz)
				strlcpy(err, "jmx_rules is not valid JSON", errsz);
			return 0;
		}
		ok = load_rules(parsed, cfg, err, errsz);
		json_decref(parsed);
		return ok;
	}
	if (json_is_object(v))
		return load_rule(v, cfg, err, errsz);
	if (json_is_array(v)) {
		size_t i;
		for (i = 0; i < json_array_size(v); i++) {
			if (!load_rule(json_array_get(v, i), cfg, err, errsz))
				return 0;
		}
		return 1;
	}
	if (err && errsz)
		strlcpy(err, "jmx_rules must be an object or array", errsz);
	return 0;
}

static const char *json_text(json_t *root, const char *key)
{
	json_t *v = root ? json_object_get(root, key) : NULL;
	return v && json_is_string(v) ? json_string_value(v) : NULL;
}

static int load_flag(json_t *v, int *dst, const char *key, char *err, size_t errsz)
{
	const char *s;

	if (!v)
		return 1;
	if (json_is_true(v) || (json_is_integer(v) && json_integer_value(v))) {
		*dst = 1;
		return 1;
	}
	if (json_is_false(v) || (json_is_integer(v) && !json_integer_value(v))) {
		*dst = 0;
		return 1;
	}
	s = json_string_value(v);
	if (s && truthy(s)) {
		*dst = 1;
		return 1;
	}
	if (s && falsy(s)) {
		*dst = 0;
		return 1;
	}
	if (err && errsz)
		snprintf(err, errsz, "%s must be on or off", key);
	return 0;
}

jmx_target_cfg *jmx_cfg_from_json(json_t *root, char *err, size_t errsz)
{
	jmx_target_cfg *cfg = calloc(1, sizeof(*cfg));

	if (err && errsz)
		err[0] = 0;
	if (!cfg)
		return NULL;
	cfg->registry_tls = JMX_TLS_AUTO;
	cfg->connector_tls = JMX_TLS_AUTO;
	if (!root)
		return cfg;
	cfg->username = dup_or_null(json_text(root, "username"));
	cfg->password = dup_or_null(json_text(root, "password"));
	if (json_object_get(root, "jmx_registry_tls"))
		cfg->registry_tls = tls_mode(json_object_get(root, "jmx_registry_tls"), 0);
	if (json_object_get(root, "jmx_connector_tls"))
		cfg->connector_tls = tls_mode(json_object_get(root, "jmx_connector_tls"), 1);
	if (!load_string_list(json_object_get(root, "jmx_include_object_name"), &cfg->include_objects, &cfg->ninclude_objects, err, errsz) ||
	    !load_string_list(json_object_get(root, "jmx_exclude_object_name"), &cfg->exclude_objects, &cfg->nexclude_objects, err, errsz) ||
	    !load_string_list(json_object_get(root, "jmx_include_attribute"), &cfg->include_attrs, &cfg->ninclude_attrs, err, errsz) ||
	    !load_string_list(json_object_get(root, "jmx_exclude_attribute"), &cfg->exclude_attrs, &cfg->nexclude_attrs, err, errsz) ||
	    !load_object_attr_map(json_object_get(root, "jmx_include_object_attributes"), cfg, 0, err, errsz) ||
	    !load_object_attr_map(json_object_get(root, "jmx_exclude_object_attributes"), cfg, 1, err, errsz) ||
	    !load_rules(json_object_get(root, "jmx_rules"), cfg, err, errsz) ||
	    !load_flag(json_object_get(root, "jmx_exporter_names"), &cfg->exporter_names, "jmx_exporter_names", err, errsz) ||
	    !load_flag(json_object_get(root, "jmx_lowercase_output_name"), &cfg->lowercase_output_name,
		       "jmx_lowercase_output_name", err, errsz)) {
		jmx_cfg_free(cfg);
		return NULL;
	}
	return cfg;
}

static int exporter_legal(unsigned char c)
{
	return c == ':' || c == '_' ||
		(c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static void exporter_safe_name(const char *in, char *out, size_t outlen)
{
	size_t o = 0;
	int prev_us = 0;
	size_t i;

	if (!out || !outlen)
		return;
	out[0] = 0;
	if (!in)
		return;
	if (in[0] >= '0' && in[0] <= '9' && o + 1 < outlen) {
		out[o++] = '_';
		prev_us = 1;
	}
	for (i = 0; in[i] && o + 1 < outlen; i++) {
		unsigned char c = (unsigned char)in[i];
		if (!exporter_legal(c) || c == '_') {
			if (!prev_us) {
				out[o++] = '_';
				prev_us = 1;
			}
		} else {
			out[o++] = (char)c;
			prev_us = 0;
		}
	}
	out[o] = 0;
}

static int raw_append(char *raw, size_t rawlen, size_t *used, const char *part)
{
	size_t n;

	if (!part)
		part = "";
	n = strlen(part);
	if (*used) {
		if (*used + 1 >= rawlen)
			return 0;
		raw[(*used)++] = '_';
	}
	if (*used + n >= rawlen)
		return 0;
	memcpy(raw + *used, part, n);
	*used += n;
	raw[*used] = 0;
	return 1;
}

/* Read one ObjectName property. Quoted values are unescaped. */
static int next_object_prop(const char **pp, char *key, size_t keylen, char *val, size_t vallen)
{
	const char *p = *pp;
	size_t k = 0, v = 0;

	if (!p || !*p || !key || !val || keylen < 2 || vallen < 2)
		return 0;
	while (*p == ' ')
		p++;
	while (*p && *p != '=') {
		if (k + 1 >= keylen)
			return 0;
		key[k++] = *p++;
	}
	if (*p != '=' || !k)
		return 0;
	key[k] = 0;
	p++;
	if (*p == '"') {
		p++;
		while (*p && *p != '"') {
			char c = *p++;
			if (c == '\\' && *p) {
				c = *p++;
				if (c == 'n')
					c = '\n';
			}
			if (v + 1 >= vallen)
				return 0;
			val[v++] = c;
		}
		if (*p != '"')
			return 0;
		p++;
	} else {
		while (*p && *p != ',') {
			if (v + 1 >= vallen)
				return 0;
			val[v++] = *p++;
		}
	}
	val[v] = 0;
	if (*p == ',')
		p++;
	*pp = p;
	return 1;
}

int jmx_exporter_format(const char *object, const char *attribute, const char *item, int lowercase,
	char *name, size_t namelen, char labels[][2][256], int *nlabels)
{
	const char *colon;
	const char *p;
	char raw[1024];
	char safe[1024];
	char key[128];
	char val[256];
	size_t used = 0;
	int nprop = 0;
	int nlab = 0;
	size_t i;

	if (nlabels)
		*nlabels = 0;
	if (!name || namelen == 0)
		return 0;
	name[0] = 0;
	if (!object || !object[0] || !attribute || !attribute[0])
		return 0;
	colon = strchr(object, ':');
	raw[0] = 0;
	if (!colon) {
		if (!raw_append(raw, sizeof(raw), &used, object))
			return 0;
	} else {
		char domain[256];
		size_t dlen = (size_t)(colon - object);
		if (!dlen || dlen >= sizeof(domain))
			return 0;
		memcpy(domain, object, dlen);
		domain[dlen] = 0;
		if (!raw_append(raw, sizeof(raw), &used, domain))
			return 0;
		p = colon + 1;
		while (*p) {
			if (!next_object_prop(&p, key, sizeof(key), val, sizeof(val)))
				return 0;
			if (nprop == 0) {
				if (!raw_append(raw, sizeof(raw), &used, val))
					return 0;
			} else if (labels && nlab < JMX_EXPORTER_LABELS) {
				exporter_safe_name(key, labels[nlab][0], sizeof(labels[nlab][0]));
				strlcpy(labels[nlab][1], val, sizeof(labels[nlab][1]));
				if (labels[nlab][0][0])
					nlab++;
			}
			nprop++;
		}
	}
	if (!raw_append(raw, sizeof(raw), &used, attribute))
		return 0;
	if (item && item[0]) {
		const char *s = item;
		while (*s) {
			const char *dot = strchr(s, '.');
			char part[256];
			size_t n = dot ? (size_t)(dot - s) : strlen(s);
			if (n && n < sizeof(part)) {
				memcpy(part, s, n);
				part[n] = 0;
				if (!raw_append(raw, sizeof(raw), &used, part))
					return 0;
			}
			if (!dot)
				break;
			s = dot + 1;
		}
	}
	exporter_safe_name(raw, safe, sizeof(safe));
	if (lowercase) {
		for (i = 0; safe[i]; i++) {
			if (safe[i] >= 'A' && safe[i] <= 'Z')
				safe[i] = (char)(safe[i] - 'A' + 'a');
		}
	}
	if (!safe[0] || strlen(safe) >= namelen)
		return 0;
	strlcpy(name, safe, namelen);
	if (nlabels)
		*nlabels = nlab;
	return 1;
}

static char **clone_list(char **src, int n)
{
	char **out;
	int i;

	if (!src || n <= 0)
		return NULL;
	out = calloc((size_t)n, sizeof(*out));
	if (!out)
		return NULL;
	for (i = 0; i < n; i++)
		out[i] = dup_or_null(src[i]);
	return out;
}

jmx_target_cfg *jmx_cfg_clone(const jmx_target_cfg *src)
{
	json_t *root;
	jmx_target_cfg *dst;
	int i;

	if (!src)
		return NULL;
	/* Clone through the same structure so compiled regexes stay independent. */
	dst = calloc(1, sizeof(*dst));
	if (!dst)
		return NULL;
	dst->registry_tls = src->registry_tls;
	dst->connector_tls = src->connector_tls;
	dst->exporter_names = src->exporter_names;
	dst->lowercase_output_name = src->lowercase_output_name;
	dst->username = dup_or_null(src->username);
	dst->password = dup_or_null(src->password);
	dst->include_objects = clone_list(src->include_objects, src->ninclude_objects);
	dst->ninclude_objects = src->ninclude_objects;
	dst->exclude_objects = clone_list(src->exclude_objects, src->nexclude_objects);
	dst->nexclude_objects = src->nexclude_objects;
	dst->include_attrs = clone_list(src->include_attrs, src->ninclude_attrs);
	dst->ninclude_attrs = src->ninclude_attrs;
	dst->exclude_attrs = clone_list(src->exclude_attrs, src->nexclude_attrs);
	dst->nexclude_attrs = src->nexclude_attrs;
	if (src->nobject_attrs) {
		dst->object_attrs = calloc((size_t)src->nobject_attrs, sizeof(*dst->object_attrs));
		if (!dst->object_attrs) {
			jmx_cfg_free(dst);
			return NULL;
		}
		for (i = 0; i < src->nobject_attrs; i++) {
			dst->object_attrs[i].object = dup_or_null(src->object_attrs[i].object);
			dst->object_attrs[i].attribute = dup_or_null(src->object_attrs[i].attribute);
			dst->object_attrs[i].exclude = src->object_attrs[i].exclude;
		}
		dst->nobject_attrs = src->nobject_attrs;
	}
	if (src->nrules) {
		char err[128];
		root = json_array();
		for (i = 0; i < src->nrules; i++) {
			json_t *obj = json_object();
			json_t *labels = json_object();
			int j;
			if (src->rules[i].pattern)
				json_object_set_new(obj, "pattern", json_string(src->rules[i].pattern));
			if (src->rules[i].name)
				json_object_set_new(obj, "name", json_string(src->rules[i].name));
			if (src->rules[i].help)
				json_object_set_new(obj, "help", json_string(src->rules[i].help));
			if (src->rules[i].type)
				json_object_set_new(obj, "type", json_string(src->rules[i].type));
			if (src->rules[i].value)
				json_object_set_new(obj, "value", json_string(src->rules[i].value));
			if (src->rules[i].has_factor)
				json_object_set_new(obj, "valueFactor", json_real(src->rules[i].value_factor));
			for (j = 0; j < src->rules[i].nlabels; j++)
				json_object_set_new(labels, src->rules[i].labels[j].name, json_string(src->rules[i].labels[j].value));
			if (src->rules[i].nlabels)
				json_object_set_new(obj, "labels", labels);
			else
				json_decref(labels);
			json_array_append_new(root, obj);
		}
		err[0] = 0;
		if (!load_rules(root, dst, err, sizeof(err))) {
			json_decref(root);
			jmx_cfg_free(dst);
			return NULL;
		}
		json_decref(root);
	}
	return dst;
}

static void free_list(char **list, int n)
{
	int i;
	if (!list)
		return;
	for (i = 0; i < n; i++)
		free(list[i]);
	free(list);
}

void jmx_cfg_free(jmx_target_cfg *cfg)
{
	int i;

	if (!cfg)
		return;
	free(cfg->username);
	if (cfg->password) {
		memset(cfg->password, 0, strlen(cfg->password));
		free(cfg->password);
	}
	free_list(cfg->include_objects, cfg->ninclude_objects);
	free_list(cfg->exclude_objects, cfg->nexclude_objects);
	free_list(cfg->include_attrs, cfg->ninclude_attrs);
	free_list(cfg->exclude_attrs, cfg->nexclude_attrs);
	for (i = 0; i < cfg->nobject_attrs; i++) {
		free(cfg->object_attrs[i].object);
		free(cfg->object_attrs[i].attribute);
	}
	free(cfg->object_attrs);
	for (i = 0; i < cfg->nrules; i++) {
		int j;
		free(cfg->rules[i].pattern);
		free(cfg->rules[i].name);
		free(cfg->rules[i].help);
		free(cfg->rules[i].type);
		free(cfg->rules[i].value);
		for (j = 0; j < cfg->rules[i].nlabels; j++) {
			free(cfg->rules[i].labels[j].name);
			free(cfg->rules[i].labels[j].value);
		}
		free(cfg->rules[i].labels);
		if (cfg->rules[i].compiled)
			pcre2_local_code_free(cfg->rules[i].compiled);
	}
	free(cfg->rules);
	free(cfg);
}

int jmx_cfg_auth_enabled(const jmx_target_cfg *cfg)
{
	return cfg && ((cfg->username && cfg->username[0]) || (cfg->password && cfg->password[0]));
}

const jmx_rule *jmx_rule_match_caps(const jmx_target_cfg *cfg, const char *input, int *use_default,
	char caps[][256], int capn, int *ncaps)
{
	int i;
	size_t n;

	if (use_default)
		*use_default = 0;
	if (ncaps)
		*ncaps = 0;
	if (!cfg || !cfg->nrules) {
		if (use_default)
			*use_default = 1;
		return NULL;
	}
	if (!input)
		return NULL;
	n = strlen(input);
	if (n > JMX_RULE_INPUT_MAX)
		n = JMX_RULE_INPUT_MAX;
	for (i = 0; i < cfg->nrules; i++) {
		int rc;
		pcre2_match_context *mctx;
		pcre2_match_data *md;

		if (!cfg->rules[i].compiled)
			continue;
		mctx = pcre2_local_match_context();
		if (mctx)
			pcre2_local_match_context_set_limit(mctx, 100000);
		md = pcre2_local_match_data(cfg->rules[i].compiled);
		rc = md ? pcre2_local_match(cfg->rules[i].compiled, md, mctx, 0, input, n, 0, 0)
			: PCRE2_ERROR_NOMATCH;
		if (rc >= 0) {
			int c;
			int got = rc > 0 ? rc : 1;
			if (got > 10)
				got = 10;
			if (caps && capn > 0) {
				const PCRE2_SIZE *ov = pcre2_local_get_ovector_pointer(md);
				for (c = 0; c < got && c < capn; c++) {
					PCRE2_SIZE a = ov[c * 2];
					PCRE2_SIZE b = ov[c * 2 + 1];
					caps[c][0] = 0;
					if (a != PCRE2_UNSET && b != PCRE2_UNSET && b >= a && (size_t)b <= n && (b - a) < 256) {
						memcpy(caps[c], input + a, (size_t)(b - a));
						caps[c][b - a] = 0;
					}
				}
			}
			if (ncaps)
				*ncaps = got;
			pcre2_local_match_data_free(md);
			pcre2_local_match_context_free(mctx);
			return &cfg->rules[i];
		}
		pcre2_local_match_data_free(md);
		pcre2_local_match_context_free(mctx);
	}
	return NULL;
}

const jmx_rule *jmx_rule_match(const jmx_target_cfg *cfg, const char *input, int *use_default)
{
	return jmx_rule_match_caps(cfg, input, use_default, NULL, 0, NULL);
}

void jmx_rule_expand(const char *tmpl, char caps[][256], int ncaps, char *out, size_t outlen)
{
	size_t o = 0;

	if (!out || !outlen)
		return;
	out[0] = 0;
	if (!tmpl)
		return;
	while (*tmpl && o + 1 < outlen) {
		if (tmpl[0] == '$' && tmpl[1] >= '0' && tmpl[1] <= '9') {
			int idx = tmpl[1] - '0';
			const char *rep = (caps && idx < ncaps) ? caps[idx] : "";
			size_t n = strlen(rep);
			if (o + n >= outlen)
				n = outlen - o - 1;
			memcpy(out + o, rep, n);
			o += n;
			tmpl += 2;
			continue;
		}
		out[o++] = *tmpl++;
	}
	out[o] = 0;
}
