#include <string.h>
#include <strings.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include "url.h"
#include "base64.h"
#include "common/logs.h"
#include "common/selector.h"
#include "main.h"
void url_set_proto(host_aggregator_info *hi, char **tmp, char *match, size_t size, int8_t proto, int8_t transport, char *transport_string, uint8_t tls)
{
	if (!strncmp(*tmp, match, size))
	{
		hi->proto = proto;
		hi->transport = transport;
		hi->transport_string = transport_string;
		hi->tls = tls;
		*tmp += size;
	}
}

void url_get_unix_path(host_aggregator_info *hi, char **tmp)
{
	char *end = strstr(*tmp, ":");
	if (!end)
	{
		hi->host = strdup(*tmp);
		*tmp = (void*)1;
		return;
	}
	hi->host = strndup(*tmp, end-*tmp);

	*tmp = end+1;
}

void url_get_auth_data(host_aggregator_info *hi, char **tmp)
{
	char *end = strrchr(*tmp, '@');
	if (!end)
		return;

	char *delim = memchr(*tmp, ':', end - *tmp);
	if (!delim) {
		/* user-only auth (e.g. SNMP community in udp://community@host:161/oid) */
		hi->user = strndup(*tmp, end - *tmp);
	}
	else {
		size_t sz;
		hi->user = strndup(*tmp, (delim - *tmp));
		hi->pass = strndup(delim + 1, end - delim - 1);
		hi->auth = base64_encode(*tmp, end - *tmp, &sz);
	}

	*tmp = end + 1;
}

// return symbol indicator after *tmp
// 0 == end of url
// 1 == : (port indication)
// 2 == / (path indication)
// 3 == ? (args indication)
int8_t url_get_hostname(host_aggregator_info *hi, char **tmp)
{
	char *slash;
	char *colon;
	char *params;
	int8_t rc = 0;

	if (*tmp && **tmp == '[') {
		char *rb = strchr(*tmp, ']');
		if (rb) {
			hi->host_header = strndup(*tmp + 1, (size_t)(rb - *tmp - 1));
			*tmp = rb + 1;
			if (**tmp == ':') {
				*tmp += 1;
				rc = 1;
			} else if (**tmp == '/') {
				rc = 2;
			} else if (**tmp == '?') {
				rc = 3;
			} else if (!**tmp) {
				*tmp = NULL;
				rc = 0;
			}
			if (!hi->host && hi->host_header)
				hi->host = strdup(hi->host_header);
			return rc;
		}
	}

	slash = strstr(*tmp, "/");
	colon = strstr(*tmp, ":");
	params = strstr(*tmp, "?");

	/* kmsg is a device path, like file:// — do not split on ':' or '/'. */
	if ((hi->proto == APROTO_FILE) || (hi->proto == APROTO_PROCESS) || (hi->proto == APROTO_KMSG))
	{
		hi->host_header = strdup(*tmp);
		*tmp = NULL;
	}
	else if (!slash && !colon && !params)
	{
		hi->host_header = strdup(*tmp);
		*tmp = NULL;
	}
	else if (!slash && !colon && params)
	{
		hi->host_header = strndup(*tmp, params-*tmp);
		*tmp = params;
		rc = 3;
	}
	else if (!colon)
	{
		hi->host_header = strndup(*tmp, slash-*tmp);
		*tmp = slash;
		rc = 2;
	}
	else if (!slash)
	{
		hi->host_header = strndup(*tmp, colon-*tmp);
		*tmp = colon+1;
		rc = 1;
	}
	else if (colon > slash)
	{
		hi->host_header = strndup(*tmp, slash-*tmp);
		*tmp = slash;
		rc = 2;
	}
	else if (colon < slash)
	{
		hi->host_header = strndup(*tmp, colon-*tmp);
		*tmp = colon+1;
		rc = 1;
	}

	if (!hi->host && hi->host_header)
		hi->host = strdup(hi->host_header);

	return rc;
}

void url_set_default_port(host_aggregator_info *hi)
{
	if (hi->proto == APROTO_HTTP)
		strlcpy(hi->port, "80", 3);
	if (hi->proto == APROTO_HTTPS)
		strlcpy(hi->port, "443", 4);
	if (hi->proto == APROTO_WS)
		strlcpy(hi->port, "80", 3);
	if (hi->proto == APROTO_WSS)
		strlcpy(hi->port, "443", 4);
	if (hi->proto == APROTO_KAFKA)
		strlcpy(hi->port, "9092", 5);
	if (hi->proto == APROTO_GRPC && hi->tls)
		strlcpy(hi->port, "443", 4);
	if (hi->proto == APROTO_GRPC && !hi->tls)
		strlcpy(hi->port, "80", 3);
}

void url_get_port(host_aggregator_info *hi, char **tmp)
{
	size_t portlen = strspn(*tmp, "1234567890");
	size_t n = portlen < sizeof(hi->port) - 1 ? portlen : sizeof(hi->port) - 1;

	memcpy(hi->port, *tmp, n);
	hi->port[n] = 0;
	*tmp += portlen;
}

void url_get_query(host_aggregator_info *hi, char *tmp)
{
	//printf("url_get_query: tmp %s, hi->proto %d\n", tmp, hi->proto);
	if (!tmp || !*tmp)
	{
		if ((hi->proto == APROTO_HTTP) || (hi->proto == APROTO_HTTPS))
			hi->query = strdup("/");
		else
			hi->query = calloc(1, 1);
	}
	else
	{
		if ((hi->proto == APROTO_HTTP) || (hi->proto == APROTO_HTTPS))
			hi->query = strdup(tmp);
		else
			hi->query = strdup(tmp+1);
	}
}

void url_dump(host_aggregator_info *hi)
{
	if (!hi)
		return;

	glog(L_DEBUG, "===url dump===\n");
	if (hi->transport == APROTO_DTLS)
		glog(L_DEBUG, "transport: DTLS\n");
	if (hi->transport == APROTO_TLS)
		glog(L_DEBUG, "transport: TLS\n");
	if (hi->transport == APROTO_TCP)
		glog(L_DEBUG, "transport: TCP\n");
	if (hi->transport == APROTO_UDP)
		glog(L_DEBUG, "transport: UDP\n");
	if (hi->transport == APROTO_PROCESS)
		glog(L_DEBUG, "transport: run process\n");
	if (hi->transport == APROTO_FILE)
		glog(L_DEBUG, "transport: open file\n");
	if (hi->transport == APROTO_KMSG)
		glog(L_DEBUG, "transport: kmsg\n");
	if (hi->transport == APROTO_ICMP)
		glog(L_DEBUG, "transport: icmp\n");

	if (hi->proto == APROTO_DTLS)
		glog(L_DEBUG, "proto: DTLS\n");
	if (hi->proto == APROTO_TLS)
		glog(L_DEBUG, "proto: TLS\n");
	if (hi->proto == APROTO_TCP)
		glog(L_DEBUG, "proto: TCP\n");
	if (hi->proto == APROTO_UDP)
		glog(L_DEBUG, "proto: UDP\n");
	if (hi->proto == APROTO_PROCESS)
		glog(L_DEBUG, "proto: run process\n");
	if (hi->proto == APROTO_FILE)
		glog(L_DEBUG, "proto: open file\n");
	if (hi->proto == APROTO_KMSG)
		glog(L_DEBUG, "proto: kmsg\n");
	if (hi->proto == APROTO_GRPC)
		glog(L_DEBUG, "proto: grpc\n");
	if (hi->proto == APROTO_ICMP)
		glog(L_DEBUG, "proto: icmp\n");
	if (hi->proto == APROTO_FCGI)
		glog(L_DEBUG, "proto: fastcgi\n");
	if (hi->proto == APROTO_HTTP)
		glog(L_DEBUG, "proto: http\n");
	if (hi->proto == APROTO_RESOLVER)
		glog(L_DEBUG, "proto: resolver\n");


	glog(L_DEBUG, "url parse: port=%s\n", hi->port);

	if (hi->host)
		glog(L_DEBUG, "url parse: address=%s\n", hi->host);
	if (hi->host_header)
		glog(L_DEBUG, "url parse: Host header=%s\n", hi->host_header);
	if (hi->query)
		glog(L_DEBUG, "url parse: query=%s\n", hi->query);
	if (hi->auth)
		glog(L_DEBUG, "url parse: auth enabled\n");
}

// http://example.com
// http://unix:/var/run/run.sock:example.com/
// https://user:password@example.com:443/testr?12=sdcsa:av
// tcp://:password@example.com
// tcp://user@example.com
host_aggregator_info *parse_url(char *str, size_t len)
{
	host_aggregator_info *hi = calloc(1, sizeof(*hi));
	char jmxbuf[1024];
	hi->url = strdup(str);
	hi->auth = 0;
	char *tmp = str;
	(void)len;
	/* Standard JMX service URL keeps the registry address after /jndi/rmi://. */
	if (str && !strncmp(str, "service:jmx:rmi:", 16)) {
		const char *jndi = strstr(str, "/jndi/rmi://");
		if (jndi) {
			snprintf(jmxbuf, sizeof(jmxbuf), "jmx://%s", jndi + strlen("/jndi/rmi://"));
			tmp = jmxbuf;
		}
	}
	url_set_proto(hi, &tmp, "http://unix:/", 12, APROTO_HTTP, APROTO_UNIX, "unix", 0);
	url_set_proto(hi, &tmp, "https://unix:/", 13, APROTO_HTTPS, APROTO_UNIX, "unix", 1);
	url_set_proto(hi, &tmp, "fastcgi://unix:/", 15, APROTO_FCGI, APROTO_UNIX, "unix", 0);
	url_set_proto(hi, &tmp, "tcp://unix:/", 11, APROTO_TCP, APROTO_UNIX, "unix", 0);
	url_set_proto(hi, &tmp, "tls://unix:/", 11, APROTO_TLS, APROTO_UNIX, "unix", 1);
	url_set_proto(hi, &tmp, "udp://unix:/", 11, APROTO_UDP, APROTO_UNIX, "unix", 0);
	url_set_proto(hi, &tmp, "dtls://unix:/", 12, APROTO_DTLS, APROTO_UNIX, "unix", 1);
	url_set_proto(hi, &tmp, "unix://", 7, APROTO_TCP, APROTO_UNIX, "unix", 0);
	url_set_proto(hi, &tmp, "unixgram://", 11, APROTO_UDP, APROTO_UNIXGRAM, "unixgram", 0);
	url_set_proto(hi, &tmp, "http://", 7, APROTO_HTTP, APROTO_TCP, "tcp", 0);
	url_set_proto(hi, &tmp, "https://", 8, APROTO_HTTPS, APROTO_TLS, "tcp", 1);
	url_set_proto(hi, &tmp, "grpcs://", 8, APROTO_GRPC, APROTO_TCP, "tcp", 1);
	url_set_proto(hi, &tmp, "grpc://", 7, APROTO_GRPC, APROTO_TCP, "tcp", 0);
	url_set_proto(hi, &tmp, "fastcgi://", 10, APROTO_FCGI, APROTO_TCP, "tcp", 0);
	url_set_proto(hi, &tmp, "tcp://", 6, APROTO_TCP, APROTO_TCP, "tcp", 0);
	url_set_proto(hi, &tmp, "tls://", 6, APROTO_TLS, APROTO_TCP, "tcp", 1);
	url_set_proto(hi, &tmp, "udp://", 6, APROTO_UDP, APROTO_UDP, "udp", 0);
	url_set_proto(hi, &tmp, "dtls://", 7, APROTO_DTLS, APROTO_UDP, "udp", 1);
	url_set_proto(hi, &tmp, "icmp://", 7, APROTO_ICMP, APROTO_ICMP, "icmp", 0);
	url_set_proto(hi, &tmp, "exec://", 7, APROTO_PROCESS, APROTO_PROCESS, "exec", 0);
	url_set_proto(hi, &tmp, "file://", 7, APROTO_FILE, APROTO_FILE, "file", 0);
	url_set_proto(hi, &tmp, "kmsg://", 7, APROTO_KMSG, APROTO_KMSG, "kmsg", 0);
	url_set_proto(hi, &tmp, "postgresql://", 13, APROTO_PG, APROTO_PG, "postgresql", 0);
	url_set_proto(hi, &tmp, "mysql://", 8, APROTO_MY, APROTO_MY, "mysql", 0);
	url_set_proto(hi, &tmp, "cassandra://", 12, APROTO_CASSANDR, APROTO_CASSANDR, "cassandra", 0);
	url_set_proto(hi, &tmp, "zookeeper://", 12, APROTO_ZKCONF, APROTO_ZKCONF, "zookeeper", 0);
	url_set_proto(hi, &tmp, "resolver://", 11, APROTO_RESOLVER, APROTO_RESOLVER, "resolver", 0);
	url_set_proto(hi, &tmp, "wss://",  6, APROTO_WSS, APROTO_WSS, "wss", 1);
	url_set_proto(hi, &tmp, "ws://",   5, APROTO_WS,  APROTO_WS,  "ws",  0);
	url_set_proto(hi, &tmp, "kafka://", 8, APROTO_KAFKA, APROTO_KAFKA, "kafka", 0);
	url_set_proto(hi, &tmp, "jmx://", 6, APROTO_JMX, APROTO_TCP, "tcp", 0);

	url_set_default_port(hi);

	if (hi->transport == APROTO_UNIX || hi->transport == APROTO_UNIXGRAM)
		url_get_unix_path(hi, &tmp);

	if (tmp == (void*)1)
		return hi;

	url_get_auth_data(hi, &tmp);

	int8_t indicator = url_get_hostname(hi, &tmp);

	if (indicator == 1)
		url_get_port(hi, &tmp);

	url_get_query(hi, tmp);

	//url_dump(hi);
	return hi;
}

void url_free(host_aggregator_info *hi)
{
	if (!hi)
		return;
	if (hi->host)
		free(hi->host);
	if (hi->host_header)
		free(hi->host_header);
	if (hi->query)
		free(hi->query);
	if (hi->auth)
		free(hi->auth);
	if (hi->user)
		free(hi->user);
	if (hi->pass)
		free(hi->pass);
	if (hi->url)
		free(hi->url);

	free(hi);
}

size_t url_scheme_copy(const char *url, char *out, size_t outsz)
{
	const char *sep;
	size_t n;
	size_t i;

	if (!url || !out || outsz < 2)
		return 0;
	sep = strstr(url, "://");
	if (!sep || sep == url)
		return 0;
	n = (size_t)(sep - url);
	if (n >= outsz)
		n = outsz - 1;
	for (i = 0; i < n; i++) {
		unsigned char c = (unsigned char)url[i];
		if (!(isalnum(c) || c == '+' || c == '-' || c == '.'))
			return 0;
		out[i] = (char)tolower(c);
	}
	out[n] = 0;
	return n;
}

int url_scheme_is_http_family(const char *url)
{
	char scheme[32];

	if (!url_scheme_copy(url, scheme, sizeof(scheme)))
		return 0;
	return !strcmp(scheme, "http") || !strcmp(scheme, "https");
}

int filesystem_path_is_safe(const char *path)
{
	const unsigned char *p;

	if (!path || !path[0] || path[0] != '/')
		return 0;
	for (p = (const unsigned char *)path; *p; p++) {
		unsigned char c = *p;

		if (c == '\n' || c == '\r' || c == '`' || c == '$' || c == ';' ||
		    c == '|' || c == '&')
			return 0;
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '/' || c == '-'))
			return 0;
	}
	return 1;
}

static int url_scheme_allow_has(const char *scheme, size_t len)
{
	uint64_t i;

	if (!ac || !ac->url_scheme_allow || !scheme || !len)
		return 0;
	for (i = 0; i < ac->url_scheme_allow->l; i++) {
		string *s = ac->url_scheme_allow->str[i];
		if (s && s->l == len && !strncasecmp(s->s, scheme, len))
			return 1;
	}
	return 0;
}

static int url_contains_unix_transport(const char *url, const char *unix_scheme, size_t unix_scheme_len)
{
	const char *p;
	size_t i;

	if (!url || !unix_scheme || !unix_scheme_len)
		return 0;
	p = strstr(url, "://");
	if (!p)
		return 0;
	p += 3;
	for (i = 0; unix_scheme[i]; i++) {
		if (p[i] != unix_scheme[i])
			return 0;
	}
	if (p[i] != ':')
		return 0;
	return 1;
}

int url_scheme_allowed(const char *url)
{
	char scheme[32];
	size_t n;

	if (url && !strncmp(url, "service:jmx:rmi:", 16))
		return url_scheme_allow_has("jmx", 3);
	n = url_scheme_copy(url, scheme, sizeof(scheme));
	if (!n)
		return 0;
	if (!url_scheme_allow_has(scheme, n))
		return 0;
	if (url_contains_unix_transport(url, "unix", 4))
		return url_scheme_allow_has("unix", 4);
	if (url_contains_unix_transport(url, "unixgram", 8))
		return url_scheme_allow_has("unixgram", 8);
	return 1;
}

void url_scheme_allow_free(void)
{
	if (!ac || !ac->url_scheme_allow)
		return;
	string_tokens_free(ac->url_scheme_allow);
	ac->url_scheme_allow = NULL;
}

void url_scheme_allow_init_default(void)
{
	static const char *defaults[] = {
		"http", "https", "tcp", "tls", "udp", "dtls", "icmp",
		"kmsg", "fastcgi",
		"postgresql", "mysql", "cassandra", "zookeeper",
		"resolver", "ws", "wss", "kafka", "grpc", "jmx",
		NULL
	};
	size_t i;

	if (!ac)
		return;
	url_scheme_allow_free();
	ac->url_scheme_allow = string_tokens_new();
	if (!ac->url_scheme_allow)
		return;
	for (i = 0; defaults[i]; i++)
		string_tokens_push_dupn(ac->url_scheme_allow, (char *)defaults[i], strlen(defaults[i]));
}

void url_scheme_allow_set_from_json(json_t *value)
{
	string_tokens *next;
	size_t i;
	size_t n;

	if (!ac || !value)
		return;

	next = string_tokens_new();
	if (!next)
		return;

	if (json_is_array(value)) {
		n = json_array_size(value);
		for (i = 0; i < n; i++) {
			json_t *el = json_array_get(value, i);
			const char *s;
			char scheme[32];
			size_t len;

			if (!json_is_string(el))
				continue;
			s = json_string_value(el);
			if (!s || !s[0])
				continue;
			len = url_scheme_copy(s, scheme, sizeof(scheme));
			if (!len) {
				/* bare scheme token without "://" */
				len = strlen(s);
				if (len >= sizeof(scheme))
					len = sizeof(scheme) - 1;
				for (size_t j = 0; j < len; j++)
					scheme[j] = (char)tolower((unsigned char)s[j]);
				scheme[len] = 0;
			}
			if (len)
				string_tokens_push_dupn(next, scheme, len);
		}
	} else if (json_is_string(value)) {
		const char *s = json_string_value(value);
		char scheme[32];
		size_t len;

		if (s && s[0]) {
			len = url_scheme_copy(s, scheme, sizeof(scheme));
			if (!len) {
				len = strlen(s);
				if (len >= sizeof(scheme))
					len = sizeof(scheme) - 1;
				for (size_t j = 0; j < len; j++)
					scheme[j] = (char)tolower((unsigned char)s[j]);
				scheme[len] = 0;
			}
			if (len)
				string_tokens_push_dupn(next, scheme, len);
		}
	} else {
		string_tokens_free(next);
		return;
	}

	url_scheme_allow_free();
	ac->url_scheme_allow = next;
}
