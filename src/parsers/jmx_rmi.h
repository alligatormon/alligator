#pragma once

#include <stddef.h>
#include <stdint.h>

struct jmx_target_cfg;

#define JMX_SAMPLE_LABELS 16
#define JMX_MAX_MBEANS 100000
#define JMX_MAX_SAMPLES 100000
#define JMX_MAX_ATTRS 64

typedef struct jmx_sample_label {
	char name[128];
	char value[256];
} jmx_sample_label;

typedef void (*jmx_sample_fn)(void *arg, const char *object, const char *attribute, const char *item,
	int is_int, int64_t ival, double dval, const char *text,
	const jmx_sample_label *extra, int nextra);

typedef struct jmx_session jmx_session;

enum {
	JMX_STEP_MORE = 0,
	JMX_STEP_WRITE = 1,
	JMX_STEP_RECONNECT = 2,
	JMX_STEP_DONE = 3,
	JMX_STEP_FAIL = 4
};

jmx_session *jmx_session_create(void);
void jmx_session_destroy(jmx_session *s);
int jmx_session_start(jmx_session *s, const char *host, int port, int registry_tls,
	const char *bind_name, const char *object_glob);
void jmx_session_configure(jmx_session *s, const struct jmx_target_cfg *cfg);
void jmx_session_connection_open(jmx_session *s);
int jmx_session_active(const jmx_session *s);
int jmx_session_wants_reconnect(const jmx_session *s);
void jmx_session_clear_reconnect(jmx_session *s);
const char *jmx_session_host(const jmx_session *s);
int jmx_session_port(const jmx_session *s);
int jmx_session_tls(const jmx_session *s);
int jmx_session_retry_registry_host(jmx_session *s);
int jmx_session_ready(const jmx_session *s, const uint8_t *data, size_t n);
int jmx_session_feed(jmx_session *s, const uint8_t *data, size_t n, size_t *consumed,
	jmx_sample_fn cb, void *arg, uint8_t **out, size_t *outlen);
void jmx_session_abort(jmx_session *s, const char *msg);
const char *jmx_session_error(const jmx_session *s);
int jmx_session_mbeans(const jmx_session *s);
int jmx_session_samples(const jmx_session *s);
int jmx_session_names_truncated(const jmx_session *s);
int jmx_session_attrs_truncated(const jmx_session *s);
int jmx_handshake_message(uint8_t *out, size_t outlen);

/* Exposed for unit tests. */
int jmx_ser_write_object_name(uint8_t **out, size_t *outlen, const char *name);
int jmx_ser_write_marshalled_null(uint8_t **out, size_t *outlen);
int jmx_ser_write_string_array(uint8_t **out, size_t *outlen, const char *a, const char *b);
int jmx_stub_inspect(const uint8_t *ann, size_t n, char *host, size_t hostlen, int *port, int *ssl,
	char *err, size_t errsz);
/* Deserialize one Java value and flatten numeric leaves. Used by unit tests. */
int jmx_test_flatten_value(const uint8_t *stream, size_t n, jmx_sample_fn cb, void *arg,
	char *err, size_t errsz);
int jmx_test_stub_stream(const uint8_t *stream, size_t n, char *host, size_t hostlen, int *port, int *ssl,
	char *err, size_t errsz);
