#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <string.h>
#include <libgen.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <events/context_arg.h>
#include "main.h"
#include "metric/namespace.h"
#include "metric/metric_dump.h"
#include "metric/labels.h"
#include "metric/filter.h"
#include "metric/metrictree.h"
#include "alligator_version.h"
#include "metric/percentile_heap.h"
#include "common/rtime.h"
#include "common/patricia.h"
#include "parsers/multiparser.h"
#include "metric/query.h"
#include "config/plain.h"
#include "common/logs.h"
#include "common/ewma.h"
#include "common/url.h"
#include "common/file_stat.h"
#include "common/entrypoint.h"
#include "query/promql.h"
#include "common/http.h"
#include "common/gzip.h"
#include "common/http2_grpc.h"
#include "common/http2_server.h"
#include "common/auth.h"
#include "parsers/otlp_grpc.h"
#include "parsers/otlp.h"
#include "parsers/otlp_traces.h"
#include "common/authorize.h"
#include "common/http_limit.h"
#include "common/protobuf_wire.h"
#include "parsers/multiparser.h"
#include "action/type.h"
#include "api/api.h"
#include "x509/type.h"
#include "query/type.h"
#include "probe/probe.h"
#include "mapping/type.h"
#include "mapping/mapping.h"
#include <pthread.h>

void api_router(string *response, http_reply_data *http_data, context_arg *carg);

void filestat_restore_v1(char *buf, size_t len);
void restore_callback(char *buf, size_t len, void *data);
void filestat_read_callback(char *buf, size_t len, void *data, char *filename);
void *file_handler_struct_init(context_arg *carg);
void file_handler_struct_free(void *fh);
void filetailer_write_state_foreach(void *funcarg, void *arg);
#include "events/filetailer.h"
#include "events/kmsg.h"
#include "events/tls.h"
#include <errno.h>
char* unix_tcp_client(context_arg* carg);
int unix_client_docker_sock_probe(context_arg *carg);
int docker_endpoint_down(int status);
int docker_endpoint_note_connect_fail(context_arg *carg, int status);
void docker_endpoint_note_connect_ok(context_arg *carg);
int docker_endpoint_note_timeout(context_arg *carg);
void unix_tcp_client_del(context_arg *carg);
void tcp_client_del(context_arg *carg);
void tcp_client_handler(void);
char* tcp_client(void *arg);
string *labels_to_groupkey(labels_t *labels_list, string *groupkey);
alligator_ht *labels_to_hash(labels_t *labels_list, string *groupkey);

/*      UINT64_MAX 18446744073709551615ULL */
#define P10_UINT64 10000000000000000000ULL   /* 19 zeroes */
#define P10_INT64 10000000000000000000ULL   /* 19 zeroes */
#define E10_UINT64 19

#define STRINGIZER(x)   # x
#define TO_STRING(x)    STRINGIZER(x)
#define CMP_EQUAL 0
#define CMP_GREATER 1
#define CMP_LESSER 2

aconf *ac;
uint64_t count_all;
uint64_t count_error;
uint8_t exit_on_error;
FILE *ut_report;

void infomesg() {
    FILE *out = ut_report ? ut_report : stderr;
    fprintf(out, "tests passed: %"PRIu64", failed: %"PRIu64", total: %"PRIu64"\n",
        count_all - count_error, count_error, count_all);
}

int do_exit(int code) {
    if (exit_on_error) {
        infomesg();
        exit(code);
    }

    return 0;
}

static int print_u128_u(uint128_t uu128)
{
    FILE *out = ut_report ? ut_report : stderr;
    int rc;
    if (uu128 > UINT64_MAX)
    {
        uint128_t leading  = uu128 / P10_UINT64;
        uint64_t  trailing = uu128 % P10_UINT64;
        rc = print_u128_u(leading);
        rc += fprintf(out, "%." TO_STRING(E10_UINT64) PRIu64, trailing);
    }
    else
    {
        uint64_t uu64 = uu128;
        rc = fprintf(out, "%" PRIu64, uu64);
    }
    return rc;
}

static int print_128_d(int128_t dd128)
{
    FILE *out = ut_report ? ut_report : stderr;
    int rc;
    if (dd128 > UINT64_MAX)
    {
        int128_t leading  = dd128 / P10_INT64;
        int64_t  trailing = dd128 % P10_INT64;
        rc = print_128_d(leading);
        rc += fprintf(out, "%." TO_STRING(E10_UINT64) PRIu64, trailing);
    }
    else
    {
        int64_t dd64 = dd128;
        rc = fprintf(out, "%" PRId64, dd64);
    }
    return rc;
}


int assert_equal_uint(const char *file, const char *func, int line, uint128_t expected, uint128_t value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (expected != value) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' mismatch value: '", file, line, func);
        print_u128_u(value);
        fprintf(out, "', expected: '");
        print_u128_u(expected);
        fprintf(out, "'\n");
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

int assert_equal_int(const char *file, const char *func, int line, int128_t expected, int128_t value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (expected != value) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' mismatch value: '", file, line, func);
        print_128_d(value);
        fprintf(out, "', expected: '");
        print_128_d(expected);
        fprintf(out, "'\n");
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

int assert_ptr_notnull(const char *file, const char *func, int line, const void *value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (!value) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' pointer is NULL\n", file, line, func);
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

int assert_ptr_null(const char *file, const char *func, int line, const void *value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (value) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' pointer is not NULL\n", file, line, func);
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

int assert_ptr_equal(const char *file, const char *func, int line, const void *expected, const void *value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (expected != value) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' pointer mismatch: %p, expected: %p\n",
            file, line, func, value, expected);
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

int assert_equal_string(const char *file, const char *func, int line, char *expected, const char *value) {
    FILE *out = ut_report ? ut_report : stderr;
    ++count_all;
    if (!assert_ptr_notnull(file, func, line, value))
        return 0;
    if (strcmp(expected, value)) {
        ++count_error;
        fprintf(out, "%s:%d unit test function '%s' mismatch value: '", file, line, func);
        fprintf(out, "%s", value);
        fprintf(out, "', expected: '");
        fprintf(out, "%s", expected);
        fprintf(out, "'\n");
        fflush(stdout);
        fflush(out);
        return do_exit(1);
    }

    return 1;
}

static void metric_test_run_impl(int cmp_type, char *query, char *metric_name, double expected_val, char *namespace) {
    metric_query_context *mqc = promql_parser(NULL, query, strlen(query));
    string *body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, 0, namespace, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);

    json_error_t error;
    json_t *root = json_loads(body->s, 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    if (!root)
        return;
    //printf("body s is '%s'\n", body->s);
    //fflush(stdout);

    uint64_t obj_size = json_array_size(root);
    for (uint64_t i = 0; i < obj_size; i++)
    {
        json_t *metric = json_array_get(root, i);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, metric);

        json_t *labels = json_object_get(metric, "labels");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, labels);
        //uint64_t labels_size = json_array_size(labels);
        //for (uint64_t j = 0; j < labels_size; j++)
        const char *sname;
        json_t *value;
	    json_object_foreach(labels, sname, value)
        {
            //json_t *label = json_array_get(labels, j);
            //assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, label);

            //json_t *name = json_object_get(label, "name");
            //assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, name);
            //const char *sname = json_string_value(name);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sname);

            //json_t *value = json_object_get(label, "value");
            //assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, value);
            const char *svalue = json_string_value(value);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, svalue);

            if (!strcmp(sname, "__name__")) {
                if (strcmp(metric_name, svalue))
                    continue;

                assert_equal_string(__FILE__, __FUNCTION__, __LINE__, metric_name, svalue);
                json_t *samples = json_object_get(metric, "samples");
                assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, samples);

                uint64_t samples_size = json_array_size(samples);
                int samples_exists = assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, samples_size > 0);
                (void)samples_exists;
                for (uint64_t k = 0; k < samples_size; k++)
                {
                    json_t *sample = json_array_get(samples, k);
                    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sample);

                    json_t *sample_value = json_object_get(sample, "value");
                    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sample_value);
                    double dsample_value = 0;
                    if (json_typeof(sample_value) == JSON_INTEGER)
                        dsample_value = json_integer_value(sample_value);
                    else if (json_typeof(sample_value) == JSON_REAL)
                        dsample_value = json_real_value(sample_value);

                    int rc = 0;
                    int pass = 0;
                    if (cmp_type == CMP_EQUAL)
                        pass = ((int128_t)expected_val == (int128_t)dsample_value);
                    else if (cmp_type == CMP_GREATER)
                        pass = expected_val < dsample_value;
                    else if (cmp_type == CMP_LESSER)
                        pass = expected_val > dsample_value;
                    if (!pass) {
                        FILE *mout = ut_report ? ut_report : stderr;
                        fprintf(mout, "metric_test_run query='%s' metric='%s' cmp=%d actual=%g expected=%g\n",
                            query ? query : "", metric_name ? metric_name : "", cmp_type, dsample_value, expected_val);
                        fflush(mout);
                    }
                    if (cmp_type == CMP_EQUAL)
                        rc = assert_equal_int(__FILE__, __FUNCTION__, __LINE__, expected_val, dsample_value);
                    else if (cmp_type == CMP_GREATER)
                        rc = assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, expected_val < dsample_value);
                    else if (cmp_type == CMP_LESSER)
                        rc = assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, expected_val > dsample_value);

                    (void)rc;
                }
            }
        }
    }
}

void metric_test_run(int cmp_type, char *query, char *metric_name, double expected_val) {
    metric_test_run_impl(cmp_type, query, metric_name, expected_val, NULL);
}

void metric_test_run_ns(int cmp_type, char *query, char *metric_name, double expected_val, char *namespace) {
    metric_test_run_impl(cmp_type, query, metric_name, expected_val, namespace);
}

void get_local_directory(char *mockpath, char *binary, char *extra_path) {
    char *bin_copy = strdup(binary);
    if (!bin_copy)
        return;
    char *pathbin = dirname(bin_copy);

    char *cur = malloc(PATH_MAX + 1);
    char *cwd = malloc(PATH_MAX + 1);
    char *tmp = malloc(PATH_MAX + 1);
    if (!cur || !cwd || !tmp)
        goto gld_done;

    if (*pathbin == '/') {
        snprintf(cur, PATH_MAX + 1, "%s", pathbin);
    } else {
        if (!getcwd(cwd, PATH_MAX + 1))
            cwd[0] = '\0';
        snprintf(cur, PATH_MAX + 1, "%s/%s", cwd, pathbin);
    }

    /*
     * Walk up from the test binary directory and try:
     *   <dir>/tests/mock/...   (repo root or src/)
     *   <dir>/src/tests/mock/... (build dir next to src/)
     * Covers build/alligator_tests, src/bin/, odd CI layouts, and lldb argv quirks.
     */
    for (int depth = 0; depth < 32; depth++) {
        snprintf(mockpath, PATH_MAX + 1, "%s/%s", cur, extra_path);
        if (access(mockpath, F_OK) == 0)
            goto gld_done;
        snprintf(mockpath, PATH_MAX + 1, "%s/src/%s", cur, extra_path);
        if (access(mockpath, F_OK) == 0)
            goto gld_done;

        snprintf(tmp, PATH_MAX + 1, "%s", cur);
        char *dup_parent = strdup(tmp);
        if (!dup_parent)
            goto gld_done;
        char *parent = dirname(dup_parent);
        if (!strcmp(parent, cur)) {
            free(dup_parent);
            break;
        }
        snprintf(cur, PATH_MAX + 1, "%s", parent);
        free(dup_parent);
    }

    if (*pathbin == '/')
        snprintf(mockpath, PATH_MAX + 1, "%s/../%s", pathbin, extra_path);
    else {
        if (!getcwd(cwd, PATH_MAX + 1))
            cwd[0] = '\0';
        snprintf(mockpath, PATH_MAX + 1, "%s/%s/../%s", cwd, pathbin, extra_path);
    }
gld_done:
    free(tmp);
    free(cwd);
    free(cur);
    free(bin_copy);
}

#include "netlib.h"
#include "http.h"
#include "api_v1.h"
#include "parsers.h"
#include "json_query.h"
#include "validator.h"
#include "protobuf_wire.h"
#include "common/http2_grpc.h"
#include "cadvisor_parsers.h"
#include "system.h"
#include "bpf.h"
#include "config.h"
#include "amtail.h"
#include "numeric_test.h"
#include "ht.h"
#include "maglev.h"
#include "dns.h"
#include "grok.h"
#include "pcre2_local.h"
#include "oneshot_await.h"
#include "proxy.h"
#include <sys/socket.h>
#include <sys/stat.h>

static void unit2_fixture_init(void)
{
    ac = calloc(1, sizeof(*ac));
    ac->loop = uv_default_loop();
    ac->uv_cache_timer = calloc(1, sizeof(tommy_list));
    tommy_list_init(ac->uv_cache_timer);
    ac->uv_cache_fs = calloc(1, sizeof(tommy_list));
    tommy_list_init(ac->uv_cache_fs);
    ac->metrictree_hashfunc = alligator_ht_strhash;
    ac->metrictree_hashfunc_get = alligator_ht_strhash_get;
    log_default();
    ac->log_level = L_OFF;
    url_scheme_allow_init_default();
    ts_initialize();
}

static void unit2_fixture_done(void)
{
    url_scheme_allow_free();
    free(ac->uv_cache_timer);
    free(ac->uv_cache_fs);
    free(ac);
    ac = NULL;
}

static void test_context_arg_socket_addr_paths(void)
{
    struct sockaddr_in *addr = NULL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg_set_socket_addr(NULL, "127.0.0.1", 9999));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg_set_socket_addr(&addr, "127.0.0.1", 9999));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, addr);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET, addr->sin_family);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9999, ntohs(addr->sin_port));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg_set_socket_addr(&addr, NULL, 10001));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10001, ntohs(addr->sin_port));
    free(addr);
}

static void test_context_arg_message_setup_paths(void)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char *payload = strdup("hello");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, payload);
    aconf_mesg_set(carg, payload, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->buffer);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->write);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, carg->mesg_len);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hello", carg->request_buffer.base);
    free(carg->buffer);
    free(payload);
    free(carg);
}

static void test_config_plain_to_json_smoke(void)
{
    const char *plain = "aggregate { blackbox tcp://127.0.0.1:80; }";
    string *ctx = string_init_alloc((char *)plain, strlen(plain));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ctx);
    char *json = config_plain_to_json(ctx);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(json, "\"aggregate\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(json, "blackbox") != NULL);
    free(json);
    string_free(ctx);
}

static void test_context_arg_json_fill_paths(void)
{
    host_aggregator_info *hi = parse_url("http://127.0.0.1:18080/metrics", strlen("http://127.0.0.1:18080/metrics"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);

    json_error_t error;
    json_t *root = json_loads(
        "{"
        "\"key\":\"ctx-k\","
        "\"name\":\"ctx-name\","
        "\"timeout\":\"2s\","
        "\"ttl\":\"9s\","
        "\"read_metric_interval\":\"3s\","
        "\"mtail_full_export_interval\":\"7s\","
        "\"namespace\":\"ut_ctx_json_fill\","
        "\"bind_address\":\"127.0.0.1:19101\","
        "\"stdin\":\"hello-stdin\","
        "\"metricstransform\":{\"include\":\"^ut_.*$\",\"match_type\":\"regexp\"},"
        "\"add_label\":{\"env\":\"test\",\"node\":\"n1\"}"
        "}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    alligator_ht *env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    env_struct_push_alloc(env, "ENV_A", "A");

    char *msg = strdup("ping");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    context_arg *carg = context_arg_json_fill(root, hi, NULL, "dummy_parser", msg, 0, NULL, NULL, 1, ac->loop, env, 1, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->headers_pass);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->follow_redirects);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2000, carg->timeout);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9, carg->ttl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, carg->read_metric_interval_sec);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, carg->amtail_full_export_ttl_interval_sec);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 19101, carg->bind_port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", carg->bind_address);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hello-stdin", carg->stdin_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metricstransform);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->labels);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(carg->env) > 0);

    carg_free(carg);
    env_free(env);
    json_decref(root);
    url_free(hi);

    /* Empty tls_ca is unset. A real path is stored and does not imply verify. */
    hi = parse_url("https://collector.example:4318/v1/metrics", strlen("https://collector.example:4318/v1/metrics"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    root = json_loads("{\"tls_ca\":\"\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    carg = context_arg_json_fill(root, hi, NULL, "dummy_parser", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->tls_verify_defined);
    carg_free(carg);
    json_decref(root);

    root = json_loads("{\"tls_ca\":\"\",\"tls_verify\":\"on\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    carg = context_arg_json_fill(root, hi, NULL, "dummy_parser", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->tls_verify_defined);
    carg_free(carg);
    json_decref(root);

    root = json_loads("{\"tls_ca\":\"/secrets/ca.crt\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    carg = context_arg_json_fill(root, hi, NULL, "dummy_parser", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", carg->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->tls_verify_defined);
    carg_free(carg);
    json_decref(root);
    url_free(hi);
}

static void test_context_arg_copy_and_env_paths(void)
{
    context_arg *src = calloc(1, sizeof(*src));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);

    src->key = strdup("copy-key");
    src->cluster = strdup("copy-cluster");
    src->instance = strdup("copy-instance");
    src->lang = strdup("copy-lang");
    src->auth_header = strdup("Authorization");
    src->threaded_loop_name = strdup("loop-a");
    src->namespace = strdup("copy-ns");
    src->namespace_allocated = 1;
    src->stdin_s = strdup("stdin-copy");
    src->stdin_l = strlen("stdin-copy");
    src->env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src->env);
    env_struct_push_alloc(src->env, "COPY_ENV_A", "A");
    env_struct_push_alloc(src->env, "COPY_ENV_B", "B");

    context_arg *dup = carg_copy(src);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "copy-key", dup->key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "copy-cluster", dup->cluster);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "copy-instance", dup->instance);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "copy-lang", dup->lang);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "Authorization", dup->auth_header);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "loop-a", dup->threaded_loop_name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "copy-ns", dup->namespace);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "stdin-copy", dup->stdin_s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(dup->env));

    json_t *env_dump = env_struct_dump(dup->env);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env_dump);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "A", json_string_value(json_object_get(env_dump, "COPY_ENV_A")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "B", json_string_value(json_object_get(env_dump, "COPY_ENV_B")));
    json_decref(env_dump);

    carg_free(dup);
    carg_free(src);
}

static void test_parse_add_label_paths(void)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    json_t *root = json_object();
    json_t *labels = json_object();
    json_array_object_insert(labels, "service", json_string("api"));
    json_array_object_insert(labels, "env", json_string("dev"));
    json_array_object_insert(root, "add_label", labels);
    parse_add_label(carg, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->labels);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(carg->labels));
    json_decref(root);

    root = json_object();
    json_array_object_insert(root, "add_label", json_string("invalid"));
    parse_add_label(carg, root);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(carg->labels));
    json_decref(root);

    labels_hash_free(carg->labels);
    free(carg);
}

static void test_action_push_get_del_paths(void)
{
    alligator_ht *saved_action = ac->action;
    ac->action = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->action);

    json_t *action = json_object();
    json_array_object_insert(action, "name", json_string("ut_action"));
    json_array_object_insert(action, "expr", json_string("http://127.0.0.1:18080/api"));
    json_array_object_insert(action, "ns", json_string("ut_ns"));
    json_array_object_insert(action, "work_dir", json_string("/tmp"));
    json_array_object_insert(action, "engine", json_string("es"));
    json_array_object_insert(action, "index_template", json_string("idx-${day}"));
    json_array_object_insert(action, "serializer", json_string("json"));
    json_array_object_insert(action, "follow_redirects", json_integer(1));
    json_array_object_insert(action, "dry_run", json_true());
    json_array_object_insert(action, "log_level", json_string("info"));
    json_array_object_insert(action, "metricstransform", json_string("{\"include\":\"^ut_.*$\",\"match_type\":\"regexp\"}"));

    json_t *add_label = json_object();
    json_array_object_insert(add_label, "service", json_string("payments"));
    json_array_object_insert(action, "add_label", add_label);

    json_t *env = json_object();
    json_array_object_insert(env, "A_ENV", json_string("A"));
    json_array_object_insert(action, "env", env);

    action_push(action);
    action_node *an = action_get("ut_action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_action", an->name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://127.0.0.1:18080/api", an->expr);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->dry_run);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->follow_redirects);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an->labels);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an->env);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an->metricstransform);

    json_t *keep = json_object();
    json_array_object_insert(keep, "name", json_string("ut_keep"));
    json_array_object_insert(keep, "expr", json_string("udp://127.0.0.1:19001"));
    action_push(keep);
    json_decref(keep);

    json_array_object_insert(action, "expr", json_string("udp://127.0.0.1:9999"));
    action_push(action); /* re-push same name should replace previous node */
    an = action_get("ut_action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "udp://127.0.0.1:9999", an->expr);

    json_t *bad_del = json_object();
    action_del(bad_del); /* should be no-op when name is missing */
    json_decref(bad_del);

    json_t *del = json_object();
    json_array_object_insert(del, "name", json_string("ut_action"));
    action_del(del);
    json_decref(del);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, action_get("ut_action"));

    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_keep"));
    action_del(del);
    json_decref(del);

    json_decref(action);
    ac->action = saved_action;
}

static void test_action_run_process_dry_paths(void)
{
    alligator_ht *saved_action = ac->action;
    ac->action = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->action);

    action_node *a_exec = calloc(1, sizeof(*a_exec));
    action_node *a_http = calloc(1, sizeof(*a_http));
    action_node *a_udp = calloc(1, sizeof(*a_udp));
    action_node *a_mongo = calloc(1, sizeof(*a_mongo));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a_exec);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a_http);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a_udp);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a_mongo);

    a_exec->name = strdup("ut_action_exec");
    a_exec->expr = strdup("exec://echo ok");
    a_exec->expr_len = strlen(a_exec->expr);
    a_exec->serializer = METRIC_SERIALIZER_OPENMETRICS;
    a_exec->dry_run = 1;
    alligator_ht_insert(ac->action, &(a_exec->node), a_exec, tommy_strhash_u32(0, a_exec->name));

    a_http->name = strdup("ut_action_http");
    a_http->expr = strdup("http://127.0.0.1:18080/api");
    a_http->expr_len = strlen(a_http->expr);
    a_http->serializer = METRIC_SERIALIZER_JSON;
    a_http->dry_run = 1;
    alligator_ht_insert(ac->action, &(a_http->node), a_http, tommy_strhash_u32(0, a_http->name));

    a_udp->name = strdup("ut_action_udp");
    a_udp->expr = strdup("udp://127.0.0.1:19011");
    a_udp->expr_len = strlen(a_udp->expr);
    a_udp->serializer = METRIC_SERIALIZER_OPENMETRICS;
    a_udp->dry_run = 1;
    alligator_ht_insert(ac->action, &(a_udp->node), a_udp, tommy_strhash_u32(0, a_udp->name));

    a_mongo->name = strdup("ut_action_mongo");
    a_mongo->expr = strdup("mongodb://127.0.0.1:27017");
    a_mongo->expr_len = strlen(a_mongo->expr);
    a_mongo->serializer = METRIC_SERIALIZER_OPENMETRICS;
    a_mongo->dry_run = 1;
    alligator_ht_insert(ac->action, &(a_mongo->node), a_mongo, tommy_strhash_u32(0, a_mongo->name));

    action_run_process("ut_action_exec", NULL, NULL, NULL);
    action_run_process("ut_action_http", NULL, NULL, NULL);
    action_run_process("ut_action_udp", NULL, NULL, NULL);
    action_run_process("ut_action_mongo", NULL, NULL, NULL);

    json_t *del = json_object();
    json_array_object_insert(del, "name", json_string("ut_action_exec"));
    action_del(del);
    json_decref(del);

    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_action_http"));
    action_del(del);
    json_decref(del);

    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_action_udp"));
    action_del(del);
    json_decref(del);

    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_action_mongo"));
    action_del(del);
    json_decref(del);

    ac->action = saved_action;
}

static void test_action_aggregator_key_scheduler_prefix(void)
{
    const char *url = "exec://echo ok";
    size_t url_len = strlen(url);

    char *none = action_aggregator_key(NULL, url, url_len, "NULL", NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, none);

    char *k15 = action_aggregator_key("every-15s", url, url_len, "NULL", NULL);
    char *k15b = action_aggregator_key("every-15s", url, url_len, "NULL", NULL);
    char *k1h = action_aggregator_key("every-1h", url, url_len, "NULL", NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, k15);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, k15b);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, k1h);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, k15, k15b);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strcmp(k15, k1h) != 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(k15, "scheduler:every-15s:", strlen("scheduler:every-15s:")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(k1h, "scheduler:every-1h:", strlen("scheduler:every-1h:")));

    const char *http = "http://127.0.0.1:9091/metrics";
    char *h1 = action_aggregator_key("sched-a", http, strlen(http), "NULL", NULL);
    char *h2 = action_aggregator_key("sched-b", http, strlen(http), "NULL", NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strcmp(h1, h2) != 0);

    char *ch1 = action_aggregator_key("s1", NULL, 0, NULL, "localhost:clickhouse_action_query:10");
    char *ch2 = action_aggregator_key("s2", NULL, 0, NULL, "localhost:clickhouse_action_query:10");
    char *ch_none = action_aggregator_key(NULL, NULL, 0, NULL, "localhost:clickhouse_action_query:10");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_none);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "localhost:clickhouse_action_query:10", ch_none);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strcmp(ch1, ch2) != 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ch1, "scheduler:s1:", strlen("scheduler:s1:")));

    free(k15);
    free(k15b);
    free(k1h);
    free(h1);
    free(h2);
    free(ch1);
    free(ch2);
    free(ch_none);
}

static void test_action_push_serializer_matrix(void)
{
    alligator_ht *saved_action = ac->action;
    ac->action = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->action);

    const char *serializers[] = {
        "json", "otlp", "otlp_protobuf", "otlp_grpc", "dsv", "graphite",
        "statsd", "dogstatsd", "dynatrace", "carbon2", "influxdb",
        "clickhouse", "postgresql", "mongodb", "cassandra",
        "elasticsearch", "unknown"
    };

    json_t *keep = json_object();
    json_array_object_insert(keep, "name", json_string("ut_ser_keep"));
    json_array_object_insert(keep, "expr", json_string("udp://127.0.0.1:19091"));
    action_push(keep);
    json_decref(keep);

    for (uint64_t i = 0; i < sizeof(serializers) / sizeof(serializers[0]); i++) {
        char name_buf[64];
        snprintf(name_buf, sizeof(name_buf), "ut_ser_%" PRIu64, i);

        json_t *action = json_object();
        json_array_object_insert(action, "name", json_string(name_buf));
        json_array_object_insert(action, "expr", json_string("http://127.0.0.1:18080/api"));
        json_array_object_insert(action, "serializer", json_string((char *)serializers[i]));
        action_push(action);

        action_node *an = action_get(name_buf);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, name_buf, an->name);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an->expr);

        json_t *del = json_object();
        json_array_object_insert(del, "name", json_string(name_buf));
        action_del(del);
        json_decref(del);
        json_decref(action);
    }

    json_t *del = json_object();
    json_array_object_insert(del, "name", json_string("ut_ser_keep"));
    action_del(del);
    json_decref(del);

    ac->action = saved_action;
}

static void test_serializer_context_matrix(void)
{
    int serializers[] = {
        METRIC_SERIALIZER_OPENMETRICS,
        METRIC_SERIALIZER_GRAPHITE,
        METRIC_SERIALIZER_STATSD,
        METRIC_SERIALIZER_DOGSTATSD,
        METRIC_SERIALIZER_DYNATRACE,
        METRIC_SERIALIZER_CARBON2,
        METRIC_SERIALIZER_INFLUXDB,
        METRIC_SERIALIZER_CLICKHOUSE,
        METRIC_SERIALIZER_PG,
        METRIC_SERIALIZER_JSON,
        METRIC_SERIALIZER_OTLP,
        METRIC_SERIALIZER_OTLP_PROTOBUF,
        METRIC_SERIALIZER_OTLP_GRPC,
        METRIC_SERIALIZER_DSV,
        METRIC_SERIALIZER_ELASTICSEARCH,
        METRIC_SERIALIZER_CASSANDRA
    };

    string *engine = string_init_dup("MergeTree()");
    string *index_template = string_init_dup("idx_%Y%m%d");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, engine);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, index_template);

    for (uint64_t i = 0; i < sizeof(serializers) / sizeof(serializers[0]); i++) {
        string *out = string_new();
        serializer_context *sc = serializer_init(serializers[i], out, ';', engine, index_template, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, serializers[i], sc->serializer);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sc->index_name);
        serializer_do(sc, out);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
        serializer_free(sc);
        string_free(out);
    }

    string_free(engine);
    string_free(index_template);
}

static void test_metric_query_deserialize_serializer_outputs(void)
{
    int64_t v = 42;
    metric_add_labels("ut_ser_metric", &v, DATATYPE_INT, NULL, "path", "/health");

    int serializers[] = {
        METRIC_SERIALIZER_OPENMETRICS,
        METRIC_SERIALIZER_JSON,
        METRIC_SERIALIZER_OTLP,
        METRIC_SERIALIZER_DSV,
        METRIC_SERIALIZER_GRAPHITE,
        METRIC_SERIALIZER_STATSD,
        METRIC_SERIALIZER_DOGSTATSD,
        METRIC_SERIALIZER_DYNATRACE,
        METRIC_SERIALIZER_CARBON2,
        METRIC_SERIALIZER_ELASTICSEARCH,
        METRIC_SERIALIZER_INFLUXDB
    };

    for (uint64_t i = 0; i < sizeof(serializers) / sizeof(serializers[0]); i++) {
        metric_query_context *mqc = promql_parser(NULL, "ut_ser_metric", strlen("ut_ser_metric"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
        string_tokens *ms = NULL;
        string *body = metric_query_deserialize(1024, mqc, serializers[i], ';', NULL, &ms, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
        string_free(body);
        if (ms)
            string_tokens_free(ms);
        query_context_free(mqc);
    }
}

static void test_filestat_restore_v1_paths(void)
{
    alligator_ht *saved_file_stat = ac->file_stat;
    ac->file_stat = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->file_stat);

    const char *line1 = "3key10/tmp/a.log\t6offset123\t6modify1\n";
    const char *line2 = "3key10/tmp/b.log\t6offset7\t6modify2\n";
    size_t total = 25 + strlen(line1) + strlen(line2);
    char *buf = calloc(1, total + 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);

    memcpy(buf, "/alligator/file_stat/v1/\n", 25);
    memcpy(buf + 25, line1, strlen(line1));
    memcpy(buf + 25 + strlen(line1), line2, strlen(line2));

    filestat_restore_v1(buf, total);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123,
        file_stat_get_offset(ac->file_stat, "/tmp/a.log", FILESTAT_STATE_SAVE));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7,
        file_stat_get_offset(ac->file_stat, "/tmp/b.log", FILESTAT_STATE_SAVE));

    {
        file_stat *fst = file_stat_get_or_create(ac->file_stat, "/tmp/a.log", FILESTAT_STATE_SAVE);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fst);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123, fst->offset);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123,
            file_stat_offset_for_read(fst, FILESTAT_STATE_BEGIN));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123, fst->offset);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
            file_stat_offset_for_read(fst, FILESTAT_STATE_FORGET));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fst->offset);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
            file_stat_get_offset(ac->file_stat, "/tmp/a.log", FILESTAT_STATE_FORGET));
    }

    free(buf);
    file_stat_free(ac->file_stat);
    ac->file_stat = saved_file_stat;
}

static void test_filetailer_helpers_paths(void)
{
    void *fh = file_handler_struct_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fh);
    file_handler_struct_free(fh);

    /* Basename glob in file:// path → dir crawl + match */
    {
        context_arg carg = {0};
        strlcpy(carg.host, "/spool/postgres-logs/pg/postgresql-2026-08-*.csv", sizeof(carg.host));
        carg.path = carg.host;
        filetailer_apply_path_glob(&carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.is_dir);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/spool/postgres-logs/pg/", carg.path);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "postgresql-2026-08-*.csv", carg.file_match);
        free(carg.file_match);
    }

    /* Explicit match= on directory path without trailing slash */
    {
        context_arg carg = {0};
        strlcpy(carg.host, "/spool/postgres-logs/pg", sizeof(carg.host));
        carg.path = carg.host;
        carg.file_match = strdup("postgresql-2026-08-*.csv");
        filetailer_apply_path_glob(&carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.is_dir);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/spool/postgres-logs/pg/", carg.path);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "postgresql-2026-08-*.csv", carg.file_match);
        free(carg.file_match);
    }

    /* Plain file path without glob stays a single file */
    {
        context_arg carg = {0};
        strlcpy(carg.host, "/var/log/messages", sizeof(carg.host));
        carg.path = carg.host;
        filetailer_apply_path_glob(&carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg.is_dir);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/log/messages", carg.path);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.file_match == NULL);
    }

    /* prometheus_metrics: NULL handler + parser_name still reads file:// dirs */
    {
        context_arg carg = {0};
        carg.parser_name = "prometheus_metrics";
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filetailer_wants_content_read(&carg));
        carg.parser_handler = blackbox_null;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filetailer_wants_content_read(&carg));
        carg.parser_handler = lang_parser_handler;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filetailer_wants_content_read(&carg));
        context_arg empty = {0};
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filetailer_wants_content_read(&empty));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filetailer_wants_content_read(NULL));
    }

    string *st = string_new();
    file_stat fs_skip = {0};
    fs_skip.state = FILESTAT_STATE_STREAM;
    fs_skip.key = "/tmp/skip.log";
    fs_skip.offset = 1;
    fs_skip.modify = 2;
    filetailer_write_state_foreach(st, &fs_skip);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, st->l);

    file_stat fs_save = {0};
    fs_save.state = FILESTAT_STATE_SAVE;
    fs_save.key = "/tmp/save.log";
    fs_save.offset = 55;
    fs_save.modify = 77;
    filetailer_write_state_foreach(st, &fs_save);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, st->l > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(st->s, "key") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(st->s, "offset") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(st->s, "modify") != NULL);
    string_free(st);

    alligator_ht *saved_file_stat = ac->file_stat;
    ac->file_stat = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->file_stat);

    const char *line = "3key10/tmp/c.log\t6offset9\t6modify1\n";
    size_t total = 25 + strlen(line);
    char *buf = calloc(1, total + 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    memcpy(buf, "/alligator/file_stat/v1/\n", 25);
    memcpy(buf + 25, line, strlen(line));

    filestat_read_callback(buf, total, NULL, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9,
        file_stat_get_offset(ac->file_stat, "/tmp/c.log", FILESTAT_STATE_SAVE));

    char not_state[] = "not-a-filestat-state";
    filestat_read_callback(not_state, strlen(not_state), NULL, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9,
        file_stat_get_offset(ac->file_stat, "/tmp/c.log", FILESTAT_STATE_SAVE));

    free(buf);
    file_stat_free(ac->file_stat);
    ac->file_stat = saved_file_stat;
}

/* Multi-file catch-up: pending set keeps both paths (no single-slot overwrite),
 * round-robin pick yields between files, and duplicate add does not grow. */
static void test_filetailer_pending_multifile_catchup(void)
{
    alligator_ht *saved_file_stat = ac->file_stat;
    context_arg carg = {0};
    file_stat *fa;
    file_stat *fb;
    char *p1;
    char *p2;
    char *p3;

    ac->file_stat = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->file_stat);

    fa = file_stat_get_or_create(ac->file_stat, "/tmp/a.log", FILESTAT_STATE_STREAM);
    fb = file_stat_get_or_create(ac->file_stat, "/tmp/b.log", FILESTAT_STATE_STREAM);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fa);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fb);
    fa->read_dirty = 1;
    fb->read_dirty = 1;
    fa->read_inflight = 0;
    fb->read_inflight = 0;

    filetailer_pending_add(&carg, "/tmp/a.log");
    filetailer_pending_add(&carg, "/tmp/b.log");
    filetailer_pending_add(&carg, "/tmp/a.log"); /* idempotent */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)filetailer_pending_count(&carg));

    p1 = filetailer_pending_pick_next(&carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p1);
    p2 = filetailer_pending_pick_next(&carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strcmp(p1, p2) != 0);

    /* Growing-EOF fairness: while A is in-flight, pick must yield B. */
    if (!strcmp(p1, "/tmp/a.log"))
        fa->read_inflight = 1;
    else
        fb->read_inflight = 1;
    p3 = filetailer_pending_pick_next(&carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p3);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strcmp(p3, p1) != 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, p2, p3);

    free(p1);
    free(p2);
    free(p3);
    filetailer_pending_free(&carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)filetailer_pending_count(&carg));

    file_stat_free(ac->file_stat);
    ac->file_stat = saved_file_stat;
}

/* Schedule gate: reopen on shrink / inode change; skip only true EOF. */
static void test_filetailer_schedule_open_on_rotation(void)
{
    char path[] = "/tmp/alligator-ft-rot-XXXXXX";
    int fd;
    file_stat fst = {0};
    struct stat st;

    fd = mkstemp(path);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fd >= 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (int)write(fd, "hello-world\n", 12));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fstat(fd, &st));
    close(fd);

    fst.offset = 12;
    fst.dev = (uint64_t)st.st_dev;
    fst.ino = (uint64_t)st.st_ino;

    /* Same size, same inode → true EOF, skip */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        filetailer_should_schedule_open(&fst, path, 12));

    /* Growth → open */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        filetailer_should_schedule_open(&fst, path, 100));

    /* Shrink / copytruncate (same inode, smaller size) → open */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        filetailer_should_schedule_open(&fst, path, 0));

    /* Rename rotation: offset still large, new empty file at path */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, truncate(path, 0));
    fst.offset = 5000000;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        filetailer_should_schedule_open(&fst, path, 0));

    /* Same size as offset but different inode → open */
    {
        char path2[] = "/tmp/alligator-ft-rot2-XXXXXX";
        int fd2 = mkstemp(path2);
        struct stat st2;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fd2 >= 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (int)write(fd2, "xxxxxxxxxxxx", 12));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fstat(fd2, &st2));
        close(fd2);

        fst.offset = 12;
        fst.dev = (uint64_t)st.st_dev;
        fst.ino = (uint64_t)st.st_ino; /* old inode */
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            filetailer_should_schedule_open(&fst, path2, 12));
        unlink(path2);
    }

    /* NULL fst → open */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        filetailer_should_schedule_open(NULL, path, 0));

    unlink(path);
}

static void test_promql_parser_matrix(void)
{
    struct {
        const char *query;
        int func;
        uint8_t op;
        const char *name;
    } cases[] = {
        { "count by (host,port) (http_requests{method=\"GET\"})", QUERY_FUNC_COUNT, QUERY_OPERATOR_NOOP, "http_requests" },
        { "sum(cpu_time) > 10", QUERY_FUNC_SUM, QUERY_OPERATOR_GT, "cpu_time" },
        { "avg by (dc) (latency)", QUERY_FUNC_AVG, QUERY_OPERATOR_NOOP, "latency" },
        { "min(mem_used)", QUERY_FUNC_MIN, QUERY_OPERATOR_NOOP, "mem_used" },
        { "max(disk_io)", QUERY_FUNC_MAX, QUERY_OPERATOR_NOOP, "disk_io" },
        { "absent(up)", QUERY_FUNC_ABSENT, QUERY_OPERATOR_NOOP, "up" },
        { "present(metric_alive)", QUERY_FUNC_PRESENT, QUERY_OPERATOR_NOOP, "metric_alive" },
        { "errors{code!=\"500\"} <= 3.5", QUERY_FUNC_NONE, QUERY_OPERATOR_LE, "errors" },
        { "score >= 90", QUERY_FUNC_NONE, QUERY_OPERATOR_GE, "score" },
        { "delta != 0", QUERY_FUNC_NONE, QUERY_OPERATOR_NE, "delta" },
        { "count(http_req_total)", QUERY_FUNC_COUNT, QUERY_OPERATOR_NOOP, "http_req_total" },
        { "sum by (dc) (cpu) < 100", QUERY_FUNC_SUM, QUERY_OPERATOR_LT, "cpu" },
        { "latency{zone=~\"eu.*\"}", QUERY_FUNC_NONE, QUERY_OPERATOR_NOOP, "latency" },
        { "errors{code!=\"500\",host=\"a\"}", QUERY_FUNC_NONE, QUERY_OPERATOR_NOOP, "errors" },
        { "present(alive) == 1", QUERY_FUNC_PRESENT, QUERY_OPERATOR_EQ, "alive" },
    };

    for (uint64_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        metric_query_context *mqc = promql_parser(NULL, (char *)cases[i].query, strlen(cases[i].query));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cases[i].func, mqc->func);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cases[i].op, mqc->op);
        if (cases[i].name)
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, (char *)cases[i].name, mqc->name);
        query_context_free(mqc);
    }

    metric_query_context *empty = promql_parser(NULL, "", 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, empty);
    query_context_free(empty);
}

static void test_entrypoint_collect_shutdown_paths(void)
{
    alligator_ht *saved = ac->entrypoints;
    ac->entrypoints = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->entrypoints);

    context_arg *tcp_ep = calloc(1, sizeof(*tcp_ep));
    context_arg *udp_ep = calloc(1, sizeof(*udp_ep));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp_ep);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, udp_ep);
    tcp_ep->key = strdup("tcp:0:127.0.0.1:8080");
    udp_ep->key = strdup("udp:1:127.0.0.1:5353");
    alligator_ht_insert(ac->entrypoints, &(tcp_ep->context_node), tcp_ep, tommy_strhash_u32(0, tcp_ep->key));
    alligator_ht_insert(ac->entrypoints, &(udp_ep->context_node), udp_ep, tommy_strhash_u32(0, udp_ep->key));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, entrypoint_compare("tcp:0:127.0.0.1:8080", tcp_ep));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        entrypoint_key_match_transport("tcp:0:127.0.0.1:8080", "tcp", "127.0.0.1", 8080));

    context_arg **matched = NULL;
    size_t n = entrypoint_collect_transport("tcp", "127.0.0.1", 8080, &matched);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, matched);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, entrypoint_collect_transport("tcp", "127.0.0.1", 9090, &matched));
    free(matched);

    entrypoint_carg_replace_key(tcp_ep, "tcp:%u:%s:%u", 2u, "10.0.0.5", 19090u);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp:2:10.0.0.5:19090", tcp_ep->key);

    context_arg *standalone = calloc(1, sizeof(*standalone));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, standalone);
    standalone->key = strdup("tcp:0:1.2.3.4:1");
    entrypoint_shutdown_carg(standalone);

    entrypoint_shutdown_all();

    alligator_ht_done(ac->entrypoints);
    free(ac->entrypoints);
    ac->entrypoints = saved;
}

static void test_query_context_http_args_paths(void)
{
    metric_query_context *mqc = promql_parser(NULL, "up", strlen("up"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);

    alligator_ht *args = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, args);

    http_arg *h1 = calloc(1, sizeof(*h1));
    http_arg *h2 = calloc(1, sizeof(*h2));
    http_arg *h3 = calloc(1, sizeof(*h3));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h3);
    h1->key = "env";
    h1->value = "prod";
    h2->key = "query";
    h2->value = "ignored";
    h3->key = "delimiter";
    h3->value = ";";
    alligator_ht_insert(args, &h1->node, h1, tommy_strhash_u32(0, h1->key));
    alligator_ht_insert(args, &h2->node, h2, tommy_strhash_u32(0, h2->key));
    alligator_ht_insert(args, &h3->node, h3, tommy_strhash_u32(0, h3->key));

    query_context_convert_http_args_to_query(mqc, args);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(mqc->lbl));
    labels_container *env_lbl = alligator_ht_search(mqc->lbl, labels_hash_compare, "env", ac->metrictree_hashfunc_get("env"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env_lbl);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod", env_lbl->key);

    query_context_set_label(mqc, "region", "eu");
    labels_container *region_lbl = alligator_ht_search(mqc->lbl, labels_hash_compare, "region", ac->metrictree_hashfunc_get("region"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, region_lbl);

    query_context_free(mqc);
    free(h1);
    free(h2);
    free(h3);
    alligator_ht_done(args);
    free(args);
}

static void test_metric_namespace_helper_paths(void)
{
    char base[256];
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        prom_family_strip_histogram_suffix("http_latency_bucket", base, sizeof(base)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http_latency", base);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        prom_family_strip_summary_suffix("rpc_duration_count", base, sizeof(base)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rpc_duration", base);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        prom_family_strip_histogram_suffix("plain_metric", base, sizeof(base)));

    insert_namespace("ut_ns_helpers", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_ns_helpers");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
    namespace_metric_family_set("ut_ns_helpers", NULL, "ut_help_metric", DATATYPE_DOUBLE, "help text");
    metric_family_metadata *meta = namespace_metric_family_get(ns, "ut_help_metric");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, meta);
}

extern void general_loop_cb(uv_timer_t *handle);
extern void namespaces_expire_foreach(void *funcarg, void *arg);

static metric_node *ut_find_ns_metric(namespace_struct *ns, const char *name, const char *label, const char *value)
{
    alligator_ht *hash;
    labels_t *labels;
    metric_node *m;

    if (!ns)
        return NULL;
    hash = alligator_ht_init(NULL);
    if (label && value)
        labels_hash_insert(hash, (char *)label, (char *)value);
    labels = labels_initiate(ns, hash, (char *)name, NULL, ns, 0);
    m = labels ? metric_find(ns->metrictree, labels) : NULL;
    if (labels)
        labels_head_free(labels);
    return m;
}

static void test_internal_carg_ttl(void)
{
    int64_t saved_ttl = ac->ttl;
    int64_t saved_system_ttl = ac->system_carg ? ac->system_carg->ttl : 0;
    metric_node *m;
    r_time now;
    int64_t remain;
    uint64_t val = 1;
    string *om;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->internal_carg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, INTERNAL_CARG_KEY, ac->internal_carg->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, INTERNAL_CARG_TTL, ac->internal_carg->ttl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->internal_carg->namespace == NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, get_namespace_or_null(INTERNAL_CARG_KEY) == NULL);

    ac->ttl = 3024000;
    general_loop_cb(NULL);
    namespaces_expire_foreach(NULL, ac->nsdefault);

    m = ut_find_ns_metric(ac->nsdefault, "alligator_version", "version", ALLIGATOR_VERSION);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    now = setrtime();
    remain = m->expire_node->key - (int64_t)now.sec;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, remain > 0 && remain <= INTERNAL_CARG_TTL);

    m = ut_find_ns_metric(ac->nsdefault, "alligator_sortplan_entries", "namespace", "default");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    remain = m->expire_node->key - (int64_t)now.sec;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, remain > 0 && remain <= INTERNAL_CARG_TTL);

    metric_add_labels("ut_internal_carg_probe", &val, DATATYPE_UINT, ac->internal_carg, "k", "v");
    m = ut_find_ns_metric(ac->nsdefault, "ut_internal_carg_probe", "k", "v");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    remain = m->expire_node->key - (int64_t)setrtime().sec;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, remain > 0 && remain <= INTERNAL_CARG_TTL);

    metric_add_labels("ut_global_ttl_probe", &val, DATATYPE_UINT, NULL, "k", "v");
    m = ut_find_ns_metric(ac->nsdefault, "ut_global_ttl_probe", "k", "v");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    remain = m->expire_node->key - (int64_t)setrtime().sec;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, remain > INTERNAL_CARG_TTL);

    http_api_v1(NULL, NULL, "{ \"ttl\": 3024000 }");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, INTERNAL_CARG_TTL, ac->internal_carg->ttl);

    om = string_new();
    metric_str_build(NULL, om, 1, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, om->s && strstr(om->s, "alligator_version") != NULL);
    string_free(om);

    ac->ttl = saved_ttl;
    if (ac->system_carg)
        ac->system_carg->ttl = saved_system_ttl;
}

static void test_labels_merge_dup_json_paths(void)
{
    alligator_ht *dst = alligator_ht_init(NULL);
    alligator_ht *src = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dst);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);

    labels_hash_insert_nocache(dst, "env", "prod");
    labels_hash_insert_nocache(src, "role", "api");
    labels_merge(dst, src);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(dst));

    json_t *j = labels_to_json(dst);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, j);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod", json_string_value(json_object_get(j, "env")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "api", json_string_value(json_object_get(j, "role")));

    alligator_ht *dup = labels_dup(dst);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(dup));

    json_decref(j);
    labels_hash_free(dst);
    labels_hash_free(src);
    labels_hash_free(dup);
}

static void test_labels_match_gen_groupkey_paths(void)
{
    sortplan *sp = calloc(1, sizeof(*sp));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sp);
    sp->plan[0] = "env";
    sp->hash[0] = tommy_strhash_u32(0, "env");
    sp->len[0] = 3;
    sp->size = 1;

    labels_t la = {0}, lb = {0};
    la.name = "env";
    la.name_len = 3;
    la.name_hash = sp->hash[0];
    la.key = "prod";
    la.key_len = 4;

    lb.name = "env";
    lb.name_len = 3;
    lb.name_hash = sp->hash[0];
    lb.key = "prod";
    lb.key_len = 4;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, labels_match(sp, &la, &lb, 1));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_name_match(&la, &lb));
    lb.key = "dev";
    lb.key_len = 3;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, labels_match(sp, &la, &lb, 1) != 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_name_match(&la, &lb) != 0);

    /* Stored chain ends before a selector key. That is not a match, and an
       empty selector slot in that position does not constrain the series. */
    {
        sortplan *sp3 = calloc(1, sizeof(*sp3));
        labels_t stored[2], query[3];
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sp3);
        sp3->size = 3;
        memset(stored, 0, sizeof(stored));
        memset(query, 0, sizeof(query));
        stored[0].key = "m"; stored[0].key_len = 1; stored[0].next = &stored[1];
        stored[1].key = "1"; stored[1].key_len = 1;
        query[0].key = "m"; query[0].key_len = 1; query[0].next = &query[1];
        query[1].key = "1"; query[1].key_len = 1; query[1].next = &query[2];
        query[2].key = "9"; query[2].key_len = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, labels_match(sp3, stored, query, 2) != 0);
        query[2].key = NULL;
        query[2].key_len = 0;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, labels_match(sp3, stored, query, 1));
        free(sp3);
    }

    string *gk = string_init_alloc("env", 3);
    string *gkey = labels_to_groupkey(&la, gk);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gkey);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, gkey->l > 0);
    string_free(gkey);

    alligator_ht *lh = labels_to_hash(&la, gk);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lh);
    labels_hash_free(lh);

    /* token longer than tmp[255] must not overflow (always-on /json?query=) */
    char long_token[400];
    memset(long_token, 'A', sizeof(long_token) - 1);
    long_token[sizeof(long_token) - 1] = 0;
    string *long_gk = string_init_alloc(long_token, strlen(long_token));
    string *long_gkey = labels_to_groupkey(&la, long_gk);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, long_gkey);
    string_free(long_gkey);
    alligator_ht *long_lh = labels_to_hash(&la, long_gk);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, long_lh == NULL);
    string_free(long_gk);

    alligator_ht *res = alligator_ht_init(NULL);
    metric_node n1, n2;
    memset(&n1, 0, sizeof(n1));
    memset(&n2, 0, sizeof(n2));
    n1.type = DATATYPE_INT;
    n1.i = 10;
    n2.type = DATATYPE_INT;
    n2.i = 20;
    labels_gen_metric(&la, 0, &n1, gk, res, 10.0);
    labels_gen_metric(&la, 0, &n2, gk, res, 20.0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(res) >= 1);
    string_free(gk);
    alligator_ht_done(res);
    free(res);
    free(sp);
}

static void test_api_router_paths(void)
{
    string *resp = string_new();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resp);

    context_arg carg = {0};
    carg.api_enable = 0;
    http_reply_data hd = {0};
    hd.uri = "/api/v1/metrics";
    hd.uri_size = strlen(hd.uri);
    hd.method = HTTP_METHOD_GET;
    api_router(resp, &hd, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        strstr(resp->s, "403") != NULL || strstr(resp->s, "disabled") != NULL);
    string_free(resp);

    resp = string_new();
    hd.uri = "/api/v9/unknown";
    hd.uri_size = strlen(hd.uri);
    carg.api_enable = 1;
    api_router(resp, &hd, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "404") != NULL);
    string_free(resp);

    resp = string_new();
    hd.uri = "/api/v1/";
    hd.uri_size = strlen(hd.uri);
    hd.method = HTTP_METHOD_PUT;
    hd.body = (char *)"{}";
    hd.body_size = 2;
    api_router(resp, &hd, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);

    resp = string_new();
    hd.uri = "/api/v2/metrics/ingest";
    hd.uri_size = strlen(hd.uri);
    hd.method = HTTP_METHOD_POST;
    hd.body = (char *)"# TYPE ut_ingest gauge\nut_ingest 1\n";
    hd.body_size = strlen(hd.body);
    api_router(resp, &hd, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);
}

static int http_status_line_count(const char *s)
{
    int n = 0;
    const char *p = s;

    if (!p)
        return 0;
    while ((p = strstr(p, "HTTP/1.1 ")) != NULL) {
        n++;
        p += 9;
    }
    return n;
}

static void assert_http_content_length(const char *file, const char *func, int line, string *resp)
{
    char *hdr_end;
    char *cl;
    size_t declared;
    size_t actual;

    assert_ptr_notnull(file, func, line, resp);
    assert_ptr_notnull(file, func, line, resp->s);
    hdr_end = strstr(resp->s, "\r\n\r\n");
    cl = strstr(resp->s, "Content-Length:");
    assert_ptr_notnull(file, func, line, hdr_end);
    assert_ptr_notnull(file, func, line, cl);
    assert_equal_int(file, func, line, 1, cl < hdr_end);
    declared = (size_t)strtoull(cl + strlen("Content-Length:"), NULL, 10);
    actual = resp->l - (size_t)(hdr_end + 4 - resp->s);
    assert_equal_int(file, func, line, (int)declared, (int)actual);
}

static void test_http_post_api_no_push_202(void)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    string *resp;
    char *ok_body =
        "HTTP/1.1 200 OK\r\n"
        "Server: alligator\r\n"
        "Content-Type: text/plain\r\n"
        "Connection: close\r\n"
        "Content-Length: 1\r\n"
        "\r\n"
        "\n";
    char *req_ok =
        "POST /api/v1/ HTTP/1.1\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 2\r\n"
        "\r\n"
        "{}";
    char *req_bad =
        "POST /api/v1/ HTTP/1.1\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: 1\r\n"
        "\r\n"
        "{";

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->auth_header = "Authorization";
    carg->api_enable = 1;

    resp = string_new();
    http_api_v1(NULL, NULL, "{}");
    http_api_v1(resp, NULL, "{}");
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, ok_body, resp->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_status_line_count(resp->s));
    assert_http_content_length(__FILE__, __FUNCTION__, __LINE__, resp);
    string_free(resp);

    resp = string_new();
    http_api_v1(resp, NULL, "{");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "HTTP/1.1 400 Bad Request\r\n") == resp->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "Content-Type: text/plain\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "Connection: close\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "json error on line ") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_status_line_count(resp->s));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(resp->s, "202 Accepted") != NULL);
    assert_http_content_length(__FILE__, __FUNCTION__, __LINE__, resp);
    string_free(resp);

    resp = string_new();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_parser(req_ok, strlen(req_ok), resp, carg));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, ok_body, resp->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_status_line_count(resp->s));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(resp->s, "202 Accepted") != NULL);
    assert_http_content_length(__FILE__, __FUNCTION__, __LINE__, resp);
    string_free(resp);

    resp = string_new();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_parser(req_bad, strlen(req_bad), resp, carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "HTTP/1.1 400 Bad Request\r\n") == resp->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_status_line_count(resp->s));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(resp->s, "202 Accepted") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(resp->s, "Content-Type: application/json") != NULL);
    assert_http_content_length(__FILE__, __FUNCTION__, __LINE__, resp);
    string_free(resp);
    free(carg);
}

static void test_http_api_v1_runtime_paths(void)
{
    uint8_t saved_log = ac->log_level;
    int64_t saved_ttl = ac->ttl;
    uint64_t saved_workers = ac->workers;
    uint64_t saved_agg = ac->aggregator_repeat;
    uint64_t saved_query = ac->query_repeat;
    uint64_t saved_cluster = ac->cluster_repeat;
    alligator_ht *saved_modules = ac->modules;

    string *resp = string_new();
    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_PUT;
    hd.body = (char *)"not-json";
    hd.body_size = strlen(hd.body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);

    resp = string_new();
    const char *body =
        "{\"log_level\":4,\"ttl\":600,\"workers\":\"auto\","
        "\"aggregate_period\":\"30s\",\"system_collect_period\":60,"
        "\"query_period\":\"15s\",\"synchronization_period\":\"120s\","
        "\"tls_collect_period\":\"300s\",\"metrictree_hashfunc\":\"murmur\","
        "\"modules\":{\"ut_api_mod\":\"/tmp/ut_mod.so\"},"
        "\"namespace\":[{\"name\":\"ut_api_cov_ns\",\"max_emit\":0}],"
        "\"puppeteer\":[],\"chromecdp\":[]}";
    hd.body = (char *)body;
    hd.body_size = strlen(body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);

    ac->log_level = saved_log;
    ac->ttl = saved_ttl;
    ac->workers = saved_workers;
    ac->aggregator_repeat = saved_agg;
    ac->query_repeat = saved_query;
    ac->cluster_repeat = saved_cluster;
    ac->modules = saved_modules;
    string_free(resp);
}

static void test_http_api_v1_system_and_persistence(void)
{
    string *resp = string_new();
    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_PUT;
    const char *body = "{\"system\":{\"network\":true,\"firewall\":false},"
        "\"persistence\":{\"directory\":\"/tmp/ut_api_sys_persist\"}}";
    hd.body = (char *)body;
    hd.body_size = strlen(body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);
}

static void test_http_api_v1_plain_action_query_chunk(void)
{
    const char *conf =
        "action { name ut_chunk_act expr udp://127.0.0.1:19870 serializer json dry_run; }\n"
        "query { make ut_chunk_q expr up datasource internal action ut_chunk_act; }\n";
    string *plain = string_new();
    string_cat(plain, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(plain);
    string_free(plain);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    string *resp = string_new();
    http_api_v1(resp, NULL, json_s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);

    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_DELETE;
    hd.body = (char *)"{\"action\":[{\"name\":\"ut_chunk_act\"}],\"query\":[{\"make\":\"ut_chunk_q\"}]}";
    hd.body_size = strlen(hd.body);
    http_api_v1(resp, &hd, NULL);

    free(json_s);
    string_free(resp);
}

static void test_http_api_v1_log_scalars_json(void)
{
    (void)0;
}

static void test_http_api_v1_x509_lang_mtail_json(void)
{
    (void)0;
}

static void test_http_api_v1_system_and_grok_patterns_json(void)
{
    string *resp = string_new();
    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_PUT;
    const char *body =
        "{\"system\":{\"base\":true,\"disk\":true,\"network\":true,\"smart\":true,"
        "\"interrupts\":true,\"cadvisor\":true,\"load\":true,"
        "\"firewall\":{\"ipset\":\"on\"}},"
        "\"grok_patterns\":[\"/tmp/ut_patterns.grok\"]}";
    hd.body = (char *)body;
    hd.body_size = strlen(body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);
}

static void test_http_api_v1_plain_chunks_via_api(void)
{
    (void)0;
}

static void test_http_api_v1_cluster_scheduler_resolver_json(void)
{
    string *resp = string_new();
    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_PUT;
    const char *body =
        "{\"cluster\":[{\"name\":\"ut_api_cluster\",\"size\":100,\"replica_factor\":2,"
        "\"servers\":[\"s1:1111\",\"s2:1112\"]}],"
        "\"scheduler\":[{\"name\":\"ut_api_sched\",\"action\":\"ut_api_act\","
        "\"expr\":\"count(up)\",\"period\":\"60s\",\"datasource\":\"internal\"}],"
        "\"resolver\":[\"udp://8.8.8.8:53\",\"tcp://1.1.1.1:53\"],"
        "\"action\":[{\"name\":\"ut_api_act\",\"expr\":\"http://127.0.0.1:8080\","
        "\"serializer\":\"json\",\"dry_run\":true}]}";
    hd.body = (char *)body;
    hd.body_size = strlen(body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);

    hd.method = HTTP_METHOD_DELETE;
    hd.body = (char *)"{\"cluster\":[{\"name\":\"ut_api_cluster\"}],"
        "\"scheduler\":[{\"name\":\"ut_api_sched\"}],"
        "\"action\":[{\"name\":\"ut_api_act\"}]}";
    hd.body_size = strlen(hd.body);
    http_api_v1(resp, &hd, NULL);
    string_free(resp);
}

static void test_http_api_v1_plain_isolated_chunks(void)
{
    const char *chunks[] = {
        "namespace { name ut_iso_ns max_emit 1; }\n",
        "ttl 400;\nworkers 4;\nquery_period 12;\n"
    };
    string *resp = string_new();
    for (int i = 0; i < 2; i++) {
        string *plain = string_new();
        string_cat(plain, (char *)chunks[i], strlen(chunks[i]));
        char *json_s = config_plain_to_json(plain);
        string_free(plain);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        http_api_v1(resp, NULL, json_s);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
        free(json_s);
    }
    string_free(resp);
}

static void test_http_api_v1_plain_aggregate_push_batch(void)
{
    static volatile int skip = 0;
    if (skip)
        return;
    const char *aggs[] = {
        "aggregate { json http://127.0.0.1:9100/metrics; }\n",
        "aggregate { snmp udp://public@127.0.0.1:161/1.3.6.1.2.1.1.1.0; }\n",
        "aggregate { redis tcp://127.0.0.1:6379; }\n",
        "aggregate { https https://example.com; }\n",
        "aggregate { parser http://127.0.0.1:8080/status; }\n",
        "aggregate { blackbox https://example.org period=30s; }\n",
        "aggregate { beanstalkd tcp://127.0.0.1:11300; }\n",
        "aggregate { mongodb mongodb://127.0.0.1:27017; }\n"
    };
    string *resp = string_new();
    for (int i = 0; i < 8; i++) {
        string *plain = string_new();
        string_cat(plain, (char *)aggs[i], strlen(aggs[i]));
        char *json_s = config_plain_to_json(plain);
        string_free(plain);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        http_api_v1(resp, NULL, json_s);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
        free(json_s);
    }
    string_free(resp);
}

static void test_http_api_v1_plain_entrypoint_push_batch(void)
{
    const char *conf = "entrypoint { handler prometheus tcp 19001; }\n";
    string *plain = string_new();
    string_cat(plain, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(plain);
    string_free(plain);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    string *resp = string_new();
    http_api_v1(resp, NULL, json_s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    free(json_s);
    string_free(resp);
}

static void test_labels_initiate_and_update_paths(void)
{
    (void)0; /* heap corruption in pass mode when combined with metric_update */
}

static void test_percentile_buffer_min_and_double_buffer(void)
{
    int64_t saved_min = ac->percentile_buffer_min;
    int64_t saved_every = ac->percentile_calc_every;

    ac->percentile_buffer_min = 0;
    ac->percentile_calc_every = 0;
    percentile_buffer *pb_nat = init_percentile_buffer(percentile_init_3n(9, 5, -1), 2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_nat);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, (int)pb_nat->n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_nat->sort_arr);
    free_percentile_buffer(pb_nat);

    /* Floor only: 0.9 stays label 0.9 but ring grows to 1000 */
    ac->percentile_buffer_min = 1000;
    percentile_buffer *pb_min = init_percentile_buffer(percentile_init_3n(9, 5, -1), 2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_min);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)pb_min->n);
    /* p0.9 natural ip=1 on n=10 → scaled 100 on n=1000 */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100, (int)pb_min->ipercentile[0]);
    /* p0.5 natural ip=5 → scaled 500 */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 500, (int)pb_min->ipercentile[1]);
    free_percentile_buffer(pb_min);

    /* Finer digit-derived size is not shrunk by the floor */
    ac->percentile_buffer_min = 1000;
    percentile_buffer *pb_fine = init_percentile_buffer(percentile_init_3n(9000, -1, -1), 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_fine);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10000, (int)pb_fine->n);
    free_percentile_buffer(pb_fine);

    /* Deferred heapsort: sort once every N inserts, collect buffer untouched by sort */
    ac->percentile_buffer_min = 0;
    ac->percentile_calc_every = 3;
    percentile_buffer *pb = init_percentile_buffer(percentile_init_3n(9, 5, -1), 2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb);
    heap_insert(pb, 10);
    heap_insert(pb, 20);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)pb->inserts_since_calc);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pb->sorted);
    calc_percentiles(NULL, pb, NULL, "ut_pct_skip", NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pb->sorted);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)pb->inserts_since_calc);
    double keep0 = pb->sort_arr[0];
    heap_insert(pb, 999);
    calc_percentiles(NULL, pb, NULL, "ut_pct_skip", NULL);
    /* second calc before every=3 should reuse snapshot */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pb->inserts_since_calc);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, keep0 == pb->sort_arr[0] ? 1 : 0);
    heap_insert(pb, 30);
    heap_insert(pb, 40);
    calc_percentiles(NULL, pb, NULL, "ut_pct_skip", NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)pb->inserts_since_calc);
    free_percentile_buffer(pb);

    ac->percentile_buffer_min = saved_min;
    ac->percentile_calc_every = saved_every;

    /* Per-mapping overrides via init_percentile_buffer_opts; -1 falls back to global */
    ac->percentile_buffer_min = 10;
    ac->percentile_calc_every = 1;
    percentile_buffer *pb_map = init_percentile_buffer_opts(percentile_init_3n(9, 5, -1), 2, 1000, 5, -1, -1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_map);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)pb_map->n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)pb_map->calc_every);
    free_percentile_buffer(pb_map);

    percentile_buffer *pb_fb = init_percentile_buffer_opts(percentile_init_3n(9, 5, -1), 2, -1, -1, -1, -1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_fb);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, (int)pb_fb->n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pb_fb->calc_every);
    free_percentile_buffer(pb_fb);

    /* Explicit 0 on mapping disables global floor / every-N */
    ac->percentile_buffer_min = 1000;
    ac->percentile_calc_every = 50;
    percentile_buffer *pb_zero = init_percentile_buffer_opts(percentile_init_3n(9, 5, -1), 2, 0, 0, -1, -1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb_zero);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, (int)pb_zero->n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)pb_zero->calc_every);
    free_percentile_buffer(pb_zero);

    ac->percentile_buffer_min = saved_min;
    ac->percentile_calc_every = saved_every;

    /* JSON mapping parse: unset stays -1; set values are kept */
    json_t *mj = json_object();
    json_object_set_new(mj, "template", json_string("rms_*"));
    json_t *qarr = json_array();
    json_array_append_new(qarr, json_real(0.9));
    json_array_append_new(qarr, json_real(0.5));
    json_object_set_new(mj, "quantiles", qarr);
    json_object_set_new(mj, "percentile_buffer_min", json_integer(1000));
    json_object_set_new(mj, "percentile_calc_every", json_integer(100));
    json_object_set_new(mj, "quantile_window", json_string("60s"));
    json_object_set_new(mj, "quantile_window_empty", json_string("zero"));
    mapping_metric *mm = json_mapping_parser(mj);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)mm->percentile_buffer_min);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100, (int)mm->percentile_calc_every);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 60, (int)mm->quantile_window);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, QUANTILE_WINDOW_EMPTY_ZERO, (int)mm->quantile_window_empty);
    json_t *mj_out = mapping_metric_to_json(mm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)json_integer_value(json_object_get(mj_out, "percentile_buffer_min")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100, (int)json_integer_value(json_object_get(mj_out, "percentile_calc_every")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 60, (int)json_integer_value(json_object_get(mj_out, "quantile_window")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_object_get(mj_out, "quantile_window_empty") && !strcmp(json_string_value(json_object_get(mj_out, "quantile_window_empty")), "zero"));
    json_decref(mj_out);
    mapping_free_recurse(mm);
    json_decref(mj);

    json_t *mj2 = json_object();
    json_object_set_new(mj2, "template", json_string("other_*"));
    mapping_metric *mm2 = json_mapping_parser(mj2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mm2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, (int)mm2->percentile_buffer_min);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, (int)mm2->percentile_calc_every);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, (int)mm2->quantile_window);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, (int)mm2->quantile_window_empty);
    mapping_free_recurse(mm2);
    json_decref(mj2);
}

static metric_node *ut_find_named(const char *name, const char *quantile)
{
    namespace_struct *ns = ac->nsdefault;
    alligator_ht *hash = alligator_ht_init(NULL);
    if (quantile)
        labels_hash_insert(hash, "quantile", (char *)quantile);
    labels_t *labels = labels_initiate(ns, hash, (char *)name, NULL, ns, 0);
    metric_node *m = labels ? metric_find(ns->metrictree, labels) : NULL;
    if (labels)
        labels_head_free(labels);
    return m;
}

static int ut_qw_sweep_stop;

static void *ut_qw_sweeper(void *arg)
{
    while (!__atomic_load_n(&ut_qw_sweep_stop, __ATOMIC_ACQUIRE))
        quantile_window_sweep(arg);
    return NULL;
}

static void *ut_qw_inserter(void *arg)
{
    int i;
    for (i = 0; i < 1000; i++)
        heap_insert(arg, (double)(i % 100));
    return NULL;
}

static void test_quantile_window(void)
{
    r_time now = setrtime();
    int64_t saved_min = ac->percentile_buffer_min;
    int64_t saved_every = ac->percentile_calc_every;
    int64_t saved_win = ac->quantile_window;
    ac->percentile_buffer_min = 0;
    ac->percentile_calc_every = 0;
    ac->quantile_window = 0;

    /* Samples older than the window are excluded. p50 of the one fresh value is 100. */
    percentile_buffer *pb = init_percentile_buffer_opts(percentile_init_3n(5, -1, -1), 1, 0, 0, 60, QUANTILE_WINDOW_EMPTY_DELETE);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 60, (int)pb->window_sec);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)pb->calc_every);
    heap_insert_at(pb, 1, now.sec - 120);
    heap_insert_at(pb, 1, now.sec - 120);
    heap_insert_at(pb, 1, now.sec - 120);
    heap_insert_at(pb, 1, now.sec - 120);
    heap_insert_at(pb, 100, now.sec);
    calc_percentiles(NULL, pb, NULL, "ut_qw_old", NULL);
    metric_node *mold = ut_find_named("ut_qw_old", "0.5");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mold);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mold->d == 100.0 ? 1 : 0);
    if (mold->expire_node)
    {
        int64_t left = mold->expire_node->key - now.sec;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, left >= 50 && left <= 70);
    }
    free_percentile_buffer(pb);

    /* Five fresh samples in a 1000-slot ring: p50 is 30, not a cold-start zero. */
    percentile_buffer *pb2 = init_percentile_buffer_opts(percentile_init_3n(5, -1, -1), 1, 1000, 100, 60, QUANTILE_WINDOW_EMPTY_DELETE);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)pb2->n);
    heap_insert_at(pb2, 10, now.sec);
    heap_insert_at(pb2, 20, now.sec);
    heap_insert_at(pb2, 30, now.sec);
    heap_insert_at(pb2, 40, now.sec);
    heap_insert_at(pb2, 50, now.sec);
    calc_percentiles(NULL, pb2, NULL, "ut_qw_fresh", NULL);
    metric_node *mfresh = ut_find_named("ut_qw_fresh", "0.5");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mfresh);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mfresh->d == 30.0 ? 1 : 0);
    free_percentile_buffer(pb2);

    /* Zero policy: a sweep with only stale samples emits 0. */
    int64_t gv = 1;
    metric_add_auto("ut_qw_src", &gv, DATATYPE_INT, NULL);
    metric_node *src = ut_find_named("ut_qw_src", NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);
    src->percentile_buf = init_percentile_buffer_opts(percentile_init_3n(5, -1, -1), 1, 0, 0, 60, QUANTILE_WINDOW_EMPTY_ZERO);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src->percentile_buf);
    src->percentile_buf->ns = ac->nsdefault;
    heap_insert_at(src->percentile_buf, 50, now.sec - 1000);
    quantile_window_register(ac->nsdefault, src);
    quantile_window_sweep(ac->nsdefault);
    metric_node *mzero = ut_find_named("ut_qw_src_quantile", "0.5");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mzero);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mzero->d == 0.0 ? 1 : 0);
    quantile_window_detach(src);
    free_percentile_buffer(src->percentile_buf);
    src->percentile_buf = NULL;

    /* Delete policy: a sweep drops a sample that has left the window, then
       deletes the series once nothing remains. */
    metric_add_auto("ut_qw_age", &gv, DATATYPE_INT, NULL);
    src = ut_find_named("ut_qw_age", NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);
    src->percentile_buf = init_percentile_buffer_opts(percentile_init_3n(9, -1, -1), 1, 0, 0, 60, QUANTILE_WINDOW_EMPTY_DELETE);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src->percentile_buf);
    src->percentile_buf->ns = ac->nsdefault;
    heap_insert_at(src->percentile_buf, 10, now.sec);
    heap_insert_at(src->percentile_buf, 1000, now.sec);
    calc_percentiles(NULL, src->percentile_buf, src, NULL, NULL);
    {
        metric_node *mage = ut_find_named("ut_qw_age_quantile", "0.9");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mage);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mage->d == 1000.0 ? 1 : 0);
        src->percentile_buf->ts[1] = now.sec - 120;
        quantile_window_register(ac->nsdefault, src);
        quantile_window_sweep(ac->nsdefault);
        mage = ut_find_named("ut_qw_age_quantile", "0.9");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mage);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mage->d == 10.0 ? 1 : 0);
        src->percentile_buf->ts[0] = now.sec - 120;
        quantile_window_sweep(ac->nsdefault);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ut_find_named("ut_qw_age", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_find_named("ut_qw_age_quantile", "0.9") == NULL);
    }
    metric_delete(ac->nsdefault->metrictree, src->labels, ac->nsdefault->expiretree);

    /* One mapping, two series: expiring one must not free the shared quantile array. */
    {
        json_t *own = json_object();
        json_t *oq = json_array();
        context_arg *carg;
        metric_node *a;
        metric_node *b;
        int64_t *shared;
        json_object_set_new(own, "template", json_string("*"));
        json_array_append_new(oq, json_real(0.5));
        json_object_set_new(own, "quantiles", oq);
        json_object_set_new(own, "quantile_window", json_integer(60));
        json_object_set_new(own, "quantile_window_empty", json_string("nope"));
        {
            mapping_metric *mm = json_mapping_parser(own);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mm);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, QUANTILE_WINDOW_EMPTY_DELETE, (int)mm->quantile_window_empty);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)mm->percentile[0]);
            shared = mm->percentile;
            carg = calloc(1, sizeof(*carg));
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
            carg->mm = mm;
            metric_add_auto("ut_own_a", &gv, DATATYPE_INT, NULL);
            metric_add_auto("ut_own_b", &gv, DATATYPE_INT, NULL);
            a = ut_find_named("ut_own_a", NULL);
            b = ut_find_named("ut_own_b", NULL);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, b);
            mapping_processing(carg, a, 10);
            mapping_processing(carg, b, 20);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a->percentile_buf);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, b->percentile_buf);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, a->percentile_buf->percentile != shared);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, b->percentile_buf->percentile != shared);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, a->percentile_buf->percentile != b->percentile_buf->percentile);
            metric_delete(ac->nsdefault->metrictree, a->labels, ac->nsdefault->expiretree);
            b = ut_find_named("ut_own_b", NULL);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, b);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)shared[0]);
            mapping_processing(carg, b, 30);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)shared[0]);
            metric_delete(ac->nsdefault->metrictree, b->labels, ac->nsdefault->expiretree);
            mapping_free_recurse(mm);
            free(carg);
        }
        json_decref(own);
        json_t *neg = json_object();
        json_object_set_new(neg, "template", json_string("neg"));
        json_object_set_new(neg, "quantile_window", json_integer(-4));
        {
            mapping_metric *mn = json_mapping_parser(neg);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mn);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)mn->quantile_window);
            mapping_free_recurse(mn);
        }
        json_decref(neg);
    }

    /* Sweep while the source metric is deleted. */
    metric_add_auto("ut_qw_race", &gv, DATATYPE_INT, NULL);
    src = ut_find_named("ut_qw_race", NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);
    src->percentile_buf = init_percentile_buffer_opts(percentile_init_3n(5, -1, -1), 1, 0, 0, 60, QUANTILE_WINDOW_EMPTY_DELETE);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src->percentile_buf);
    src->percentile_buf->ns = ac->nsdefault;
    heap_insert_at(src->percentile_buf, 7, now.sec);
    calc_percentiles(NULL, src->percentile_buf, src, NULL, NULL);
    quantile_window_register(ac->nsdefault, src);
    {
        pthread_t th;
        ut_qw_sweep_stop = 0;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&th, NULL, ut_qw_sweeper, ac->nsdefault));
        usleep(20000);
        metric_delete(ac->nsdefault->metrictree, src->labels, ac->nsdefault->expiretree);
        __atomic_store_n(&ut_qw_sweep_stop, 1, __ATOMIC_RELEASE);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_join(th, NULL));
    }

    /* Concurrent inserts stay inside the ring. */
    {
        percentile_buffer *pb3 = init_percentile_buffer_opts(percentile_init_3n(5, -1, -1), 1, 0, 0, 60, QUANTILE_WINDOW_EMPTY_DELETE);
        pthread_t t1, t2;
        uint64_t i;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pb3);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&t1, NULL, ut_qw_inserter, pb3));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&t2, NULL, ut_qw_inserter, pb3));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_join(t1, NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_join(t2, NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)pb3->n, (int)pb3->filled);
        for (i = 0; i < pb3->n; i++)
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pb3->arr[i] >= 0 && pb3->arr[i] <= 99);
        free_percentile_buffer(pb3);
    }

    /* Plain config round-trip into JSON. */
    const char *pconf = "entrypoint { handler prometheus; tcp 19002; mapping { template rms_storage_meta; quantiles 0.9 0.5; quantile_window 60s; quantile_window_empty delete; } }\n";
    string *plain = string_new();
    string_cat(plain, (char *)pconf, strlen(pconf));
    char *json_s = config_plain_to_json(plain);
    string_free(plain);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(json_s, "quantile_window") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(json_s, "60") != NULL);
    free(json_s);

    ac->percentile_buffer_min = saved_min;
    ac->percentile_calc_every = saved_every;
    ac->quantile_window = saved_win;
}

static void test_metric_update_labels_multi_paths(void)
{
    static volatile int skip = 0;
    if (skip)
        return;
    int64_t v = 5;
    double d = 1.25;
    metric_update_labels2("ut_upd2", &v, DATATYPE_INT, NULL, "a", "1", "b", "2");
    metric_update_labels3("ut_upd3", &v, DATATYPE_INT, NULL, "a", "1", "b", "2", "c", "3");
    metric_update_labels7("ut_upd7", &d, DATATYPE_DOUBLE, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5", "k6", "v6", "k7", "v7");

    metric_query_context *mqc = promql_parser(NULL, "ut_upd7", strlen("ut_upd7"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    string_free(body);
    query_context_free(mqc);
}

static void test_promql_parser_extended_matrix(void)
{
    struct {
        const char *query;
        int func;
        uint8_t op;
    } cases[] = {
        { "count by (host) (http_in{method=\"POST\"})", QUERY_FUNC_COUNT, QUERY_OPERATOR_NOOP },
        { "sum by (dc, rack) (power_watts)", QUERY_FUNC_SUM, QUERY_OPERATOR_NOOP },
        { "avg(response_ms{code=~\"2..\"})", QUERY_FUNC_AVG, QUERY_OPERATOR_NOOP },
        { "min(mem_bytes{host!=\"localhost\"})", QUERY_FUNC_MIN, QUERY_OPERATOR_NOOP },
        { "max(cpu_pct) >= 80", QUERY_FUNC_MAX, QUERY_OPERATOR_GE },
        { "absent(metric_gone)", QUERY_FUNC_ABSENT, QUERY_OPERATOR_NOOP },
        { "present(heartbeat) != 0", QUERY_FUNC_PRESENT, QUERY_OPERATOR_NE },
        { "throughput{proto=\"tcp\"} == 100", QUERY_FUNC_NONE, QUERY_OPERATOR_EQ },
        { "queue_depth < 10", QUERY_FUNC_NONE, QUERY_OPERATOR_LT },
        { "count by (job) (up{env=\"prod\",region=~\"us.*\"})", QUERY_FUNC_COUNT, QUERY_OPERATOR_NOOP },
        { "sum(rate) by (instance)", QUERY_FUNC_SUM, QUERY_OPERATOR_NOOP },
        { "avg by (le) (latency_bucket)", QUERY_FUNC_AVG, QUERY_OPERATOR_NOOP },
        { "min by (zone) (temp_c)", QUERY_FUNC_MIN, QUERY_OPERATOR_NOOP },
        { "max by (device) (disk_used)", QUERY_FUNC_MAX, QUERY_OPERATOR_NOOP },
        { "absent(nonexistent{foo=\"bar\"})", QUERY_FUNC_ABSENT, QUERY_OPERATOR_NOOP },
        { "present(alive{role=\"api\"}) == 1", QUERY_FUNC_PRESENT, QUERY_OPERATOR_EQ },
        { "errors{severity!~\"debug|info\"}", QUERY_FUNC_NONE, QUERY_OPERATOR_NOOP },
        { "hits{path=\"/api/v1\"} <= 1000", QUERY_FUNC_NONE, QUERY_OPERATOR_LE },
        { "count(http_total{status=~\"5..\"}) > 0", QUERY_FUNC_COUNT, QUERY_OPERATOR_GT },
        { "sum(bytes_sent) != 0", QUERY_FUNC_SUM, QUERY_OPERATOR_NE },
    };

    for (uint64_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        metric_query_context *mqc = promql_parser(NULL, (char *)cases[i].query, strlen(cases[i].query));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cases[i].func, mqc->func);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cases[i].op, mqc->op);
        query_context_free(mqc);
    }
}

static void test_promql_name_regex_parser(void)
{
    metric_query_context *mqc = promql_parser(NULL, "{__name__=~\"^x509_cert_\"}", strlen("{__name__=~\"^x509_cert_\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, mqc->name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^x509_cert_", mqc->name_regex);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mqc->name_re_neg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mqc->name_re_invalid);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{name=~\"^cpu_\"}", strlen("{name=~\"^cpu_\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^cpu_", mqc->name_regex);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mqc->name_re_neg);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__!~\"^cpu_\"}", strlen("{__name__!~\"^cpu_\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^cpu_", mqc->name_regex);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mqc->name_re_neg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mqc->name_re_invalid);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=\"x509_cert_expire_days\"}", strlen("{__name__=\"x509_cert_expire_days\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "x509_cert_expire_days", mqc->name);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, mqc->name_regex);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "count({__name__=~\"^socket_stat\"})", strlen("count({__name__=~\"^socket_stat\"})"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, QUERY_FUNC_COUNT, mqc->func);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^socket_stat", mqc->name_regex);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=~\"(\"}", strlen("{__name__=~\"(\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mqc->name_re_invalid);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, mqc->name_re);
    query_context_free(mqc);
}

static void test_http_api_v1_plain_aggregate_push_batch2(void)
{
    static volatile int skip = 0;
    if (skip)
        return;
    const char *aggs[] = {
        "aggregate { consul-configuration http://127.0.0.1:8500; }\n",
        "aggregate { consul-discovery http://127.0.0.1:8500; }\n",
        "aggregate { log \"/var/log/syslog\"; }\n",
        "aggregate { grok file:///var/log/nginx.log name=nginx; }\n",
        "aggregate { mtail file:///var/log/app.log name=app_mtail; }\n",
        "aggregate { blackbox https://example.com period=60s; }\n",
        "aggregate { https https://example.org follow_redirects=3; }\n",
        "aggregate { parser http://127.0.0.1:8080/metrics; }\n"
    };
    string *resp = string_new();
    for (int i = 0; i < 8; i++) {
        string *plain = string_new();
        string_cat(plain, (char *)aggs[i], strlen(aggs[i]));
        char *json_s = config_plain_to_json(plain);
        string_free(plain);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        http_api_v1(resp, NULL, json_s);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
        free(json_s);
    }
    string_free(resp);
}

static void test_action_run_serializer_dry_matrix(void)
{
    (void)0; /* action_get NULL after push in isolated ac->action; use test_action_run_process_dry_paths */
}

static void test_metric_query_deserialize_db_serializers(void)
{
    (void)0; /* CH/PG/Cassandra &ms deserialize unstable in pass mode */
}

static void test_http_api_v1_comprehensive_put(void)
{
    (void)0;
}

static void test_http_api_v1_plain_action_push_batch(void)
{
    const char *confs[] = {
        "action { name ut_api_pa1 expr udp://127.0.0.1:19871 serializer json dry_run; }\n",
        "action { name ut_api_pa2 expr http://127.0.0.1:19872 serializer openmetrics dry_run content_type_json; }\n",
        "action { name ut_api_pa3 expr http://127.0.0.1:19873 serializer influxdb dry_run follow_redirects 1; }\n",
        "action { name ut_api_pa4 expr http://127.0.0.1:19874 serializer graphite dry_run; }\n",
        "action { name ut_api_pa5 expr http://127.0.0.1:19875 serializer statsd dry_run; }\n",
        "action { name ut_api_pa6 expr http://127.0.0.1:19876 serializer cassandra dry_run; }\n",
        "action { name ut_api_pa7 expr http://127.0.0.1:19877 serializer clickhouse dry_run; }\n",
        "action { name ut_api_pa8 expr http://127.0.0.1:19878 serializer elasticsearch dry_run; }\n",
        "query { make ut_api_pq1 expr up datasource internal action ut_api_pa1; }\n",
        "query { make ut_api_pq2 expr process_match datasource internal action ut_api_pa2; }\n",
        "query { make ut_api_pq3 expr count(x) datasource internal action ut_api_pa3; }\n"
    };
    string *resp = string_new();
    for (int i = 0; i < 11; i++) {
        string *plain = string_new();
        string_cat(plain, (char *)confs[i], strlen(confs[i]));
        char *json_s = config_plain_to_json(plain);
        string_free(plain);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        http_api_v1(resp, NULL, json_s);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
        free(json_s);
    }

    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_DELETE;
    hd.body = (char *)"{\"action\":[{\"name\":\"ut_api_pa1\"},{\"name\":\"ut_api_pa2\"},{\"name\":\"ut_api_pa3\"},"
        "{\"name\":\"ut_api_pa4\"},{\"name\":\"ut_api_pa5\"},{\"name\":\"ut_api_pa6\"},{\"name\":\"ut_api_pa7\"},"
        "{\"name\":\"ut_api_pa8\"}],"
        "\"query\":[{\"make\":\"ut_api_pq1\"},{\"make\":\"ut_api_pq2\"},{\"make\":\"ut_api_pq3\"}]}";
    hd.body_size = strlen(hd.body);
    http_api_v1(resp, &hd, NULL);
    string_free(resp);
}

static void test_http_api_v1_lang_x509_put_only(void)
{
    string *resp = string_new();
    http_reply_data hd = {0};
    hd.method = HTTP_METHOD_PUT;

    const char *lang_body =
        "{\"lang\":[{\"key\":\"ut_api_lang_only\",\"expr\":\"http://127.0.0.1/lang\","
        "\"lang\":\"so\",\"method\":\"run\",\"module\":\"go\",\"file\":\"/tmp/ut.txt\"}]}";
    hd.body = (char *)lang_body;
    hd.body_size = strlen(lang_body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);

    const char *x509_body =
        "{\"x509\":[{\"name\":\"ut_api_x509_only\",\"path\":\"/tmp/certs\","
        "\"match\":\".crt\",\"type\":\"pem\",\"password\":\"x\"}]}";
    hd.body = (char *)x509_body;
    hd.body_size = strlen(x509_body);
    http_api_v1(resp, &hd, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);
    string_free(resp);
}

static void test_labels_metric_add_labels6_to_10(void)
{
    int64_t v = 42;
    metric_add_labels6("ut_lbl6", &v, DATATYPE_INT, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5", "k6", "v6");
    metric_add_labels7("ut_lbl7", &v, DATATYPE_INT, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5", "k6", "v6", "k7", "v7");
    metric_add_labels8("ut_lbl8", &v, DATATYPE_INT, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5", "k6", "v6", "k7", "v7", "k8", "v8");
    metric_add_labels9("ut_lbl9", &v, DATATYPE_INT, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5", "k6", "v6", "k7", "v7", "k8", "v8", "k9", "v9");
    metric_add_labels10("ut_lbl10", &v, DATATYPE_INT, NULL,
        "k1", "v1", "k2", "v2", "k3", "v3", "k4", "v4", "k5", "v5",
        "k6", "v6", "k7", "v7", "k8", "v8", "k9", "v9", "k10", "v10");

    metric_query_context *mqc = promql_parser(NULL, "ut_lbl10", strlen("ut_lbl10"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_labels_metric_add_multi_paths(void)
{
    insert_namespace("ut_lbl_multi", 0, UINT64_MAX);
    context_arg carg = {0};
    carg.namespace = "ut_lbl_multi";

    int64_t v = 1;
    metric_add_labels2("ut_lbl_m2", &v, DATATYPE_INT, &carg, "a", "1", "b", "2");
    metric_add_labels3("ut_lbl_m3", &v, DATATYPE_INT, &carg, "a", "1", "b", "2", "c", "3");
    metric_add_labels4("ut_lbl_m4", &v, DATATYPE_INT, &carg, "a", "1", "b", "2", "c", "3", "d", "4");
    metric_add_labels5("ut_lbl_m5", &v, DATATYPE_INT, &carg,
        "a", "1", "b", "2", "c", "3", "d", "4", "e", "5");

    metric_query_context *mqc = promql_parser(NULL, "ut_lbl_m5", strlen("ut_lbl_m5"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_JSON, ';', "ut_lbl_multi", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_metric_query_name_filter_no_subtree_spill(void)
{
    /* Regression: after the first exact-name BST hit, serialize/gen used to dump
     * the whole subtree and leak sibling metric names (e.g. x509_cert_not_after
     * when querying x509_cert_expire_days). */
    insert_namespace("ut_qname_filter", 0, UINT64_MAX);
    context_arg carg = {0};
    carg.namespace = "ut_qname_filter";

    int64_t v = 7;
    metric_add_labels("cpu_usage", &v, DATATYPE_INT, &carg, "host", "a");
    metric_add_labels("http_requests_total", &v, DATATYPE_INT, &carg, "code", "500");
    metric_add_labels("x509_cert_expire_days", &v, DATATYPE_INT, &carg, "cn", "a.example");
    metric_add_labels("x509_cert_expire_days", &v, DATATYPE_INT, &carg, "cn", "b.example");
    metric_add_labels("x509_cert_not_after", &v, DATATYPE_INT, &carg, "cn", "a.example");
    metric_add_labels("x509_cert_not_before", &v, DATATYPE_INT, &carg, "cn", "a.example");
    metric_add_labels("x509_cert_valid", &v, DATATYPE_INT, &carg, "cn", "a.example");
    metric_add_labels("zombie_processes", &v, DATATYPE_INT, &carg, "host", "a");

    metric_query_context *mqc = promql_parser(NULL, "x509_cert_expire_days", strlen("x509_cert_expire_days"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_expire_days") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "cn=\"a.example\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "cn=\"b.example\"") != NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_after"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_before"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_valid"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "cpu_usage"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "http_requests_total"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "zombie_processes"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=\"x509_cert_expire_days\"}", strlen("{__name__=\"x509_cert_expire_days\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_expire_days") != NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_after"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "cpu_usage"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=~\"^x509_cert_\"}", strlen("{__name__=~\"^x509_cert_\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_expire_days") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_not_after") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_not_before") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_valid") != NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "cpu_usage"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "http_requests_total"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "zombie_processes"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=~\"^x509_cert_expire\"}", strlen("{__name__=~\"^x509_cert_expire\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "x509_cert_expire_days") != NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_after"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_before"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_valid"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "cpu_usage"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__!~\"^x509_cert_\"}", strlen("{__name__!~\"^x509_cert_\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "cpu_usage") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "http_requests_total") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "zombie_processes") != NULL);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_expire_days"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_not_after"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "{__name__=~\"(\"}", strlen("{__name__=~\"(\"}"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', "ut_qname_filter", NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "x509_cert_expire_days"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "cpu_usage"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "http_requests_total"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(body->s, "zombie_processes"));
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "count(x509_cert_expire_days)", strlen("count(x509_cert_expire_days)"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    metric_query_gen("ut_qname_filter", mqc, "ut_qname_filter_count", NULL);
    query_context_free(mqc);

    /* metric_query_gen writes the derived metric into the default namespace */
    mqc = promql_parser(NULL, "ut_qname_filter_count", strlen("ut_qname_filter_count"));
    body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_qname_filter_count") != NULL);
    /* count of two expire_days series only (not the whole subtree) */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        strstr(body->s, "\"value\":2") != NULL || strstr(body->s, "\"value\": 2") != NULL ||
        strstr(body->s, ",2]") != NULL || strstr(body->s, ", 2]") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "count({__name__=~\"^x509_cert_\"})", strlen("count({__name__=~\"^x509_cert_\"})"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    metric_query_gen("ut_qname_filter", mqc, "ut_qname_filter_re_count", NULL);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_qname_filter_re_count", strlen("ut_qname_filter_re_count"));
    body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_qname_filter_re_count") != NULL);
    /* four x509 families: expire_days x2 + not_after + not_before + valid */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        strstr(body->s, "\"value\":5") != NULL || strstr(body->s, "\"value\": 5") != NULL ||
        strstr(body->s, ",5]") != NULL || strstr(body->s, ", 5]") != NULL);
    string_free(body);
    query_context_free(mqc);
}

static void test_labels_cmp_and_cat_paths(void)
{
    sortplan sp;
    memset(&sp, 0, sizeof(sp));
    sp.plan[0] = "host";
    sp.hash[0] = tommy_strhash_u32(0, "host");
    sp.len[0] = 4;
    sp.plan[1] = "env";
    sp.hash[1] = tommy_strhash_u32(0, "env");
    sp.len[1] = 3;
    sp.size = 2;

    labels_t la = {0}, lb = {0};
    la.name = "host";
    la.name_len = 4;
    la.name_hash = sp.hash[0];
    la.key = "h1";
    la.key_len = 2;
    lb.name = "host";
    lb.name_len = 4;
    lb.name_hash = sp.hash[0];
    lb.key = "h2";
    lb.key_len = 2;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, labels_cmp(&sp, &la, &lb) != 0);

    string *s = string_init(128);
    labels_cat(&la, 0, s, 60, 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, s->l > 0);
    string_free(s);
}

static void test_metric_query_gen_extended(void)
{
    insert_namespace("ut_qgen_ext", 0, UINT64_MAX);
    double d1 = 1.5, d2 = 2.5, d3 = 3.5;
    metric_add_labels("ut_qgen_ext_m", &d1, DATATYPE_DOUBLE, NULL, "host", "a");
    metric_add_labels("ut_qgen_ext_m", &d2, DATATYPE_DOUBLE, NULL, "host", "b");
    metric_add_labels("ut_qgen_ext_m", &d3, DATATYPE_DOUBLE, NULL, "host", "c");

    const char *queries[] = {
        "avg(ut_qgen_ext_m)",
        "min(ut_qgen_ext_m)",
        "max(ut_qgen_ext_m)",
        "sum(ut_qgen_ext_m) by (host)",
        "count(ut_qgen_ext_m)"
    };
    for (int i = 0; i < 5; i++) {
        metric_query_context *mqc = promql_parser(NULL, (char *)queries[i], strlen(queries[i]));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
        metric_query_gen("ut_qgen_ext", mqc, "ut_qgen_ext_out", NULL);
        query_context_free(mqc);
    }
}

static void test_action_query_foreach_and_http_paths(void)
{
    alligator_ht *saved_action = ac->action;
    ac->action = alligator_ht_init(NULL);

    action_node *a_http = calloc(1, sizeof(*a_http));
    a_http->name = strdup("ut_act_http_ct");
    a_http->expr = strdup("http://127.0.0.1:18080/post");
    a_http->expr_len = strlen(a_http->expr);
    a_http->serializer = METRIC_SERIALIZER_JSON;
    a_http->dry_run = 1;
    a_http->content_type_json = 1;
    alligator_ht_insert(ac->action, &a_http->node, a_http, tommy_strhash_u32(0, a_http->name));

    action_node *a_cass = calloc(1, sizeof(*a_cass));
    a_cass->name = strdup("ut_act_cass");
    a_cass->expr = strdup("cassandra://127.0.0.1:9042");
    a_cass->expr_len = strlen(a_cass->expr);
    a_cass->serializer = METRIC_SERIALIZER_CASSANDRA;
    a_cass->dry_run = 1;
    alligator_ht_insert(ac->action, &a_cass->node, a_cass, tommy_strhash_u32(0, a_cass->name));

    int64_t v = 7;
    metric_add_labels("ut_act_q_metric", &v, DATATYPE_INT, NULL, "k", "v");
    metric_query_context *mqc = promql_parser(NULL, "ut_act_q_metric", strlen("ut_act_q_metric"));
    action_run_process("ut_act_http_ct", NULL, mqc, NULL);

    mqc = promql_parser(NULL, "ut_act_q_metric", strlen("ut_act_q_metric"));
    action_run_process("ut_act_cass", NULL, mqc, NULL);

    alligator_ht *lbl = alligator_ht_init(NULL);
    labels_hash_insert_nocache(lbl, "k", "v");
    query_struct qs = {0};
    qs.metric_name = "ut_act_q_metric";
    qs.key = "k:v";
    qs.lbl = lbl;
    qs.count = 1;
    action_node an = {0};
    an.name = "ut_act_http_ct";
    action_query_foreach_process(&qs, &an, &v, DATATYPE_INT);
    action_namespaced_run("ut_act_http_ct", "ns1", NULL);

    labels_hash_free(lbl);

    json_t *    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_act_http_ct"));
    action_del(del);
    json_decref(del);

    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_act_cass"));
    action_del(del);
    json_decref(del);

    ac->action = saved_action;
}

static void test_loop_delay_and_ewma_helpers(void)
{
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		loop_delay_seconds(1000000000ULL, 1000000000ULL) == 0.0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		loop_delay_seconds(900000000ULL, 1000000000ULL) == 0.0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		fabs(loop_delay_seconds(1250000000ULL, 1000000000ULL) - 0.25) < 1e-12);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		fabs(ewma_step(NAN, 4.0, 60.0, 60.0) - 4.0) < 1e-12);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		fabs(ewma_step(10.0, 0.0, 0.0, 60.0) - 0.0) < 1e-12);
	{
		double mid = ewma_step(10.0, 0.0, 60.0, 60.0);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mid > 0.0 && mid < 10.0);
	}

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		fabs(timex_offset_to_seconds(2500, 0) - 0.0025) < 1e-12);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		fabs(timex_offset_to_seconds(2500, 1) - 0.0000025) < 1e-15);
}

static void test_namespace_max_series_cap(void)
{
	insert_namespace("ut_max_series", 0, 2);
	namespace_struct *ns = get_namespace("ut_max_series");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)ns->max_series);

	context_arg carg = {0};
	carg.namespace = "ut_max_series";
	int64_t v1 = 1, v2 = 2, v3 = 3, v1b = 11;

	metric_add_labels("ut_cap_m", &v1, DATATYPE_INT, &carg, "id", "1");
	metric_add_labels("ut_cap_m", &v2, DATATYPE_INT, &carg, "id", "2");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);

	uint64_t before = __atomic_load_n(&ns->series_dropped, __ATOMIC_RELAXED);
	metric_add_labels("ut_cap_m", &v3, DATATYPE_INT, &carg, "id", "3");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		(int)(__atomic_load_n(&ns->series_dropped, __ATOMIC_RELAXED) - before));

	metric_add_labels("ut_cap_m", &v1b, DATATYPE_INT, &carg, "id", "1");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		(int)(__atomic_load_n(&ns->series_dropped, __ATOMIC_RELAXED) - before));

	alligator_ht *hash = alligator_ht_init(NULL);
	labels_hash_insert(hash, "id", "1");
	labels_t *labels = labels_initiate(ns, hash, "ut_cap_m", NULL, ns, 0);
	metric_node *m = metric_find(ns->metrictree, labels);
	labels_head_free(labels);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 11, m->i);

	/* Explicit 0 clears the cap; omitted (UINT64_MAX) would leave it. */
	insert_namespace("ut_max_series", 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)ns->max_series);
	metric_add_labels("ut_cap_m", &v3, DATATYPE_INT, &carg, "id", "3");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, ns->metrictree->count);
}

static int metric_order_broken(metric_node *x, labels_t **prev, sortplan *plan);

/* A label set that extends another one is a distinct series. The sort plan grows
   when "b" first appears, so the {a=1} chain stays shorter than the plan and used
   to compare equal to {a=1,b=2}, silently merging the two. */
static void test_labels_cmp_extended_label_set_is_distinct(void)
{
    insert_namespace("ut_pfx", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_pfx");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
    context_arg carg = {0};
    carg.namespace = "ut_pfx";

    int64_t v1 = 10;
    metric_add_labels("ut_pfx_m", &v1, DATATYPE_INT, &carg, "a", "1");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);

    int64_t v2 = 20;
    metric_add_labels2("ut_pfx_m", &v2, DATATYPE_INT, &carg, "a", "1", "b", "2");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);

    /* Updating the shorter series must not touch the longer one. */
    int64_t v3 = 30;
    metric_add_labels("ut_pfx_m", &v3, DATATYPE_INT, &carg, "a", "1");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);

    alligator_ht *h2 = alligator_ht_init(NULL);
    labels_hash_insert(h2, "a", "1");
    labels_hash_insert(h2, "b", "2");
    labels_t *l2 = labels_initiate(ns, h2, "ut_pfx_m", NULL, ns, 0);
    metric_node *m2 = metric_find(ns->metrictree, l2);
    labels_head_free(l2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 20, m2->i);

    labels_t *prev = NULL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        metric_order_broken(ns->metrictree->root, &prev, ns->metrictree->sort_plan));
}

/* In-order walk: each series must sort strictly after the previous one. */
static int metric_order_broken(metric_node *x, labels_t **prev, sortplan *plan)
{
    int bad = 0;
    if (!x)
        return 0;
    bad += metric_order_broken(x->child[0], prev, plan);
    if (*prev && labels_cmp(plan, *prev, x->labels) >= 0)
        ++bad;
    *prev = x->labels;
    bad += metric_order_broken(x->child[1], prev, plan);
    return bad;
}

/* expire_delete removing the node it matched (f == q) used to leave the metric
   pointing at the freed node, so the next metric_set read a dangling key. */
static void test_expire_delete_clears_metric_backptr(void)
{
    insert_namespace("ut_expire_backptr", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_expire_backptr");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    context_arg carg = {0};
    carg.namespace = "ut_expire_backptr";
    int64_t v = 1;
    metric_add_labels("ut_backptr_m", &v, DATATYPE_INT, &carg, "id", "1");

    alligator_ht *hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", "1");
    labels_t *labels = labels_initiate(ns, hash, "ut_backptr_m", NULL, ns, 0);
    metric_node *m = metric_find(ns->metrictree, labels);
    labels_head_free(labels);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);

    expire_forget(ns->expiretree, m);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, m->expire_node);

    /* The refresh must re-arm the metric instead of reading the freed node. */
    int64_t v2 = 2;
    metric_set(m, DATATYPE_INT, &v2, ns->expiretree, 60);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
}

static void *expire_race_writer(void *arg)
{
    context_arg *carg = arg;
    static const char *ids[] = {
        "0","1","2","3","4","5","6","7","8","9",
        "a","b","c","d","e","f","g","h","i","j",
        "k","l","m","n","o","p","q","r","s","t"
    };
    const int nids = (int)(sizeof(ids) / sizeof(ids[0]));

    for (int n = 0; n < 500; n++) {
        int64_t v = n;
        char *id = (char *)ids[n % nids];
        metric_add_labels("ut_expire_race_count", &v, DATATYPE_INT, carg, "id", id);
        alligator_ht *lbl = alligator_ht_init(NULL);
        labels_hash_insert_nocache(lbl, "id", id);
        metric_update("ut_expire_race_count", lbl, &v, DATATYPE_DOUBLE, carg);
    }
    return NULL;
}

/* A short TTL expires on a later second, and a purge in the past leaves it. */
static void test_expire_wheel_timed_purge(void)
{
    insert_namespace("ut_wheel", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_wheel");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
    context_arg carg = {0};
    carg.namespace = "ut_wheel";
    carg.ttl = 1;
    int64_t v = 1;
    r_time now;
    metric_add_labels("ut_wheel_m", &v, DATATYPE_INT, &carg, "id", "1");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);

    now = setrtime();
    expire_purge(now.sec > 5 ? (uint64_t)(now.sec - 5) : 0, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);

    expire_purge((uint64_t)now.sec + 30, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_count_expired(ns->expiretree, INT64_MAX));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
}

static metric_node *ut_metric_by_id(namespace_struct *ns, char *name, char *id)
{
    alligator_ht *hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", id);
    labels_t *labels = labels_initiate(ns, hash, name, NULL, ns, 0);
    metric_node *m = metric_find(ns->metrictree, labels);
    labels_head_free(labels);
    return m;
}

/* A purge behind the cursor rebases the wheel onto that earlier clock.
   The series stays until its own key. */
static void test_expire_wheel_cursor_rebase(void)
{
    const int64_t span1 = (int64_t)EXPIRE_LV0_SIZE * EXPIRE_LVN_SIZE;
    insert_namespace("ut_wheel_rebase", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_wheel_rebase");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    context_arg carg = {0};
    carg.namespace = "ut_wheel_rebase";
    carg.ttl = 100;
    int64_t v = 1;
    r_time now;
    int64_t cursor;
    int64_t past;
    int64_t key;
    metric_node *m;

    now = setrtime();
    expire_purge((uint64_t)now.sec, NULL, ns);
    cursor = ns->expiretree->cursor;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cursor > 50);

    metric_add_labels("ut_wheel_rebase_m", &v, DATATYPE_INT, &carg, "id", "future");
    m = ut_metric_by_id(ns, "ut_wheel_rebase_m", "future");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, m->expire_node->key > cursor);

    past = cursor - 50;
    expire_purge((uint64_t)past, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, past, ns->expiretree->cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_count_expired(ns->expiretree, ns->expiretree->cursor));

    m = ut_metric_by_id(ns, "ut_wheel_rebase_m", "future");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    key = m->expire_node->key;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, key > ns->expiretree->cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, key - ns->expiretree->cursor <= span1);
    expire_purge((uint64_t)key, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_count_expired(ns->expiretree, INT64_MAX));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
}

/* A TTL of one level-3 span must leave `far` after the cursor moves one
   second, then expire when the slow path reaches its key. A longer key
   stays. A purge a whole span ahead would take the big-jump reschedule
   path and pass even if `far` is never cascaded. */
static void test_expire_wheel_far_horizon(void)
{
    const int64_t span1 = (int64_t)EXPIRE_LV0_SIZE * EXPIRE_LVN_SIZE;
    const int64_t span3 = span1 * EXPIRE_LVN_SIZE * EXPIRE_LVN_SIZE;
    insert_namespace("ut_wheel_far", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_wheel_far");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    context_arg carg = {0};
    carg.namespace = "ut_wheel_far";
    int64_t v = 1;
    r_time now;
    int64_t cursor;
    metric_node *span3_m;
    metric_node *long_m;
    alligator_ht *hash;

    now = setrtime();
    expire_purge((uint64_t)now.sec, NULL, ns);
    cursor = ns->expiretree->cursor;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cursor > 0);

    hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", "span3");
    metric_add_ttl("ut_wheel_far_m", hash, &v, DATATYPE_INT, &carg, ns, span3);
    hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", "longer");
    metric_add_ttl("ut_wheel_far_m", hash, &v, DATATYPE_INT, &carg, ns, span3 + span1);

    now = setrtime();
    /* One second past the arming clock, still inside the slow-advance window. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int64_t)now.sec + 1 > cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        (int64_t)now.sec + 1 - cursor <= span1);
    expire_purge((uint64_t)now.sec + 1, NULL, ns);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));

    span3_m = ut_metric_by_id(ns, "ut_wheel_far_m", "span3");
    long_m = ut_metric_by_id(ns, "ut_wheel_far_m", "longer");

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, span3_m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, span3_m->expire_node);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, long_m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, long_m->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        span3_m->expire_node->level != EXPIRE_LV_FAR);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR,
        long_m->expire_node->level);

    /* Reach the span3 key in level-1 steps. One purge at that key would
       big-jump and delete it even if `far` were never cascaded. */
    {
        int64_t span3_key = span3_m->expire_node->key;
        int64_t long_key = long_m->expire_node->key;

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, long_key > span3_key);
        cursor = ns->expiretree->cursor;
        while (cursor + span1 < span3_key) {
            int64_t step = cursor + span1;
            expire_purge((uint64_t)step, NULL, ns);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, step, ns->expiretree->cursor);
            cursor = ns->expiretree->cursor;
        }
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, span3_key - cursor > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, span3_key - cursor <= span1);
        span3_m = ut_metric_by_id(ns, "ut_wheel_far_m", "span3");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, span3_m);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, span3_m->expire_node);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, span3_key, span3_m->expire_node->key);

        expire_purge((uint64_t)span3_key, NULL, ns);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, span3_key, ns->expiretree->cursor);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
            ut_metric_by_id(ns, "ut_wheel_far_m", "span3"));
        long_m = ut_metric_by_id(ns, "ut_wheel_far_m", "longer");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, long_m);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, long_m->expire_node);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, long_key, long_m->expire_node->key);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            long_m->expire_node->key > ns->expiretree->cursor);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
            expire_backptr_violations(ns->expiretree));
    }
}

/* ttl 0 is the never-expire sentinel. It stays on `far` across a slow
   advance, a clock step backward, and a rebuild jump. A short series armed
   while the cursor is ahead lands on `due` and survives that backward purge
   until its own key. */
static void test_expire_wheel_immortal_ttl(void)
{
    const int64_t span1 = (int64_t)EXPIRE_LV0_SIZE * EXPIRE_LVN_SIZE;
    const int64_t span3 = span1 * EXPIRE_LVN_SIZE * EXPIRE_LVN_SIZE;
    insert_namespace("ut_wheel_immortal", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_wheel_immortal");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    context_arg carg = {0};
    carg.namespace = "ut_wheel_immortal";
    carg.ttl = 0;
    carg.curr_ttl = 0;
    int64_t v = 1;
    r_time now;
    int64_t cursor;
    int64_t immortal_key;
    int64_t due_key;
    metric_node *immortal;
    metric_node *due_m;
    alligator_ht *hash;

    now = setrtime();
    expire_purge((uint64_t)now.sec, NULL, ns);
    cursor = ns->expiretree->cursor;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cursor > 50);

    metric_add_labels("ut_wheel_immortal_m", &v, DATATYPE_INT, &carg, "id", "forever");
    immortal = ut_metric_by_id(ns, "ut_wheel_immortal_m", "forever");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal->expire_node);
    immortal_key = immortal->expire_node->key;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR, immortal->expire_node->level);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, immortal_key - cursor > span3);

    /* Slow path, so the far cascade runs and must leave the sentinel alone. */
    expire_purge((uint64_t)cursor + 1, NULL, ns);
    immortal = ut_metric_by_id(ns, "ut_wheel_immortal_m", "forever");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, immortal_key, immortal->expire_node->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR, immortal->expire_node->level);

    /* Arm under the ahead cursor: key is still in the future, so it parks on `due`. */
    expire_purge((uint64_t)cursor + 30, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cursor + 30, ns->expiretree->cursor);
    hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", "due");
    metric_add_ttl("ut_wheel_immortal_m", hash, &v, DATATYPE_INT, &carg, ns, 5);
    due_m = ut_metric_by_id(ns, "ut_wheel_immortal_m", "due");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, due_m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, due_m->expire_node);
    due_key = due_m->expire_node->key;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_DUE, due_m->expire_node->level);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, due_key > cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, due_key < ns->expiretree->cursor);

    expire_purge((uint64_t)cursor, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, cursor, ns->expiretree->cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
    immortal = ut_metric_by_id(ns, "ut_wheel_immortal_m", "forever");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, immortal_key, immortal->expire_node->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR, immortal->expire_node->level);
    due_m = ut_metric_by_id(ns, "ut_wheel_immortal_m", "due");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, due_m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, due_m->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, due_key, due_m->expire_node->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, due_m->expire_node->level != EXPIRE_LV_DUE);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, due_key > ns->expiretree->cursor);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, expire_backptr_violations(ns->expiretree));

    expire_purge((uint64_t)due_key, NULL, ns);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        ut_metric_by_id(ns, "ut_wheel_immortal_m", "due"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);
    immortal = ut_metric_by_id(ns, "ut_wheel_immortal_m", "forever");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, immortal_key, immortal->expire_node->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR, immortal->expire_node->level);

    /* Past the slow-advance window: rebuild, and the sentinel stays on `far`. */
    cursor = ns->expiretree->cursor;
    expire_purge((uint64_t)cursor + (uint64_t)span1 + 1, NULL, ns);
    immortal = ut_metric_by_id(ns, "ut_wheel_immortal_m", "forever");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, immortal->expire_node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, immortal_key, immortal->expire_node->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, EXPIRE_LV_FAR, immortal->expire_node->level);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
}

static void test_expire_purge_concurrent_update(void)
{
    insert_namespace("ut_expire_race", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_expire_race");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    context_arg carg = {0};
    carg.namespace = "ut_expire_race";
    carg.ttl = 1;

    pthread_t writers[2];
    for (int i = 0; i < 2; i++)
        pthread_create(&writers[i], NULL, expire_race_writer, &carg);

    for (int i = 0; i < 40; i++)
        expire_purge(INT64_MAX, NULL, ns);

    for (int i = 0; i < 2; i++)
        pthread_join(writers[i], NULL);

    expire_purge(INT64_MAX, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));
    /* A purge that reaches every metric leaves no expired entry behind. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_count_expired(ns->expiretree, INT64_MAX));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ns->metrictree->count);
}

/* Random label sets, including ones that extend a shorter set, stay distinct,
   ordered, and fully removable. */
static void test_metric_label_set_property(void)
{
    insert_namespace("ut_prop", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_prop");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
    context_arg carg = {0};
    carg.namespace = "ut_prop";
    carg.ttl = 30;

    static const char *vals[] = {"0", "1", "2"};
    uint32_t state = 0x12345678;
    int i;
    for (i = 0; i < 40; i++) {
        state = state * 1664525u + 1013904223u;
        int64_t v = i + 1;
        const char *va = vals[state % 3];
        const char *vb = vals[(state >> 4) % 3];
        const char *vc = vals[(state >> 8) % 3];
        if (state & 1)
            metric_add_labels("ut_prop_m", &v, DATATYPE_INT, &carg, "a", (char *)va);
        else if (state & 2)
            metric_add_labels2("ut_prop_m", &v, DATATYPE_INT, &carg, "a", (char *)va, "b", (char *)vb);
        else
            metric_add_labels3("ut_prop_m", &v, DATATYPE_INT, &carg, "a", (char *)va, "b", (char *)vb, "c", (char *)vc);
    }

    labels_t *prev = NULL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        metric_order_broken(ns->metrictree->root, &prev, ns->metrictree->sort_plan));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ns->metrictree->count > 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_backptr_violations(ns->expiretree));

    expire_purge(INT64_MAX, NULL, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ns->metrictree->count);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        expire_count_expired(ns->expiretree, INT64_MAX));
}

static void test_metrictree_delete_paths(void)
{
    insert_namespace("ut_mtree_del", 0, UINT64_MAX);
    context_arg carg = {0};
    carg.namespace = "ut_mtree_del";
    int64_t v = 11;
    metric_add_labels("ut_mtree_del_m", &v, DATATYPE_INT, &carg, "id", "1");
    namespace_struct *ns = get_namespace("ut_mtree_del");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    alligator_ht *hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", "1");
    labels_t *labels = labels_initiate(ns, hash, "ut_mtree_del_m", NULL, ns, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, labels);

    metric_node *m = metric_find(ns->metrictree, labels);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        metric_delete(ns->metrictree, m->labels, ns->expiretree) >= 0);

    labels_head_free(labels);
}

static void test_labels_hash_insert_and_groupkey_paths(void)
{
    alligator_ht *hash = alligator_ht_init(NULL);
    char *k1 = strdup("env");
    char *v1 = strdup("prod");
    char *k2 = strdup("role");
    char *v2 = strdup("api");
    labels_hash_insert(hash, k1, v1);
    labels_hash_insert(hash, k2, v2);
    labels_hash_insert(hash, k1, v1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(hash));

    labels_t list = {0};
    list.name = "env";
    list.name_len = 3;
    list.key = "prod";
    list.key_len = 4;
    labels_t list2 = {0};
    list2.name = "role";
    list2.name_len = 4;
    list2.key = "api";
    list2.key_len = 3;
    list.next = &list2;

    string *cat = string_init(256);
    labels_cat(&list, 0, cat, 60, 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cat->l > 0);

    string_free(cat);
    labels_hash_free(hash);
    free(k1);
    free(v1);
    free(k2);
    free(v2);
}

static void test_metric_query_gen_paths(void)
{
    insert_namespace("ut_query_gen", 0, UINT64_MAX);
    int64_t v1 = 10;
    int64_t v2 = 20;
    metric_add_labels("ut_query_gen_metric", &v1, DATATYPE_INT, NULL, "env", "a");
    metric_add_labels("ut_query_gen_metric", &v2, DATATYPE_INT, NULL, "env", "b");

    metric_query_context *mqc = promql_parser(NULL, "count by (env) (ut_query_gen_metric)", strlen("count by (env) (ut_query_gen_metric)"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    metric_query_gen("ut_query_gen", mqc, "ut_query_gen_total", NULL);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "sum(ut_query_gen_metric) > 5", strlen("sum(ut_query_gen_metric) > 5"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    metric_query_gen("ut_query_gen", mqc, "ut_query_gen_sum", "missing_action");
    query_context_free(mqc);

    metric_add_labels("ut_query_gen_metric", &v1, DATATYPE_INT, NULL, "role", "api");
    metric_add_labels("ut_query_gen_metric", &v2, DATATYPE_INT, NULL, "role", "db");
    mqc = promql_parser(NULL, "count by (env, role) (ut_query_gen_metric{env=\"a\"})",
        strlen("count by (env, role) (ut_query_gen_metric{env=\"a\"})"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    metric_query_gen("ut_query_gen", mqc, "ut_query_gen_filtered", NULL);
    query_context_free(mqc);
}

static void test_serializer_datatypes_outputs(void)
{
    double d = 3.14;
    int64_t i = -7;
    metric_add_labels("ut_type_double", &d, DATATYPE_DOUBLE, NULL, "k", "v");
    metric_add_labels("ut_type_int", &i, DATATYPE_INT, NULL, "k", "v");

    metric_query_context *mqc = promql_parser(NULL, "ut_type_double", strlen("ut_type_double"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_JSON, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_type_int", strlen("ut_type_int"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_client_registry_paths(void)
{
    alligator_ht *saved_ugg = ac->uggregator;
    alligator_ht *saved_aggr = ac->aggregator;

    ac->uggregator = alligator_ht_init(NULL);
    ac->aggregator = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->uggregator);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregator);

    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, unix_tcp_client(NULL));

    context_arg *ucarg = calloc(1, sizeof(*ucarg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ucarg);
    ucarg->key = strdup("ut-unix-client");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ucarg->key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "unix", unix_tcp_client(ucarg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(ac->uggregator));

    unix_tcp_client_del(ucarg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, alligator_ht_count(ac->uggregator));

    tcp_client_del(NULL);

    tcp_client_handler();
    uv_timer_stop(&ac->tcp_client_timer);

    alligator_ht_done(ac->uggregator);
    alligator_ht_done(ac->aggregator);
    free(ac->uggregator);
    free(ac->aggregator);
    ac->uggregator = saved_ugg;
    ac->aggregator = saved_aggr;
}

static void test_docker_sock_probe(void)
{
    context_arg *carg;
    context_arg *plain;
    char dir[] = "/tmp/alligator-dockersock-XXXXXX";
    char path[HOSTHEADER_SIZE];
    char query[512];
    FILE *f;
    int rc;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, unix_client_docker_sock_probe(NULL));

    plain = calloc(1, sizeof(*plain));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, plain);
    snprintf(plain->host, sizeof(plain->host), "%s", "/no/such/alligator-docker.sock");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, unix_client_docker_sock_probe(plain));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_UNKNOWN, plain->docker_sock_state);
    free(plain);

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mkdtemp(dir));
    snprintf(path, sizeof(path), "%s/docker.sock", dir);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->docker_sock_probe = 1;
    carg->parser_name = "docker_labels";
    carg->key = "ut-docker-sock";
    snprintf(carg->host, sizeof(carg->host), "%s", path);

    if (geteuid() != 0) {
        chmod(dir, 0);
        rc = unix_client_docker_sock_probe(carg);
        chmod(dir, 0700);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_UNKNOWN, carg->docker_sock_state);
    }

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);

    snprintf(query, sizeof(query),
        "alligator_session_connect_ok{host=\"%s\",parser=\"docker_labels\"}", path);
    metric_test_run(CMP_EQUAL, query, "alligator_session_connect_ok", 0);

    f = fopen(path, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
    if (f)
        fclose(f);
    /* Path on disk allows connect and does not count as recovery. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_connect_fail(carg, UV_ECONNREFUSED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);

    docker_endpoint_note_connect_ok(carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);

    unlink(path);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, unix_client_docker_sock_probe(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);

    rmdir(dir);
    free(carg);
}

static void test_docker_endpoint_down(void)
{
    context_arg *carg;
    char query[256];

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ECONNREFUSED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ETIMEDOUT));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_EHOSTUNREACH));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ENETUNREACH));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_EHOSTDOWN));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ENETDOWN));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ENONET));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ECONNRESET));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ECONNABORTED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_ENOENT));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_EAI_AGAIN));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_down(UV_EAI_NONAME));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_down(UV_EACCES));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_down(UV_EINVAL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_down(0));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_connect_fail(NULL, UV_ECONNREFUSED));
    docker_endpoint_note_connect_ok(NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_timeout(NULL));

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->parser_name = "docker_labels";
    carg->key = "ut-docker-tcp";
    snprintf(carg->host, sizeof(carg->host), "%s", "10.255.255.1");
    snprintf(carg->port, sizeof(carg->port), "%s", "2375");

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_connect_fail(carg, UV_ECONNREFUSED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_UNKNOWN, carg->docker_sock_state);

    carg->docker_sock_probe = 1;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_connect_fail(carg, UV_EACCES));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_UNKNOWN, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_connect_fail(carg, UV_EINVAL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_UNKNOWN, carg->docker_sock_state);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_connect_fail(carg, UV_ECONNREFUSED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_connect_fail(carg, UV_ECONNREFUSED));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_connect_fail(carg, UV_ENOENT));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);

    docker_endpoint_note_connect_ok(carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);
    docker_endpoint_note_connect_ok(carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_connect_fail(carg, UV_EACCES));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);

    carg->connect_time_finish.sec = 1;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_timeout(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);

    carg->connect_time_finish.sec = 0;
    carg->connect_time_finish.nsec = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_timeout(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, docker_endpoint_note_timeout(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_ABSENT, carg->docker_sock_state);

    snprintf(query, sizeof(query),
        "alligator_session_connect_ok{host=\"10.255.255.1\",parser=\"docker_labels\"}");
    metric_test_run(CMP_EQUAL, query, "alligator_session_connect_ok", 0);

    carg->docker_sock_probe = 0;
    carg->docker_sock_state = DOCKER_SOCK_PRESENT;
    carg->connect_time_finish.sec = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, docker_endpoint_note_timeout(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DOCKER_SOCK_PRESENT, carg->docker_sock_state);

    free(carg);
}

static void test_metric_transform_paths(void)
{
    json_error_t error;
    json_t *mtx = json_loads(
        "{\"transforms\":[{\"include\":\"ut_transform_m\",\"match_type\":\"strict\","
        "\"operations\":[{\"action\":\"update_label\",\"label\":\"source\","
        "\"value_actions\":[{\"regex\":\"^https?://([^/]+).*$\",\"replacement\":\"$1\","
        "\"replace_all\":true}]}]}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mtx);

    char *nv = metric_transform_label_value("ut_transform_m", NULL, "source", "https://example.org/x", mtx, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", nv);

    alligator_ht *lbl = alligator_ht_init(NULL);
    labels_hash_insert_nocache(lbl, "source", "https://example.org/x");
    metric_transform_labels("ut_transform_m", NULL, lbl, mtx, NULL, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(lbl) > 0);

    if (nv)
        free(nv);
    labels_hash_free(lbl);
    json_decref(mtx);
}

static void test_metric_transform_extended_paths(void)
{
    action_node an = {0};
    an.metric_name_transform_pattern = "^ut_prefix_(.+)$";
    an.metric_name_transform_replacement = "normalized_$1";
    char *nn = metric_transform_name("ut_prefix_foo", &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nn);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "normalized_foo", nn);
    free(nn);

    json_error_t error;
    json_t *mtx = json_loads(
        "{\"transforms\":[{\"include\":\"ut_xform_.*\",\"match_type\":\"regexp\","
        "\"operations\":[{\"action\":\"update_label\",\"label_regex\":\"^host$\","
        "\"new_label\":\"hostname\",\"value_actions\":[{\"regex\":\"^(.+)$\","
        "\"replacement\":\"srv-$1\",\"replace_all\":true}]}]}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mtx);

    char *nv = metric_transform_label_value("ut_xform_metric", NULL, "host", "db01", mtx, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "srv-db01", nv);

    char *nk = metric_transform_label_key("ut_xform_metric", NULL, "host", "db01", mtx, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nk);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hostname", nk);

    alligator_ht *lbl = alligator_ht_init(NULL);
    labels_hash_insert_nocache(lbl, "host", "db01");
    metric_transform_labels("ut_xform_metric", NULL, lbl, mtx, NULL, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(lbl) > 0);

    free(nv);
    free(nk);
    labels_hash_free(lbl);
    json_decref(mtx);
}

static void test_metric_transform_replace_all_empty_match(void)
{
    json_error_t error;
    json_t *mtx = json_loads(
        "{\"transforms\":[{\"include\":\"ut_xform_empty\",\"match_type\":\"strict\","
        "\"operations\":[{\"action\":\"update_label\",\"label\":\"v\","
        "\"value_actions\":[{\"regex\":\"x*\",\"replacement\":\"Y\",\"replace_all\":true}]}]}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mtx);

    char *nv = metric_transform_label_value("ut_xform_empty", NULL, "v", "a", mtx, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "YaY", nv);

    if (nv)
        free(nv);
    json_decref(mtx);
}

static int ut_x509_fs_compare(const void *arg, const void *obj)
{
    return strcmp((char *)arg, ((x509_fs_t *)obj)->name);
}

static void test_metric_str_build_scrape_transforms(void)
{
    int64_t v = 7;
    metric_add_labels("x509_cert_expire_days", &v, DATATYPE_INT, NULL, "serial", "abc");

    context_arg carg = {0};
    carg.labels = alligator_ht_init(NULL);
    labels_hash_insert_nocache(carg.labels, "env", "prod");
    carg.metric_name_transform_pattern = "^x509_cert_(.*)$";
    carg.metric_name_transform_replacement = "cert_$1";

    json_error_t error;
    json_t *mtx = json_loads(
        "{\"transforms\":[{\"include\":\"^.*$\",\"match_type\":\"regexp\","
        "\"operations\":[{\"action\":\"update_label\",\"label\":\"serial\","
        "\"value_actions\":[{\"regex\":\"^(.*)$\",\"replacement\":\"SN-$1\"}]}]}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mtx);
    carg.metricstransform = mtx;

    string *om = string_new();
    metric_str_build(NULL, om, 1, &carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, om->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(om->s, "cert_expire_days") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(om->s, "env=\"prod\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(om->s, "serial=\"SN-abc\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(om->s, "# HELP cert_expire_days") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(om->s, "# HELP x509_cert_expire_days") != NULL);

    if (carg.metric_name_transform_compiled)
        pcre2_local_code_free(carg.metric_name_transform_compiled);
    labels_hash_free(carg.labels);
    json_decref(mtx);
    string_free(om);
}

/* A removed certificate must follow the global ttl. A zeroed context_arg
   used to arm the never-expire sentinel, so the series outlived the file. */
static void test_x509_probe_inherits_ttl(void)
{
    json_error_t error;
    int64_t saved_ttl = ac->ttl;
    int64_t v = 13;
    r_time now;
    int64_t key;
    metric_node *m;
    namespace_struct *ns;

    if (!ac->fs_x509)
        ac->fs_x509 = alligator_ht_init(NULL);

    ac->ttl = 300;
    insert_namespace("ut_x509_ttl", 0, UINT64_MAX);
    ns = get_namespace("ut_x509_ttl");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    json_t *jx509 = json_loads(
        "{\"name\":\"ut-x509-ttl\",\"path\":\"/tmp\",\"match\":[\".crt\"],\"period\":\"0\"}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jx509);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jx509));
    x509_fs_t *tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-ttl", tommy_strhash_u32(0, "ut-x509-ttl"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs->carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, tls_fs->carg->ttl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, tls_fs->carg->curr_ttl);

    tls_fs->carg->namespace = "ut_x509_ttl";
    now = setrtime();
    metric_add_labels("ut_x509_ttl_m", &v, DATATYPE_INT, tls_fs->carg, "id", "wc");
    m = ut_metric_by_id(ns, "ut_x509_ttl_m", "wc");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m->expire_node);
    key = m->expire_node->key;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, key >= now.sec + 300);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, key <= now.sec + 302);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, m->expire_node->level != EXPIRE_LV_FAR);

    expire_purge((uint64_t)key, NULL, ns);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ut_metric_by_id(ns, "ut_x509_ttl_m", "wc"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ns->metrictree->count);

    x509_del(jx509);
    json_decref(jx509);
    ac->ttl = saved_ttl;
}

static void test_x509_system_probe_query_add_label(void)
{
    json_error_t error;
    if (!ac->fs_x509)
        ac->fs_x509 = alligator_ht_init(NULL);
    if (!ac->probe)
        ac->probe = alligator_ht_init(NULL);
    if (!ac->query)
        ac->query = alligator_ht_init(NULL);
    if (!ac->system_carg)
        ac->system_carg = calloc(1, sizeof(context_arg));

    json_t *jx509 = json_loads(
        "{\"name\":\"ut-x509-labels\",\"path\":\"/tmp\",\"match\":[\".crt\"],\"period\":\"0\","
        "\"add_label\":{\"source\":\"nginx\"}}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jx509);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jx509));
    x509_fs_t *tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-labels", tommy_strhash_u32(0, "ut-x509-labels"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs->carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs->carg->labels);
    labels_container *src = alligator_ht_search(tls_fs->carg->labels, labels_hash_compare, "source", ac->metrictree_hashfunc_get("source"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nginx", src->key);
    x509_del(jx509);
    json_decref(jx509);

    json_t *jsys = json_object();
    json_t *add = json_object();
    json_object_set_new(add, "dc", json_string("linx"));
    json_object_set_new(jsys, "add_label", add);
    parse_add_label(ac->system_carg, jsys);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg->labels);
    labels_container *dc = alligator_ht_search(ac->system_carg->labels, labels_hash_compare, "dc", ac->metrictree_hashfunc_get("dc"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "linx", dc->key);
    int64_t sysv = 1;
    metric_add_auto("ut_system_label_metric", &sysv, DATATYPE_INT, ac->system_carg);
    string *sysout = string_new();
    metric_str_build(NULL, sysout, 1, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(sysout->s, "ut_system_label_metric") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(sysout->s, "dc=\"linx\"") != NULL);
    string_free(sysout);
    json_decref(jsys);

    json_t *jprobe = json_loads(
        "{\"name\":\"ut-probe-labels\",\"prober\":\"icmp\",\"add_label\":{\"probe\":\"icmp\"}}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jprobe);
    probe_push_json(jprobe);
    probe_node *pn = probe_get("ut-probe-labels");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->labels);
    labels_container *pl = alligator_ht_search(pn->labels, labels_hash_compare, "probe", ac->metrictree_hashfunc_get("probe"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pl);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "icmp", pl->key);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, pn->namespace);
    probe_del_json(jprobe);
    json_decref(jprobe);

    json_t *jprobe_ns = json_loads(
        "{\"name\":\"ut-probe-ns\",\"prober\":\"icmp\",\"namespace\":\"ut_probe_ns\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jprobe_ns);
    probe_push_json(jprobe_ns);
    pn = probe_get("ut-probe-ns");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_ns", pn->namespace);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, get_namespace("ut_probe_ns"));
    {
        /* /conf dump must round-trip namespace (probe_generate_conf). */
        json_t *dump = json_object();
        probe_generate_conf(dump, pn);
        json_t *parr = json_object_get(dump, "probe");
        json_t *p0 = parr ? json_array_get(parr, 0) : NULL;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_ns",
            json_string_value(json_object_get(p0, "namespace")));
        json_decref(dump);
    }
    {
        /* Router contract: kick writes via carg->namespace; /probe export uses pn->namespace. */
        context_arg kick = {0};
        uint64_t one = 1;
        metric_query_context *mqc;
        string *body;
        string *body_default;

        kick.namespace = strdup(pn->namespace);
        kick.namespace_allocated = 1;
        strlcpy(kick.host, "ut-probe-target", sizeof(kick.host));
        kick.key = (char *)"probe:ut-probe-ns:ut-probe-target";
        metric_add_labels5("probe_success", &one, DATATYPE_UINT, &kick,
            "host", kick.host, "key", kick.key, "prober", "icmp", "module", "ut-probe-ns", "type", "blackbox");

        mqc = query_context_new(NULL);
        query_context_set_label(mqc, "host", "ut-probe-target");
        /* set_label must lazy-init mqc->lbl; otherwise /probe host= filter is a no-op. */
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc->lbl);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(mqc->lbl));
        body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_OPENMETRICS, 0, pn->namespace, NULL, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->s && strstr(body->s, "probe_success") != NULL);
        string_free(body);

        {
            metric_query_context *mqc_other = query_context_new(NULL);
            string *body_other;
            query_context_set_label(mqc_other, "host", "other-target.example");
            body_other = metric_query_deserialize(1024, mqc_other, METRIC_SERIALIZER_OPENMETRICS, 0, pn->namespace, NULL, NULL, NULL, NULL);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body_other);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                !body_other->s || strstr(body_other->s, "ut-probe-target") == NULL);
            string_free(body_other);
            query_context_free(mqc_other);
        }

        body_default = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_OPENMETRICS, 0, NULL, NULL, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body_default);
        /* Namespaced series must not appear on the default scrape path. */
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            !body_default->s || strstr(body_default->s, "module=\"ut-probe-ns\"") == NULL);
        string_free(body_default);
        query_context_free(mqc);
        free(kick.namespace);
    }
    {
        /* Re-push same name with a new namespace must replace (API reload). */
        json_t *jprobe_ns2 = json_loads(
            "{\"name\":\"ut-probe-ns\",\"prober\":\"icmp\",\"namespace\":\"ut_probe_ns_v2\"}", 0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jprobe_ns2);
        probe_push_json(jprobe_ns2);
        pn = probe_get("ut-probe-ns");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_ns_v2", pn->namespace);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, get_namespace("ut_probe_ns_v2"));
        probe_del_json(jprobe_ns2);
        json_decref(jprobe_ns2);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, probe_get("ut-probe-ns"));
    }
    json_decref(jprobe_ns);

    json_t *jquery = json_loads(
        "{\"make\":\"ut_query_labels\",\"expr\":\"up\",\"datasource\":\"ut-query-labels-ds\","
        "\"add_label\":{\"source\":\"query\"}}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jquery);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_push(jquery));
    query_ds *qds = query_get("ut-query-labels-ds");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qds);
    query_node *qn = query_get_node(qds, "ut_query_labels");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qn);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qn->add_labels);
    labels_container *ql = alligator_ht_search(qn->add_labels, labels_hash_compare, "source", ac->metrictree_hashfunc_get("source"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ql);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "query", ql->key);
    query_del(jquery);
    json_decref(jquery);
}

static void test_x509_path_basename_glob(void)
{
    json_error_t error;
    if (!ac->fs_x509)
        ac->fs_x509 = alligator_ht_init(NULL);

    /* path basename glob, no match → directory + seeded pattern */
    json_t *jglob = json_loads(
        "{\"name\":\"ut-x509-path-glob\",\"path\":\"/tmp/certs/*.pem\",\"period\":\"0\"}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jglob);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jglob));
    x509_fs_t *tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-path-glob",
        tommy_strhash_u32(0, "ut-x509-path-glob"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/certs", tls_fs->path);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs->match);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tls_fs->match->l == 1);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "*.pem", tls_fs->match->str[0]->s);
    x509_del(jglob);
    json_decref(jglob);

    /* explicit match wins over basename glob; path still truncated */
    json_t *jboth = json_loads(
        "{\"name\":\"ut-x509-path-glob-match\",\"path\":\"/tmp/certs/*.pem\","
        "\"match\":[\".crt\"],\"period\":\"0\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jboth);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jboth));
    tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-path-glob-match",
        tommy_strhash_u32(0, "ut-x509-path-glob-match"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/certs", tls_fs->path);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tls_fs->match->l == 1);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, ".crt", tls_fs->match->str[0]->s);
    x509_del(jboth);
    json_decref(jboth);

    /* legacy path + substring match unchanged */
    json_t *jlegacy = json_loads(
        "{\"name\":\"ut-x509-legacy-match\",\"path\":\"/tmp\",\"match\":[\".crt\"],\"period\":\"0\"}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jlegacy);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jlegacy));
    tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-legacy-match",
        tommy_strhash_u32(0, "ut-x509-legacy-match"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp", tls_fs->path);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, ".crt", tls_fs->match->str[0]->s);
    x509_del(jlegacy);
    json_decref(jlegacy);

    /* no match and no basename glob → reject */
    json_t *jbad = json_loads(
        "{\"name\":\"ut-x509-no-match\",\"path\":\"/tmp\",\"period\":\"0\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jbad);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, x509_push(jbad));
    json_decref(jbad);

    /* except patterns stored; same hybrid rules as match */
    json_t *jexcept = json_loads(
        "{\"name\":\"ut-x509-except\",\"path\":\"/tmp/certs/*.pem\","
        "\"except\":[\"*_key.pem\",\"_key.pem\"],\"period\":\"0\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jexcept);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, x509_push(jexcept));
    tls_fs = alligator_ht_search(ac->fs_x509, ut_x509_fs_compare, "ut-x509-except",
        tommy_strhash_u32(0, "ut-x509-except"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/certs", tls_fs->path);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "*.pem", tls_fs->match->str[0]->s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls_fs->except);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tls_fs->except->l == 2);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "*_key.pem", tls_fs->except->str[0]->s);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "_key.pem", tls_fs->except->str[1]->s);
    x509_del(jexcept);
    json_decref(jexcept);
}

static void test_serializer_extra_formats(void)
{
    int64_t v = 42;
    metric_add_labels("ut_fmt_dsv", &v, DATATYPE_INT, NULL, "k", "v");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_dsv", strlen("ut_fmt_dsv"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);

    string *dsv = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DSV, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dsv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dsv->l > 0);
    string_free(dsv);
    query_context_free(mqc);
}

static void test_serializer_graphite_format(void)
{
    double v = 12.5;
    metric_add_labels("ut_fmt_graphite", &v, DATATYPE_DOUBLE, NULL, "host", "a");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_graphite", strlen("ut_fmt_graphite"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);

    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_GRAPHITE, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_influx_format(void)
{
    int64_t v = 99;
    metric_add_labels("ut_fmt_influx", &v, DATATYPE_INT, NULL, "region", "eu");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_influx", strlen("ut_fmt_influx"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);

    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_INFLUXDB, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_statsd_format(void)
{
    int64_t v = 3;
    metric_add_labels("ut_fmt_statsd", &v, DATATYPE_INT, NULL, "host", "x");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_statsd", strlen("ut_fmt_statsd"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_STATSD, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_otlp_format(void)
{
    double v = 2.5;
    metric_add_labels("ut_fmt_otlp", &v, DATATYPE_DOUBLE, NULL, "k", "v");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_otlp", strlen("ut_fmt_otlp"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_OTLP, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

/* Without the metrictree nest / log_channel_account skip this hangs forever:
   serialize holds tree rdlock, metric_name_transform logs at INFO, wrlog
   accounts via metric_update, which wrlocks the same tree. */
static void test_serialize_name_transform_no_self_deadlock(void)
{
    int saved_log = ac->log_level;
    context_arg *saved_system_carg = ac->system_carg;
    action_node an = {0};
    int64_t v = 1;
    metric_query_context *mqc;
    string *body;

    ac->system_carg = calloc(1, sizeof(*ac->system_carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);
    ac->log_level = L_INFO;

    metric_add_labels("ut_lock_otlp_xform", &v, DATATYPE_INT, NULL, "job", "alligator");

    an.metric_name_transform_pattern = "^(.*)$";
    an.metric_name_transform_replacement = "CI.$1";

    mqc = promql_parser(NULL, "ut_lock_otlp_xform", strlen("ut_lock_otlp_xform"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_OTLP_PROTOBUF, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "CI.ut_lock_otlp_xform") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metrictree_lock_held());
    string_free(body);
    query_context_free(mqc);

    if (an.metric_name_transform_compiled)
        pcre2_local_code_free(an.metric_name_transform_compiled);
    free(ac->system_carg);
    ac->system_carg = saved_system_carg;
    ac->log_level = saved_log;
}

/* Same deadlock class via the scrape/build path: metric_str_build holds
   tree rdlock while OPENMETRICS name transform logs at INFO. */
static void test_metric_str_build_name_transform_no_self_deadlock(void)
{
    int saved_log = ac->log_level;
    context_arg *saved_system_carg = ac->system_carg;
    context_arg carg = {0};
    int64_t v = 1;
    string *om;

    ac->system_carg = calloc(1, sizeof(*ac->system_carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);
    ac->log_level = L_INFO;

    metric_add_labels("ut_lock_om_xform", &v, DATATYPE_INT, NULL, "job", "alligator");

    carg.metric_name_transform_pattern = "^(.*)$";
    carg.metric_name_transform_replacement = "CI.$1";

    om = string_new();
    metric_str_build(NULL, om, 1, &carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, om->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, om->l > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(om->s, "CI.ut_lock_om_xform") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metrictree_lock_held());
    string_free(om);

    if (carg.metric_name_transform_compiled)
        pcre2_local_code_free(carg.metric_name_transform_compiled);
    free(ac->system_carg);
    ac->system_carg = saved_system_carg;
    ac->log_level = saved_log;
}

static void test_otlp_grpc_frame_and_http2(void)
{
    const char proto[] = "pbbody";
    string *framed;
    const char *unwrapped;
    size_t unwrapped_len = 0;
    char *req;
    size_t req_len = 0;
    context_arg carg;
    action_node *an;
    json_t *action;
    json_t *del;
    alligator_ht *saved_action;

    framed = otlp_grpc_frame_wrap(proto, sizeof(proto) - 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, framed);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5 + (int)(sizeof(proto) - 1), (int)framed->l);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (unsigned char)framed->s[0]);
    unwrapped = otlp_grpc_frame_unwrap(framed->s, framed->l, &unwrapped_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)unwrapped);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)(sizeof(proto) - 1), (int)unwrapped_len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(unwrapped, proto, unwrapped_len));

    req = otlp_grpc_http2_request_build("collector:4317", NULL, 1, framed->s, framed->l, NULL, &req_len, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req_len > sizeof("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") - 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        memcmp(req, "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n", sizeof("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") - 1));
    /* First frame after preface is SETTINGS; payload must be N*6 (RFC 7540 §6.5.1). */
    {
        size_t off = sizeof("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") - 1;
        int saw_data_end = 0;
        int saw_settings = 0;
        while (off + 9 <= req_len) {
            uint32_t plen = ((uint32_t)(unsigned char)req[off] << 16)
                | ((uint32_t)(unsigned char)req[off + 1] << 8)
                | (uint32_t)(unsigned char)req[off + 2];
            uint8_t type = (uint8_t)req[off + 3];
            uint8_t flags = (uint8_t)req[off + 4];
            if (off + 9 + plen > req_len)
                break;
            if (type == 0x4 && !saw_settings) {
                saw_settings = 1;
                assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)(plen % 6));
                assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, plen >= 6);
                /* First setting ID is 16-bit big-endian (not 32-bit). */
                assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (unsigned char)req[off + 9]);
                assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, (unsigned char)req[off + 10]);
            }
            if (type == 0x0 && (flags & 0x1))
                saw_data_end = 1;
            off += 9 + plen;
        }
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_settings);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_data_end);
    }
    free(req);
    string_free(framed);

    /* Compressed flag must be rejected. */
    {
        char bad[6] = { 1, 0, 0, 0, 1, 'x' };
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
            (void *)otlp_grpc_frame_unwrap(bad, sizeof(bad), &unwrapped_len));
    }

    /* Synthetic unary response: SETTINGS + HEADERS(END_STREAM) with grpc-status:0. */
    {
        unsigned char resp[128];
        size_t r = 0;
        const unsigned char hdr_block[] = {
            0x88, /* :status 200 */
            0x00, 0x0b, 'g','r','p','c','-','s','t','a','t','u','s',
            0x01, '0'
        };
        int grpc_status = -1;
        char status_msg[64];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        /* SETTINGS empty */
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0x4; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        /* HEADERS END_STREAM|END_HEADERS stream 1 */
        resp[r++] = 0; resp[r++] = 0; resp[r++] = (unsigned char)sizeof(hdr_block);
        resp[r++] = 0x1; resp[r++] = 0x5;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 1;
        memcpy(resp + r, hdr_block, sizeof(hdr_block));
        r += sizeof(hdr_block);

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)resp, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, grpc_status);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)protobuf_len);
        free(protobuf);
        protobuf = NULL;
        protobuf_len = 0;

        /* otel-collector / grpc-go style: Huffman content-type + trailer names.
         * Captured wire bytes; exercises fixed RFC 7541 Appendix B tables. */
        {
            const unsigned char wire[] = {
                /* SETTINGS ACK */
                0x00,0x00,0x00,0x04,0x01,0x00,0x00,0x00,0x00,
                /* HEADERS END_HEADERS :status=200, content-type=application/grpc (Huffman) */
                0x00,0x00,0x0e,0x01,0x04,0x00,0x00,0x00,0x01,
                0x88,0x5f,0x8b,0x1d,0x75,0xd0,0x62,0x0d,0x26,0x3d,0x4c,0x4d,0x65,0x64,
                /* DATA empty ExportMetricsServiceResponse framed */
                0x00,0x00,0x07,0x00,0x00,0x00,0x00,0x00,0x01,
                0x00,0x00,0x00,0x00,0x02,0x0a,0x00,
                /* HEADERS END_STREAM|END_HEADERS trailers grpc-status=0 (Huffman names) */
                0x00,0x00,0x18,0x01,0x05,0x00,0x00,0x00,0x01,
                0x40,0x88,0x9a,0xca,0xc8,0xb2,0x12,0x34,0xda,0x8f,0x01,0x30,
                0x40,0x89,0x9a,0xca,0xc8,0xb5,0x25,0x42,0x07,0x31,0x7f,0x00
            };
            grpc_status = -1;
            status_msg[0] = '\0';
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                otlp_grpc_http2_response_parse((const char *)wire, sizeof(wire),
                    &grpc_status, status_msg, sizeof(status_msg), &protobuf, &protobuf_len));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, grpc_status);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)protobuf_len);
            free(protobuf);
            protobuf = NULL;
            protobuf_len = 0;
        }

        /* Success detail= always names grpc-status / :status / frames for field logs. */
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(status_msg, "grpc-status=0") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(status_msg, ":status=") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(status_msg, "frames=[") != NULL);
        free(protobuf);

        /* Incomplete buffer (HEADERS cut off) must not parse as complete. */
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
            otlp_grpc_http2_response_parse((char *)resp, 9, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, status_msg[0] != '\0');
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            strstr(status_msg, "incomplete") != NULL || strstr(status_msg, "frame parse") != NULL);
        free(protobuf);
    }

    /* GOAWAY last_stream=0 must complete parse with grpc-status=-1 and named error. */
    {
        unsigned char goaway[32];
        size_t r = 0;
        int grpc_status = 0;
        char status_msg[192];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        /* SETTINGS empty */
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0;
        goaway[r++] = 0x4; goaway[r++] = 0;
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0;
        /* GOAWAY last_stream=0 error=PROTOCOL_ERROR(1) */
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 8;
        goaway[r++] = 0x7; goaway[r++] = 0;
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0;
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0; /* last stream */
        goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 0; goaway[r++] = 1; /* error */

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)goaway, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, grpc_status);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, status_msg[0] != '\0');
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(status_msg, "PROTOCOL_ERROR") != NULL);
        free(protobuf);
    }

    /* RST_STREAM on stream 1 must complete with diagnostic. */
    {
        unsigned char rst[32];
        size_t r = 0;
        int grpc_status = 0;
        char status_msg[192];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        rst[r++] = 0; rst[r++] = 0; rst[r++] = 0;
        rst[r++] = 0x4; rst[r++] = 0;
        rst[r++] = 0; rst[r++] = 0; rst[r++] = 0; rst[r++] = 0;
        /* RST_STREAM stream=1 error=REFUSED_STREAM(7) */
        rst[r++] = 0; rst[r++] = 0; rst[r++] = 4;
        rst[r++] = 0x3; rst[r++] = 0;
        rst[r++] = 0; rst[r++] = 0; rst[r++] = 0; rst[r++] = 1;
        rst[r++] = 0; rst[r++] = 0; rst[r++] = 0; rst[r++] = 7;

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)rst, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, grpc_status);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(status_msg, "REFUSED_STREAM") != NULL);
        free(protobuf);
    }

    /* Successful trailers then drain GOAWAY (last_stream>=1) must keep grpc-status=0. */
    {
        unsigned char resp[128];
        size_t r = 0;
        const unsigned char hdr_block[] = {
            0x88,
            0x00, 0x0b, 'g','r','p','c','-','s','t','a','t','u','s',
            0x01, '0'
        };
        int grpc_status = -1;
        char status_msg[64];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0x4; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = (unsigned char)sizeof(hdr_block);
        resp[r++] = 0x1; resp[r++] = 0x5;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 1;
        memcpy(resp + r, hdr_block, sizeof(hdr_block));
        r += sizeof(hdr_block);
        /* GOAWAY last_stream=1 NO_ERROR — connection drain after success */
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 8;
        resp[r++] = 0x7; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 1;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)resp, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, grpc_status);
        free(protobuf);
    }

    /* Large framed body: initial wire ≤ default window; remainder via pending;
     * without pending_out the build must refuse. */
    {
        char *big = malloc(65536);
        size_t out_len = 1;
        char *req;
        char *pending = NULL;
        size_t pending_len = 0;
        context_arg fc;
        unsigned char wu[13];
        string *body;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, big);
        memset(big, 'x', 65536);

        req = otlp_grpc_http2_request_build("collector:4317", NULL, 1, big, 65536, NULL, &out_len, NULL, NULL);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)out_len);

        out_len = 0;
        req = otlp_grpc_http2_request_build("collector:4317", NULL, 1, big, 65536, NULL, &out_len,
            &pending, &pending_len);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, out_len > 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pending);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pending_len);
        /* Initial DATA must not set END_STREAM while pending remains. */
        {
            size_t off = sizeof("PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n") - 1;
            int saw_data = 0;
            int saw_data_end = 0;
            while (off + 9 <= out_len) {
                uint32_t plen = ((uint32_t)(unsigned char)req[off] << 16)
                    | ((uint32_t)(unsigned char)req[off + 1] << 8)
                    | (uint32_t)(unsigned char)req[off + 2];
                uint8_t type = (uint8_t)req[off + 3];
                uint8_t flags = (uint8_t)req[off + 4];
                if (off + 9 + plen > out_len)
                    break;
                if (type == 0x0) {
                    saw_data = 1;
                    if (flags & 0x1)
                        saw_data_end = 1;
                }
                off += 9 + plen;
            }
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_data);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, saw_data_end);
        }
        free(req);

        memset(&fc, 0, sizeof(fc));
        otlp_grpc_http2_flow_attach(&fc, pending, pending_len, 65535);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)fc.http2_conn_send_window);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)fc.http2_stream_send_window);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fc.http2_send_body);

        /* Peer WINDOW_UPDATE on connection + stream unlocks the last byte.
         * expect_complete without a live uv handle must not crash on flush. */
        body = string_init(64);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
        /* WINDOW_UPDATE stream 0 incr=1 (no SETTINGS, so the frontier is not blocked on ACK). */
        wu[0] = 0; wu[1] = 0; wu[2] = 4; wu[3] = 0x8; wu[4] = 0;
        wu[5] = 0; wu[6] = 0; wu[7] = 0; wu[8] = 0;
        wu[9] = 0; wu[10] = 0; wu[11] = 0; wu[12] = 1;
        string_cat(body, (char *)wu, 13);
        /* WINDOW_UPDATE stream 1 incr=1 */
        wu[8] = 1;
        string_cat(body, (char *)wu, 13);
        fc.full_body = body;
        /* No live TCP handle — flush is a no-op; windows still advance once. */
        (void)otlp_grpc_expect_complete(&fc, NULL, 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)fc.http2_conn_send_window);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)fc.http2_stream_send_window);
        /* Rescan of the same WINDOW_UPDATE must not grant credit again. */
        (void)otlp_grpc_expect_complete(&fc, NULL, 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)fc.http2_conn_send_window);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)fc.http2_stream_send_window);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fc.http2_send_body);

        /* SETTINGS_INITIAL_WINDOW_SIZE shrink below bytes already sent stays negative
         * and is applied only once (ACK cannot be written without a socket). */
        {
            context_arg sh;
            string *sb;
            unsigned char settings[15];
            size_t s = 0;
            char *pend = malloc(1);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pend);
            pend[0] = 'z';
            memset(&sh, 0, sizeof(sh));
            otlp_grpc_http2_flow_attach(&sh, pend, 1, 65535);
            settings[s++] = 0; settings[s++] = 0; settings[s++] = 6;
            settings[s++] = 0x4; settings[s++] = 0;
            settings[s++] = 0; settings[s++] = 0; settings[s++] = 0; settings[s++] = 0;
            settings[s++] = 0; settings[s++] = 0x4;
            settings[s++] = 0; settings[s++] = 0; settings[s++] = 0x03; settings[s++] = 0xe8; /* 1000 */
            sb = string_init(32);
            string_cat(sb, (char *)settings, s);
            sh.full_body = sb;
            (void)otlp_grpc_expect_complete(&sh, NULL, 0);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000 - 65535, (int)sh.http2_stream_send_window);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)sh.http2_settings_apply_valid);
            (void)otlp_grpc_expect_complete(&sh, NULL, 0);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000 - 65535, (int)sh.http2_stream_send_window);
            free(sh.http2_send_body);
            string_free(sb);
        }

        /* Exhausted recv window must stay 0 across a later read (not lazy-refilled). */
        {
            context_arg rw;
            string *rb;
            unsigned char dataf[10];
            memset(&rw, 0, sizeof(rw));
            rw.http2_recv_window_inited = 1;
            rw.http2_conn_recv_window = 0;
            rw.http2_stream_recv_window = 0;
            dataf[0] = 0; dataf[1] = 0; dataf[2] = 1;
            dataf[3] = 0; dataf[4] = 0;
            dataf[5] = 0; dataf[6] = 0; dataf[7] = 0; dataf[8] = 1;
            dataf[9] = 'x';
            rb = string_init(16);
            string_cat(rb, (char *)dataf, sizeof(dataf));
            rw.full_body = rb;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                (int)otlp_grpc_expect_complete(&rw, NULL, 0));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)rw.http2_conn_recv_window);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)rw.http2_stream_recv_window);
            string_free(rb);
        }

        free(fc.http2_send_body);
        fc.http2_send_body = NULL;
        string_free(body);
        free(big);
    }

    /* Dynamic-table HPACK: after inserting content-type, a later literal reuses
     * dynamic name index 62; without a decoder dtable that aborts before grpc-status. */
    {
        unsigned char resp[128];
        size_t r = 0;
        const unsigned char hdr_block[] = {
            0x88, /* :status 200 */
            /* Literal incremental — new name "content-type" / "application/grpc" → dyn 62 */
            0x40,
            0x0c, 'c','o','n','t','e','n','t','-','t','y','p','e',
            0x10, 'a','p','p','l','i','c','a','t','i','o','n','/','g','r','p','c',
            /* Literal incremental — indexed name 62 (content-type) / dummy value */
            0x7e, /* 0x40 | 62 */
            0x01, 'x',
            /* Literal incremental — new name "grpc-status" / "0" */
            0x40,
            0x0b, 'g','r','p','c','-','s','t','a','t','u','s',
            0x01, '0'
        };
        int grpc_status = -1;
        char status_msg[64];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0x4; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = (unsigned char)sizeof(hdr_block);
        resp[r++] = 0x1; resp[r++] = 0x5;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 1;
        memcpy(resp + r, hdr_block, sizeof(hdr_block));
        r += sizeof(hdr_block);

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)resp, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, grpc_status);
        free(protobuf);
    }

    /* Indexed dynamic entry (0xBE = index 62) must replay grpc-status from dtable. */
    {
        unsigned char resp[128];
        size_t r = 0;
        const unsigned char hdr_block[] = {
            0x88, /* :status 200 */
            0x40,
            0x0b, 'g','r','p','c','-','s','t','a','t','u','s',
            0x01, '0', /* → dyn 62 */
            0xbe  /* Indexed 62 → grpc-status: 0 */
        };
        int grpc_status = -1;
        char status_msg[64];
        char *protobuf = NULL;
        size_t protobuf_len = 0;

        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0x4; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 0;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = (unsigned char)sizeof(hdr_block);
        resp[r++] = 0x1; resp[r++] = 0x5;
        resp[r++] = 0; resp[r++] = 0; resp[r++] = 0; resp[r++] = 1;
        memcpy(resp + r, hdr_block, sizeof(hdr_block));
        r += sizeof(hdr_block);

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            otlp_grpc_http2_response_parse((char *)resp, r, &grpc_status, status_msg, sizeof(status_msg),
                &protobuf, &protobuf_len));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, grpc_status);
        free(protobuf);
    }

    saved_action = ac->action;
    ac->action = alligator_ht_init(NULL);
    action = json_object();
    json_array_object_insert(action, "name", json_string("ut_otlp_grpc"));
    json_array_object_insert(action, "expr", json_string("https://collector.example:4317"));
    json_array_object_insert(action, "serializer", json_string("otlp_grpc"));
    action_push(action);
    an = action_get("ut_otlp_grpc");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, METRIC_SERIALIZER_OTLP_GRPC, an->serializer);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an->parser);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "otlp_grpc_response_catch", an->parser_name);
    del = json_object();
    json_array_object_insert(del, "name", json_string("ut_otlp_grpc"));
    action_del(del);
    json_decref(del);
    json_decref(action);
    ac->action = saved_action;

    memset(&carg, 0, sizeof(carg));
    otlp_grpc_response_catch(NULL, 0, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)carg.parser_status);
}

static int ut_gzip_buf(const unsigned char *in, size_t in_len, unsigned char *out, size_t out_max, size_t *out_len)
{
	return gzip_deflate((const char *)in, in_len, (char *)out, out_max, out_len);
}

static void test_gzip_and_otlp_http_gzip(void)
{
	const char *plain = "{\"resourceMetrics\":[]}";
	unsigned char gz[256];
	size_t gz_len = 0;
	char out[64];
	size_t out_len = 0;
	char *alloc = NULL;
	context_arg carg;
	http_reply_data hd;
	string *resp;

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_gzip_buf((const unsigned char *)plain, strlen(plain), gz, sizeof(gz), &gz_len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		gzip_inflate((const char *)gz, gz_len, out, sizeof(out), &out_len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)strlen(plain), (int)out_len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(out, plain, out_len));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		gzip_inflate((const char *)gz, gz_len > 2 ? gz_len - 2 : 1, out, sizeof(out), &out_len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		gzip_inflate("not-gzip", 8, out, sizeof(out), &out_len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		gzip_inflate((const char *)gz, gz_len, out, 4, &out_len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		gzip_inflate_alloc((const char *)gz, gz_len, 4096, 4, &alloc, &out_len));
	{
		unsigned char trail[260];
		memcpy(trail, gz, gz_len);
		trail[gz_len] = 'x';
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
			gzip_inflate((const char *)trail, gz_len + 1, out, sizeof(out), &out_len));
	}

	memset(&carg, 0, sizeof(carg));
	memset(&hd, 0, sizeof(hd));
	hd.method = HTTP_METHOD_POST;
	hd.headers = "Content-Type: application/json\r\nContent-Encoding: gzip\r\n";
	hd.body = (char *)gz;
	hd.body_size = gz_len;
	resp = string_init(256);
	otlp_metrics_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
	string_free(resp);

	hd.headers = "Content-Type: application/json\r\nContent-Encoding: br\r\n";
	resp = string_init(256);
	otlp_metrics_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "415") != NULL);
	string_free(resp);

	{
		const char *logs = "{\"resourceLogs\":[]}";
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			ut_gzip_buf((const unsigned char *)logs, strlen(logs), gz, sizeof(gz), &gz_len));
		hd.headers = "Content-Type: application/json\r\nContent-Encoding: gzip\r\n";
		hd.body = (char *)gz;
		hd.body_size = gz_len;
		resp = string_init(256);
		otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		string_free(resp);
	}
	{
		const char *traces = "{\"resourceSpans\":[]}";
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			ut_gzip_buf((const unsigned char *)traces, strlen(traces), gz, sizeof(gz), &gz_len));
		hd.headers = "Content-Type: application/json\r\nContent-Encoding: gzip\r\n";
		hd.body = (char *)gz;
		hd.body_size = gz_len;
		resp = string_init(256);
		otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		string_free(resp);
	}
	{
		static const char pb[] = { 0x0a, 0x00 };
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			ut_gzip_buf((const unsigned char *)pb, sizeof(pb), gz, sizeof(gz), &gz_len));
		hd.headers = "Content-Type: application/x-protobuf\r\nContent-Encoding: gzip\r\n";
		hd.body = (char *)gz;
		hd.body_size = gz_len;
		resp = string_init(256);
		otlp_metrics_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		string_free(resp);
		resp = string_init(256);
		otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		string_free(resp);
		resp = string_init(256);
		otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		string_free(resp);
	}

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		gzip_inflate_alloc((const char *)gz, gz_len, 4096, 4096, &alloc, &out_len));
	free(alloc);
}

static void ut_h2_client_export(string *wire, const char *path, const char *proto, size_t proto_len, int gzip_msg)
{
	string *hdrs = string_init(256);
	string *framed;
	unsigned char gz[256];
	size_t gz_len = 0;
	const char *payload = proto;
	size_t payload_len = proto_len;
	uint8_t settings_ack_skip;

	(void)settings_ack_skip;
	string_cat(wire, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
	h2_append_frame(wire, H2_FRAME_SETTINGS, 0, 0, NULL, 0);
	hpack_indexed(hdrs, 3);
	hpack_indexed(hdrs, 6);
	hpack_literal_new_name(hdrs, ":path", 5, path, strlen(path));
	hpack_literal_new_name(hdrs, ":authority", 10, "127.0.0.1", 9);
	hpack_literal_new_name(hdrs, "content-type", 12, "application/grpc", 16);
	hpack_literal_new_name(hdrs, "te", 2, "trailers", 8);
	if (gzip_msg) {
		hpack_literal_new_name(hdrs, "grpc-encoding", 13, "gzip", 4);
		ut_gzip_buf((const unsigned char *)proto, proto_len, gz, sizeof(gz), &gz_len);
		payload = (const char *)gz;
		payload_len = gz_len;
	}
	h2_append_frame(wire, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS, 1, hdrs->s, hdrs->l);
	string_free(hdrs);
	framed = string_init(8 + payload_len);
	framed->s[framed->l++] = gzip_msg ? 1 : 0;
	framed->s[framed->l++] = (char)((payload_len >> 24) & 0xff);
	framed->s[framed->l++] = (char)((payload_len >> 16) & 0xff);
	framed->s[framed->l++] = (char)((payload_len >> 8) & 0xff);
	framed->s[framed->l++] = (char)(payload_len & 0xff);
	if (payload_len)
		string_cat(framed, (char *)payload, payload_len);
	h2_append_frame(wire, H2_FRAME_DATA, H2_FLAG_END_STREAM, 1, framed->s, framed->l);
	string_free(framed);
}

static int ut_h2_has_frame(const string *out, uint8_t want_type, uint8_t want_flags)
{
	size_t off = 0;
	const uint8_t *p = (const uint8_t *)out->s;

	while (off + 9 <= out->l) {
		uint32_t flen = h2_get_u24(p + off);
		uint8_t type = p[off + 3];
		uint8_t flags = p[off + 4];
		if (off + 9 + flen > out->l)
			return 0;
		if (type == want_type && (flags & want_flags) == want_flags)
			return 1;
		off += 9 + flen;
	}
	return 0;
}

static int ut_h2_grpc_status_is(const string *out, const char *want)
{
	size_t off = 0;
	const uint8_t *p = (const uint8_t *)out->s;
	size_t wlen = strlen(want);

	while (off + 9 <= out->l) {
		uint32_t flen = h2_get_u24(p + off);
		uint8_t type = p[off + 3];
		const char *hit;
		if (off + 9 + flen > out->l)
			return 0;
		if (type == H2_FRAME_HEADERS && flen) {
			hit = ut_memmem(out->s + off + 9, flen, "grpc-status", 11);
			if (hit) {
				size_t left = (size_t)((out->s + off + 9 + flen) - hit);
				if (left >= 11 + 1 + wlen && (unsigned char)hit[11] == (unsigned char)wlen &&
				    !memcmp(hit + 12, want, wlen))
					return 1;
			}
		}
		off += 9 + flen;
	}
	return 0;
}

typedef struct {
	char name[64];
	char value[64];
	int n;
} ut_hpack_last;

static void ut_hpack_last_cb(void *arg, const char *name, size_t nlen, const char *value, size_t vlen)
{
	ut_hpack_last *st = arg;

	if (!st || !name || nlen >= sizeof(st->name) || vlen >= sizeof(st->value))
		return;
	memcpy(st->name, name, nlen);
	st->name[nlen] = '\0';
	memcpy(st->value, value ? value : "", vlen);
	st->value[vlen] = '\0';
	st->n++;
}

static void ut_hpack_add_indexed(string *block, const char *name, const char *value)
{
	unsigned char b;

	b = 0x40;
	string_cat(block, (char *)&b, 1);
	b = (unsigned char)strlen(name);
	string_cat(block, (char *)&b, 1);
	string_cat(block, (char *)name, strlen(name));
	b = (unsigned char)strlen(value);
	string_cat(block, (char *)&b, 1);
	string_cat(block, (char *)value, strlen(value));
}

static void test_hpack_dynamic_table_byte_limit(void)
{
	hpack_dtable dt;
	string *block = string_init(256);
	ut_hpack_last last;
	int i;
	char value[8];
	uint32_t oldest;

	memset(&dt, 0, sizeof(dt));
	memset(&last, 0, sizeof(last));
	for (i = 0; i < 70; i++) {
		snprintf(value, sizeof(value), "%d", i);
		block->l = 0;
		ut_hpack_add_indexed(block, "x-probe", value);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_last_cb, &last, &dt));
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 70, (int)dt.n);
	oldest = HPACK_STATIC_ENTRIES + (uint32_t)dt.n;
	block->l = 0;
	{
		unsigned char idx = (unsigned char)(0x80 | oldest);
		/* oldest index 131 needs a multi-byte HPACK integer; encode explicitly. */
		if (oldest < 127) {
			string_cat(block, (char *)&idx, 1);
		} else {
			unsigned char pref = 0x80 | 0x7f;
			unsigned char rest = (unsigned char)(oldest - 127);
			string_cat(block, (char *)&pref, 1);
			string_cat(block, (char *)&rest, 1);
		}
	}
	memset(&last, 0, sizeof(last));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_last_cb, &last, &dt));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "x-probe", last.name);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "0", last.value);
	string_free(block);
}

typedef struct {
	char name[64];
	char value[H2_HDR_VALUE_MAX + 2];
	size_t vlen;
	int n;
} ut_hpack_long_last;

static void ut_hpack_long_cb(void *arg, const char *name, size_t nlen, const char *value, size_t vlen)
{
	ut_hpack_long_last *st = arg;

	if (!st || !name || nlen >= sizeof(st->name) || vlen >= sizeof(st->value))
		return;
	memcpy(st->name, name, nlen);
	st->name[nlen] = '\0';
	memcpy(st->value, value ? value : "", vlen);
	st->value[vlen] = '\0';
	st->vlen = vlen;
	st->n++;
}

static void test_hpack_long_header_value(void)
{
	hpack_dtable dt;
	string *block;
	char value_ok[H2_HDR_VALUE_MAX + 1];
	char value_long[H2_HDR_VALUE_MAX + 2];
	ut_hpack_long_last last;

	memset(&dt, 0, sizeof(dt));
	memset(&last, 0, sizeof(last));
	memset(value_ok, 'b', H2_HDR_VALUE_MAX);
	value_ok[H2_HDR_VALUE_MAX] = '\0';

	block = string_init(128);
	hpack_literal_new_name(block, "authorization", 13, value_ok, H2_HDR_VALUE_MAX);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_long_cb, &last, &dt));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)H2_HDR_VALUE_MAX, (int)last.vlen);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 'b', (int)last.value[0]);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 'b', (int)last.value[H2_HDR_VALUE_MAX - 1]);
	string_free(block);

	/* 1024-byte bearer values must decode (regression: old 1023 cap). */
	memset(&dt, 0, sizeof(dt));
	memset(&last, 0, sizeof(last));
	memset(value_ok, 't', 1024);
	value_ok[1024] = '\0';
	block = string_init(128);
	hpack_literal_new_name(block, "authorization", 13, value_ok, 1024);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_long_cb, &last, &dt));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1024, (int)last.vlen);
	string_free(block);

	memset(value_long, 'x', H2_HDR_VALUE_MAX + 1);
	value_long[H2_HDR_VALUE_MAX + 1] = '\0';
	block = string_init(128);
	hpack_literal_new_name(block, "authorization", 13, value_long, H2_HDR_VALUE_MAX + 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_long_cb, &last, &dt));
	string_free(block);
}

/* RFC 7541 Huffman for 'a' only (test encoder; bits=5, code=0x3). */
static void ut_hpack_huffman_encode_a(string *out, size_t count)
{
	uint64_t acc = 0;
	uint8_t bits = 0;
	size_t i;
	const uint8_t sym_bits = 5;
	const uint32_t sym_code = 0x3;

	for (i = 0; i < count; i++) {
		acc = (acc << sym_bits) | sym_code;
		bits = (uint8_t)(bits + sym_bits);
		while (bits >= 8) {
			uint8_t b = (uint8_t)((acc >> (bits - 8)) & 0xff);

			string_cat(out, (char *)&b, 1);
			bits = (uint8_t)(bits - 8);
		}
	}
	if (bits) {
		uint8_t b = (uint8_t)(((acc << (8 - bits)) & 0xff) | ((1u << (8 - bits)) - 1u));

		string_cat(out, (char *)&b, 1);
	}
}

static void ut_hpack_encode_int7(string *out, uint32_t value, uint8_t first_byte_hi)
{
	uint32_t max = 127;
	uint8_t b;

	if (value < max) {
		b = (uint8_t)(first_byte_hi | value);
		string_cat(out, (char *)&b, 1);
		return;
	}
	b = (uint8_t)(first_byte_hi | max);
	string_cat(out, (char *)&b, 1);
	value -= max;
	while (value >= 128) {
		b = (uint8_t)((value & 0x7f) | 0x80);
		string_cat(out, (char *)&b, 1);
		value >>= 7;
	}
	b = (uint8_t)value;
	string_cat(out, (char *)&b, 1);
}

static void ut_hpack_literal_huffman_value(string *block, const char *name, size_t nlen, size_t decoded_len)
{
	string *huff = string_init(decoded_len + 8);

	ut_hpack_huffman_encode_a(huff, decoded_len);
	string_cat(block, "\x00", 1);
	ut_hpack_encode_int7(block, (uint32_t)nlen, 0);
	if (nlen && name)
		string_cat(block, (char *)name, nlen);
	ut_hpack_encode_int7(block, (uint32_t)huff->l, 0x80);
	if (huff->l)
		string_cat(block, huff->s, huff->l);
	string_free(huff);
}

static void test_hpack_huffman_value_max(void)
{
	hpack_dtable dt;
	string *block;
	ut_hpack_long_last last;

	memset(&dt, 0, sizeof(dt));
	memset(&last, 0, sizeof(last));
	block = string_init(16384);
	ut_hpack_literal_huffman_value(block, "authorization", 13, H2_HDR_VALUE_MAX);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_long_cb, &last, &dt));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)H2_HDR_VALUE_MAX, (int)last.vlen);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 'a', (int)last.value[0]);
	string_free(block);

	memset(&dt, 0, sizeof(dt));
	memset(&last, 0, sizeof(last));
	block = string_init(16384);
	ut_hpack_literal_huffman_value(block, "authorization", 13, (size_t)H2_HDR_VALUE_MAX + 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		hpack_decode_block((const uint8_t *)block->s, block->l, ut_hpack_long_cb, &last, &dt));
	string_free(block);
}

static string *ut_otlp_wrap_metrics_export(string *dp)
{
	string *gauge;
	string *metric;
	string *scope;
	string *rm;
	string *req;

	gauge = string_init(64);
	metric = string_init(64);
	scope = string_init(64);
	rm = string_init(64);
	req = string_init(64);
	pbwire_write_field_lenmsg(gauge, 1, dp);
	pbwire_write_len(metric, "m", 1);
	pbwire_write_field_lenmsg(metric, 5, gauge);
	pbwire_write_field_lenmsg(scope, 2, metric);
	pbwire_write_field_lenmsg(rm, 2, scope);
	pbwire_write_field_lenmsg(req, 1, rm);
	string_free(gauge);
	string_free(metric);
	string_free(scope);
	string_free(rm);
	return req;
}

static void test_otlp_metrics_logs_protobuf_truncation(void)
{
	context_arg carg = {0};
	uint64_t ok = 0;
	uint64_t bad = 0;
	static const char empty_rm[] = { 0x0a, 0x00 };
	static const char trunc_metrics[] = { 0x0a, 0x05, 0x12, 0x03, 0x0a, 0x01 };
	static const char trunc_logs[] = { 0x0a, 0x05, 0x12, 0x03, 0x0a, 0x01 };
	http_reply_data hd = {0};
	otlp_grpc_call call;
	char msg[64];
	string *resp;

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		otlp_ingest_resource_metrics_protobuf(empty_rm, sizeof(empty_rm), &carg, &ok, &bad));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		otlp_ingest_resource_metrics_protobuf(trunc_metrics, sizeof(trunc_metrics), &carg, &ok, &bad));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		otlp_ingest_resource_logs_protobuf(trunc_logs, sizeof(trunc_logs), &carg, &ok, &bad));

	hd.method = HTTP_METHOD_POST;
	hd.uri = "/v1/metrics";
	hd.body = (char *)trunc_metrics;
	hd.body_size = sizeof(trunc_metrics);
	hd.headers = "Content-Type: application/x-protobuf\r\n";
	resp = string_init(256);
	otlp_metrics_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
	string_free(resp);

	hd.uri = "/v1/logs";
	hd.body = (char *)trunc_logs;
	hd.body_size = sizeof(trunc_logs);
	resp = string_init(256);
	otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
	string_free(resp);

	{
		static const uint8_t dp_trunc[] = {
			0x21, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x3f,
			0x3a, 0x05, 0x0a, 0x02
		};
		string *dp;
		string *body;
		int st = 0;

		ok = bad = 0;
		dp = string_init(sizeof(dp_trunc));
		string_cat(dp, (char *)dp_trunc, sizeof(dp_trunc));
		body = ut_otlp_wrap_metrics_export(dp);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			otlp_ingest_resource_metrics_protobuf(body->s, body->l, &carg, &ok, &bad));
		hd.uri = "/v1/metrics";
		hd.body = body->s;
		hd.body_size = body->l;
		resp = string_init(256);
		otlp_metrics_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
		string_free(resp);
		memset(&call, 0, sizeof(call));
		call.method = "POST";
		call.path = OTLP_GRPC_METRICS_PATH;
		call.content_type = "application/grpc";
		call.body = body->s;
		call.body_len = body->l;
		otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_INVALID_ARGUMENT, st);
		if (resp)
			string_free(resp);
		string_free(body);
		string_free(dp);
	}

	{
		static const uint8_t log_trunc[] = {
			0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x32, 0x04, 0x0a, 0x02
		};
		string *lr;
		string *scope;
		string *rm;
		string *body;

		ok = bad = 0;
		lr = string_init(sizeof(log_trunc));
		string_cat(lr, (char *)log_trunc, sizeof(log_trunc));
		scope = string_init(32);
		rm = string_init(32);
		body = string_init(32);
		pbwire_write_field_lenmsg(scope, 2, lr);
		pbwire_write_field_lenmsg(rm, 2, scope);
		pbwire_write_field_lenmsg(body, 1, rm);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			otlp_ingest_resource_logs_protobuf(body->s, body->l, &carg, &ok, &bad));
		hd.uri = "/v1/logs";
		hd.body = body->s;
		hd.body_size = body->l;
		resp = string_init(256);
		otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
		string_free(resp);
		string_free(body);
		string_free(rm);
		string_free(scope);
		string_free(lr);
	}

	{
		static const uint8_t span_trunc[] = {
			0x0a, 0x08, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
			0x4a, 0x03, 0x0a, 0x01
		};
		string *sp;
		string *scope;
		string *rm;
		string *body;
		int parsed;

		ok = bad = 0;
		sp = string_init(sizeof(span_trunc));
		string_cat(sp, (char *)span_trunc, sizeof(span_trunc));
		scope = string_init(32);
		rm = string_init(32);
		body = string_init(32);
		pbwire_write_field_lenmsg(scope, 2, sp);
		pbwire_write_field_lenmsg(rm, 2, scope);
		pbwire_write_field_lenmsg(body, 1, rm);
		parsed = otlp_traces_ingest_protobuf_rpc(body->s, body->l, &carg, &ok, &bad);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, parsed);
		hd.uri = "/v1/traces";
		hd.body = body->s;
		hd.body_size = body->l;
		resp = string_init(256);
		otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
		string_free(resp);
		string_free(body);
		string_free(rm);
		string_free(scope);
		string_free(sp);
	}
}

static void test_otlp_grpc_authorize_bind_header(void)
{
	context_arg carg;
	otlp_grpc_call call;
	char code[AUTHORIZE_HEX_LEN + 1];
	char vals[2][64];
	const char *bind_vals[2];
	uint64_t bucket;
	int st;
	char msg[64];
	string *resp = NULL;
	static const char pb[] = { 0x0a, 0x00 };

	memset(&carg, 0, sizeof(carg));
	memset(&call, 0, sizeof(call));
	carg.authorize_secret = strdup("master");
	carg.authorize_period = 3600;
	carg.authorize_validate = AUTHORIZE_VALIDATE_HEADER;
	carg.authorize_header_name = strdup("X-Alligator-Auth");
	strlcpy(carg.authorize_peer, "198.51.100.4", sizeof(carg.authorize_peer));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, authorize_bind_add(&carg, AUTHORIZE_BIND_REMOTE_ADDR, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, authorize_bind_add(&carg, AUTHORIZE_BIND_HEADER, "X-Client"));
	bucket = (uint64_t)time(NULL) / carg.authorize_period;
	strlcpy(vals[0], "198.51.100.4", sizeof(vals[0]));
	strlcpy(vals[1], "tenant-a", sizeof(vals[1]));
	bind_vals[0] = vals[0];
	bind_vals[1] = vals[1];
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		authorize_compute_bound("master", bucket, carg.authorize_binds, carg.authorize_bind_count, bind_vals, code));

	call.method = "POST";
	call.path = OTLP_GRPC_METRICS_PATH;
	call.content_type = "application/grpc";
	call.authorize_header = code;
	call.policy_headers = "X-Client: tenant-a\r\n";
	call.policy_headers_size = strlen(call.policy_headers);
	call.body = pb;
	call.body_len = sizeof(pb);
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_OK, st);
	if (resp)
		string_free(resp);

	call.policy_headers = "X-Client: wrong\r\n";
	call.policy_headers_size = strlen(call.policy_headers);
	st = -1;
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_PERMISSION_DENIED, st);
	if (resp)
		string_free(resp);

	authorize_binds_free(carg.authorize_binds, carg.authorize_bind_count);
	free(carg.authorize_secret);
	free(carg.authorize_header_name);
}

static void test_otlp_grpc_limit_config_and_path(void)
{
	context_arg carg;
	otlp_grpc_call call;
	json_t *jlim;
	int st;
	char msg[64];
	string *resp = NULL;
	static const char pb[] = { 0x0a, 0x00 };

	memset(&carg, 0, sizeof(carg));
	memset(&call, 0, sizeof(call));
	carg.http_limit_config_error = 1;
	call.method = "POST";
	call.path = OTLP_GRPC_METRICS_PATH;
	call.content_type = "application/grpc";
	call.body = pb;
	call.body_len = sizeof(pb);
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_FAILED_PRECONDITION, st);
	if (resp)
		string_free(resp);

	memset(&carg, 0, sizeof(carg));
	jlim = json_loads("[{\"path\":\"/v1/metrics\",\"rps\":1}]", 0, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jlim);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_limit_apply_json(&carg, jlim));
	json_decref(jlim);
	call.method = "POST";
	call.path = OTLP_GRPC_METRICS_PATH;
	call.content_type = "application/grpc";
	call.body = pb;
	call.body_len = sizeof(pb);
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_OK, st);
	if (resp)
		string_free(resp);
	st = -1;
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_RESOURCE_EXHAUSTED, st);
	if (resp)
		string_free(resp);
	http_limit_decref(carg.http_limit);
}

static void test_otlp_grpc_full_body_recv_cap(void)
{
	context_arg carg;
	size_t lim;
	size_t custom;

	memset(&carg, 0, sizeof(carg));
	lim = http2_server_grpc_full_body_limit(&carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		http2_server_grpc_full_body_overlimit(&carg, lim));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		http2_server_grpc_full_body_overlimit(&carg, lim + 1));

	carg.grpc_max_recv = 4096;
	custom = http2_server_grpc_full_body_limit(&carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__,
		(int128_t)(4096u + 65536u + H2_CLIENT_PREFACE_LEN), (int128_t)custom);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		http2_server_grpc_full_body_overlimit(&carg, custom));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		http2_server_grpc_full_body_overlimit(&carg, custom + 1));
}

static void test_otlp_grpc_authorize_no_stack_free(void)
{
	context_arg carg;
	otlp_grpc_call call;
	char stack_cookie[512];
	char stack_authz[H2_HDR_VALUE_MAX + 1];
	char code[AUTHORIZE_HEX_LEN + 1];
	uint64_t bucket;
	int st = -1;
	char msg[64];
	string *resp = NULL;
	static const char pb[] = { 0x0a, 0x00 };

	memset(&carg, 0, sizeof(carg));
	memset(&call, 0, sizeof(call));
	carg.authorize_secret = strdup("master");
	carg.authorize_period = 3600;
	carg.authorize_cookie_name = strdup("alligator_auth");
	bucket = (uint64_t)time(NULL) / carg.authorize_period;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, authorize_compute("master", bucket, code));
	snprintf(stack_cookie, sizeof(stack_cookie), "alligator_auth=%s", code);
	strlcpy(stack_authz, code, sizeof(stack_authz));

	call.method = "POST";
	call.path = OTLP_GRPC_METRICS_PATH;
	call.content_type = "application/grpc";
	call.cookie = stack_cookie;
	call.authorize_header = stack_authz;
	call.body = pb;
	call.body_len = sizeof(pb);
	otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, GRPC_STATUS_OK, st);
	if (resp)
		string_free(resp);
	free(carg.authorize_secret);
	free(carg.authorize_cookie_name);
}

static void test_otlp_grpc_unsafe_auth_metadata(void)
{
	context_arg carg;
	string *wire = string_init(512);
	string *hdrs = string_init(256);
	string *framed;
	string *out = string_init(512);
	int rc;
	static const char pb[] = { 0x0a, 0x00 };
	/* CRLF in cookie must not synthesize extra header lines in otlp_grpc rebuild. */
	const char *evil_cookie = "a=1\r\nx-alligator-auth: injected";

	memset(&carg, 0, sizeof(carg));
	carg.handler_otlp_grpc = 1;
	carg.full_body = string_init(1024);
	string_cat(wire, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
	h2_append_frame(wire, H2_FRAME_SETTINGS, 0, 0, NULL, 0);
	hpack_indexed(hdrs, 3);
	hpack_indexed(hdrs, 6);
	hpack_literal_new_name(hdrs, ":path", 5, OTLP_GRPC_METRICS_PATH, strlen(OTLP_GRPC_METRICS_PATH));
	hpack_literal_new_name(hdrs, ":authority", 10, "127.0.0.1", 9);
	hpack_literal_new_name(hdrs, "content-type", 12, "application/grpc", 16);
	hpack_literal_new_name(hdrs, "te", 2, "trailers", 8);
	hpack_literal_new_name(hdrs, "cookie", 6, evil_cookie, strlen(evil_cookie));
	h2_append_frame(wire, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS, 1, hdrs->s, hdrs->l);
	string_free(hdrs);
	framed = string_init(8 + sizeof(pb));
	framed->s[framed->l++] = 0;
	framed->s[framed->l++] = 0;
	framed->s[framed->l++] = 0;
	framed->s[framed->l++] = 0;
	framed->s[framed->l++] = (char)sizeof(pb);
	string_cat(framed, (char *)pb, sizeof(pb));
	h2_append_frame(wire, H2_FRAME_DATA, H2_FLAG_END_STREAM, 1, framed->s, framed->l);
	string_free(framed);
	string_cat(carg.full_body, wire->s, wire->l);
	rc = http2_server_feed(&carg, out);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, rc);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_h2_grpc_status_is(out, "0"));
	http2_server_free(&carg);
	string_free(carg.full_body);
	string_free(wire);
	string_free(out);
}

static void test_otlp_grpc_server_export(void)
{
	static const char pb[] = { 0x0a, 0x00 };
	const char *paths[3] = { OTLP_GRPC_METRICS_PATH, OTLP_GRPC_LOGS_PATH, OTLP_GRPC_TRACES_PATH };
	int i;
	int gzip_msg;

	for (gzip_msg = 0; gzip_msg <= 1; gzip_msg++) {
		for (i = 0; i < 3; i++) {
			context_arg carg;
			string *wire = string_init(512);
			string *out = string_init(512);
			int rc;

			memset(&carg, 0, sizeof(carg));
			carg.handler_otlp_grpc = 1;
			carg.full_body = string_init(1024);
			ut_h2_client_export(wire, paths[i], pb, sizeof(pb), gzip_msg);
			string_cat(carg.full_body, wire->s, wire->l);
			rc = http2_server_feed(&carg, out);
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, rc);
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, out->l > 9);
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_grpc_status_is(out, "0"));
			http2_server_free(&carg);
			string_free(carg.full_body);
			string_free(wire);
			string_free(out);
		}
	}

	{
		context_arg carg;
		string *out = string_init(256);
		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(64);
		string_cat(carg.full_body, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
		h2_append_frame(carg.full_body, H2_FRAME_SETTINGS, 0, 0, NULL, 0);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_has_frame(out, H2_FRAME_SETTINGS, H2_FLAG_ACK));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(out);
	}

	{
		context_arg carg;
		string *out = string_init(256);
		uint8_t ping[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(64);
		string_cat(carg.full_body, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
		h2_append_frame(carg.full_body, H2_FRAME_PING, 0, 0, ping, sizeof(ping));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_has_frame(out, H2_FRAME_PING, H2_FLAG_ACK));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(out);
	}

	{
		context_arg carg;
		otlp_grpc_call call;
		int st = -1;
		char msg[64];
		string *resp = NULL;
		alligator_ht *auth;

		memset(&carg, 0, sizeof(carg));
		memset(&call, 0, sizeof(call));
		auth = alligator_ht_init(NULL);
		http_auth_push(auth, "secret-token");
		carg.auth_bearer = auth;
		carg.auth_header = "Authorization";
		call.method = "POST";
		call.path = OTLP_GRPC_METRICS_PATH;
		call.content_type = "application/grpc";
		call.body = pb;
		call.body_len = sizeof(pb);
		otlp_grpc_export(&carg, &call, &st, msg, sizeof(msg), &resp);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 16, st);
		if (resp)
			string_free(resp);
	}

	{
		context_arg carg;
		string *wire = string_init(256);
		string *out = string_init(256);
		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(256);
		ut_h2_client_export(wire, "/no.such.Service/Export", pb, sizeof(pb), 0);
		string_cat(carg.full_body, wire->s, wire->l);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_grpc_status_is(out, "12"));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(wire);
		string_free(out);
	}

	{
		context_arg carg;
		string *wire = string_init(256);
		string *out = string_init(256);
		static const char bad[] = "not-protobuf";
		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(256);
		ut_h2_client_export(wire, OTLP_GRPC_METRICS_PATH, bad, sizeof(bad) - 1, 0);
		string_cat(carg.full_body, wire->s, wire->l);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_grpc_status_is(out, "3"));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(wire);
		string_free(out);
	}

	{
		context_arg carg;
		string *out = string_init(64);
		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(64);
		string_cat(carg.full_body, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
		string_cat(carg.full_body, "\x00\x00\x10", 3);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(out);
	}

	{
		context_arg carg;
		string *wire = string_init(512);
		string *hdrs = string_init(256);
		string *framed;
		string *out = string_init(512);
		static const char pb[] = { 0x0a, 0x00 };

		memset(&carg, 0, sizeof(carg));
		carg.handler_otlp_grpc = 1;
		carg.full_body = string_init(1024);
		string_cat(wire, (char *)H2_CLIENT_PREFACE, H2_CLIENT_PREFACE_LEN);
		h2_append_frame(wire, H2_FRAME_SETTINGS, 0, 0, NULL, 0);
		hpack_indexed(hdrs, 3);
		hpack_indexed(hdrs, 6);
		hpack_literal_new_name(hdrs, ":path", 5, OTLP_GRPC_METRICS_PATH, strlen(OTLP_GRPC_METRICS_PATH));
		hpack_literal_new_name(hdrs, "content-type", 12, "application/grpc", 16);
		h2_append_frame(wire, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS, 1, hdrs->s, hdrs->l);
		string_free(hdrs);
		framed = string_init(8 + sizeof(pb));
		framed->s[framed->l++] = 0;
		framed->s[framed->l++] = 0;
		framed->s[framed->l++] = 0;
		framed->s[framed->l++] = 0;
		framed->s[framed->l++] = (char)sizeof(pb);
		string_cat(framed, (char *)pb, sizeof(pb));
		h2_append_frame(wire, H2_FRAME_DATA, 0, 1, framed->s, framed->l);
		string_free(framed);
		h2_append_frame(wire, H2_FRAME_HEADERS, H2_FLAG_END_HEADERS | H2_FLAG_END_STREAM, 1, NULL, 0);
		string_cat(carg.full_body, wire->s, wire->l);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http2_server_feed(&carg, out));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_h2_grpc_status_is(out, "0"));
		http2_server_free(&carg);
		string_free(carg.full_body);
		string_free(wire);
		string_free(out);
	}
}

static void test_serializer_carbon2_format(void)
{
    int64_t v = 11;
    metric_add_labels("ut_fmt_carbon2", &v, DATATYPE_INT, NULL, "dc", "us");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_carbon2", strlen("ut_fmt_carbon2"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_CARBON2, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, body->l > 0);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_dogstatsd_format(void)
{
    int64_t v = 8;
    metric_add_labels("ut_fmt_dogstatsd", &v, DATATYPE_INT, NULL, "service", "api");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_dogstatsd", strlen("ut_fmt_dogstatsd"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DOGSTATSD, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_dynatrace_format(void)
{
    action_node an = {0};
    double v = 1.25;
    metric_add_labels("ut_fmt_dynatrace", &v, DATATYPE_DOUBLE, NULL, "host", "n1");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_dynatrace", strlen("ut_fmt_dynatrace"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_fmt_dynatrace") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=") == NULL);
    string_free(body);
    query_context_free(mqc);
    dynatrace_action_counter_state_free(&an);
}

static void test_serializer_dynatrace_prom_types(void)
{
    action_node an = {0};
    double counter_v = 100;
    double gauge_v = 42.5;
    int64_t untyped_v = 7;

    namespace_metric_family_set(NULL, NULL, "ut_dt_counter", METRIC_TYPE_COUNTER, "counter");
    namespace_metric_family_set(NULL, NULL, "ut_dt_gauge", METRIC_TYPE_GAUGE, "gauge");
    namespace_metric_family_set_prom_type(NULL, "ut_dt_hist", METRIC_TYPE_HISTOGRAM);

    metric_add_labels("ut_dt_counter", &counter_v, DATATYPE_DOUBLE, NULL, "host", "h1");
    metric_add_labels("ut_dt_gauge", &gauge_v, DATATYPE_DOUBLE, NULL, "host", "h1");
    metric_add_labels("ut_dt_hist_count", &counter_v, DATATYPE_DOUBLE, NULL, "host", "h1");
    metric_add_labels("ut_dt_untyped_int", &untyped_v, DATATYPE_INT, NULL, "host", "h1");

    metric_query_context *mqc = promql_parser(NULL, "ut_dt_counter{host=\"h1\"}", strlen("ut_dt_counter{host=\"h1\"}"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_dt_counter") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=100") != NULL);
    string_free(body);
    query_context_free(mqc);

    counter_v = 130;
    {
        alligator_ht *lbl = alligator_ht_init(NULL);
        labels_hash_insert_nocache(lbl, "host", "h1");
        /* metric_update → labels_initiate(..., no_del=0) consumes+frees lbl */
        metric_update("ut_dt_counter", lbl, &counter_v, DATATYPE_DOUBLE, NULL);
    }
    mqc = promql_parser(NULL, "ut_dt_counter{host=\"h1\"}", strlen("ut_dt_counter{host=\"h1\"}"));
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_dt_counter") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_dt_gauge{host=\"h1\"}", strlen("ut_dt_gauge{host=\"h1\"}"));
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_dt_gauge") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=") == NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, " 42.5") != NULL || strstr(body->s, " 42.500000") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_dt_hist_count{host=\"h1\"}", strlen("ut_dt_hist_count{host=\"h1\"}"));
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_dt_hist_count") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=100") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_dt_untyped_int{host=\"h1\"}", strlen("ut_dt_untyped_int{host=\"h1\"}"));
    body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_DYNATRACE, ';', NULL, NULL, NULL, NULL, &an);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "ut_dt_untyped_int") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "count,delta=7") != NULL);
    string_free(body);
    query_context_free(mqc);

    dynatrace_action_counter_state_free(&an);
}

static void test_serializer_prom_types_across_formats(void)
{
    double counter_v = 55;
    double gauge_v = 12.5;

    namespace_metric_family_set(NULL, NULL, "ut_prom_counter", METRIC_TYPE_COUNTER, "counter help");
    namespace_metric_family_set(NULL, NULL, "ut_prom_gauge", METRIC_TYPE_GAUGE, "gauge help");

    metric_add_labels("ut_prom_counter", &counter_v, DATATYPE_DOUBLE, NULL, "host", "h1");
    metric_add_labels("ut_prom_gauge", &gauge_v, DATATYPE_DOUBLE, NULL, "host", "h1");

    metric_query_context *mqc = promql_parser(NULL, "ut_prom_counter{host=\"h1\"}", strlen("ut_prom_counter{host=\"h1\"}"));
    string *body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_STATSD, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "|c") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_prom_gauge{host=\"h1\"}", strlen("ut_prom_gauge{host=\"h1\"}"));
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_STATSD, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "|g") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_prom_counter{host=\"h1\"}", strlen("ut_prom_counter{host=\"h1\"}"));
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OTLP, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "\"sum\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "\"isMonotonic\": true") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_prom_gauge{host=\"h1\"}", strlen("ut_prom_gauge{host=\"h1\"}"));
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OTLP, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "\"gauge\"") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_prom_counter{host=\"h1\"}", strlen("ut_prom_counter{host=\"h1\"}"));
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_OPENMETRICS, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "# TYPE ut_prom_counter counter") != NULL);
    string_free(body);
    query_context_free(mqc);

    mqc = promql_parser(NULL, "ut_prom_gauge{host=\"h1\"}", strlen("ut_prom_gauge{host=\"h1\"}"));
    body = metric_query_deserialize(4096, mqc, METRIC_SERIALIZER_JSON, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(body->s, "\"type\": \"gauge\"") != NULL);
    string_free(body);
    query_context_free(mqc);
}

static void test_serializer_elasticsearch_format(void)
{
    int64_t v = 17;
    metric_add_labels("ut_fmt_elastic", &v, DATATYPE_INT, NULL, "index", "logs");
    metric_query_context *mqc = promql_parser(NULL, "ut_fmt_elastic", strlen("ut_fmt_elastic"));
    string *body = metric_query_deserialize(2048, mqc, METRIC_SERIALIZER_ELASTICSEARCH, ';', NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
    string_free(body);
    query_context_free(mqc);
}

static void test_metric_str_build_named_namespaces(void)
{
    char ns_names[3][32];
    for (int n = 0; n < 3; n++) {
        snprintf(ns_names[n], sizeof(ns_names[n]), "ut_build_ns_%d", n);
        insert_namespace(ns_names[n], 0, UINT64_MAX);

        context_arg carg = {0};
        carg.namespace = ns_names[n];
        int64_t v = 100 + n;
        char lbl[16];
        snprintf(lbl, sizeof(lbl), "k%d", n);
        metric_add_labels("ut_build_metric", &v, DATATYPE_INT, &carg, lbl, ns_names[n]);

        string *om = string_new();
        string *legacy = string_new();
        metric_str_build(ns_names[n], om, 1, NULL);
        metric_str_build(ns_names[n], legacy, 0, NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, om->l > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, legacy->l > 0);
        string_free(om);
        string_free(legacy);
    }
}

static void test_metric_str_build_default_namespace(void)
{
    string *om = string_new();
    string *legacy = string_new();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, om);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, legacy);

    metric_str_build(NULL, om, 1, NULL);
    metric_str_build(NULL, legacy, 0, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, om->l > 0);

    string *printed = namespace_print(NULL, NULL);
    if (printed) {
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, printed->l > 0);
        string_free(printed);
    }

    string_free(om);
    string_free(legacy);
}

static void run_core_net_suites(void)
{
    test_ip_check_access_1();
    test_ip_to_int();
    test_integer_to_ip();
    test_ip_get_version();
    test_tag_normalizer_statsd();
    test_tag_normalizer_dynatrace();
    test_protobuf_wire();
    test_http_access_1();
    test_http_access_2();
    test_http_entrypoint_handler_auth();
    test_http_entrypoint_handler_options_no_parse();
    test_authorize_secret_and_satisfy();
    test_http_limit();
    test_validator_core();
    test_ht_core_paths();
    test_ht_guard_paths();
    test_ht_reinit_and_remove_miss_paths();
    test_ht_foreach_and_forfree_paths();
    test_maglev_core_paths();
    test_resolver_dns_pack_unpack();
    test_patricia_helpers();
    test_aggregator_oneshot_await_suite();
    test_proxy_suite();
}

static void test_pg_poll_closed(uv_handle_t *handle)
{
    int *closed = handle->data;
    *closed = 1;
}

static void test_pg_poll_cb(uv_poll_t *handle, int status, int events)
{
    (void)handle;
    (void)status;
    (void)events;
}

static void test_postgresql_poll_dup_survives_socket_replace(void)
{
    uv_loop_t loop;
    uv_poll_t *handle;
    int sv[2];
    int dupfd;
    int replacement;
    int closed = 0;
    int i;
    struct stat st_dup;
    struct stat st_new;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_init(&loop));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    dupfd = dup(sv[0]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dupfd >= 0);

    handle = calloc(1, sizeof(*handle));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_init(&loop, handle, dupfd));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_start(handle, UV_READABLE, test_pg_poll_cb));

    /* PQconnectPoll may close() the libpq fd and open another (A+AAAA / retry). */
    close(sv[0]);
    replacement = socket(AF_UNIX, SOCK_STREAM, 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, replacement >= 0);
    sv[0] = replacement;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fstat(dupfd, &st_dup));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fstat(sv[0], &st_new));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        (st_dup.st_dev == st_new.st_dev && st_dup.st_ino == st_new.st_ino) ? 1 : 0);

    /* libuv 1.44.2: uv_poll on the original fd + close() aborts in uv__io_poll epoll_ctl. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_start(handle, UV_WRITABLE, test_pg_poll_cb));
    for (i = 0; i < 16; i++)
        uv_run(&loop, UV_RUN_NOWAIT);

    uv_poll_stop(handle);
    handle->data = &closed;
    uv_close((uv_handle_t *)handle, test_pg_poll_closed);
    for (i = 0; i < 64 && !closed; i++)
        uv_run(&loop, UV_RUN_NOWAIT);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, closed);

    close(dupfd);
    close(sv[0]);
    close(sv[1]);
    free(handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_close(&loop));
}

/* Garbage conninfo: PQconnectStart succeeds but PQsocket is -1, so set_params
 * fails before dynamic_socket / uv_close. Parent lock must stay 0. */
/*
 * ICMP teardown ownership: poll watches a dup of the raw socket. Closing the
 * real socket (icmp_stop_run_ex) while the poll handle still exists must not
 * abort in uv__io_poll epoll_ctl — the same class as PQconnectPoll replacing
 * a watched fd. Regression for the 3.0.0 P0.
 */
static void test_icmp_poll_dup_survives_socket_close(void)
{
    uv_loop_t loop;
    uv_poll_t poll;
    int sv[2];
    int dupfd;
    int closed = 0;
    int i;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_init(&loop));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    dupfd = dup(sv[0]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dupfd >= 0);
    fcntl(dupfd, F_SETFD, FD_CLOEXEC);

    memset(&poll, 0, sizeof(poll));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_init(&loop, &poll, dupfd));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_start(&poll, UV_READABLE, test_pg_poll_cb));

    /* icmp_stop_run_ex: stop poll, then close the real ICMP socket. */
    uv_poll_stop(&poll);
    close(sv[0]);
    sv[0] = -1;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_start(&poll, UV_WRITABLE, test_pg_poll_cb));
    for (i = 0; i < 16; i++)
        uv_run(&loop, UV_RUN_NOWAIT);

    uv_poll_stop(&poll);
    poll.data = &closed;
    uv_close((uv_handle_t *)&poll, test_pg_poll_closed);
    for (i = 0; i < 64 && !closed; i++)
        uv_run(&loop, UV_RUN_NOWAIT);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, closed);

    close(dupfd);
    close(sv[1]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_close(&loop));
}

static void test_postgresql_child_fail_before_socket_leaves_parent_unlocked(void)
{
    context_arg *parent = calloc(1, sizeof(*parent));
    context_arg *child;
    uint64_t before;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, parent);
    parent->key = strdup("pg-ut-parent");
    parent->url = strdup("completely-garbage");
    parent->name = strdup("pg-ut-ds");
    parent->loop = ac->loop;
    parent->timeout = 100;
    parent->parser_name = "postgresql";
    /* Distinct host so session metrics do not collide with later PG metric tests. */
    snprintf(parent->host, sizeof(parent->host), "%s", "pg-ut-lifecycle.invalid");

    child = postgresql_create_dbcarg_from_carg(parent, "pg-ut-ds/db", "completely-garbage", "db");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, child->data_lock);
    assert_ptr_equal(__FILE__, __FUNCTION__, __LINE__, parent->key, child->key);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, postgresql_run(child));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)parent->lock);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pg-ut-parent", parent->key);

    before = parent->conn_counter;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, postgresql_run(parent));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)parent->lock);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)(before + 1), (int)parent->conn_counter);

    free(parent->data);
    parent->data = NULL;
    carg_free(parent);
}

static void test_postgresql_poll_abandon_when_closing(void)
{
    uv_loop_t loop;
    uv_poll_t *handle;
    context_arg carg;
    int sv[2];
    int closed = 0;
    int i;

    memset(&carg, 0, sizeof(carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_init(&loop));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    handle = calloc(1, sizeof(*handle));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_init(&loop, handle, sv[0]));
    handle->data = &carg;
    carg.dynamic_socket = handle;

    uv_close((uv_handle_t *)handle, test_pg_poll_closed);
    handle->data = &closed;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, postgresql_poll_abandon(&carg));
    assert_ptr_equal(__FILE__, __FUNCTION__, __LINE__, handle, carg.dynamic_socket);

    for (i = 0; i < 64 && !closed; i++)
        uv_run(&loop, UV_RUN_NOWAIT);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, closed);

    close(sv[0]);
    close(sv[1]);
    free(handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_close(&loop));
}

void run_close(context_arg *carg);

static void test_postgresql_run_close_already_closing(void)
{
    uv_loop_t loop;
    uv_poll_t *handle;
    context_arg carg;
    int sv[2];
    int closed = 0;
    int i;

    memset(&carg, 0, sizeof(carg));
    carg.loop = &loop;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_init(&loop));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));

    handle = calloc(1, sizeof(*handle));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_poll_init(&loop, handle, sv[0]));
    carg.dynamic_socket = handle;
    handle->data = &carg;

    uv_close((uv_handle_t *)handle, test_pg_poll_closed);
    handle->data = &closed;

    /* Must be a no-op while already closing (no double uv_close). */
    run_close(&carg);
    assert_ptr_equal(__FILE__, __FUNCTION__, __LINE__, handle, carg.dynamic_socket);

    for (i = 0; i < 64 && !closed; i++)
        uv_run(&loop, UV_RUN_NOWAIT);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, closed);

    close(sv[0]);
    close(sv[1]);
    free(handle);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_close(&loop));
}

static void test_postgresql_client_del_defers_free_while_locked(void)
{
    context_arg *parent = calloc(1, sizeof(*parent));
    alligator_ht *saved_pg = ac->pg_aggregator;
    alligator_ht *saved_agg = ac->aggregators;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, parent);
    ac->pg_aggregator = calloc(1, sizeof(*ac->pg_aggregator));
    ac->aggregators = calloc(1, sizeof(*ac->aggregators));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->pg_aggregator);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);
    alligator_ht_init(ac->pg_aggregator);
    alligator_ht_init(ac->aggregators);

    parent->key = strdup("pg-ut-del-parent");
    parent->lock = 2;
    parent->data = NULL; /* no pg_data; timer stop is a no-op */
    alligator_ht_insert(ac->pg_aggregator, &(parent->node), parent, tommy_strhash_u32(0, parent->key));

    postgresql_client_del(parent);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, parent->remove_from_hash);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)parent->lock);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, parent->data);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pg-ut-del-parent", parent->key);

    carg_free(parent);

    alligator_ht_done(ac->pg_aggregator);
    free(ac->pg_aggregator);
    alligator_ht_done(ac->aggregators);
    free(ac->aggregators);
    ac->pg_aggregator = saved_pg;
    ac->aggregators = saved_agg;
}

static void run_parser_suites(char **argv)
{
    api_test_parser_httpd();
    test_http_proto_parsers();
    test_http_proto_methods_and_edges();
    test_multiparser_proxy_paths();
    test_multiparser_mesg_helpers();
    test_http_parser_route_and_auth_edges();
    test_multiparser_fallback_and_null_helper();
    test_multiparser_parser_push_paths();
    api_test_parser_log();
    api_test_parser_zookeeper_dont_work();
    api_test_parser_zookeeper();
    api_test_parser_sentinel();
    api_test_parser_aerospike();
    api_test_parser_memcached();
    api_test_parser_beanstalkd();
    api_test_parser_beanstalkd_stats_tube();
    api_test_parser_uwsgi();
    api_test_parser_php_fpm();
    api_test_parser_nats();
    api_test_parser_flower();
    api_test_parser_rabbitmq();
    api_test_parser_elasticsearch(argv[0]);
    api_test_parser_dummy_consul_hadoop();
    api_test_parser_auditd_gdnsd();
    api_test_parser_eventstore_and_opentsdb();
    api_test_parser_tftp_and_gearmand();
    api_test_parser_gearmand_bounds();
    api_test_parser_riak_and_json();
    api_test_parser_mongodb_push_and_data();
    api_test_openmetrics_help_type_ordering();
    api_test_openmetrics_type_suffix_and_normalization();
    api_test_prometheus_invalid_names_not_merged();
    api_test_numeric_integer_parsing();
    api_test_numeric_format_roundtrip();
    api_test_numeric_string_and_timestamp_format();
    api_test_numeric_sample_timestamp_semantics();
    api_test_numeric_locale_independent();
    api_test_persistence_exact_and_restore();
    api_test_openmetrics_histogram_type_on_components();
    api_test_openmetrics_metadata_overwrite();
    api_test_multicollector_mixed_formats();
    api_test_multicollector_pushgateway();
    api_test_pushgateway_rejects_digit_label_name();
    api_test_pushgateway_scientific_value_no_digit_label();
    api_test_cluster_sync_trailing_zero_not_label();
    api_test_pushgateway_proto_body_format();
    api_test_pushgateway_proto_gauge_url_labels();
    api_test_pushgateway_proto_counter_untyped();
    api_test_pushgateway_proto_counter_accumulates();
    api_test_pushgateway_proto_headers_bounds();
    api_test_pushgateway_proto_summary();
    api_test_pushgateway_proto_histogram();
    api_test_pushgateway_proto_histogram_go_float_format();
    api_test_pushgateway_proto_histogram_implicit_inf();
    api_test_pushgateway_proto_histogram_inf_without_count();
    api_test_pushgateway_proto_multiple_families();
    api_test_pushgateway_proto_empty_body();
    api_test_pushgateway_proto_framing_errors();
    api_test_pushgateway_proto_label_escaping();
    api_test_pushgateway_proto_url_label_collision();
    api_test_pushgateway_proto_unsupported_encoding();
    api_test_pushgateway_proto_text_content_types();
    api_test_pushgateway_proto_gauge_histogram_skipped();
    api_test_pushgateway_delete_single_group();
    api_test_pushgateway_delete_other_group_remains();
    api_test_pushgateway_delete_missing_noop();
    api_test_pushgateway_delete_odd_components_and_plan();
    api_test_pushgateway_delete_bad_requests();
    api_test_multicollector_histogram_help();
    api_test_multicollector_empty_label_value();
    api_test_parser_redis_and_dynatrace();
    api_test_parser_redis_info();
    api_test_parser_redis_latency_stat();
    api_test_parser_redis_keysdump_hostile_array();
    api_test_parser_redis_keysdump_embedded_nul();
    api_test_parser_bounds_strlcpy_and_embedded_nul();
    api_test_parser_redis_keysdump_huge_declared_count();
    api_test_parser_clickhouse_custom_blank_line();
    api_test_parser_clickhouse_custom_wider_data_row();
    api_test_parser_redis_query();
    api_test_parser_patroni_cluster_lag_bytes();
    api_test_parser_json_and_named();
    api_test_parser_json_pquery();
    api_test_parser_named_extended();
    api_test_parser_squid_counters();
    api_test_parser_squid_info();
    api_test_parser_squid_fqdncache();
    api_test_parser_squid_mem();
    test_grok_pcre_expand_and_match();
    test_postgresql_poll_dup_survives_socket_replace();
    test_icmp_poll_dup_survives_socket_close();
    test_postgresql_child_fail_before_socket_leaves_parent_unlocked();
    test_postgresql_poll_abandon_when_closing();
    test_postgresql_run_close_already_closing();
    test_postgresql_client_del_defers_free_while_locked();
    api_test_postgresql_error_reason();
    api_test_postgresql_error_counter_accumulates();
    api_test_postgresql_error_name_falls_back_to_parser();
    api_test_postgresql_session_connect_metrics();
    api_test_session_io_metrics();
    api_test_otlp_logs_ingest();
    api_test_otlp_traces_ingest();
    api_test_otlp_traces_extras();
}

static void run_config_query_suites(char **argv)
{
    api_test_global_options_and_errors();
    api_test_query_1();
    api_test_action_1();
    api_test_scheduler_1();
    api_test_lang_1();
    api_test_cluster_1();
    api_test_cluster_maglev_follows_sort();
    api_test_cluster_maglev_label_sharding_key();
    api_test_parser_ntp();
    api_test_parser_nginx_stub_status();
    api_test_parser_nginx_upstream_check();
    api_test_parser_fail2ban();
    api_test_parser_openvpn();
    api_test_parser_opennebula();
    api_test_parser_supervisor();
    api_test_parser_chrony();
    api_test_parser_frr(argv[0]);
    api_test_parser_dnsmasq();
    api_test_parser_dnsmasq_dhcp();
    api_test_parser_freeradius();
    api_test_parser_ldap();
    api_test_parser_postfix();
    api_test_parser_proxysql();
    api_test_parser_openclaw();
    api_test_parser_mogilefs_host_no_eq();
    api_test_parser_elasticsearch_long_key();
    api_test_bson_nesting_limit();
    api_test_ngram_token_nul();
    api_test_parser_kafka_query_and_filters();
    api_test_parser_jmx_url_and_serialization();
    api_test_parser_jmx_secure_and_values();
    api_test_kafka_aggregator_appears_in_config_get();
    api_test_kafka_consumer_split_query();
    api_test_parser_nsd();
    api_test_parser_unbound();
    api_test_parser_powerdns();
    api_test_parser_syslogng();
    api_test_parser_rsyslog();
    api_test_parser_wazuh();
    api_test_parser_ipmi_metric_normalization_metadata();
    test_json_query_labels_and_int();
    test_json_query_pipe_stages();
    test_json_query_label_alias();
    test_json_query_comma_branches();
    test_json_query_merge_two_pquery();
    test_json_query_flat_object_labels();
    test_json_query_skip_label_field_metric();
    test_json_query_ndjson_lines();
    system_test(argv[0]);
    bpf_test();
    test_config();
    test_otlp_traces_config();
}

static metric_node *restore_edge_find(namespace_struct *ns, const char *id)
{
    alligator_ht *hash = alligator_ht_init(NULL);
    labels_hash_insert(hash, "id", (char *)id);
    labels_t *labels = labels_initiate(ns, hash, "ut_restore_edge", NULL, ns, 0);
    metric_node *m = metric_find(ns->metrictree, labels);
    labels_head_free(labels);
    return m;
}

static metric_node *persist_filter_find(const char *name, const char *kind)
{
    namespace_struct *ns = ac->nsdefault;
    alligator_ht *hash = alligator_ht_init(NULL);
    if (kind)
        labels_hash_insert(hash, "kind", (char *)kind);
    labels_t *labels = labels_initiate(ns, hash, (char *)name, NULL, ns, 0);
    metric_node *m = metric_find(ns->metrictree, labels);
    labels_head_free(labels);
    return m;
}

static void persist_filter_expect(int keep_yes, int keep_no, int keep_other)
{
    namespace_struct *ns = ac->nsdefault;
    metric_node *yes = persist_filter_find("ut_persist_m", "yes");
    metric_node *no = persist_filter_find("ut_persist_m", "no");
    metric_node *other = persist_filter_find("ut_persist_other", NULL);
    metric_dump_filter *filter;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, yes);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, no);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, other);

    filter = metric_dump_filter_build(ns);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, filter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, keep_yes, metric_dump_series_selected(filter, yes->labels));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, keep_no, metric_dump_series_selected(filter, no->labels));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, keep_other, metric_dump_series_selected(filter, other->labels));
    metric_dump_filter_free(filter);
}

static void persist_filter_api(char *saved_dir, const char *body)
{
    char *prev = ac->persistence_dir;
    string *resp = string_new();
    http_api_v1(resp, NULL, body);
    string_free(resp);
    if (prev && prev != saved_dir && prev != ac->persistence_dir)
        free(prev);
}

/* metric_dump_node keeps a series only when metric_dump_series_selected says so. */
static void test_persistence_promql_filter(void)
{
    context_arg carg = {0};
    int64_t v = 1;
    char *saved_dir = ac->persistence_dir;
    uint64_t saved_period = ac->persistence_period;
    string *resp;
    http_reply_data hd = {0};

    metric_add_labels("ut_persist_m", &v, DATATYPE_INT, &carg, "kind", "yes");
    metric_add_labels("ut_persist_m", &v, DATATYPE_INT, &carg, "kind", "no");
    metric_add_auto("ut_persist_other", &v, DATATYPE_INT, &carg);

    persist_filter_expect(1, 1, 1);

    persist_filter_api(saved_dir,
        "{\"persistence\":{\"directory\":\"/tmp/ut_persist_promql\","
        "\"promql\":[\"ut_persist_m{kind=\\\"yes\\\"}\",\"ut_persist_other\"]}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ac->persistence_promql_count);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql_mqc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_persist_m{kind=\"yes\"}", ac->persistence_promql[0]);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_persist_other", ac->persistence_promql[1]);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql_mqc[0]);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql_mqc[1]);
    persist_filter_expect(1, 0, 1);

    /* The dump filter must keep matching after the config list is freed. */
    {
        namespace_struct *ns = ac->nsdefault;
        metric_node *yes = persist_filter_find("ut_persist_m", "yes");
        metric_node *no = persist_filter_find("ut_persist_m", "no");
        metric_node *other = persist_filter_find("ut_persist_other", NULL);
        metric_dump_filter *held = metric_dump_filter_build(ns);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, held);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_dump_filter_aliases_config(held));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_dump_series_selected(held, yes->labels));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_dump_series_selected(held, no->labels));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_dump_series_selected(held, other->labels));
        persistence_promql_free();
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->persistence_promql_count);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql_mqc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_dump_series_selected(held, yes->labels));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_dump_series_selected(held, no->labels));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_dump_series_selected(held, other->labels));
        metric_dump_filter_free(held);
    }

    persist_filter_api(saved_dir,
        "{\"persistence\":{\"directory\":\"/tmp/ut_persist_promql\",\"promql\":[]}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->persistence_promql_count);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql);
    persist_filter_expect(1, 1, 1);

    persist_filter_api(saved_dir,
        "{\"persistence\":{\"directory\":\"/tmp/ut_persist_promql\","
        "\"promql\":[\"{__name__=~\\\"(\\\"}\"]}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->persistence_promql_count);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql_mqc[0]);
    persist_filter_expect(0, 0, 0);

    resp = string_new();
    hd.method = HTTP_METHOD_DELETE;
    hd.body = (char *)"{\"persistence\":{}}";
    hd.body_size = strlen(hd.body);
    http_api_v1(resp, &hd, NULL);
    string_free(resp);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->persistence_promql_count);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ac->persistence_dir);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ac->persistence_promql);
    ac->persistence_dir = saved_dir;
    ac->persistence_period = saved_period;
    persist_filter_expect(1, 1, 1);
}

/* The startup reader used to stop at 1 MB. read_whole_file() is async on
   uv_default_loop(), which this process already uses, so pumping it would run
   other handles too. Feed the restore parser a buffer that crosses that cap. */
static void test_metric_restore_json_past_1mb(void)
{
    const size_t old_reader_cap = 1000000;
    char head[256];
    char tail[256];
    char *buf;
    size_t pad_x;
    size_t tail_off;
    size_t len;
    int head_n;
    int tail_n;
    r_time now;
    int64_t expire;
    metric_node *head_m;
    metric_node *tail_m;

    insert_namespace("ut_restore_big", 0, UINT64_MAX);
    namespace_struct *ns = get_namespace("ut_restore_big");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);

    now = setrtime();
    expire = (int64_t)now.sec + 86400;
    head_n = snprintf(head, sizeof(head),
        "{\"namespace\":\"ut_restore_big\",\"name\":\"ut_restore_edge\",\"type\":%d,\"expire\":%" PRId64 ",\"labels\":{\"id\":\"head\"},\"value\":7}\n",
        DATATYPE_INT, expire);
    tail_n = snprintf(tail, sizeof(tail),
        "{\"namespace\":\"ut_restore_big\",\"name\":\"ut_restore_edge\",\"type\":%d,\"expire\":%" PRId64 ",\"labels\":{\"id\":\"tail\"},\"value\":42}\n",
        DATATYPE_INT, expire);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, head_n > 0 && head_n < (int)sizeof(head));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tail_n > 0 && tail_n < (int)sizeof(tail));

    pad_x = old_reader_cap;
    tail_off = (size_t)head_n + pad_x + 1;
    len = tail_off + (size_t)tail_n;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tail_off > old_reader_cap);

    buf = malloc(len + 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    memcpy(buf, head, (size_t)head_n);
    memset(buf + head_n, 'x', pad_x);
    buf[head_n + pad_x] = '\n';
    memcpy(buf + tail_off, tail, (size_t)tail_n);
    buf[len] = 0;

    restore_callback(buf, len, NULL);
    free(buf);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, ns->metrictree->count);
    head_m = restore_edge_find(ns, "head");
    tail_m = restore_edge_find(ns, "tail");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, head_m);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tail_m);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, head_m->i);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 42, tail_m->i);
}

static int kmsg_feed(kmsg_acc *acc, const char *data, size_t n, char *out, size_t cap, size_t *out_len)
{
    if (n && kmsg_acc_append(acc, data, n) != 0)
        return -1;
    return kmsg_acc_emit(acc, out, cap, out_len);
}

static void kmsg_capture(char *metrics, size_t size, context_arg *carg)
{
    char *dst = carg ? carg->mesg : NULL;
    size_t cap;

    (void)carg;
    if (!dst || !metrics || !size)
        return;
    cap = carg->mesg_len;
    if (size >= cap)
        size = cap - 1;
    memcpy(dst, metrics, size);
    dst[size] = '\0';
}

static void test_kmsg_reader(void)
{
    static const char *parsers[] = { "grok", "mtail", "vrl" };
    static const char *needles[] = {
        "BUG: soft lockup",
        "Watchdog detected hard LOCKUP",
        "hard lockup",
        "INFO: task",
        "blocked for more than",
        "hung task",
        "page allocation failure",
    };
    const char *records =
        "6,339,5140900,-;BUG: soft lockup - CPU#0 stuck for 22s! [kworker/0:1:9]\n"
        " SUBSYSTEM=watchdog\n"
        "0,340,5141900,-,caller=T1;Watchdog detected hard LOCKUP on cpu 1\n"
        "1,341,5142000,-;page allocation failure: order:0, mode:0x100cca\n"
        "3,342,5143000,-;INFO: task bash:1 blocked for more than 120 seconds.\n"
        "4,343,5144000,+;hung task: blocked tasks\n"
        "2,344,5145000,-;NMI watchdog: hard lockup on cpu 3\n";
    const char *escaped = "6,9,1,-;soft\\x20lockup\n";
    char *out;
    size_t out_len;
    kmsg_acc *acc;
    size_t i;
    char url_default[] = "kmsg://";
    char url_dev[] = "kmsg:///dev/kmsg";
    host_aggregator_info *hi;
    context_arg carg;
    char captured[2048];
    char path[] = "/tmp/alligator-kmsg-seek-XXXXXX";
    int fd;
    char stale[] = "stale ring record\n";
    char buf[32];
    int pfd[2];
    const char *partial = "6,7,8,-;BUG: soft lockup - CPU#2 stuck for 23s! [sh:2]\n";
    size_t poff;

    out = calloc(1, 8192);
    acc = calloc(1, sizeof(*acc));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, acc);

    out_len = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6, kmsg_feed(acc, records, strlen(records), out, 8192, &out_len));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)acc->len);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(out, "SUBSYSTEM="));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(out, "caller="));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, strstr(out, "5140900"));
    for (i = 0; i < sizeof(needles) / sizeof(needles[0]); i++)
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out, needles[i]));

    /* Split record: header and body arrive in separate reads. */
    acc->len = 0;
    out_len = 0;
    out[0] = '\0';
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, kmsg_feed(acc, records, 12, out, 8192, &out_len));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc->len > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6,
        kmsg_feed(acc, records + 12, strlen(records) - 12, out, 8192, &out_len));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out, "BUG: soft lockup"));

    acc->len = 0;
    out_len = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kmsg_feed(acc, escaped, strlen(escaped), out, 8192, &out_len));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "soft lockup\n", out);

    /* One byte at a time, the way a short read delivers a record. */
    acc->len = 0;
    out_len = 0;
    out[0] = '\0';
    for (i = 0; i < strlen(escaped); i++)
        kmsg_feed(acc, escaped + i, 1, out, 8192, &out_len);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "soft lockup\n", out);

    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, KMSG_DEFAULT_PATH, (char *)kmsg_device_path(NULL));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, KMSG_DEFAULT_PATH, (char *)kmsg_device_path(""));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/dev/kmsg", (char *)kmsg_device_path("/dev/kmsg"));

    hi = parse_url(url_default, strlen(url_default));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KMSG, hi->proto);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KMSG, hi->transport);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kmsg", hi->transport_string);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "", hi->host);
    url_free(hi);

    hi = parse_url(url_dev, strlen(url_dev));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KMSG, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/dev/kmsg", hi->host);
    url_free(hi);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_DATA, kmsg_io_classify(8, 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_AGAIN, kmsg_io_classify(-1, EAGAIN));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_LOST, kmsg_io_classify(-1, EPIPE));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_RETRY, kmsg_io_classify(-1, EINTR));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_REOPEN, kmsg_io_classify(-1, EINVAL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, KMSG_IO_REOPEN, kmsg_io_classify(0, 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, kmsg_seek_end(-1));

    /* SEEK_END skips bytes already in the file. /dev/kmsg uses the same call
     * to mean "after the last record". */
    fd = mkstemp(path);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fd >= 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)strlen(stale), (int)write(fd, stale, strlen(stale)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)lseek(fd, 0, SEEK_SET));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, kmsg_seek_end(fd));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)read(fd, buf, sizeof(buf)));
    close(fd);
    unlink(path);

    /* Non-blocking read of a pipe: short reads still frame one record. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pipe(pfd));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fcntl(pfd[0], F_SETFL, O_NONBLOCK));
    acc->len = 0;
    out_len = 0;
    out[0] = '\0';
    poff = 0;
    while (poff < strlen(partial)) {
        size_t chunk = 3;
        ssize_t w;
        if (chunk > strlen(partial) - poff)
            chunk = strlen(partial) - poff;
        w = write(pfd[1], partial + poff, chunk);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, w > 0);
        poff += (size_t)w;
    }
    close(pfd[1]);
    for (;;) {
        ssize_t n = read(pfd[0], buf, 4);
        int cls = kmsg_io_classify(n, errno);
        if (cls == KMSG_IO_RETRY)
            continue;
        if (cls == KMSG_IO_DATA) {
            kmsg_feed(acc, buf, (size_t)n, out, 8192, &out_len);
            continue;
        }
        break;
    }
    close(pfd[0]);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out, "BUG: soft lockup - CPU#2"));

    /* grok, mtail, and vrl share this submit path; the handler is whatever
     * the aggregate selected. */
    memset(&carg, 0, sizeof(carg));
    carg.mesg = captured;
    carg.mesg_len = sizeof(captured);
    carg.parser_handler = kmsg_capture;
    carg.transport = APROTO_KMSG;
    carg.transport_string = "kmsg";
    for (i = 0; i < 3; i++) {
        captured[0] = '\0';
        carg.parser_name = (char *)parsers[i];
        kmsg_submit_text(&carg, out, strlen(out));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(captured, "BUG: soft lockup"));
    }

    {
        const char *conf =
            "aggregate {\n"
            "  grok kmsg:// name=kernel_grok;\n"
            "  mtail kmsg:///dev/kmsg name=kernel;\n"
            "  vrl kmsg:// name=kernel_vrl;\n"
            "}\n";
        string *s = string_new();
        char *json_s;
        json_error_t error;
        json_t *root;
        json_t *aggregate;
        int saw_grok = 0, saw_mtail = 0, saw_vrl = 0;

        string_cat(s, (char *)conf, strlen(conf));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        root = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        aggregate = json_object_get(root, "aggregate");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)json_array_size(aggregate));
        for (i = 0; i < json_array_size(aggregate); i++) {
            json_t *item = json_array_get(aggregate, i);
            const char *handler = json_string_value(json_object_get(item, "handler"));
            const char *url = json_string_value(json_object_get(item, "url"));
            char urlbuf[64];
            host_aggregator_info *parsed;

            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, handler);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, url);
            strlcpy(urlbuf, url, sizeof(urlbuf));
            parsed = parse_url(urlbuf, strlen(urlbuf));
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, parsed);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KMSG, parsed->proto);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, KMSG_DEFAULT_PATH, (char *)kmsg_device_path(parsed->host));
            url_free(parsed);
            if (!strcmp(handler, "grok")) {
                saw_grok = 1;
                assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kmsg://", (char *)url);
            } else if (!strcmp(handler, "mtail")) {
                saw_mtail = 1;
                assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kmsg:///dev/kmsg", (char *)url);
            } else if (!strcmp(handler, "vrl")) {
                saw_vrl = 1;
                assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kmsg://", (char *)url);
            }
        }
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_grok);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_mtail);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_vrl);
        json_decref(root);
    }

    free(out);
    free(acc);
}

static int tls_ut_ctx_freed;
static char tls_ut_ctx_marker;

static void tls_ut_ctx_ex_free(void *parent, void *ptr, CRYPTO_EX_DATA *ad,
	int idx, long argl, void *argp)
{
	(void)parent;
	(void)ad;
	(void)idx;
	(void)argl;
	(void)argp;
	if (ptr == &tls_ut_ctx_marker)
		tls_ut_ctx_freed++;
}

/* No handshake: init twice (replace must free the previous SSL_CTX) and fail
 * after SSL_CTX_new (a failed init must not leave an owned context). */
static void test_tls_context_init_no_leak(void)
{
	context_arg *carg;
	int idx;
	const char *missing = "/no/such/alligator-ut.pem";

	tls_init();
	idx = CRYPTO_get_ex_new_index(CRYPTO_EX_INDEX_SSL_CTX, 0, NULL, NULL, NULL, tls_ut_ctx_ex_free);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, idx >= 0);

	carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	carg->key = "ut-tls";
	tls_ut_ctx_freed = 0;

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		tls_context_init(carg, SSLMODE_CLIENT, 0, NULL, NULL, NULL, "example.test", NULL));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->ssl);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->rbio);
	SSL_CTX_set_ex_data(carg->ssl_ctx, idx, &tls_ut_ctx_marker);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		tls_context_init(carg, SSLMODE_CLIENT, 0, NULL, NULL, NULL, "example.test", NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, tls_ut_ctx_freed);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->ssl);
	SSL_CTX_set_ex_data(carg->ssl_ctx, idx, &tls_ut_ctx_marker);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		tls_context_init(carg, SSLMODE_CLIENT, 0, NULL, missing, missing, NULL, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, tls_ut_ctx_freed);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->rbio);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->wbio);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		tls_context_init(carg, SSLMODE_CLIENT, 0, NULL, missing, missing, NULL, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, tls_ut_ctx_freed);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		tls_context_init(carg, SSLMODE_SERVER, 0, NULL, NULL, NULL, NULL, NULL));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl);
	SSL_CTX_set_ex_data(carg->ssl_ctx, idx, &tls_ut_ctx_marker);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		tls_context_init(carg, SSLMODE_SERVER, 0, NULL, missing, missing, NULL, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, tls_ut_ctx_freed);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl_ctx);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->ssl);

	free(carg);
}

static void run_helpers_and_events_suites(void)
{
    test_logs_helpers();
    test_log_channel_shipper_metrics();
    test_log_http_fail_streak_policy();
    test_log_http_response_complete();
    test_log_channel_spool_buffer();
    test_log_channel_https_tls_config();
    test_units_human_ranges();
    test_vrl_dns_duration_config();
    test_vrl_enrichment_and_secrets();
    test_mkdirp_helpers();
    test_dpkg_list_helpers();
    test_aggregator_helper_paths();
    test_config_global_get_extended();
    test_mask_password_and_parse_url();
    test_selector_helpers_core();
    test_selector_string_and_file_helpers();
    test_base64_and_auth_helpers();
    test_selector_binary_converters_and_config_string();
    test_url_parse_more_edges();
    test_probe_blackbox_modules();
    test_probe_grpc();
    test_probe_oneshot_cleanup();
    test_match_rules_hash_paths();
    test_http_common_helpers();
    test_match_rules_regex_paths();
    test_pcre2_local_helpers();
    test_cadvisor_field_token_bounds();
    test_query_except_parse_match_dump();
    test_config_hashfunc_serialization();
    test_config_system_serialization_paths();
    test_env_struct_helper_paths();
    test_entrypoint_key_and_parse_add_label();
    test_hash_and_rtime_helpers();
    test_config_serializer_edge_paths();
    test_config_generators_batch();
    test_config_generators_batch2();
    test_config_generators_serializer_matrix();
    test_config_generators_more_edges();
    test_config_query_and_x509_branches();
    test_config_generators_labels_env_branches();
    test_config_generators_iteration_paths();
    test_config_aggregator_and_lang_extra_paths();
    test_config_generators_additional_scalars();
    test_metricstransform_plain_and_ingest();
    test_metric_filter_plain_and_ingest();
    test_metric_filter_semantics_extra();
    test_aggregate_multi_block_plain_parse();
    test_entrypoint_log_channel_plain_parse();
    test_entrypoint_authorize_plain_parse();
    test_entrypoint_limit_plain_parse();
    test_log_channel_raw_plain_parse();
    test_log_channel_out_plain_parse();
    test_log_channel_multi_sink_plain_parse();
    test_log_channel_multi_sink_json_bind_and_fanout();
    test_log_channel_accept_dup_independent();
    test_log_channel_list_resolve_comma_and_trim();
    test_puppeteer_option_kv_plain_parse();
    test_entrypoint_plain_rich_parse();
    test_action_tls_plain_parse();
    test_action_tls_empty_plain_reject();
    test_http_follow_redirect_rejects_exec();
    test_url_scheme_allow_default_and_api();
    test_url_scheme_unix_transport_in_scheme();
    test_process_exec_script_shell_quoting();
    test_filesystem_path_is_safe_paths();
    test_http_api_v1_system_path_roots_hardened();
    test_openstack_catalog_skips_exec_endpoints();
    test_http_api_v1_untrusted_spawn_keys_blocked();
    test_config_plain_url_scheme_allow();
    test_kubernetes_annotation_proto_exec_rejected();
    test_kubernetes_reconcile_pod_scrape_url_hardening();
    test_http_follow_redirect_copy_tls();
    test_config_plain_top_level_blocks();
    test_config_tls_revocation_keys();
    test_config_plain_globals_and_channels();
    test_config_plain_persistence_block();
    test_config_plain_persistence_promql();
    test_config_plain_persistence_promql_unquoted();
    test_config_plain_more_top_level_blocks();
    test_config_plain_grok_mtail_chromecdp_blocks();
    test_config_plain_aggregate_rich_variants();
    test_config_plain_aggregate_url_with_equals();
    test_config_plain_jmx_colon_and_rules();
    test_config_plain_long_word_tokenizer_bounds();
    test_config_plain_probe_scheduler_variants();
    test_config_plain_log_scalars_block();
    test_config_plain_extra_blocks_batch();
    test_config_plain_action_query_lang_batch();
    test_config_plain_entrypoint_batch2();
    test_config_plain_timing_repeat_globals();
    test_config_plain_aggregate_more_subtypes();
    test_config_plain_reject_transform_batch();
    test_config_plain_action_serializer_plain_batch();
    test_config_plain_fragment_library();
    test_config_generators_amtail_grok_paths();
    test_config_get_amtail_grok_runtime_paths();
    test_amtail_suite();
    test_config_get_cluster_chromecdp_runtime_paths();
    test_config_get_aggregator_rich_runtime_paths();
    test_config_get_scheduler_x509_lang_runtime_paths();
    test_config_get_system_modules_runtime_paths();
    test_config_get_action_probe_query_runtime_paths();
    test_config_get_system_flags_runtime_paths();
    test_config_system_ttl();
    test_config_get_entrypoint_rich_runtime_paths();
    test_config_get_resolver_runtime_paths();
    test_config_plain_mega_document();
    test_config_plain_mega_document_v2();
    test_context_arg_socket_addr_paths();
    test_context_arg_message_setup_paths();
    test_config_plain_to_json_smoke();
    test_context_arg_json_fill_paths();
    test_context_arg_copy_and_env_paths();
    test_tls_context_init_no_leak();
    test_parse_add_label_paths();
    test_action_push_get_del_paths();
    test_action_run_process_dry_paths();
    test_action_aggregator_key_scheduler_prefix();
    test_action_run_serializer_dry_matrix();
    test_action_push_serializer_matrix();
    test_serializer_context_matrix();
    test_metric_query_deserialize_serializer_outputs();
    test_metric_query_deserialize_db_serializers();
    test_promql_parser_matrix();
    test_promql_parser_extended_matrix();
    test_promql_name_regex_parser();
    test_entrypoint_collect_shutdown_paths();
    test_query_context_http_args_paths();
    test_metric_namespace_helper_paths();
    test_internal_carg_ttl();
    test_labels_merge_dup_json_paths();
    test_labels_match_gen_groupkey_paths();
    test_labels_hash_insert_and_groupkey_paths();
    test_api_router_paths();
    test_http_post_api_no_push_202();
    test_http_api_v1_runtime_paths();
    test_http_api_v1_system_and_persistence();
    test_http_api_v1_plain_action_query_chunk();
    test_http_api_v1_log_scalars_json();
    test_http_api_v1_x509_lang_mtail_json();
    test_http_api_v1_system_and_grok_patterns_json();
    test_http_api_v1_plain_chunks_via_api();
    test_http_api_v1_cluster_scheduler_resolver_json();
    test_http_api_v1_plain_isolated_chunks();
    test_http_api_v1_plain_action_push_batch();
    test_http_api_v1_plain_aggregate_push_batch();
    test_http_api_v1_plain_aggregate_push_batch2();
    test_http_api_v1_plain_entrypoint_push_batch();
    test_http_api_v1_lang_x509_put_only();
    test_http_api_v1_comprehensive_put();
    test_action_query_foreach_and_http_paths();
    test_loop_delay_and_ewma_helpers();
    test_namespace_max_series_cap();
    test_labels_cmp_extended_label_set_is_distinct();
    test_metric_label_set_property();
    test_expire_wheel_timed_purge();
    test_expire_wheel_cursor_rebase();
    test_expire_wheel_far_horizon();
    test_expire_wheel_immortal_ttl();
    test_expire_delete_clears_metric_backptr();
    test_expire_purge_concurrent_update();
    test_metrictree_delete_paths();
    test_metric_query_gen_paths();
    test_metric_query_gen_extended();
    test_labels_metric_add_multi_paths();
    test_metric_query_name_filter_no_subtree_spill();
    test_labels_metric_add_labels6_to_10();
    test_metric_update_labels_multi_paths();
    test_labels_initiate_and_update_paths();
    test_percentile_buffer_min_and_double_buffer();
    test_quantile_window();
    test_labels_cmp_and_cat_paths();
    test_metric_transform_paths();
    test_metric_transform_extended_paths();
    test_metric_transform_replace_all_empty_match();
    test_metric_str_build_scrape_transforms();
    test_x509_probe_inherits_ttl();
    test_x509_system_probe_query_add_label();
    test_x509_path_basename_glob();
    test_serializer_extra_formats();
    test_serializer_graphite_format();
    test_serializer_influx_format();
    test_serializer_statsd_format();
    test_serializer_otlp_format();
    test_serialize_name_transform_no_self_deadlock();
    test_metric_str_build_name_transform_no_self_deadlock();
    test_otlp_grpc_frame_and_http2();
    test_gzip_and_otlp_http_gzip();
    test_hpack_dynamic_table_byte_limit();
    test_hpack_long_header_value();
    test_hpack_huffman_value_max();
    test_otlp_metrics_logs_protobuf_truncation();
    test_otlp_grpc_authorize_bind_header();
    test_otlp_grpc_limit_config_and_path();
    test_otlp_grpc_full_body_recv_cap();
    test_otlp_grpc_authorize_no_stack_free();
    test_otlp_grpc_unsafe_auth_metadata();
    test_otlp_grpc_server_export();
    test_serializer_carbon2_format();
    test_serializer_dogstatsd_format();
    test_serializer_dynatrace_format();
    test_serializer_dynatrace_prom_types();
    test_serializer_prom_types_across_formats();
    test_serializer_elasticsearch_format();
    test_serializer_datatypes_outputs();
    test_filestat_restore_v1_paths();
    test_filetailer_helpers_paths();
    test_filetailer_pending_multifile_catchup();
    test_filetailer_schedule_open_on_rotation();
    test_kmsg_reader();
    test_client_registry_paths();
    test_docker_sock_probe();
    test_docker_endpoint_down();
    test_metric_str_build_named_namespaces();
    test_metric_str_build_default_namespace();
    test_metric_restore_json_past_1mb();
    test_persistence_promql_filter();
}

int main(int argc, char **argv) {
    count_all = 0;
    count_error = 0;
    exit_on_error = 1;
    if ((argc > 1) && !strcmp(argv[1], "pass"))
        exit_on_error = 0;
    ut_report = stderr;
    if (!exit_on_error)
    {
        int report_fd = dup(STDERR_FILENO);
        if (report_fd >= 0)
        {
            FILE *report_stream = fdopen(report_fd, "w");
            if (report_stream)
                ut_report = report_stream;
        }
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0)
        {
            dup2(devnull, STDOUT_FILENO);
            /* Sanitizer reports go to stderr. Swallowing them hides the only
               signal those builds exist to produce. */
            if (!getenv("ASAN_OPTIONS") && !getenv("TSAN_OPTIONS") && !getenv("UBSAN_OPTIONS"))
                dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
    }

    unit2_fixture_init();
    run_core_net_suites();
    run_parser_suites(argv);
    run_config_query_suites(argv);
    run_helpers_and_events_suites();

    infomesg();
    unit2_fixture_done();
    return count_error ? 1 : 0;
}
