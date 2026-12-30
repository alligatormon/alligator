#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include "config/get.h"
#include "probe/grpc.h"
#include "config/plain.h"
#include "common/url.h"
#include "parsers/kubernetes_common.h"
#include "common/selector.h"
#include "common/base64.h"
#include "common/auth.h"
#include "common/http.h"
#include "common/logs.h"
#include "parsers/multiparser.h"
#include "common/log_tcp.h"
#include "common/log_http.h"
#include "common/log_kafka.h"
#include "common/log_spool.h"
#include "common/log_elastic.h"
#include "common/log_json.h"
#include <pthread.h>
#include "events/context_arg.h"
#include "common/aggregator.h"
#include "resolver/resolver.h"
#include "resolver/dns.h"
#include "common/entrypoint.h"
#include "common/units.h"
#include "common/mkdirp.h"
#include "common/murmurhash.h"
#include "common/crc32.h"
#include "common/xxh.h"
#include "common/rtime.h"
#include "main.h"
#include "lang/type.h"
#include "action/type.h"
#include "probe/probe.h"
#include "events/icmp.h"
#include "modules/modules.h"
#include "system/linux/sysctl.h"
#include "query/type.h"
#include "scheduler/type.h"
#include "metric/namespace.h"
#include "x509/type.h"
#include "cluster/type.h"
#include "vrl/type.h"
#include "parsers/otlp_traces.h"
#include "puppeteer/puppeteer.h"
#include "chromecdp/chromecdp.h"
#include "api/api.h"
#include "events/process.h"
#include "router/router.h"
#include "grok/type.h"
#include "amtail/type.h"
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>

char *mask_password(const char *url);
uint64_t count_nl(char *buffer, uint64_t size);
size_t get_any_file_size(char *filename);
void config_global_get(json_t *dst);
void system_config_get(json_t *dst);
void system_mapper_generate_conf(void *funcarg, void* arg);
void system_pidfile_generate_conf(json_t *dst);
void lang_generate_conf(void *funcarg, void* arg);
void action_generate_conf(void *funcarg, void* arg);
void probe_generate_conf(void *funcarg, void* arg);
void modules_generate_conf(void *funcarg, void* arg);
void userprocess_generate_conf(void *funcarg, void* arg);
void groupprocess_generate_conf(void *funcarg, void* arg);
void sysctl_generate_conf(void *funcarg, void* arg);
void query_node_generate_conf(void *funcarg, void* arg);
void query_generate_conf(void *funcarg, void* arg);
void labels_kv_deserialize(void *funcarg, void* arg);
void env_struct_conf_deserialize(void *funcarg, void* arg);
void aggregator_generate_conf(void *funcarg, void* arg);
void fs_x509_generate_conf(void *funcarg, void* arg);
void cluster_generate_conf(void *funcarg, void* arg);
void entrypoints_generate_conf(void *funcarg, void* arg);
void resolver_generate_conf(json_t *dst);
uint64_t getrtime_ms(r_time t1, r_time t2);
void puppeteer_generate_conf(void *funcarg, void* arg);
void chromecdp_root_generate_conf(json_t *dst);
void chromecdp_generate_conf(void *funcarg, void* arg);
void amtail_generate_conf(void *funcarg, void* arg);
void grok_generate_conf(void *funcarg, void* arg);
void query_node_generate_field_conf(void *funcarg, void* arg);
uint8_t string_tokens_push_dupn(string_tokens *st, char *s, uint64_t l);
void glog(int priority, const char *format, ...);
void smart_aggregator_key_normalize(char *key);
void smart_aggregator_del_key_gen(char *transport_string, char *parser_name, char *host, char *port, char *query);
void aggregate_free_foreach(void *funcarg, void* arg);
size_t get_rec_dir (char *str, size_t len, uint64_t num, int *fin);
char * get_dir (char *str, uint64_t num, int *fin);
void dpkg_list(char *str, size_t len);

void test_config()
{
    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_decref(root);
}

void test_logs_helpers()
{
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, get_log_level_by_name("off", 3));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_FATAL, get_log_level_by_name("fatal", 5));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_ERROR, get_log_level_by_name("error", 5));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_WARN, get_log_level_by_name("warn", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_WARN, get_log_level_by_name("warning", 7));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_INFO, get_log_level_by_name("info", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_DEBUG, get_log_level_by_name("debug", 5));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_TRACE, get_log_level_by_name("trace", 5));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, get_log_level_by_name("4", 1));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, get_log_level_by_name("unknown", 7));
    /* Prefix matches must not succeed (exact name only). */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, get_log_level_by_name("information", 11));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, get_log_level_by_name("debugging", 9));
    {
        int parsed = -1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_level_parse("info", 4, &parsed));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_INFO, parsed);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, log_level_parse("information", 11, &parsed));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, log_level_parse("99", 2, &parsed));
    }
    {
        context_arg carg = {0};
        int saved = ac->log_level;
        ac->log_level = L_INFO;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_INFO, carg_effective_log_level(&carg));
        carg_set_log_level(&carg, L_OFF);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_level_defined);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, carg_effective_log_level(&carg));
        /* Explicit OFF stays OFF even if process level rises. */
        ac->log_level = L_TRACE;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, carg_effective_log_level(&carg));
        ac->log_level = saved;
    }
    {
        int parsed = -1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_level_parse("off", 3, &parsed));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, parsed);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_level_parse("0", 1, &parsed));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, L_OFF, parsed);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, log_level_parse("tracee", 6, &parsed));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, log_level_parse("-1", 2, &parsed));
    }

    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "off", get_log_level_by_id(L_OFF));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "fatal", get_log_level_by_id(L_FATAL));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "error", get_log_level_by_id(L_ERROR));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "warn", get_log_level_by_id(L_WARN));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "info", get_log_level_by_id(L_INFO));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "debug", get_log_level_by_id(L_DEBUG));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "trace", get_log_level_by_id(L_TRACE));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, get_log_level_by_id(777) != NULL);

    {
        char preview[64];
        unsigned char dns_qid[4] = { 0x00, 0x58, 0x01, 0x00 };

        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "GET /metrics",
            log_printable_preview(preview, sizeof(preview), "GET /metrics", 0));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "",
            log_printable_preview(preview, sizeof(preview), NULL, 0));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "[binary 4 bytes]",
            log_printable_preview(preview, sizeof(preview), (char *)dns_qid, sizeof(dns_qid)));
        /* Empty SETTINGS frame — NUL length must not render as ''. */
        {
            unsigned char h2_settings[9] = { 0, 0, 0, 0x4, 0, 0, 0, 0, 0 };
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "[binary HTTP/2 9 bytes]",
                log_printable_preview(preview, sizeof(preview), (char *)h2_settings, sizeof(h2_settings)));
        }
        /* CR/LF in previews must not split a physical log line. */
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "a b c",
            log_printable_preview(preview, sizeof(preview), "a\nb\rc", 5));
    }

    /* Plain format embeds level=; severity gate suppresses DEBUG at ERROR. */
    {
        const char *path = "/tmp/alligator-ut2-level-prefix.log";
        log_channel *ch;
        int saved_level = ac->log_level;
        int saved_form = ac->log_form;
        int saved_time = ac->log_time;
        FILE *lf;
        char line[512];
        size_t n;
        int saw_level = 0;
        int saw_debug = 0;

        unlink(path);
        ac->log_level = L_ERROR;
        ac->log_form = FORM_SIMPLE;
        ac->log_time = 0;
        ch = log_channel_upsert("ut-level-prefix", "file:///tmp/alligator-ut2-level-prefix.log",
            FORM_SIMPLE, 0, NULL, LOG_FORMAT_PLAIN, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
        {
            context_arg carg = {0};
            carg.log_ch = ch;
            carg_set_log_level(&carg, L_ERROR);
            carglog(&carg, L_ERROR, "ut: level_prefix check=1\n");
            carglog(&carg, L_DEBUG, "ut: should_not_appear\n");
        }
        log_channel_account_flush();
        lf = fopen(path, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lf);
        while (fgets(line, sizeof(line), lf)) {
            if (strstr(line, "level=error") && strstr(line, "ut: level_prefix"))
                saw_level = 1;
            if (strstr(line, "should_not_appear"))
                saw_debug = 1;
            /* Dynamic newlines must not create a second physical line for one event. */
            n = strlen(line);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0 && line[n - 1] == '\n');
        }
        fclose(lf);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_level);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, saw_debug);
        ac->log_level = saved_level;
        ac->log_form = saved_form;
        ac->log_time = saved_time;
    }

    /* File sink open failure is accounted as error (not sent). */
    {
        log_channel *ch;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);
        ch = log_channel_upsert("ut-file-fail", "file:///tmp/alligator-ut2-no-such-dir/denied.log",
            -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
        metric_test_run(CMP_GREATER,
            "alligator_log_channel_errors_total{channel=\"ut-file-fail\",kind=\"diag\",reason=\"open\"}",
            "alligator_log_channel_errors_total", 0);
    }

    ac->log_dest = NULL;
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, fileno(stdout), ac->log_socket);

    ac->log_dest = "stdout";
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, fileno(stdout), ac->log_socket);

    ac->log_dest = "stderr";
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, fileno(stderr), ac->log_socket);

    ac->log_host = NULL;
    ac->log_port = 1514;
    ac->log_dest = "udp://127.0.0.1:1514";
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->log_socket >= 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->log_host);
    glog(L_INFO, "ut2 udp log\n");
    if (ac->log_socket > 2) {
        close(ac->log_socket);
    }
    if (ac->log_host) {
        free(ac->log_host);
        ac->log_host = NULL;
    }

    ac->log_dest = "file:///tmp/alligator-ut2.log";
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->log_socket >= 0);
    glog(L_INFO, "ut2 file log\n");
    if (ac->log_socket > 2) {
        close(ac->log_socket);
    }

    /* >8KB payload used to SIGSEGV: vsnprintf length was memcpy'd from a 8KB stack buf */
    {
        char large[10000];
        int saved_level = ac->log_level;
        FILE *lf;
        long sz;

        memset(large, 'A', sizeof(large) - 1);
        large[sizeof(large) - 1] = '\0';
        ac->log_level = L_INFO;
        ac->log_dest = "file:///tmp/alligator-ut2-large.log";
        log_init();
        glog(L_INFO, "ut2 large log %s\n", large);
        if (ac->log_socket > 2)
            close(ac->log_socket);
        ac->log_level = saved_level;

        lf = fopen("/tmp/alligator-ut2-large.log", "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lf);
        fseek(lf, 0, SEEK_END);
        sz = ftell(lf);
        fclose(lf);
        unlink("/tmp/alligator-ut2-large.log");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sz >= (long)sizeof(large));
    }

    ac->log_dest = "some-unknown-dest";
    log_init();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, fileno(stdout), ac->log_socket);

    log_channel *agg = log_channel_upsert("aggregate", "file:///tmp/alligator-ut2-aggregate.log", -1, -1, NULL, -1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "aggregate", agg->name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, agg->socket >= 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, log_channel_get("aggregate"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_get("missing") == log_channel_default());

    log_channel *tcp_ch = log_channel_upsert("tcp-test", "tcp://127.0.0.1:59999", -1, -1, NULL, -1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp_ch);
    log_channel_set_buffer(tcp_ch, 0, NULL, 0, 1);
    log_channel_open(tcp_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_tcp(tcp_ch));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        log_tcp_sink_write(tcp_ch, "dropped\n", 8, "diag"));
    log_tcp_sink_close(tcp_ch);

    log_channel *elastic_ch = log_channel_upsert("elastic-tcp", "tcp://127.0.0.1:59999", -1, -1, NULL,
        LOG_FORMAT_ELASTIC, "alligator-test");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, elastic_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_format_elastic(elastic_ch));
    {
        char *doc;
        size_t doclen = 0;
        doc = log_elastic_format_doc_msg(elastic_ch, NULL, L_INFO, "hello\n", 6, &doclen);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, doc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, doclen > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"message\":\"hello\\n\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"@timestamp\"") != NULL);
        free(doc);
    }
    log_tcp_sink_close(elastic_ch);

    log_channel *http_ch = log_channel_upsert("elastic-http", "http://127.0.0.1:9200/alligator/_bulk", -1, -1, NULL, -1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, http_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_http(http_ch));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_format_elastic(http_ch));
    log_http_sink_close(http_ch);

    {
        log_channel *https_ch = log_channel_upsert("elastic-https",
            "https://127.0.0.1:9200/alligator/_bulk", -1, -1, NULL, -1, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, https_ch);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_http(https_ch));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_format_elastic(https_ch));
        log_channel_set_tls(https_ch, "/secrets/tls.crt", "/secrets/tls.key",
            "/secrets/ca.crt", 1, 1);
        log_channel_open(https_ch);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", https_ch->tls_cert_file);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", https_ch->tls_key_file);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", https_ch->tls_ca_file);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, https_ch->tls_verify);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, https_ch->tls_verify_defined);
        log_http_sink_close(https_ch);
    }

    log_channel *kafka_ch = log_channel_upsert("kafka-test", "kafka://127.0.0.1:9092/alligator-logs?key=test-host", -1, -1, NULL,
        LOG_FORMAT_JSON, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kafka_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_kafka(kafka_ch));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_format_json(kafka_ch));
    {
        json_t *kopts = json_object();
        json_object_set_new(kopts, "linger.ms", json_integer(10));
        json_object_set_new(kopts, "compression.type", json_string("lz4"));
        log_channel_set_kafka(kafka_ch, "test-host-override", kopts);
        json_decref(kopts);
        log_channel_open(kafka_ch);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_kafka(kafka_ch));
    }
    {
        /* Flood only exercises librdkafka queue drops; skip Prom accounting noise. */
        context_arg *saved_system_carg = ac->system_carg;
        size_t i;
        char msg[64];
        ac->system_carg = NULL;
        for (i = 0; i < 20000; i++) {
            snprintf(msg, sizeof(msg), "kafka flood %zu\n", i);
            log_kafka_sink_write(kafka_ch, msg, strlen(msg), "diag");
        }
        ac->system_carg = saved_system_carg;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_kafka_sink_dropped(kafka_ch) > 0);
    }
    log_kafka_sink_close(kafka_ch);

    log_channel *json_ch = log_channel_upsert("json-tcp", "tcp://127.0.0.1:59999", -1, 1, NULL,
        LOG_FORMAT_JSON, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_format_json(json_ch));
    {
        context_arg json_carg = {0};
        char *doc;
        size_t doclen = 0;
        strlcpy(json_carg.host, "127.0.0.1", sizeof(json_carg.host));
        json_carg.key = "test-key";
        doc = log_json_format_doc_msg(json_ch, &json_carg, L_INFO, "hello\n", 6, &doclen);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, doc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, doclen > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"message\":\"hello\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"level\":\"info\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"key\":\"test-key\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(doc, "\"date\":") != NULL);
        free(doc);
    }
    log_tcp_sink_close(json_ch);

    {
        const char *raw_plain_path = "/tmp/alligator-ut2-raw-plain.log";
        const char *raw_json_path = "/tmp/alligator-ut2-raw-json.log";
        unlink(raw_plain_path);
        unlink(raw_json_path);

        log_channel *raw_plain = log_channel_upsert("raw-plain", "file:///tmp/alligator-ut2-raw-plain.log",
            -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
        log_channel *raw_json = log_channel_upsert("raw-json", "file:///tmp/alligator-ut2-raw-json.log",
            -1, 0, NULL, LOG_FORMAT_JSON, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, raw_plain);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, raw_json);

        context_arg file_carg = {0};
        log_channel *raw_plain_list[1] = { raw_plain };
        log_channel *raw_json_list[1] = { raw_json };
        file_carg.transport = APROTO_FILE;
        file_carg.key = "file://test";
        file_carg.log_ch_raw = raw_plain_list;
        file_carg.log_ch_raw_n = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, context_allows_raw_log(&file_carg));
        log_channel_write_raw(raw_plain, &file_carg, "raw line\n", 9);

        file_carg.log_ch_raw = raw_json_list;
        file_carg.log_ch_raw_n = 1;
        log_channel_write_raw(raw_json, &file_carg, "json line\n", 10);

        context_arg http_carg = {0};
        http_carg.transport = APROTO_HTTP;
        http_carg.log_ch_raw = raw_plain_list;
        http_carg.log_ch_raw_n = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, context_allows_raw_log(&http_carg));
        carglog_raw(&http_carg, "skipped\n", 8);

        if (raw_plain->socket > 2)
            close(raw_plain->socket);
        if (raw_json->socket > 2)
            close(raw_json->socket);

        FILE *rf = fopen(raw_plain_path, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rf);
        char rbuf[32] = {0};
        size_t rn = fread(rbuf, 1, sizeof(rbuf) - 1, rf);
        fclose(rf);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9, (int)rn);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "raw line\n", rbuf);

        rf = fopen(raw_json_path, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rf);
        char jbuf[256] = {0};
        rn = fread(jbuf, 1, sizeof(jbuf) - 1, rf);
        fclose(rf);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rn > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"message\":\"json line\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"key\":\"file://test\"") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"date\":") != NULL);

        {
            const char *raw_lines_path = "/tmp/alligator-ut2-raw-lines.log";
            log_channel *raw_lines;

            unlink(raw_lines_path);
            raw_lines = log_channel_upsert("raw-lines", "file:///tmp/alligator-ut2-raw-lines.log",
                -1, 0, NULL, LOG_FORMAT_JSON, NULL);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, raw_lines);

            memset(&file_carg, 0, sizeof(file_carg));
            log_channel *raw_lines_list[1] = { raw_lines };
            file_carg.transport = APROTO_FILE;
            file_carg.key = "file://lines";
            file_carg.log_ch_raw = raw_lines_list;
            file_carg.log_ch_raw_n = 1;

            carglog_raw(&file_carg, "line1\nline2\npar", 15);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, file_carg.log_ch_raw_tail);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)file_carg.log_ch_raw_tail->l);

            carglog_raw(&file_carg, "tial\n", 5);
            assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, file_carg.log_ch_raw_tail);

            if (raw_lines->socket > 2)
                close(raw_lines->socket);

            rf = fopen(raw_lines_path, "r");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rf);
            memset(jbuf, 0, sizeof(jbuf));
            rn = fread(jbuf, 1, sizeof(jbuf) - 1, rf);
            fclose(rf);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rn > 0);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"message\":\"line1\"") != NULL);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"message\":\"line2\"") != NULL);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(jbuf, "\"message\":\"partial\"") != NULL);
            unlink(raw_lines_path);
        }

        unlink(raw_plain_path);
        unlink(raw_json_path);
    }

    {
        const char *log_handler_path = "/tmp/alligator-ut2-log-handler.log";
        unlink(log_handler_path);
        log_channel *log_ch = log_channel_upsert("log-handler", "file:///tmp/alligator-ut2-log-handler.log",
            -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
        context_arg log_carg = {0};
        log_channel *log_ch_list[1] = { log_ch };
        log_carg.transport = APROTO_FILE;
        log_carg.log_ch_raw = log_ch_list;
        log_carg.log_ch_raw_n = 1;
        alligator_multiparser("syslog line\n", 12, log_handler, NULL, &log_carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_carg.parser_status);
        if (log_ch && log_ch->socket > 2)
            close(log_ch->socket);
        FILE *lf = fopen(log_handler_path, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lf);
        char lbuf[32] = {0};
        size_t ln = fread(lbuf, 1, sizeof(lbuf) - 1, lf);
        fclose(lf);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 11, (int)ln);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "syslog line", lbuf);
        unlink(log_handler_path);
    }

    context_arg carg = {0};
    strlcpy(carg.host, "127.0.0.1", sizeof(carg.host));
    carg.key = "test-key";
    carg.log_ch = agg;
    carg.log_level = L_INFO;
    ac->log_level = L_INFO;
    carglog(&carg, L_INFO, "ut2 channel log\n");
    if (agg->socket > 2) {
        close(agg->socket);
        agg->socket = fileno(stdout);
    }
}

void test_units_human_ranges()
{
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4320000, get_ms_from_human_range("1h12m", strlen("1h12m")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 75000, get_ms_from_human_range("1m15s", strlen("1m15s")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1785852078LL, get_ms_from_human_range("18d64h4m12s78ms", strlen("18d64h4m12s78ms")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123456000, get_ms_from_human_range("123456", strlen("123456")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, get_ms_from_human_range(NULL, 0));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 123456, get_sec_from_human_range("123456", strlen("123456")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 75, get_sec_from_human_range("1m15s", strlen("1m15s")));
}

/* Plain config + vrl_push: DNS duration fields accept human units (and *_ms ints). */
void test_vrl_dns_duration_config()
{
    json_error_t error;
    const char *frag =
	"vrl { name ut_dns_units; program \".x = 1\"; "
	"dns_timeout 2s; dns_poll 50ms; dns_negative_ttl 30s; "
	"dns_negative_cache_max 50000; }\n";
    string *s = string_new();
    string_cat(s, (char *)frag, strlen(frag));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_t *part = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
    json_t *arr = json_object_get(part, "vrl");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(arr) >= 1);
    json_t *vn_j = json_array_get(arr, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "2s",
			json_string_value(json_object_get(vn_j, "dns_timeout")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "50ms",
			json_string_value(json_object_get(vn_j, "dns_poll")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "30s",
			json_string_value(json_object_get(vn_j, "dns_negative_ttl")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "50000",
			json_string_value(json_object_get(vn_j, "dns_negative_cache_max")));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, vrl_push(vn_j));
    vrl_node *vn = vrl_node_get("ut_dns_units");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, vn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2000, (int)vn->dns_timeout_ms);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 50, (int)vn->dns_poll_ms);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 30000, (int)vn->dns_negative_ttl_ms);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 50000, (int)vn->dns_negative_cache_max);
    vrl_del("ut_dns_units");
    json_decref(part);

    /* JSON integer *_ms aliases remain milliseconds. */
    json_t *cfg = json_loads(
	"{\"name\":\"ut_dns_ms\",\"program\":\".x = 1\","
	"\"dns_timeout_ms\":2500,\"dns_negative_ttl_ms\":15000,"
	"\"dns_negative_cache_max\":9}",
	0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, vrl_push(cfg));
    vn = vrl_node_get("ut_dns_ms");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, vn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2500, (int)vn->dns_timeout_ms);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 15000, (int)vn->dns_negative_ttl_ms);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9, (int)vn->dns_negative_cache_max);
    vrl_del("ut_dns_ms");
    json_decref(cfg);
}

/* enrichment_table file push + host builtin registration (secrets / enrichment). */
void test_vrl_enrichment_and_secrets()
{
	vrl_engine_init();
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("get_secret", strlen("get_secret")));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("set_secret", strlen("set_secret")));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("remove_secret", strlen("remove_secret")));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("set_semantic_meaning", strlen("set_semantic_meaning")));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("get_enrichment_table_record",
					    strlen("get_enrichment_table_record")));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
			   vrl_stdlib_lookup("find_enrichment_table_records",
					    strlen("find_enrichment_table_records")));

	const char *csv_path = "/tmp/alligator_ut_enrich.csv";
	FILE *f = fopen(csv_path, "w");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
	fputs("code,message\n", f);
	fputs("42,ok\n", f);
	fputs("7,fail\n", f);
	fclose(f);

	json_error_t error;
	json_t *cfg = json_pack("{s:s,s:s,s:s}", "name", "ut_codes", "type", "file",
				"path", csv_path);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, vrl_enrich_push_json(cfg));
	json_decref(cfg);

	vrl_fn get_fn = vrl_stdlib_lookup("get_enrichment_table_record",
					  strlen("get_enrichment_table_record"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, get_fn);

	vrl_value *table = vrl_bytes_cstr("ut_codes");
	vrl_value *cond = vrl_object_new();
	vrl_object_set_cstr(cond, "code", vrl_bytes_cstr("42"));
	vrl_value *args[2] = { table, cond };
	vrl_call_args ca = { .ctx = NULL, .args = args, .names = NULL, .n = 2, .closure = NULL };
	vrl_value *out = NULL;
	char *err = NULL;
	vrl_status st = get_fn(&ca, &out, &err);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, VRL_OK, st);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, err);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, VRL_OBJECT, out->type);
	vrl_value *msg = vrl_object_get(out, "message", strlen("message"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, VRL_BYTES, msg->type);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ok", msg->u.bytes.data);
	vrl_value_unref(out);
	vrl_value_unref(table);
	vrl_value_unref(cond);

	json_t *del = json_pack("{s:s}", "name", "ut_codes");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, vrl_enrich_del_json(del));
	json_decref(del);
	unlink(csv_path);
	(void)error;
}

void test_mkdirp_helpers()
{
    char path1[] = "/tmp/alligator/unit2/a/b";
    int fin = 0;
    size_t rc0 = get_rec_dir(path1, strlen(path1), 0, &fin);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, rc0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fin);

    fin = 0;
    size_t rc1 = get_rec_dir(path1, strlen(path1), 1, &fin);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, rc1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fin);

    fin = 0;
    size_t rc_last = get_rec_dir(path1, strlen(path1), 99, &fin);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)strlen(path1), (int)rc_last);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fin);

    fin = 0;
    char *d0 = get_dir(path1, 0, &fin);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, d0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "", d0);
    free(d0);

    fin = 0;
    char *d1 = get_dir(path1, 2, &fin);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, d1);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/alligator/", d1);
    free(d1);
}

void test_log_channel_shipper_metrics()
{
    context_arg *saved_system_carg = ac->system_carg;
    log_channel *file_ch;
    log_channel *tcp_ch;
    log_channel *http_ch;
    log_channel *kafka_ch;
    context_arg carg = {0};
    const char *file_path = "/tmp/alligator-ut2-lc-metrics.log";

    ac->system_carg = calloc(1, sizeof(*ac->system_carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);

    /* Direct account API */
    {
        log_channel fake = {0};
        fake.name = "ut-lc-account";
        log_channel_account(&fake, "raw", "sent", NULL);
        log_channel_account(&fake, "out", "dropped", "queue_full");
        log_channel_account(&fake, "diag", "error", "produce");
        metric_test_run(CMP_EQUAL,
            "alligator_log_channel_sent_total{channel=\"ut-lc-account\",kind=\"raw\"}",
            "alligator_log_channel_sent_total", 1);
        metric_test_run(CMP_EQUAL,
            "alligator_log_channel_dropped_total{channel=\"ut-lc-account\",kind=\"out\",reason=\"queue_full\"}",
            "alligator_log_channel_dropped_total", 1);
        metric_test_run(CMP_EQUAL,
            "alligator_log_channel_errors_total{channel=\"ut-lc-account\",kind=\"diag\",reason=\"produce\"}",
            "alligator_log_channel_errors_total", 1);
    }

    /* FD path: raw + out */
    unlink(file_path);
    file_ch = log_channel_upsert("ut-lc-file", "file:///tmp/alligator-ut2-lc-metrics.log",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, file_ch);
    carg.transport = APROTO_FILE;
    carg.key = "file://ut-lc";
    log_channel_write_raw_kind(file_ch, &carg, "raw-kind\n", 9, "raw");
    {
        log_channel *out_list[1] = { file_ch };
        carg.log_ch_out = out_list;
        carg.log_ch_out_n = 1;
        carg_emit_log(&carg, "out-kind\n", 9);
    }
    metric_test_run(CMP_EQUAL,
        "alligator_log_channel_sent_total{channel=\"ut-lc-file\",kind=\"raw\"}",
        "alligator_log_channel_sent_total", 1);
    metric_test_run(CMP_EQUAL,
        "alligator_log_channel_sent_total{channel=\"ut-lc-file\",kind=\"out\"}",
        "alligator_log_channel_sent_total", 1);
    if (file_ch->socket > 2)
        close(file_ch->socket);

    /* TCP disconnected drop (buffer_memory 0 keeps legacy one-slot drops) */
    tcp_ch = log_channel_upsert("ut-lc-tcp", "tcp://127.0.0.1:59998", -1, -1, NULL, -1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp_ch);
    log_channel_set_buffer(tcp_ch, 0, NULL, 0, 1);
    log_channel_open(tcp_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        log_tcp_sink_write(tcp_ch, "drop-tcp\n", 9, "diag"));
    metric_test_run(CMP_EQUAL,
        "alligator_log_channel_dropped_total{channel=\"ut-lc-tcp\",kind=\"diag\",reason=\"disconnected\"}",
        "alligator_log_channel_dropped_total", 1);
    log_tcp_sink_close(tcp_ch);

    /* HTTP disconnected drop */
    http_ch = log_channel_upsert("ut-lc-http", "http://127.0.0.1:59997/bulk", -1, -1, NULL, -1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, http_ch);
    log_channel_set_buffer(http_ch, 0, NULL, 0, 1);
    log_channel_open(http_ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        log_http_sink_write(http_ch, "drop-http\n", 10, "out"));
    metric_test_run(CMP_EQUAL,
        "alligator_log_channel_dropped_total{channel=\"ut-lc-http\",kind=\"out\",reason=\"disconnected\"}",
        "alligator_log_channel_dropped_total", 1);
    log_http_sink_close(http_ch);

    /* Kafka: one produce with tiny queue is enough for queue_full accounting */
    kafka_ch = log_channel_upsert("ut-lc-kafka", "kafka://127.0.0.1:9092/alligator-ut-lc", -1, -1, NULL,
        LOG_FORMAT_PLAIN, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kafka_ch);
    {
        json_t *kopts = json_object();
        json_object_set_new(kopts, "queue.buffering.max.messages", json_integer(1));
        json_object_set_new(kopts, "linger.ms", json_integer(5000));
        log_channel_set_kafka(kafka_ch, NULL, kopts);
        json_decref(kopts);
        log_channel_open(kafka_ch);
        log_kafka_sink_write(kafka_ch, "a\n", 2, "raw");
        log_kafka_sink_write(kafka_ch, "b\n", 2, "raw");
        log_kafka_sink_write(kafka_ch, "c\n", 2, "raw");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_kafka_sink_dropped(kafka_ch) > 0);
    }
    metric_test_run(CMP_GREATER,
        "alligator_log_channel_dropped_total{channel=\"ut-lc-kafka\",kind=\"raw\",reason=\"queue_full\"}",
        "alligator_log_channel_dropped_total", 0);
    log_kafka_sink_close(kafka_ch);

    free(ac->system_carg);
    ac->system_carg = saved_system_carg;
}

typedef struct {
	log_spool *sp;
	int id;
	int n;
	int fails;
} ut_spool_push_arg;

static void *ut_spool_push_worker(void *arg)
{
	ut_spool_push_arg *a = arg;
	int i;
	char buf[64];

	for (i = 0; i < a->n; i++) {
		int n = snprintf(buf, sizeof(buf), "t%d-%d\n", a->id, i);
		const char *reason = NULL;
		if (log_spool_push(a->sp, buf, (size_t)n, &reason) != 0)
			a->fails++;
	}
	return NULL;
}

void test_log_channel_spool_buffer(void)
{
	log_channel *ch;
	log_spool *sp;
	char *data = NULL;
	size_t len = 0;
	const char *reason = NULL;
	const char *disk_dir = "/tmp/alligator-ut2-logspool";
	char path[256];
	int i;
	pthread_t th[4];
	ut_spool_push_arg args[4];

	mkdir(disk_dir, 0755);

	/* Memory-only: accept until full, then buffer_full */
	ch = log_channel_upsert("ut-spool-mem", "tcp://127.0.0.1:59990", -1, -1, NULL, -1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	log_channel_set_buffer(ch, 64, NULL, 0, 1);
	log_channel_open(ch);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch->spool);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "abcdefghijklmnop", 16, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "abcdefghijklmnop", 16, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "abcdefghijklmnop", 16, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "abcdefghijklmnop", 16, &reason));
	reason = NULL;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
	    log_spool_push(sp, "overflow!", 9, &reason));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "buffer_full", reason);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 16, (int)len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "abcdefghijklmnop", 16));
	free(data);
	log_tcp_sink_close(ch);

	/* Disk spill: tiny memory, disk on, preserve order across migrate/refill */
	snprintf(path, sizeof(path), "%s/ut-spool-disk.spool", disk_dir);
	unlink(path);
	ch = log_channel_upsert("ut-spool-disk", "tcp://127.0.0.1:59991", -1, -1, NULL, -1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	log_channel_set_buffer(ch, 12, disk_dir, 1024 * 1024, 2);
	log_channel_open(ch);
	log_tcp_sink_close(ch);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch->spool);
	sp = ch->spool;
	log_spool_set_drain_cb(sp, NULL, NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "one-", 4, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "two-", 4, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "three-", 6, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "four-", 5, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "five-", 5, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "six-", 4, &reason));
	/* Allow worker to migrate spill to on-disk records (not just spill_bytes). */
	for (i = 0; i < 400; i++) {
		log_spool_kick_migrate(sp);
		if (log_spool_file_bytes(sp) > 32)
			break;
		usleep(5000);
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_file_bytes(sp) > 32);
	{
		char got[64];
		size_t goff = 0;
		memset(got, 0, sizeof(got));
		for (i = 0; i < 200 && goff < sizeof(got) - 1; i++) {
			data = NULL;
			len = 0;
			if (!log_spool_pop(sp, &data, &len)) {
				usleep(10000);
				continue;
			}
			if (goff + len < sizeof(got)) {
				memcpy(got + goff, data, len);
				goff += len;
			}
			free(data);
			if (goff >= strlen("one-two-three-four-five-six-"))
				break;
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		    goff >= strlen("one-two-three-four-five-six-"));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    memcmp(got, "one-two-three-four-five-six-",
		        strlen("one-two-three-four-five-six-")));
	}
	snprintf(path, sizeof(path), "%s/ut-spool-disk.spool", disk_dir);

	/* Disconnected sink with spool accepts (sent), not disconnected drop */
	ch = log_channel_upsert("ut-spool-disc", "tcp://127.0.0.1:59992", -1, -1, NULL, -1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch->spool);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_tcp_sink_write(ch, "queued\n", 7, "diag"));
	metric_test_run(CMP_GREATER,
	    "alligator_log_channel_sent_total{channel=\"ut-spool-disc\",kind=\"diag\"}",
	    "alligator_log_channel_sent_total", 0);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	log_spool_put(sp);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, (int)len);
	free(data);
	log_tcp_sink_close(ch);

	/* Multithreaded producers push concurrently into the spool */
	ch = log_channel_upsert("ut-spool-mt", "tcp://127.0.0.1:59993", -1, -1, NULL, -1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	log_channel_set_buffer(ch, 1024 * 1024, NULL, 0, 2);
	log_channel_open(ch);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch->spool);
	sp = ch->spool;
	for (i = 0; i < 4; i++) {
		args[i].sp = sp;
		args[i].id = i;
		args[i].n = 50;
		args[i].fails = 0;
		pthread_create(&th[i], NULL, ut_spool_push_worker, &args[i]);
	}
	for (i = 0; i < 4; i++)
		pthread_join(th[i], NULL);
	{
		int fails = 0;
		int pops = 0;
		for (i = 0; i < 4; i++)
			fails += args[i].fails;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fails);
		while (log_spool_pop(sp, &data, &len)) {
			pops++;
			free(data);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 200, pops);
	}
	log_tcp_sink_close(ch);

	/* too_large when record exceeds both caps */
	ch = log_channel_upsert("ut-spool-big", "tcp://127.0.0.1:59994", -1, -1, NULL, -1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	log_channel_set_buffer(ch, 8, NULL, 0, 1);
	log_channel_open(ch);
	reason = NULL;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
	    log_spool_push(ch->spool, "0123456789", 10, &reason));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "too_large", reason);
	log_tcp_sink_close(ch);

	/* Config dump round-trip for buffer_* */
	{
		json_t *arr = json_array();
		json_t *item = json_object();
		json_t *dump;
		json_t *darr;
		json_t *d0;
		json_object_set_new(item, "name", json_string("ut-spool-cfg"));
		json_object_set_new(item, "dest", json_string("tcp://127.0.0.1:59995"));
		json_object_set_new(item, "buffer_memory", json_string("4KB"));
		json_object_set_new(item, "buffer_disk", json_string(disk_dir));
		json_object_set_new(item, "buffer_disk_size", json_string("1MB"));
		json_object_set_new(item, "buffer_threads", json_integer(2));
		json_array_append_new(arr, item);
		log_channels_config_json(arr);
		json_decref(arr);
		ch = log_channel_get("ut-spool-cfg");
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->buffer_configured);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4096, (int)ch->buffer_memory);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)ch->buffer_threads);
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch->buffer_disk);
		dump = json_object();
		log_channels_generate_conf(dump);
		darr = json_object_get(dump, "log_channel");
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, darr);
		d0 = NULL;
		for (i = 0; i < (int)json_array_size(darr); i++) {
			json_t *el = json_array_get(darr, i);
			json_t *nm = json_object_get(el, "name");
			if (nm && json_is_string(nm) && !strcmp(json_string_value(nm), "ut-spool-cfg")) {
				d0 = el;
				break;
			}
		}
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, d0);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4096,
		    (int)json_integer_value(json_object_get(d0, "buffer_memory")));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2,
		    (int)json_integer_value(json_object_get(d0, "buffer_threads")));
		json_decref(dump);
		log_tcp_sink_close(ch);
	}

	/* Reopen with same disk path: buffer_memory change keeps queued lines */
	ch = log_channel_upsert("ut-spool-reopen", "tcp://127.0.0.1:59996", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 16, disk_dir, 1024 * 1024, 1);
	log_channel_open(ch);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "keep-a\n", 7, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "keep-b\n", 7, &reason));
	log_channel_set_buffer(ch, 32, disk_dir, 1024 * 1024, 2);
	log_channel_open(ch);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 32, (int)ch->buffer_memory);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, (int)len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "keep-a\n", 7));
	free(data);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "keep-b\n", 7));
	free(data);
	log_tcp_sink_close(ch);

	/* Removing buffer_disk with >half memory_cap on disk must finish (no hang) */
	ch = log_channel_upsert("ut-spool-drain", "tcp://127.0.0.1:59997", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 12, disk_dir, 1024 * 1024, 2);
	log_channel_open(ch);
	sp = ch->spool;
	for (i = 0; i < 40; i++) {
		char line[16];
		int n = snprintf(line, sizeof(line), "L%02d\n", i);
		(void)log_spool_push(sp, line, (size_t)n, &reason);
	}
	for (i = 0; i < 400; i++) {
		if (log_spool_disk_bytes(sp) > 48)
			break;
		log_spool_kick_migrate(sp);
		usleep(5000);
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_disk_bytes(sp) > 0);
	{
		struct timespec t0;
		struct timespec t1;
		int pops = 0;

		clock_gettime(CLOCK_MONOTONIC, &t0);
		log_channel_set_buffer(ch, 256 * 1024, NULL, 0, 1);
		log_channel_open(ch);
		clock_gettime(CLOCK_MONOTONIC, &t1);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		    (t1.tv_sec - t0.tv_sec) < 3);
		sp = ch->spool;
		for (i = 0; i < 600; i++) {
			data = NULL;
			len = 0;
			if (!log_spool_pop(sp, &data, &len))
				break;
			pops++;
			free(data);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pops >= 40);
	}
	log_tcp_sink_close(ch);

	/* Same disk path: changing buffer_disk_size keeps data (in-place config). */
	ch = log_channel_upsert("ut-spool-cap", "tcp://127.0.0.1:59998", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 64, disk_dir, 512 * 1024, 1);
	log_channel_open(ch);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "cap-a\n", 6, &reason));
	log_channel_set_buffer(ch, 64, disk_dir, 2 * 1024 * 1024, 1);
	log_channel_open(ch);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2 * 1024 * 1024,
	    (int)ch->buffer_disk_size);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2 * 1024 * 1024,
	    (int)log_spool_disk_cap(sp));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6, (int)len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "cap-a\n", 6));
	free(data);
	log_spool_push(sp, "cap-b\n", 6, &reason);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "cap-b\n", 6));
	free(data);
	log_tcp_sink_close(ch);

	/* unpop simulates failed sink write: line returns to spool memory */
	ch = log_channel_upsert("ut-spool-unpop", "tcp://127.0.0.1:59988", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 256, NULL, 0, 1);
	log_channel_open(ch);
	sp = ch->spool;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_push(sp, "requeue-me\n", 12, &reason));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (int)len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_spool_unpop(sp, data, len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_pop(sp, &data, &len));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (int)len);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "requeue-me\n", 12));
	free(data);
	log_tcp_sink_close(ch);

	/* Lower disk cap: oversized on-disk record skipped, smaller record still pops */
	snprintf(path, sizeof(path), "%s/ut-spool-diskcap.spool", disk_dir);
	unlink(path);
	ch = log_channel_upsert("ut-spool-diskcap", "tcp://127.0.0.1:59989", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 8, disk_dir, 64 * 1024, 1);
	log_channel_open(ch);
	log_tcp_sink_close(ch);
	sp = ch->spool;
	log_spool_set_drain_cb(sp, NULL, NULL);
	{
		char big[120];
		uint64_t filesz;

		memset(big, 'B', sizeof(big));
		big[119] = '\n';
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_spool_push(sp, big, 120, &reason));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_spool_push(sp, "tiny\n", 5, &reason));
		for (i = 0; i < 400; i++) {
			log_spool_kick_migrate(sp);
			if (log_spool_file_bytes(sp) > 32)
				break;
			usleep(5000);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_spool_file_bytes(sp) > 32);
		filesz = log_spool_file_bytes(sp);
		log_channel_set_buffer(ch, 8, disk_dir, 32, 1);
		log_channel_open(ch);
		sp = ch->spool;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 32, (int)log_spool_disk_cap(sp));
		for (i = 0; i < 300; i++) {
			if (log_spool_pop(sp, &data, &len))
				break;
			log_spool_kick_migrate(sp);
			usleep(5000);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len == 5);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "tiny\n", 5));
		free(data);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filesz > 32);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		    log_spool_file_bytes(sp) <= filesz);
	}
	log_tcp_sink_close(ch);
	snprintf(path, sizeof(path), "%s/ut-spool-diskcap.spool", disk_dir);
	unlink(path);

	/* Open/close cycles through reconnect must not hang destroy (pin balance). */
	ch = log_channel_upsert("ut-spool-cycle", "tcp://127.0.0.1:59999", -1, -1, NULL, -1, NULL);
	log_channel_set_buffer(ch, 4096, NULL, 0, 1);
	for (i = 0; i < 6; i++) {
		log_channel_open(ch);
		(void)log_tcp_sink_write(ch, "cycle\n", 6, "diag");
		log_tcp_sink_close(ch);
	}
	log_tcp_sink_close(ch);

	unlink(path);
	snprintf(path, sizeof(path), "%s/ut-spool-cfg.spool", disk_dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/ut-spool-reopen.spool", disk_dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/ut-spool-drain.spool", disk_dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/ut-spool-cap.spool", disk_dir);
	unlink(path);

	/* Replacing spool: begin_close old before publish; lines survive disk path change */
	{
		char disk_dir_b[128];

		snprintf(disk_dir_b, sizeof(disk_dir_b), "/tmp/alligator-ut2-logspool-b");
		mkdir(disk_dir_b, 0755);
		ch = log_channel_upsert("ut-spool-path", "tcp://127.0.0.1:59987", -1, -1, NULL,
		    -1, NULL);
		log_channel_set_buffer(ch, 64, disk_dir, 1024 * 1024, 1);
		log_channel_open(ch);
		sp = ch->spool;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_spool_push(sp, "swap-a\n", 7, &reason));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_spool_push(sp, "swap-b\n", 7, &reason));
		log_channel_set_buffer(ch, 64, disk_dir_b, 1024 * 1024, 1);
		log_channel_open(ch);
		sp = ch->spool;
		for (i = 0; i < 200; i++) {
			data = NULL;
			len = 0;
			if (log_spool_pop(sp, &data, &len))
				break;
			log_spool_kick_migrate(sp);
			usleep(5000);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, (int)len);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "swap-a\n", 7));
		free(data);
		for (i = 0; i < 200; i++) {
			data = NULL;
			len = 0;
			if (log_spool_pop(sp, &data, &len))
				break;
			log_spool_kick_migrate(sp);
			usleep(5000);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, (int)len);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, "swap-b\n", 7));
		free(data);
		log_tcp_sink_close(ch);
		snprintf(path, sizeof(path), "%s/ut-spool-path.spool", disk_dir);
		unlink(path);
		snprintf(path, sizeof(path), "%s/ut-spool-path.spool", disk_dir_b);
		unlink(path);
		rmdir(disk_dir_b);
	}

	/* Compact must not memcpy-overlap live tail at high read_off */
	{
		uint64_t ro = LOG_SPOOL_COMPACT_PREFIX;
		uint32_t rec_len = 7;
		const char rec_body[] = "overlap";
		uint64_t wo = ro + sizeof(rec_len) + rec_len;
		unsigned char hdr[32];
		int fd;

		snprintf(path, sizeof(path), "%s/ut-spool-compact.spool", disk_dir);
		unlink(path);
		fd = open(path, O_RDWR | O_CREAT, 0644);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fd >= 0);
		memset(hdr, 0, sizeof(hdr));
		memcpy(hdr, "ALOGSP01", 8);
		memcpy(hdr + 8, &ro, 8);
		memcpy(hdr + 16, &wo, 8);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 32,
		    (int)pwrite(fd, hdr, sizeof(hdr), 0));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)sizeof(rec_len),
		    (int)pwrite(fd, &rec_len, sizeof(rec_len), (off_t)ro));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)rec_len,
		    (int)pwrite(fd, rec_body, rec_len, (off_t)(ro + sizeof(rec_len))));
		close(fd);

		ch = log_channel_upsert("ut-spool-compact", "tcp://127.0.0.1:59985", -1, -1, NULL,
		    -1, NULL);
		log_channel_set_buffer(ch, 64, disk_dir, 256 * 1024 * 1024ULL, 1);
		log_channel_open(ch);
		sp = ch->spool;
		log_spool_set_drain_cb(sp, NULL, NULL);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__,
		    (int)(sizeof(rec_len) + rec_len), (int)log_spool_file_bytes(sp));
		log_spool_kick_compact(sp);
		usleep(50000);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__,
		    (int)(sizeof(rec_len) + rec_len), (int)log_spool_file_bytes(sp));
		for (i = 0; i < 400; i++) {
			data = NULL;
			len = 0;
			if (log_spool_pop(sp, &data, &len))
				break;
			usleep(5000);
		}
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, data != NULL);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)rec_len, (int)len);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(data, rec_body, rec_len));
		free(data);
		log_tcp_sink_close(ch);
		unlink(path);
	}

	rmdir(disk_dir);
}

void test_log_http_fail_streak_policy(void)
{
	/*
	 * Runtime pairs this with fail_holdoff on the HTTP sink: after non-2xx
	 * requeue the 1s fail-retry timer blocks log_http_try_write (including
	 * write_async drain) until the timer fires or the connection resets.
	 */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_http_fail_streak_should_drop(0));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_http_fail_streak_should_drop(LOG_HTTP_FAIL_STREAK_MAX - 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
	    log_http_fail_streak_should_drop(LOG_HTTP_FAIL_STREAK_MAX));
}

void test_log_http_response_complete(void)
{
	size_t need = 0;
	const char *partial = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel";
	const char *full = "HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello";
	const char *empty = "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n";

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_http_response_complete(partial, strlen(partial), 0, &need));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, need > strlen(partial));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
	    log_http_response_complete(full, strlen(full), 0, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
	    log_http_response_complete(empty, strlen(empty), 0, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_http_response_complete("HT", 2, 0, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
	    log_http_response_complete("GARBAGE", 7, 0, NULL));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
	    log_http_response_complete("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n",
		strlen("HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\n\r\n"), 0, NULL));
	{
		const char *chunk_part =
		    "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
		    "5\r\nhello";
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_http_response_complete(chunk_part, strlen(chunk_part), 0, NULL));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		    log_http_response_complete(chunk_part, strlen(chunk_part), 1, NULL));
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
	    log_http_response_complete("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n",
		strlen("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\n"), 0, NULL));

	{
		const char *short_cl =
		    "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nshort";

		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		    log_http_response_complete(short_cl, strlen(short_cl), 0, NULL));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		    log_http_response_complete(short_cl, strlen(short_cl), 1, NULL));
	}

	{
		log_spool *sp;
		log_channel *ch_close;
		const char *reject = NULL;

		ch_close = log_channel_upsert("ut-spool-closing", "tcp://127.0.0.1:59986",
		    -1, -1, NULL, -1, NULL);
		log_channel_set_buffer(ch_close, 256, NULL, 0, 1);
		log_channel_open(ch_close);
		sp = ch_close->spool;
		log_spool_begin_close(sp);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
		    log_spool_push(sp, "nope\n", 5, &reject));
		log_channel_set_buffer(ch_close, 0, NULL, 0, 1);
		log_channel_open(ch_close);
		log_tcp_sink_close(ch_close);
	}
}

void test_log_channel_https_tls_config(void)
{
    json_t *arr;
    json_t *good;
    json_t *bad;
    json_t *ca_only;
    log_channel *ch;
    json_t *dump;
    json_t *darr;
    json_t *d0;

    /* Good mTLS channel via JSON config. */
    arr = json_array();
    good = json_object();
    json_object_set_new(good, "name", json_string("ut-elk-mtls"));
    json_object_set_new(good, "dest", json_string("https://es.example:9200/_bulk"));
    json_object_set_new(good, "tls_certificate", json_string("/secrets/tls.crt"));
    json_object_set_new(good, "tls_key", json_string("/secrets/tls.key"));
    json_object_set_new(good, "tls_ca", json_string("/secrets/ca.crt"));
    json_object_set_new(good, "tls_verify", json_string("on"));
    json_array_append_new(arr, good);
    log_channels_config_json(arr);
    json_decref(arr);

    ch = log_channel_get("ut-elk-mtls");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch != log_channel_default());
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_http(ch));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", ch->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", ch->tls_key_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", ch->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify_defined);

    dump = json_object();
    log_channels_generate_conf(dump);
    darr = json_object_get(dump, "log_channel");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, darr);
    d0 = NULL;
    {
        size_t i;
        size_t n = json_array_size(darr);
        for (i = 0; i < n; i++) {
            json_t *it = json_array_get(darr, i);
            json_t *jn = json_object_get(it, "name");
            if (jn && json_is_string(jn) && !strcmp(json_string_value(jn), "ut-elk-mtls")) {
                d0 = it;
                break;
            }
        }
    }
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, d0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt",
        json_string_value(json_object_get(d0, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key",
        json_string_value(json_object_get(d0, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt",
        json_string_value(json_object_get(d0, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on",
        json_string_value(json_object_get(d0, "tls_verify")));
    json_decref(dump);

    /* Cert without key: reject; previous channel left in place. */
    arr = json_array();
    bad = json_object();
    json_object_set_new(bad, "name", json_string("ut-elk-mtls"));
    json_object_set_new(bad, "dest", json_string("https://es.example:9200/_bulk"));
    json_object_set_new(bad, "tls_certificate", json_string("/secrets/other.crt"));
    json_array_append_new(arr, bad);
    log_channels_config_json(arr);
    json_decref(arr);
    ch = log_channel_get("ut-elk-mtls");
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", ch->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", ch->tls_key_file);

    /* CA alone implies tls_verify on. */
    arr = json_array();
    ca_only = json_object();
    json_object_set_new(ca_only, "name", json_string("ut-elk-ca-only"));
    json_object_set_new(ca_only, "dest", json_string("https://es.example:9200/_bulk"));
    json_object_set_new(ca_only, "tls_ca", json_string("/secrets/ca.crt"));
    json_array_append_new(arr, ca_only);
    log_channels_config_json(arr);
    json_decref(arr);
    ch = log_channel_get("ut-elk-ca-only");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch != log_channel_default());
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ch->tls_cert_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, ch->tls_key_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", ch->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify_defined);

    /* https:// without tls_ca / tls_verify still defaults verify on. */
    arr = json_array();
    {
        json_t *https_only = json_object();
        json_object_set_new(https_only, "name", json_string("ut-elk-https-default-verify"));
        json_object_set_new(https_only, "dest", json_string("https://es.example:9200/_bulk"));
        json_array_append_new(arr, https_only);
    }
    log_channels_config_json(arr);
    json_decref(arr);
    ch = log_channel_get("ut-elk-https-default-verify");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch != log_channel_default());
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, log_channel_is_http(ch));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ch->tls_verify_defined);

    log_http_sink_close(log_channel_get("ut-elk-mtls"));
    log_http_sink_close(log_channel_get("ut-elk-ca-only"));
    log_http_sink_close(log_channel_get("ut-elk-https-default-verify"));
}

void test_dpkg_list_helpers()
{
    context_arg *saved_system_carg = ac->system_carg;
    match_rules *saved_packages_match = ac->packages_match;

    ac->system_carg = calloc(1, sizeof(*ac->system_carg));
    ac->packages_match = calloc(1, sizeof(*ac->packages_match));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->packages_match);
    ac->packages_match->hash = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->packages_match->hash);

    char long_pkg[400];
    char long_ver[420];
    memset(long_pkg, 'p', sizeof(long_pkg) - 1);
    memset(long_ver, 'v', sizeof(long_ver) - 1);
    long_pkg[sizeof(long_pkg) - 1] = 0;
    long_ver[sizeof(long_ver) - 1] = 0;

    size_t payload_sz = 4096;
    char *payload = calloc(1, payload_sz);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, payload);
    snprintf(payload, payload_sz,
             "Package: %s\n"
             "Status: install ok installed\n"
             "Architecture: amd64\n"
             "Version: %s-1ubuntu1\n"
             "\n"
             "Package: shortpkg\n"
             "Status: install ok installed\n"
             "Architecture: all\n"
             "Version: 2.3.4-5\n"
             "Description: package with a field-looking description\n"
             " Package: notapackage\n"
             " Version: 9.9.9-9\n"
             "\n"
             "Package: removedpkg\n"
             "Status: deinstall ok config-files\n"
             "Architecture: all\n"
             "Version: 1.0-1\n"
             "\n"
             "Package: nginx\n"
             "Status: install ok installed\n"
             "Architecture: amd64\n"
             "Version: 1.31.3-0.2.5-1.0.4-0.4.1\n"
             "\n"
             "Package: epochpkg\n"
             "Status: hold ok installed\n"
             "Architecture: amd64\n"
             "Version: 2:8.2.1-1ubuntu1\n"
             "\n",
             long_pkg, long_ver);

    dpkg_list(payload, strlen(payload));
    free(payload);

    /* removedpkg is in config-files state and notapackage lives inside a
       Description continuation line, so neither of them is counted */
    metric_test_run(CMP_EQUAL, "package_total", "package_total", 4);

    /* debian revision is the part after the last hyphen */
    metric_test_run(CMP_EQUAL,
        "package_installed{name=\"nginx\",version=\"1.31.3-0.2.5-1.0.4\",release=\"0.4.1\",arch=\"amd64\"}",
        "package_installed", 1);

    /* epoch is not a part of the upstream version */
    metric_test_run(CMP_EQUAL,
        "package_installed{name=\"epochpkg\",version=\"8.2.1\",release=\"1ubuntu1\",arch=\"amd64\"}",
        "package_installed", 1);

    metric_test_run(CMP_EQUAL,
        "package_installed{name=\"shortpkg\",version=\"2.3.4\",release=\"5\",arch=\"all\"}",
        "package_installed", 1);

    alligator_ht_done(ac->packages_match->hash);
    free(ac->packages_match->hash);
    free(ac->packages_match);
    free(ac->system_carg);

    ac->packages_match = saved_packages_match;
    ac->system_carg = saved_system_carg;
}

void test_aggregator_helper_paths()
{
    char *key = calloc(512, 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, key);
    int n = smart_aggregator_default_key(key, "tcp", "http", "127.0.0.1", "8080", "/metrics");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp:http:127.0.0.1:8080/metrics", key);

    memset(key, 0, 512);
    smart_aggregator_default_key(key, "tcp", "http", "127.0.0.1", "8080", "metrics");
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp:http:127.0.0.1:8080/metrics", key);

    char dirty[] = "ab{cd}~'\"ef\t\n";
    smart_aggregator_key_normalize(dirty);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ab_cd____ef__", dirty);

    aggregate_context actx = {0};
    actx.key = "abc";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, actx_compare("abc", &actx));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, actx_compare("abd", &actx) > 0);

    context_arg carg_cmp = {0};
    carg_cmp.key = "k1";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, aggregator_compare("k1", &carg_cmp));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, aggregator_compare("k2", &carg_cmp) > 0);

    /* del_key_gen -> del_key -> set remove_from_hash without transport-side free paths. */
    alligator_ht *saved = ac->aggregators;
    ac->aggregators = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

    context_arg *c = calloc(1, sizeof(*c));
    c->transport = -1; /* avoid smart_aggregator_del transport branches */
    c->key = strdup("tcp:http:127.0.0.1:8080/metrics");
    alligator_ht_insert(ac->aggregators, &c->node, c, tommy_strhash_u32(0, c->key));

    smart_aggregator_del_key_gen("tcp", "http", "127.0.0.1", "8080", "/metrics");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, c->remove_from_hash);

    context_arg *r = alligator_ht_remove(ac->aggregators, aggregator_compare, c->key, tommy_strhash_u32(0, c->key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, r);
    free(r->key);
    free(r);
    alligator_ht_done(ac->aggregators);
    free(ac->aggregators);
    ac->aggregators = saved;

    /* direct free-foreach helper path */
    aggregate_context *af = calloc(1, sizeof(*af));
    af->handler = calloc(1, sizeof(*af->handler));
    af->key = strdup("af");
    af->data = calloc(1, 8);
    aggregate_free_foreach(NULL, af);

    /* smart_aggregator: safe success/duplicate paths with unsupported transport */
    saved = ac->aggregators;
    ac->aggregators = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

    context_arg *sa = calloc(1, sizeof(*sa));
    sa->transport = -1;
    sa->transport_string = "x";
    sa->parser_name = "p";
    snprintf(sa->host, sizeof(sa->host), "%s", "h");
    snprintf(sa->port, sizeof(sa->port), "%s", "1");
    sa->query_url = "/q";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, smart_aggregator(sa));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sa->key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "x:p:h:1/q", sa->key);

    context_arg *sa_dup = calloc(1, sizeof(*sa_dup));
    sa_dup->transport = -1;
    sa_dup->key = strdup(sa->key);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, smart_aggregator(sa_dup));

    context_arg *sa_rm = alligator_ht_remove(ac->aggregators, aggregator_compare, sa->key, tommy_strhash_u32(0, sa->key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sa_rm);
    free(sa_rm->key);
    free(sa_rm);
    free(sa_dup->key);
    free(sa_dup);

    /* delete-by-generated-key path when query has no leading slash */
    context_arg *sa2 = calloc(1, sizeof(*sa2));
    sa2->transport = -1;
    sa2->key = strdup("x:p:h:1/q2");
    alligator_ht_insert(ac->aggregators, &sa2->node, sa2, tommy_strhash_u32(0, sa2->key));
    smart_aggregator_del_key_gen("x", "p", "h", "1", "q2");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sa2->remove_from_hash);
    context_arg *sa2_rm = alligator_ht_remove(ac->aggregators, aggregator_compare, sa2->key, tommy_strhash_u32(0, sa2->key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sa2_rm);
    free(sa2_rm->key);
    free(sa2_rm);

    /* explicit no-op normalization */
    char clean_key[] = "abc:xyz:1/ok";
    smart_aggregator_key_normalize(clean_key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abc:xyz:1/ok", clean_key);

    alligator_ht_done(ac->aggregators);
    free(ac->aggregators);
    ac->aggregators = saved;
    free(key);

    /* ICMP DNS in-flight: smart_aggregator must skip oneshot replace when
     * existing->lock (set before uv_getaddrinfo). Without this, a second
     * GET /probe frees the carg and icmp_resolved UAFs. */
    {
        alligator_ht *saved_inf = ac->aggregators;
        context_arg *in_flight;
        context_arg *second;
        context_arg *still;

        ac->aggregators = alligator_ht_init(NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

        in_flight = calloc(1, sizeof(*in_flight));
        in_flight->transport = -1;
        in_flight->context_ttl = 1;
        in_flight->lock = 1;
        in_flight->dns_awaiting = 1;
        in_flight->key = strdup("probe:mod:icmp-dns-inflight");
        alligator_ht_insert(ac->aggregators, &in_flight->context_node, in_flight,
                            tommy_strhash_u32(0, in_flight->key));

        second = calloc(1, sizeof(*second));
        second->transport = -1;
        second->context_ttl = 1;
        second->key = strdup(in_flight->key);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, smart_aggregator(second));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, in_flight->lock);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, in_flight->remove_from_hash);

        still = alligator_ht_search(ac->aggregators, aggregator_compare, in_flight->key,
                                    tommy_strhash_u32(0, in_flight->key));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, still);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, still == in_flight);

        free(second->key);
        free(second);
        alligator_ht_remove_existing(ac->aggregators, &in_flight->context_node);
        free(in_flight->key);
        free(in_flight);
        alligator_ht_done(ac->aggregators);
        free(ac->aggregators);
        ac->aggregators = saved_inf;
    }

#ifdef __linux__
    /* icmp_client_del must not carg_free while dns_awaiting (resolve cb owns free). */
    {
        context_arg *ic = calloc(1, sizeof(*ic));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ic);
        ic->lock = 1;
        ic->dns_awaiting = 1;
        ic->context_ttl = 999999;
        ic->key = strdup("probe:ut:icmp-dns-del");
        icmp_client_del(ic);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ic->icmp_finish_pending);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ic->remove_from_hash);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ic->dns_awaiting);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ic->lock);
        free(ic->key);
        free(ic);
    }
#endif

    /* aggregators_free: file del must unlink context_node before carg_free so a
     * second aggregator in the same table is not removed via a dangling tommy node. */
    {
        alligator_ht *saved_aggr = ac->aggregators;
        alligator_ht *saved_file = ac->file_aggregator;
        context_arg *f1;
        context_arg *f2;

        ac->aggregators = alligator_ht_init(NULL);
        ac->file_aggregator = alligator_ht_init(NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->file_aggregator);

        f1 = calloc(1, sizeof(*f1));
        f2 = calloc(1, sizeof(*f2));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f1);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f2);
        f1->transport = APROTO_FILE;
        f2->transport = APROTO_FILE;
        f1->key = strdup("file:ut:1");
        f2->key = strdup("file:ut:2");
        alligator_ht_insert(ac->aggregators, &f1->context_node, f1, tommy_strhash_u32(0, f1->key));
        alligator_ht_insert(ac->aggregators, &f2->context_node, f2, tommy_strhash_u32(0, f2->key));
        alligator_ht_insert(ac->file_aggregator, &f1->node, f1, tommy_strhash_u32(0, f1->key));
        alligator_ht_insert(ac->file_aggregator, &f2->node, f2, tommy_strhash_u32(0, f2->key));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)alligator_ht_count(ac->aggregators));

        aggregators_free();
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)alligator_ht_count(ac->aggregators));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)alligator_ht_count(ac->file_aggregator));

        alligator_ht_done(ac->aggregators);
        alligator_ht_done(ac->file_aggregator);
        free(ac->aggregators);
        free(ac->file_aggregator);
        ac->aggregators = saved_aggr;
        ac->file_aggregator = saved_file;
    }

    /* Leftover process node stays in the real aggregators table while a test
     * swaps ac->aggregators and calls aggregators_ht_unlink / aggregators_free.
     * Unlink must not remove from the live table or SIGSEGV. */
    {
        alligator_ht *saved_aggr = ac->aggregators;
        alligator_ht *scratch;
        context_arg *orphan;
        context_arg *found;

        orphan = calloc(1, sizeof(*orphan));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, orphan);
        orphan->transport = APROTO_PROCESS;
        orphan->key = strdup("exec:ut:orphan-ht");
        alligator_ht_insert(ac->aggregators, &orphan->context_node, orphan, tommy_strhash_u32(0, orphan->key));

        scratch = alligator_ht_init(NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, scratch);
        ac->aggregators = scratch;
        aggregators_ht_unlink(orphan);
        alligator_ht_done(scratch);
        free(scratch);
        ac->aggregators = saved_aggr;

        found = alligator_ht_search(ac->aggregators, aggregator_compare, orphan->key, tommy_strhash_u32(0, orphan->key));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, found);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, found == orphan);
        aggregators_ht_unlink(orphan);
        free(orphan->key);
        free(orphan);
    }

    /* Explicit tls_verify off must overwrite a default-on context.
       Parent SNI must not be copied onto the follow-up. */
    {
        context_arg src = {0};
        context_arg dst = {0};

        src.tls_cert_file = "/secrets/tls.crt";
        src.tls_key_file = "/secrets/tls.key";
        src.tls_ca_file = "/secrets/ca.crt";
        src.tls_verify = 0;
        src.tls_verify_defined = 1;
        src.tls_server_name = "keystone.example";
        dst.tls_verify = 1;
        aggregator_oneshot_apply_tls(&dst, &src);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", dst.tls_cert_file);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", dst.tls_key_file);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", dst.tls_ca_file);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, dst.tls_verify);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dst.tls_verify_defined);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, dst.tls_server_name);
        free(dst.tls_cert_file);
        free(dst.tls_key_file);
        free(dst.tls_ca_file);

        memset(&src, 0, sizeof(src));
        memset(&dst, 0, sizeof(dst));
        src.tls_verify = 0;
        dst.tls_verify = 1;
        aggregator_oneshot_apply_tls(&dst, &src);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dst.tls_verify);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, dst.tls_verify_defined);
    }
}

void test_config_global_get_extended()
{
    ac->log_level = L_OFF;
    ac->aggregator_repeat = 3210;
    ac->tls_fs_repeat = 2222;
    ac->system_aggregator_repeat = 3333;
    ac->query_repeat = 4444;
    ac->cluster_repeat = 5555;
    ac->ttl = 77;
    ac->persistence_dir = "/tmp/alligator-ut2";

    setenv("UV_THREADPOOL_SIZE", "9", 1);
    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *jlog = json_object_get(root, "log_level");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jlog == NULL);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3210, json_integer_value(json_object_get(root, "aggregate_period")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2222, json_integer_value(json_object_get(root, "tls_collect_period")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3333, json_integer_value(json_object_get(root, "system_collect_period")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4444, json_integer_value(json_object_get(root, "query_period")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5555, json_integer_value(json_object_get(root, "synchronization_period")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 77, json_integer_value(json_object_get(root, "ttl")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9, json_integer_value(json_object_get(root, "workers")));

    json_t *persist = json_object_get(root, "persistence");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, persist);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/alligator-ut2", json_string_value(json_object_get(persist, "directory")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3210, json_integer_value(json_object_get(persist, "period")));

    json_decref(root);
    unsetenv("UV_THREADPOOL_SIZE");
}

void test_mask_password_and_parse_url()
{
    char *masked = mask_password("https://user:secret@example.org:443/path");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, masked);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "https://*******@example.org:443/path", masked);
    free(masked);

    masked = mask_password("postgresql://xxxx:zzzz@1.2.3.4:9000/console");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, masked);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "postgresql://*******@1.2.3.4:9000/console", masked);
    free(masked);

    masked = mask_password("tcp://user@example.com");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, masked);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp://*******@example.com", masked);
    free(masked);

    masked = mask_password("http://example.org/no-auth");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, masked);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://example.org/no-auth", masked);
    free(masked);

    char url1[] = "https://user:pass@example.org:8443/path?q=1";
    host_aggregator_info *hi = parse_url(url1, strlen(url1));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_HTTPS, hi->proto);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TLS, hi->transport);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hi->tls);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8443", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/path?q=1", hi->query);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "user", hi->user);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pass", hi->pass);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->auth);
    url_free(hi);

    char url2[] = "http://example.org";
    hi = parse_url(url2, strlen(url2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "80", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/", hi->query);
    url_free(hi);

    char url3[] = "file:///var/log/messages";
    hi = parse_url(url3, strlen(url3));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_FILE, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/log/messages", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "", hi->query);
    url_free(hi);
}

void test_selector_helpers_core()
{
    uint64_t cursor = 0;
    char nums[] = "a,-7,15,42";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -7, int_get_next(nums, strlen(nums), ',', &cursor));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 15, int_get_next(nums, strlen(nums), ',', &cursor));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 42, int_get_next(nums, strlen(nums), ',', &cursor));

    cursor = 0;
    char unums[] = "x,7,15";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, uint_get_next(unums, strlen(unums), ',', &cursor));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 15, uint_get_next(unums, strlen(unums), ',', &cursor));

    cursor = 0;
    char *token = malloc(16);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, token);
    str_get_next("abc:def", token, 16, ":", &cursor);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abc", token);
    free(token);

    string_tokens *st = string_tokens_char_split_any("a,b;c", strlen("a,b;c"), ",;");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, st);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, st->l);
    string *joined = string_tokens_join(st, "|", 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, joined);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "a|b|c", joined->s);
    string_free(joined);
    string_tokens_free(st);
}

void test_selector_string_and_file_helpers()
{
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, uint_min(2, 9));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, strcspn_n("abc:def", ":", 10));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, count_nl("a\nb\n", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, selector_count_field("a,b,c", ",", strlen("a,b,c")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sisdigit("123456"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, sisdigit("12a"));

    char mixed[] = "AbC12";
    str_tolower(mixed, sizeof(mixed));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abc12", mixed);

    char lower_before[] = "ABC:DEF";
    to_lower_before(lower_before, ":");
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abc:def", lower_before);

    char ws[] = "  xx yy  ";
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "xx yy", trim_whitespaces(ws));

    char tbuf[] = " \t ping \n";
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ping", trim(tbuf));

    string *s = string_init(4);
    string_cat(s, "ab", 2);
    string_cat(s, "cd", 2);
    string_cat(s, "ef", 2);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abcdef", s->s);

    string_sprintf(s, "-%d", 77);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(s->s, "-77") != NULL);

    string *d = string_new();
    string_copy(d, "hello", 5);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hello", d->s);
    string_string_cat(d, s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(d->s, "helloabcdef") != NULL);

    string_break(d, 5, 11);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "abcdef", d->s);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, string_compare(d, "abcdef", 6));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, string_compare(NULL, "abcdef", 6));

    string *n = string_new();
    string_uint(n, 42);
    string_cat(n, ",", 1);
    string_int(n, -9);
    string_cat(n, ",", 1);
    double pi = 3.5;
    string_number(n, &pi, DATATYPE_DOUBLE);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(n->s, "42,-9,3.5") != NULL);

    string_free(n);
    string_free(d);
    string_free(s);

    char path[] = "/tmp/alligator_ut_file_XXXXXX";
    int fd = mkstemp(path);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fd >= 0);
    char payload[] = "10\n20\nname\n";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)sizeof(payload) - 1, (int)write(fd, payload, sizeof(payload) - 1));
    close(fd);

    struct stat st;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, stat(path, &st));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, st.st_size, get_file_size(path));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, st.st_size + 1, get_any_file_size(path));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, count_file_lines(path));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, getkvfile(path));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, getkvfile_uint(path));

    uint8_t err = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, getkvfile_ext(path, &err));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, err);

    char *out = malloc(32);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, getkvfile_str(path, out, 32));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "10", out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, get_file_atime(path) > 0);

    string *fc = get_file_content(path, 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fc);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(fc->s, "name") != NULL);
    string_free(fc);

    unlink(path);

    char missing[] = "/tmp/alligator_missing_file_zz";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, getkvfile(missing));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, getkvfile_uint(missing));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, getkvfile_str(missing, out, 32));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, get_file_content(missing, 0) != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, get_any_file_size(missing));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)get_file_size(missing));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)get_file_atime(missing));

    err = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, getkvfile_ext(missing, &err));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, err);
    free(out);
}

void test_base64_and_auth_helpers()
{
    size_t outlen = 0;
    char *enc = base64_encode("root:qwerty", strlen("root:qwerty"), &outlen);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, enc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "cm9vdDpxd2VydHk=", enc);

    size_t declen = 0;
    char *dec = base64_decode(enc, outlen, &declen);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dec);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "root:qwerty", dec);
    free(dec);
    free(enc);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        base64_decode("abc", strlen("abc"), &declen) != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        base64_decode("%%%%", 4, &declen) != NULL);

    alligator_ht *h = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, h);
    http_auth_push(h, "token1");
    http_auth_push(h, "token2");

    alligator_ht *copied = http_auth_copy(h);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, copied);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_auth_delete(copied, "token1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http_auth_delete(copied, "token1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, http_auth_delete(copied, "token2"));

    alligator_ht_foreach_arg(copied, http_auth_foreach_free, NULL);
    alligator_ht_done(copied);
    free(copied);

    alligator_ht_foreach_arg(h, http_auth_foreach_free, NULL);
    alligator_ht_done(h);
    free(h);
}

void test_selector_binary_converters_and_config_string()
{
    char b16[] = {0x34, 0x12};
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x1234, to_uint16(b16));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x3412, to_uint16_swap(b16));

    char b32[] = {0x78, 0x56, 0x34, 0x12};
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x12345678U, to_uint32(b32));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x78563412U, to_uint32_swap(b32));

    char b64[] = {0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01};
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0x0102030405060708ULL, to_uint64(b64));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0x0807060504030201ULL, to_uint64_swap(b64));

    char *b128 = calloc(16, 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, b128);
    b128[0] = 1;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, to_uint128(b128) > 0);
    free(b128);

    string *cfg = config_get_string();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cfg->l > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(cfg->s, "{") != NULL);
    string_free(cfg);
}

void test_url_parse_more_edges()
{
    char u1[] = "http://example.org?x=1";
    host_aggregator_info *hi = parse_url(u1, strlen(u1));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "?x=1", hi->query);
    url_free(hi);

    char u2[] = "tcp://user@example.com";
    hi = parse_url(u2, strlen(u2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "user", hi->user);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.com", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "", hi->query);
    url_free(hi);

    char u2snmp[] = "udp://public@192.168.0.1:161/walk/1.3.6.1.2.1.1";
    hi = parse_url(u2snmp, strlen(u2snmp));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UDP, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "public", hi->user);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "192.168.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "161", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "walk/1.3.6.1.2.1.1", hi->query);
    url_free(hi);

    char u3[] = "http://unix:/var/run/alligator.sock:localhost/metrics";
    hi = parse_url(u3, strlen(u3));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UNIX, hi->transport);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/run/alligator.sock", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "localhost", hi->host_header);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/metrics", hi->query);
    url_free(hi);

    char u4[] = "https://example.org:9443";
    hi = parse_url(u4, strlen(u4));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9443", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/", hi->query);
    url_free(hi);

    char u_long_port[] = "http://example.org:123456789012345/metrics";
    hi = parse_url(u_long_port, strlen(u_long_port));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "12345", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/metrics", hi->query);
    url_free(hi);

    char u5[] = "unixgram:///var/run/chrony/chronyd.sock";
    hi = parse_url(u5, strlen(u5));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UDP, hi->proto);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UNIXGRAM, hi->transport);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/run/chrony/chronyd.sock", hi->host);
    url_free(hi);

    char kafka_u1[] = "kafka://127.0.0.1:9092";
    hi = parse_url(kafka_u1, strlen(kafka_u1));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KAFKA, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9092", hi->port);
    url_free(hi);

    char kafka_u2[] = "kafka://user:secret@broker.example";
    hi = parse_url(kafka_u2, strlen(kafka_u2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KAFKA, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "broker.example", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9092", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "user", hi->user);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "secret", hi->pass);
    url_free(hi);

    char kafka_u3[] = "kafka://127.0.0.1:9093?topic_filter=^app&sasl.mechanism=SCRAM-SHA-256";
    hi = parse_url(kafka_u3, strlen(kafka_u3));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9093", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "topic_filter=^app&sasl.mechanism=SCRAM-SHA-256", hi->query);
    url_free(hi);

    char kafka_u4[] = "kafka://127.0.0.1:9092/app-logs?group.id=alligator-grok";
    hi = parse_url(kafka_u4, strlen(kafka_u4));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_KAFKA, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9092", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "app-logs?group.id=alligator-grok", hi->query);
    url_free(hi);

    char jmx_u1[] = "jmx://127.0.0.1:19191/jmxrmi";
    hi = parse_url(jmx_u1, strlen(jmx_u1));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_JMX, hi->proto);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->transport);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, hi->tls);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "19191", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jmxrmi", hi->query);
    url_free(hi);

    char jmx_u2[] = "service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi";
    hi = parse_url(jmx_u2, strlen(jmx_u2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_JMX, hi->proto);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->transport);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "12345", hi->port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jmxrmi", hi->query);
    url_free(hi);

    char icmp6[] = "icmp://[2001:db8::1]";
    hi = parse_url(icmp6, strlen(icmp6));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_ICMP, hi->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "2001:db8::1", hi->host);
    url_free(hi);

    char icmp6p[] = "icmp://[::1]";
    hi = parse_url(icmp6p, strlen(icmp6p));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "::1", hi->host);
    url_free(hi);
}

void test_probe_blackbox_modules()
{
    json_error_t error;

    if (!ac->probe)
        ac->probe = alligator_ht_init(NULL);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET6, probe_ip_family("2001:db8::1", 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET6, probe_ip_family("::1", 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET6, probe_ip_family("[::1]", 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET, probe_ip_family("8.8.8.8", 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_UNSPEC, probe_ip_family("example.com:443", 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET6, probe_ip_family("example.com", 6));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_INET, probe_ip_family("example.com", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, AF_UNSPEC, probe_ip_family("example.com", 0));

    json_t *jhttp = json_loads(
        "{\"name\":\"ut-probe-hdr\",\"prober\":\"http\",\"env\":{\"X-Alligator-Probe\":\"1\"},"
        "\"method\":\"POST\",\"body\":\"ping\",\"timeout\":\"5s\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jhttp);
    probe_push_json(jhttp);
    probe_node *pn = probe_get("ut-probe-hdr");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, HTTP_POST, pn->method);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ping", pn->body);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5000, (int)pn->timeout);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->env);

    {
        char bf_path[] = "/tmp/alligator-ut2-body-file.json";
        FILE *bf = fopen(bf_path, "w");
        json_t *jbf;
        json_t *jboth;
        json_t *jmiss;
        string *req;
        char js[512];

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bf);
        fputs("{\"from\":\"file\"}", bf);
        fclose(bf);

        snprintf(js, sizeof(js),
            "{\"name\":\"ut-http-bodyfile\",\"prober\":\"http\",\"method\":\"POST\",\"body_file\":\"%s\"}",
            bf_path);
        jbf = json_loads(js, 0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jbf);
        probe_push_json(jbf);
        pn = probe_get("ut-http-bodyfile");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, bf_path, pn->body_file);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, pn->body);
        req = probe_http_request_body(pn);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "{\"from\":\"file\"}", req->s);
        {
            char *q = gen_http_query(pn->method, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, req);
            size_t qlen;
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(q, "POST /") != NULL);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(q, "{\"from\":\"file\"}") != NULL);
            qlen = http_query_size_with_body(q, req->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                qlen == (size_t)(strstr(q, "\r\n\r\n") - q) + 4 + req->l);
            free(q);
        }
        /* Embedded NUL in body: strlen(http_query) truncates; wire size must use body->l. */
        {
            char raw[8] = {'p', 'r', 'e', '\0', 'p', 'o', 's', 't'};
            char lead[4] = {'\0', 'a', 'b', 'c'};
            char trail[4] = {'a', 'b', 'c', '\0'};
            string *bin = string_init_alloc(raw, 8);
            string *bin_lead = string_init_alloc(lead, 4);
            string *bin_trail = string_init_alloc(trail, 4);
            char *q;
            size_t qlen;
            char *hdr_end;
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bin);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 8, (int)bin->l);
            q = gen_http_query(HTTP_POST, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, bin);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
            hdr_end = strstr(q, "\r\n\r\n");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hdr_end);
            qlen = http_query_size_with_body(q, bin->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, qlen > strlen(q));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                qlen == (size_t)(hdr_end - q) + 4 + bin->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(hdr_end + 4, raw, 8));
            free(q);
            string_free(bin);

            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bin_lead);
            q = gen_http_query(HTTP_POST, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, bin_lead);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
            hdr_end = strstr(q, "\r\n\r\n");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hdr_end);
            qlen = http_query_size_with_body(q, bin_lead->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                qlen == (size_t)(hdr_end - q) + 4 + bin_lead->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(hdr_end + 4, lead, 4));
            free(q);
            string_free(bin_lead);

            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bin_trail);
            q = gen_http_query(HTTP_POST, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, bin_trail);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
            hdr_end = strstr(q, "\r\n\r\n");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hdr_end);
            qlen = http_query_size_with_body(q, bin_trail->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                qlen == (size_t)(hdr_end - q) + 4 + bin_trail->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(hdr_end + 4, trail, 4));
            free(q);
            string_free(bin_trail);

            /* Zero-length body: wire size is headers through blank line (same as strlen). */
            q = gen_http_query(HTTP_POST, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, NULL);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
            hdr_end = strstr(q, "\r\n\r\n");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hdr_end);
            qlen = http_query_size_with_body(q, 0);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                qlen == (size_t)(hdr_end - q) + 4);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, qlen == strlen(q));
            free(q);
        }
        string_free(req);
        {
            json_t *dump = json_object();
            probe_generate_conf(dump, pn);
            json_t *parr = json_object_get(dump, "probe");
            json_t *p0 = parr ? json_array_get(parr, 0) : NULL;
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, bf_path, json_string_value(json_object_get(p0, "body_file")));
            json_decref(dump);
        }
        probe_del_json(jbf);
        json_decref(jbf);

        snprintf(js, sizeof(js),
            "{\"name\":\"ut-http-bf-both\",\"prober\":\"http\",\"body\":\"inline\",\"body_file\":\"%s\"}",
            bf_path);
        jboth = json_loads(js, 0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jboth);
        probe_push_json(jboth);
        pn = probe_get("ut-http-bf-both");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, pn->body);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, bf_path, pn->body_file);
        req = probe_http_request_body(pn);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "{\"from\":\"file\"}", req->s);
        string_free(req);
        probe_del_json(jboth);
        json_decref(jboth);

        jmiss = json_loads(
            "{\"name\":\"ut-http-bf-miss\",\"prober\":\"http\",\"body_file\":\"/no/such/alligator-body-file\"}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jmiss);
        probe_push_json(jmiss);
        pn = probe_get("ut-http-bf-miss");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
        req = probe_http_request_body(pn);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, req);
        probe_del_json(jmiss);
        json_decref(jmiss);
        unlink(bf_path);

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, icmp_cmsg_hop_limit(NULL));
#ifdef IPV6_HOPLIMIT
        {
            char cbuf[CMSG_SPACE(sizeof(int))];
            struct msghdr msg;
            struct cmsghdr *cmsg;
            int hop = 57;

            memset(&msg, 0, sizeof(msg));
            memset(cbuf, 0, sizeof(cbuf));
            msg.msg_control = cbuf;
            msg.msg_controllen = sizeof(cbuf);
            cmsg = CMSG_FIRSTHDR(&msg);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cmsg);
            cmsg->cmsg_level = IPPROTO_IPV6;
            cmsg->cmsg_type = IPV6_HOPLIMIT;
            cmsg->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(cmsg), &hop, sizeof(hop));
            msg.msg_controllen = CMSG_SPACE(sizeof(int));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 57, icmp_cmsg_hop_limit(&msg));
        }
#endif
#ifdef IP_TTL
        {
            char cbuf[CMSG_SPACE(sizeof(int))];
            struct msghdr msg;
            struct cmsghdr *cmsg;
            int hop = 64;

            memset(&msg, 0, sizeof(msg));
            memset(cbuf, 0, sizeof(cbuf));
            msg.msg_control = cbuf;
            msg.msg_controllen = sizeof(cbuf);
            cmsg = CMSG_FIRSTHDR(&msg);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cmsg);
            cmsg->cmsg_level = IPPROTO_IP;
            cmsg->cmsg_type = IP_TTL;
            cmsg->cmsg_len = CMSG_LEN(sizeof(int));
            memcpy(CMSG_DATA(cmsg), &hop, sizeof(hop));
            msg.msg_controllen = CMSG_SPACE(sizeof(int));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 64, icmp_cmsg_hop_limit(&msg));
        }
#endif
        {
            struct msghdr msg;
            memset(&msg, 0, sizeof(msg));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, icmp_cmsg_hop_limit(&msg));
        }
        {
            /* Crawl gate for ICMP oneshots: finished / closing must not restart. */
            context_arg oc = {0};
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, icmp_crawl_should_skip(&oc));
            oc.context_ttl = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, icmp_crawl_should_skip(&oc));
            oc.lock = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&oc));
            oc.lock = 0;
            oc.read_counter = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&oc));
            oc.read_counter = 0;
            oc.icmp_uv_pending = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&oc));
            oc.icmp_uv_pending = 0;
            oc.icmp_finish_pending = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&oc));
            oc.icmp_finish_pending = 0;
            oc.remove_from_hash = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&oc));
        }
        {
            /* Crawl skips permanent period aggregates after the first burst;
             * period_timer (not crawl) must restart those — see icmp_client_repeat_period. */
            context_arg pc = {0};
            pc.period = 1000;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, icmp_crawl_should_skip(&pc));
            pc.read_counter = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&pc));
            pc.lock = 1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, icmp_crawl_should_skip(&pc));
        }
        pn = probe_get("ut-probe-hdr");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    }
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->valid_status_codes_size);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "2xx", pn->valid_status_codes[0]);
    char *q = gen_http_query(pn->method, "/", NULL, "example.com", "alligator", NULL, NULL, pn->env, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(q, "X-Alligator-Probe: 1") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(q, "POST /") != NULL);
    free(q);

    json_t *dst = json_object();
    probe_generate_conf(dst, pn);
    json_t *probe = json_object_get(dst, "probe");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe);
    json_t *p0 = json_array_get(probe, 0);
    json_t *jenv = json_object_get(p0, "env");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jenv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "1", json_string_value(json_object_get(jenv, "X-Alligator-Probe")));
    json_decref(dst);
    probe_del_json(jhttp);
    json_decref(jhttp);

    json_t *jhdr = json_loads(
        "{\"name\":\"ut-probe-header-alias\",\"prober\":\"http\",\"header\":{\"X-Via\":\"header\"}}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jhdr);
    probe_push_json(jhdr);
    pn = probe_get("ut-probe-header-alias");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->env);
    probe_del_json(jhdr);
    json_decref(jhdr);

    json_t *jdns = json_loads(
        "{\"name\":\"ut-probe-dns\",\"prober\":\"dns\",\"url\":\"udp://8.8.8.8:53\",\"type\":\"aaaa\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdns);
    probe_push_json(jdns);
    pn = probe_get("ut-probe-dns");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_RESOLVER, pn->prober);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dns", pn->prober_str);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "aaaa", pn->query_type);
    probe_del_json(jdns);
    json_decref(jdns);

    json_t *jws = json_loads("{\"name\":\"ut-probe-ws\",\"prober\":\"websocket\",\"tls\":\"on\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jws);
    probe_push_json(jws);
    pn = probe_get("ut-probe-ws");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_WSS, pn->prober);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "wss://", pn->scheme);
    probe_del_json(jws);
    json_decref(jws);

    json_t *junix = json_loads("{\"name\":\"ut-probe-unix\",\"prober\":\"unix\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, junix);
    probe_push_json(junix);
    pn = probe_get("ut-probe-unix");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UNIX, pn->prober);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "unix://", pn->scheme);
    probe_del_json(junix);
    json_decref(junix);

    json_t *jgram = json_loads("{\"name\":\"ut-probe-unixgram\",\"prober\":\"unix\",\"unixgram\":\"on\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jgram);
    probe_push_json(jgram);
    pn = probe_get("ut-probe-unixgram");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UNIXGRAM, pn->prober);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "unixgram://", pn->scheme);
    probe_del_json(jgram);
    json_decref(jgram);

    json_t *jhttpunix = json_loads(
        "{\"name\":\"ut-probe-httpunix\",\"prober\":\"unix\",\"url\":\"http://unix:\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jhttpunix);
    probe_push_json(jhttpunix);
    pn = probe_get("ut-probe-httpunix");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://unix:", pn->scheme);
    probe_del_json(jhttpunix);
    json_decref(jhttpunix);

    json_t *jqr = json_loads(
        "{\"name\":\"ut-ssh-banner\",\"prober\":\"tcp\","
        "\"query_response\":[{\"expect\":\"^SSH-2.0-\",\"send\":\"SSH-2.0-blackbox-ssh-check\"}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jqr);
    probe_push_json(jqr);
    pn = probe_get("ut-ssh-banner");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->query_response_size);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^SSH-2.0-", pn->query_response[0].expect);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "SSH-2.0-blackbox-ssh-check", pn->query_response[0].send);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->query_response[0].expect_re);
    probe_del_json(jqr);
    json_decref(jqr);

    json_t *jknobs = json_loads(
        "{\"name\":\"ut-http-knobs\",\"prober\":\"http\",\"method\":\"HEAD\","
        "\"fail_if_ssl\":\"on\",\"fail_if_not_ssl\":\"off\",\"negative_test\":\"on\","
        "\"query_name\":\"example.com\",\"valid_rcodes\":[\"NOERROR\",\"NXDOMAIN\"],"
        "\"fail_if_header_matches\":[{\"header\":\"X-Foo\",\"regexp\":\"bad\",\"allow_missing\":\"on\"}],"
        "\"fail_if_body_matches_regexp\":[\"evil\"],"
        "\"payload_size\":96,\"ttl\":32,\"tos\":16,\"interval\":\"1s\"}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jknobs);
    probe_push_json(jknobs);
    pn = probe_get("ut-http-knobs");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, HTTP_HEAD, pn->method);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->fail_if_ssl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)pn->fail_if_not_ssl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->negative_test);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.com", pn->query_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)pn->valid_rcodes_size);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_rcode_is_valid(pn, 0));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_rcode_is_valid(pn, 3));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_rcode_is_valid(pn, 2));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->fail_if_header_matches_size);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "X-Foo", pn->fail_if_header_matches[0].header);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->fail_if_header_matches[0].allow_missing);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->fail_if_body_matches_re);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->fail_if_body_matches_re[0]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 96, (int)pn->icmp_payload_size);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 32, pn->icmp_ttl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 16, pn->icmp_tos);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)pn->icmp_interval);
    {
        uint64_t val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_http_eval_ssl(pn, 1, &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_http_eval_ssl(pn, 0, &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_http_eval_headers(pn, "X-Bar: 1\r\n", &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_http_eval_headers(pn, "X-Foo: bad-value\r\n", &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_http_eval_body(pn, "xxx evil yyy", 12, &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
        q = gen_http_query(pn->method, "/", NULL, "example.com", "alligator", NULL, NULL, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(q, "HEAD /") != NULL);
        free(q);
    }
    probe_del_json(jknobs);
    json_decref(jknobs);

    json_t *jput = json_loads("{\"name\":\"ut-http-put\",\"prober\":\"http\",\"method\":\"PUT\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jput);
    probe_push_json(jput);
    pn = probe_get("ut-http-put");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, HTTP_PUT, pn->method);
    probe_del_json(jput);
    json_decref(jput);

    json_t *jjsonv = json_loads(
        "{\"name\":\"ut-json-val\",\"prober\":\"http\","
        "\"fail_if_json_not_exists\":[{\"path\":\"status\"}],"
        "\"fail_if_json_matches_regexp\":[{\"path\":\"status\",\"regexp\":\"fail\"}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jjsonv);
    probe_push_json(jjsonv);
    pn = probe_get("ut-json-val");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    {
        uint64_t val = 1;
        const char *okjson = "{\"status\":\"ok\"}";
        const char *emptyjson = "{}";
        const char *failjson = "{\"status\":\"fail\"}";
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)pn->json_checks_size);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_json_validate(pn, okjson, strlen(okjson), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_json_validate(pn, emptyjson, strlen(emptyjson), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_json_validate(pn, failjson, strlen(failjson), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
    }
    probe_del_json(jjsonv);
    json_decref(jjsonv);

    {
        context_arg hcarg;
        memset(&hcarg, 0, sizeof(hcarg));
        strlcpy(hcarg.host, "ut-hist", sizeof(hcarg.host));
        hcarg.key = (char *)"probe:ut:hist";
        probe_histogram_observe(&hcarg, "alligator_icmp_response_duration_seconds", NULL, 0.01);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hcarg.hist_buckets);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)hcarg.hist_count);
        free(hcarg.hist_buckets);
    }

    json_t *judp = json_loads(
        "{\"name\":\"ut-udp-payload\",\"prober\":\"udp\",\"payload\":\"alligator-probe\",\"loop\":3,\"percent\":0.66}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, judp);
    probe_push_json(judp);
    pn = probe_get("ut-udp-payload");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "alligator-probe", pn->payload);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)pn->loop);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_udp_payload_ok("alligator-probe", 16, pn->payload, strlen(pn->payload)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_udp_payload_ok("xxalligator-probeyy", 20, pn->payload, strlen(pn->payload)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_udp_payload_ok("nope", 4, pn->payload, strlen(pn->payload)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_udp_payload_ok("x", 1, NULL, 0));
    probe_del_json(judp);
    json_decref(judp);

    json_t *jdnsre = json_loads(
        "{\"name\":\"ut-dns-ans\",\"prober\":\"dns\",\"query_name\":\"example.com\","
        "\"fail_if_answer_matches_regexp\":[\"evil\"],"
        "\"fail_if_answer_not_matches_regexp\":[\"example\\\\.com A \"]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdnsre);
    probe_push_json(jdnsre);
    pn = probe_get("ut-dns-ans");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->fail_if_answer_matches_regexp_size);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->fail_if_answer_matches_re);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->fail_if_answer_matches_re[0]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)pn->fail_if_answer_not_matches_regexp_size);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->fail_if_answer_not_matches_re[0]);
    {
        uint64_t val = 1;
        const char *okans = "example.com A 93.184.216.34\n";
        const char *evil = "example.com A evil\n";
        const char *miss = "other.net A 1.2.3.4\n";
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_dns_eval_answers(pn, okans, strlen(okans), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_dns_eval_answers(pn, evil, strlen(evil), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
        val = 1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_dns_eval_answers(pn, miss, strlen(miss), &val));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)val);
    }
    probe_del_json(jdnsre);
    json_decref(jdnsre);

    json_t *jlbl = json_loads(
        "{\"name\":\"ut-target-lbl\",\"prober\":\"http\",\"add_label\":{\"instance\":\"@target@\",\"site\":\"@target.host@\"}}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jlbl);
    probe_push_json(jlbl);
    pn = probe_get("ut-target-lbl");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn->labels);
    {
        char *s = probe_subst_target("instance=@target@", "example.com:443");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, s);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "instance=example.com:443", s);
        free(s);
        s = probe_subst_target("site=@target.host@", "example.com:443");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, s);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "site=example.com", s);
        free(s);
        s = probe_subst_target("h=@target.host@", "[2001:db8::1]:53");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, s);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "h=2001:db8::1", s);
        free(s);
        alligator_ht *lbl = labels_dup(pn->labels);
        probe_labels_subst_target(lbl, "example.com:8080");
        labels_container *lc = alligator_ht_search(lbl, labels_hash_compare, "instance", ac->metrictree_hashfunc_get("instance"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lc);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.com:8080", lc->key);
        lc = alligator_ht_search(lbl, labels_hash_compare, "site", ac->metrictree_hashfunc_get("site"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lc);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.com", lc->key);
        labels_hash_free(lbl);
    }
    probe_del_json(jlbl);
    json_decref(jlbl);

    {
        json_t *jgrpc = json_loads(
            "{\"name\":\"ut-probe-grpc\",\"prober\":\"grpc\",\"tls\":\"on\",\"service\":\"foo\"}",
            0, &error);
        json_t *dump;
        json_t *parr;
        json_t *p0;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jgrpc);
        probe_push_json(jgrpc);
        pn = probe_get("ut-probe-grpc");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, pn->prober);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "grpc", pn->prober_str);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pn->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "foo", pn->service);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, pn->scheme);
        dump = json_object();
        probe_generate_conf(dump, pn);
        parr = json_object_get(dump, "probe");
        p0 = parr ? json_array_get(parr, 0) : NULL;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "foo", json_string_value(json_object_get(p0, "service")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "grpc", json_string_value(json_object_get(p0, "prober")));
        json_decref(dump);
        probe_del_json(jgrpc);
        json_decref(jgrpc);
    }
}

static size_t ut_grpc_h2_append(unsigned char *dst, size_t cap, size_t off, uint8_t type, uint8_t flags, const unsigned char *payload, size_t plen)
{
    if (off + 9 + plen > cap || plen > 255)
        return 0;
    dst[off] = 0;
    dst[off + 1] = 0;
    dst[off + 2] = (unsigned char)plen;
    dst[off + 3] = type;
    dst[off + 4] = flags;
    dst[off + 5] = 0;
    dst[off + 6] = 0;
    dst[off + 7] = 0;
    dst[off + 8] = (type == 0x4) ? 0 : 1;
    if (plen && payload)
        memcpy(dst + off + 9, payload, plen);
    return off + 9 + plen;
}

static size_t ut_grpc_status_block(unsigned char *b, size_t cap, const char *code, int with_http_status)
{
    size_t n = 0;
    size_t clen = strlen(code);

    if (with_http_status) {
        if (cap < 1)
            return 0;
        b[n++] = 0x88;
    }
    if (n + 2 + 11 + 1 + clen > cap)
        return 0;
    b[n++] = 0x00;
    b[n++] = 11;
    memcpy(b + n, "grpc-status", 11);
    n += 11;
    b[n++] = (unsigned char)clen;
    memcpy(b + n, code, clen);
    n += clen;
    return n;
}

static int ut_grpc_metric_value(const char *ns, const char *name, const char *lk, const char *lv, int64_t *out)
{
    metric_query_context *mqc;
    string *body;
    json_error_t error;
    json_t *metrics;
    size_t i;
    int found = 0;

    mqc = promql_parser(NULL, (char *)name, strlen(name));
    if (!mqc)
        return 0;
    body = metric_query_deserialize(16384, mqc, METRIC_SERIALIZER_JSON, 0, (char *)ns, NULL, NULL, NULL, NULL);
    query_context_free(mqc);
    if (!body || !body->s)
        return 0;
    metrics = json_loads(body->s, 0, &error);
    string_free(body);
    if (!metrics || !json_is_array(metrics)) {
        if (metrics)
            json_decref(metrics);
        return 0;
    }
    for (i = 0; i < json_array_size(metrics); i++) {
        json_t *row = json_array_get(metrics, i);
        json_t *labels = json_object_get(row, "labels");
        json_t *samples = json_object_get(row, "samples");
        json_t *sample;
        json_t *val;
        if (lk && lv) {
            const char *got = labels ? json_string_value(json_object_get(labels, lk)) : NULL;
            if (!got || strcmp(got, lv))
                continue;
        }
        if (!samples || !json_array_size(samples))
            continue;
        sample = json_array_get(samples, 0);
        val = sample ? json_object_get(sample, "value") : NULL;
        if (!val)
            continue;
        if (json_is_integer(val))
            *out = json_integer_value(val);
        else if (json_is_real(val))
            *out = (int64_t)json_real_value(val);
        else
            continue;
        found = 1;
        break;
    }
    json_decref(metrics);
    return found;
}

static void ut_grpc_assert_health(const char *ns, int64_t unknown, int64_t serving, int64_t not_serving, int64_t service_unknown)
{
    int64_t v = -99;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_healthcheck_response", "serving_status", "UNKNOWN", &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)unknown, (int)v);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_healthcheck_response", "serving_status", "SERVING", &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)serving, (int)v);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_healthcheck_response", "serving_status", "NOT_SERVING", &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)not_serving, (int)v);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_healthcheck_response", "serving_status", "SERVICE_UNKNOWN", &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)service_unknown, (int)v);
}

/* memmem is not ISO C99. The gRPC request buffer also contains embedded NULs. */
static const void *ut_memmem(const void *haystack, size_t hlen, const void *needle, size_t nlen)
{
    const char *h = haystack;
    size_t i;

    if (!nlen || nlen > hlen)
        return NULL;
    for (i = 0; i + nlen <= hlen; i++) {
        if (!memcmp(h + i, needle, nlen))
            return h + i;
    }
    return NULL;
}

void test_probe_grpc()
{
    json_error_t error;
    char url[1024];
    char authority[256];
    char *req;
    size_t req_len = 0;
    const char *path = "/grpc.health.v1.Health/Check";
    context_arg carg;
    json_t *jmod;
    const char *ns = "ut_grpc_probe_ns";
    int64_t v = -99;
    int gst = 0;
    int health = 0;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(0, "api.example.com", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp://api.example.com:80", url);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "api.example.com:80", authority);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(0, "api.example.com:50051", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp://api.example.com:50051", url);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "api.example.com:50051", authority);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(0, "[::1]:50051", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp://[::1]:50051", url);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "[::1]:50051", authority);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(1, "http://host:9", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tls://host:9", url);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "host:9", authority);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(0, "https://api.example.com", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp://api.example.com:80", url);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_format_target(1, "api.example.com", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tls://api.example.com:443", url);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "api.example.com:443", authority);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, probe_grpc_format_target(0, "http://", url, sizeof(url), authority, sizeof(authority)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, probe_grpc_format_target(0, "", url, sizeof(url), authority, sizeof(authority)));

    req = probe_grpc_build_request("127.0.0.1:50051", "foo.Bar", 0, NULL, &req_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req_len > strlen(req));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ut_memmem(req, req_len, path, strlen(path)));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ut_memmem(req, req_len, "application/grpc", strlen("application/grpc")));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ut_memmem(req, req_len, "foo.Bar", 7));
    free(req);
    req_len = 0;
    req = probe_grpc_build_request("127.0.0.1:80", NULL, 0, NULL, &req_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req_len > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req_len > strlen(req));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ut_memmem(req, req_len, path, strlen(path)));
    free(req);

    {
        char u1[] = "grpc://127.0.0.1:50051";
        char u2[] = "grpc://127.0.0.1";
        char u3[] = "grpcs://api.example.com";
        char u4[] = "grpcs://api.example.com:443";
        host_aggregator_info *hi = parse_url(u1, strlen(u1));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->transport);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, hi->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp", hi->transport_string);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "50051", hi->port);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hi->proto != APROTO_FILE);
        url_free(hi);

        hi = parse_url(u2, strlen(u2));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, hi->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "80", hi->port);
        url_free(hi);

        hi = parse_url(u3, strlen(u3));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->transport);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hi->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp", hi->transport_string);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "443", hi->port);
        url_free(hi);

        hi = parse_url(u4, strlen(u4));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hi->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "443", hi->port);
        url_free(hi);
    }

    {
        const char *conf =
            "aggregate {\n"
            "  blackbox grpc://127.0.0.1:50051 service=foo;\n"
            "  blackbox grpcs://api.example.com service=bar;\n"
            "}\n";
        string *s = string_new();
        char *json_s;
        json_t *root;
        json_t *agg;
        json_t *a0;
        json_t *a1;
        char ubuf[128];
        host_aggregator_info *hi;

        string_cat(s, (char *)conf, strlen(conf));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        root = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        agg = json_object_get(root, "aggregate");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(agg));
        a0 = json_array_get(agg, 0);
        a1 = json_array_get(agg, 1);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "blackbox", json_string_value(json_object_get(a0, "handler")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "grpc://127.0.0.1:50051", json_string_value(json_object_get(a0, "url")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "foo", json_string_value(json_object_get(a0, "service")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "grpcs://api.example.com", json_string_value(json_object_get(a1, "url")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "bar", json_string_value(json_object_get(a1, "service")));
        snprintf(ubuf, sizeof(ubuf), "%s", json_string_value(json_object_get(a0, "url")));
        hi = parse_url(ubuf, strlen(ubuf));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, hi->transport);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, hi->tls);
        url_free(hi);
        snprintf(ubuf, sizeof(ubuf), "%s", json_string_value(json_object_get(a1, "url")));
        hi = parse_url(ubuf, strlen(ubuf));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_GRPC, hi->proto);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hi->tls);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "443", hi->port);
        url_free(hi);
        json_decref(root);
    }

    if (!ac->probe)
        ac->probe = alligator_ht_init(NULL);
    jmod = json_loads("{\"name\":\"ut-grpc-catch\",\"prober\":\"grpc\",\"service\":\"foo.Bar\"}", 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jmod);
    probe_push_json(jmod);
    memset(&carg, 0, sizeof(carg));
    strlcpy(carg.host, "10.0.0.8", sizeof(carg.host));
    carg.key = (char *)"probe:ut-grpc-catch:10.0.0.8";
    carg.name = (char *)"ut-grpc-catch";
    carg.namespace = (char *)ns;
    carg.parser_name = (char *)"grpc_health_probe";
    insert_namespace(carg.namespace, 0, UINT64_MAX);

    {
        unsigned char resp[256];
        unsigned char http_status = 0x88;
        unsigned char frame[7] = { 0, 0, 0, 0, 2, 0x08, 1 };
        unsigned char trail[40];
        size_t tlen = ut_grpc_status_block(trail, sizeof(trail), "0", 0);
        size_t r = 0;
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x4, 0, NULL, 0);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x4, &http_status, 1);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x0, 0, frame, sizeof(frame));
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x5, trail, tlen);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, r > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_grpc_interpret((char *)resp, r, &gst, &health));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, gst);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, health);
        carg.tls = 1;
        carg.tls_handshake_done = 1;
        grpc_health_probe_catch((char *)resp, r, &carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_ssl", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)v);
        ut_grpc_assert_health(ns, 0, 1, 0, 0);
    }
    {
        unsigned char resp[256];
        unsigned char http_status = 0x88;
        unsigned char frame[7] = { 0, 0, 0, 0, 2, 0x08, 2 };
        unsigned char trail[40];
        size_t tlen = ut_grpc_status_block(trail, sizeof(trail), "0", 0);
        size_t r = 0;
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x4, 0, NULL, 0);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x4, &http_status, 1);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x0, 0, frame, sizeof(frame));
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x5, trail, tlen);
        carg.tls = 0;
        carg.tls_handshake_done = 0;
        grpc_health_probe_catch((char *)resp, r, &carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_ssl", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        ut_grpc_assert_health(ns, 0, 0, 1, 0);
    }
    {
        unsigned char resp[128];
        unsigned char block[40];
        size_t blen = ut_grpc_status_block(block, sizeof(block), "12", 1);
        size_t r = 0;
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x4, 0, NULL, 0);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x5, block, blen);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, probe_grpc_interpret((char *)resp, r, &gst, &health));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, gst);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, health);
        grpc_health_probe_catch((char *)resp, r, &carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (int)v);
        ut_grpc_assert_health(ns, 0, 0, 0, 0);
    }
    {
        unsigned char resp[16] = { 0, 0, 0, 4 };
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, probe_grpc_interpret((char *)resp, 4, &gst, &health));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, gst);
        grpc_health_probe_catch((char *)resp, 4, &carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1, (int)v);
        ut_grpc_assert_health(ns, 0, 0, 0, 0);
    }
    probe_grpc_fail_unavailable(&carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 14, (int)v);
    ut_grpc_assert_health(ns, 0, 0, 0, 0);
    grpc_health_probe_catch(NULL, 0, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", NULL, NULL, &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 14, (int)v);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", NULL, NULL, &v));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);

    {
        context_arg agg;
        unsigned char resp[256];
        unsigned char http_status = 0x88;
        unsigned char serving[7] = { 0, 0, 0, 0, 2, 0x08, 1 };
        unsigned char not_serving[7] = { 0, 0, 0, 0, 2, 0x08, 2 };
        unsigned char trail[40];
        size_t tlen = ut_grpc_status_block(trail, sizeof(trail), "0", 0);
        size_t r = 0;

        memset(&agg, 0, sizeof(agg));
        strlcpy(agg.host, "127.0.0.1", sizeof(agg.host));
        strlcpy(agg.port, "50051", sizeof(agg.port));
        agg.name = NULL;
        agg.namespace = (char *)ns;
        agg.parser_name = (char *)"grpc_health_probe";
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x4, 0, NULL, 0);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x4, &http_status, 1);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x0, 0, serving, sizeof(serving));
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x5, trail, tlen);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, r > 0);
        grpc_health_probe_catch((char *)resp, r, &agg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", "host", "127.0.0.1:50051", &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)v);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_grpc_status_code", "host", "127.0.0.1:50051", &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);

        r = 0;
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x4, 0, NULL, 0);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x4, &http_status, 1);
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x0, 0, not_serving, sizeof(not_serving));
        r = ut_grpc_h2_append(resp, sizeof(resp), r, 0x1, 0x5, trail, tlen);
        grpc_health_probe_catch((char *)resp, r, &agg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_grpc_metric_value(ns, "probe_success", "host", "127.0.0.1:50051", &v));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)v);
    }

    probe_del_json(jmod);
    json_decref(jmod);
}

static void ut_probe_drain_loop(int rounds)
{
    int i;

    for (i = 0; i < rounds; i++) {
        uv_run(ac->loop, UV_RUN_NOWAIT);
        usleep(1000);
    }
}

typedef struct {
    const char *prefix;
    context_arg *found;
} ut_probe_key_find;

static void ut_probe_key_find_cb(void *funcarg, void *arg)
{
    ut_probe_key_find *ctx = funcarg;
    context_arg *carg = arg;

    if (!ctx || ctx->found || !carg || !carg->key || !ctx->prefix)
        return;
    if (!strncmp(carg->key, ctx->prefix, strlen(ctx->prefix)))
        ctx->found = carg;
}

static context_arg *ut_probe_aggregator_prefix(const char *prefix)
{
    ut_probe_key_find ctx;

    if (!ac->aggregators || !prefix)
        return NULL;
    ctx.prefix = prefix;
    ctx.found = NULL;
    alligator_ht_foreach_arg(ac->aggregators, ut_probe_key_find_cb, &ctx);
    return ctx.found;
}

typedef struct {
    int listen_fd;
} ut_probe_hang_srv;

static void *ut_probe_hang_accept_thread(void *arg)
{
    ut_probe_hang_srv *srv = arg;
    int cfd;

    if (!srv || srv->listen_fd < 0)
        return NULL;
    cfd = accept(srv->listen_fd, NULL, NULL);
    if (cfd >= 0) {
        while (1)
            sleep(3600);
    }
    return NULL;
}

static int ut_probe_tcp_hang_port(int *listen_fd_out)
{
    int fd;
    struct sockaddr_in addr;
    socklen_t alen = sizeof(addr);
    ut_probe_hang_srv srv;
    int port;
    pthread_t tid;

    if (listen_fd_out)
        *listen_fd_out = -1;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 1) < 0) {
        close(fd);
        return -1;
    }
    alen = sizeof(addr);
    if (getsockname(fd, (struct sockaddr *)&addr, &alen) < 0) {
        close(fd);
        return -1;
    }
    port = (int)ntohs(addr.sin_port);
    srv.listen_fd = fd;
    if (pthread_create(&tid, NULL, ut_probe_hang_accept_thread, &srv) != 0) {
        close(fd);
        return -1;
    }
    pthread_detach(tid);
    if (listen_fd_out)
        *listen_fd_out = fd;
    return port;
}

static void ut_probe_tcp_hang_port_stop(int listen_fd)
{
    if (listen_fd >= 0)
        close(listen_fd);
}

static int ut_probe_closed_port(void)
{
    int fd;
    struct sockaddr_in addr;
    socklen_t alen = sizeof(addr);
    int port;

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return 1;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return 1;
    }
    if (getsockname(fd, (struct sockaddr *)&addr, &alen) < 0) {
        close(fd);
        return 1;
    }
    port = ntohs(addr.sin_port);
    close(fd);
    return port > 0 ? port : 1;
}

void test_probe_oneshot_cleanup()
{
    json_error_t error;
    alligator_ht *saved_agg = ac->aggregators;
    json_t *jdns;
    json_t *jdns_tcp;
    json_t *jws;
    json_t *jws_sync;
    json_t *dns_root;
    host_aggregator_info *hi;
    context_arg *dcarg;
    context_arg *found;
    context_arg prcarg;
    http_reply_data pr;
    string *resp;
    char uri[256];
    char url[128];
    int port;
    int i;

    if (!ac->probe)
        ac->probe = alligator_ht_init(NULL);
    if (!ac->aggregators)
        ac->aggregators = alligator_ht_init(NULL);
    if (!ac->resolver)
        ac->resolver = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->probe);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, get_rrtype_by_str(NULL));

    hi = parse_url("udp://127.0.0.1:53", strlen("udp://127.0.0.1:53"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    dns_root = json_object();
    json_object_set_new(dns_root, "resolve", json_string("example.com"));
    json_object_set_new(dns_root, "type", json_string("aaaa"));
    dcarg = context_arg_json_fill(dns_root, hi, dns_handler, "dns_handler", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
    json_decref(dns_root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dcarg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "aaaa", dcarg->rrtype);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DNS_TYPE_AAAA, get_rrtype_by_str(dcarg->rrtype));
    carg_free(dcarg);
    url_free(hi);

    port = ut_probe_closed_port();
    snprintf(url, sizeof(url),
        "{\"name\":\"ut-probe-dns-once\",\"prober\":\"dns\",\"url\":\"udp://127.0.0.1:%d\",\"type\":\"a\",\"timeout\":\"200ms\"}",
        port);
    jdns = json_loads(url, 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdns);
    probe_push_json(jdns);

    memset(&prcarg, 0, sizeof(prcarg));
    prcarg.loop = ac->loop;
    memset(&pr, 0, sizeof(pr));
    snprintf(uri, sizeof(uri), "/probe?module=ut-probe-dns-once&target=example.com");
    pr.uri = uri;
    pr.uri_size = strlen(uri);
    resp = string_new();
    probe_router(resp, &pr, &prcarg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "200 OK") != NULL);
    string_free(resp);

    found = ut_probe_aggregator_prefix("probe:ut-probe-dns-once:");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, found);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, found->context_ttl != 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "A", found->rrtype);

    for (i = 0; i < 2000 && ut_probe_aggregator_prefix("probe:ut-probe-dns-once:"); i++)
        ut_probe_drain_loop(1);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        ut_probe_aggregator_prefix("probe:ut-probe-dns-once:"));

    {
        int64_t ps = -1;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            ut_grpc_metric_value("default", "probe_success", NULL, NULL, &ps));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)ps);
    }

    probe_del_json(jdns);
    json_decref(jdns);

    {
        int hang_fd = -1;
        int hang_port;

        hang_port = ut_probe_tcp_hang_port(&hang_fd);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hang_port > 0);
        snprintf(url, sizeof(url),
            "{\"name\":\"ut-probe-dns-tcp-once\",\"prober\":\"dns\",\"url\":\"tcp://127.0.0.1:%d\",\"type\":\"a\",\"timeout\":\"200ms\"}",
            hang_port);
        jdns_tcp = json_loads(url, 0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdns_tcp);
        probe_push_json(jdns_tcp);

        memset(&prcarg, 0, sizeof(prcarg));
        prcarg.loop = ac->loop;
        memset(&pr, 0, sizeof(pr));
        snprintf(uri, sizeof(uri), "/probe?module=ut-probe-dns-tcp-once&target=example.com");
        pr.uri = uri;
        pr.uri_size = strlen(uri);
        resp = string_new();
        probe_router(resp, &pr, &prcarg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "200 OK") != NULL);
        string_free(resp);

        for (i = 0; i < 2000 && ut_probe_aggregator_prefix("probe:ut-probe-dns-tcp-once:"); i++)
            ut_probe_drain_loop(1);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
            ut_probe_aggregator_prefix("probe:ut-probe-dns-tcp-once:"));

        {
            int64_t ps_tcp = -1;
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                ut_grpc_metric_value("default", "probe_success", "module", "ut-probe-dns-tcp-once", &ps_tcp));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)ps_tcp);
        }

        probe_del_json(jdns_tcp);
        json_decref(jdns_tcp);
        ut_probe_tcp_hang_port_stop(hang_fd);
        ut_probe_drain_loop(20);
    }

    port = ut_probe_closed_port();
    snprintf(url, sizeof(url),
        "{\"name\":\"ut-probe-ws-once\",\"prober\":\"websocket\",\"timeout\":\"200ms\"}");
    jws = json_loads(url, 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jws);
    probe_push_json(jws);

    memset(&prcarg, 0, sizeof(prcarg));
    prcarg.loop = ac->loop;
    memset(&pr, 0, sizeof(pr));
    snprintf(uri, sizeof(uri), "/probe?module=ut-probe-ws-once&target=127.0.0.1:%d/health", port);
    pr.uri = uri;
    pr.uri_size = strlen(uri);
    resp = string_new();
    probe_router(resp, &pr, &prcarg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "200 OK") != NULL);
    string_free(resp);

    found = ut_probe_aggregator_prefix("probe:ut-probe-ws-once:");
    if (found)
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, found->context_ttl != 0);

    for (i = 0; i < 2000 && ut_probe_aggregator_prefix("probe:ut-probe-ws-once:"); i++)
        ut_probe_drain_loop(1);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        ut_probe_aggregator_prefix("probe:ut-probe-ws-once:"));

    probe_del_json(jws);
    json_decref(jws);

    snprintf(url, sizeof(url),
        "{\"name\":\"ut-probe-ws-sync-fail\",\"prober\":\"websocket\",\"timeout\":\"200ms\"}");
    jws_sync = json_loads(url, 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jws_sync);
    probe_push_json(jws_sync);

    memset(&prcarg, 0, sizeof(prcarg));
    prcarg.loop = ac->loop;
    memset(&pr, 0, sizeof(pr));
    snprintf(uri, sizeof(uri), "/probe?module=ut-probe-ws-sync-fail&target=127.0.0.1:0/health");
    pr.uri = uri;
    pr.uri_size = strlen(uri);
    resp = string_new();
    probe_router(resp, &pr, &prcarg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "200 OK") != NULL);
    string_free(resp);

    for (i = 0; i < 2000 && ut_probe_aggregator_prefix("probe:ut-probe-ws-sync-fail:"); i++)
        ut_probe_drain_loop(1);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        ut_probe_aggregator_prefix("probe:ut-probe-ws-sync-fail:"));

    probe_del_json(jws_sync);
    json_decref(jws_sync);

    {
        resolver_data rd = {0};
        host_aggregator_info *rhi;
        resolver_data *old_srv_resolver[255] = {0};
        uint8_t old_resolver_size = ac->resolver_size;
        host_aggregator_info *thi;
        context_arg *tcarg;
        context_arg *ephemeral;
        r_time now = setrtime();

        for (uint16_t ri = 0; ri < 255; ++ri)
            old_srv_resolver[ri] = ac->srv_resolver[ri];

        rhi = calloc(1, sizeof(*rhi));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rhi);
        rhi->host = strdup("127.0.0.1");
        rhi->url = strdup("udp://127.0.0.1:53");
        rhi->transport_string = strdup("udp");
        snprintf(rhi->port, sizeof(rhi->port), "53");
        rd.hi = rhi;
        ac->srv_resolver[0] = &rd;
        ac->resolver_size = 1;

        thi = parse_url("tcp://needs-dns.example:80/", strlen("tcp://needs-dns.example:80/"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, thi);
        tcarg = context_arg_json_fill(NULL, thi, blackbox_null, "blackbox_null", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcarg);
        tcarg->context_ttl = now.sec;
        tcarg->key = strdup("probe:ut-http-dns-parent:tcp://needs-dns.example:80/");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcarg->key);
        ephemeral = aggregator_push_addr_strtype(tcarg, "needs-dns.example", "A", DNS_CLASS_IN);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ephemeral);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(ephemeral->key, "probe:ut-http-dns-parent") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ephemeral->resolver_ephemeral == 0);
        uv_timer_stop(&ephemeral->resolver_timer);
        resolver_del(ephemeral);
        carg_free(tcarg);
        url_free(thi);
        free(rhi->host);
        free(rhi->url);
        free(rhi->transport_string);
        free(rhi);

        for (uint16_t ri = 0; ri < 255; ++ri)
            ac->srv_resolver[ri] = old_srv_resolver[ri];
        ac->resolver_size = old_resolver_size;
        ut_probe_drain_loop(20);
    }

    {
        host_aggregator_info *whi;
        context_arg *wcarg;
        char wurl[64];

        port = ut_probe_closed_port();
        snprintf(wurl, sizeof(wurl), "ws://127.0.0.1:%d/health", port);
        whi = parse_url(wurl, strlen(wurl));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, whi);
        wcarg = context_arg_json_fill(NULL, whi, blackbox_null, "blackbox_null", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 0, NULL, 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wcarg);
        wcarg->period = 50;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, smart_aggregator(wcarg));
        ut_probe_drain_loop(20);
        found = alligator_ht_search(ac->aggregators, aggregator_compare, wcarg->key,
            tommy_strhash_u32(0, wcarg->key));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, found);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, found->context_ttl);
        found->remove_from_hash = 1;
        smart_aggregator_del(found);
        ut_probe_drain_loop(20);
        url_free(whi);
    }

    if (ac->aggregators != saved_agg) {
        alligator_ht_done(ac->aggregators);
        free(ac->aggregators);
        ac->aggregators = saved_agg;
    }
}

void test_match_rules_hash_paths()
{
    match_rules *mr = calloc(1, sizeof(*mr));
    mr->hash = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mr->hash);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, match_mapper(mr, "any", strlen("any"), "n"));

    match_push(mr, "postgres", strlen("postgres"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, alligator_ht_count(mr->hash));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, match_mapper(mr, "postgres", strlen("postgres"), "n"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, match_mapper(mr, "mysql", strlen("mysql"), "n"));

    match_del(mr, "postgres", strlen("postgres"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, alligator_ht_count(mr->hash));

    match_free(mr);
}

void test_http_common_helpers()
{
    char *encbuf = malloc(128);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, encbuf);
    uint64_t enclen = urlencode(encbuf, 128, "a b+c/=", strlen("a b+c/="));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 15, enclen);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "a%20b%2bc%2f%3d", encbuf);
    free(encbuf);

    alligator_ht *args = http_get_args("/x?foo=bar&x=10%2f20&plus=a+b", strlen("/x?foo=bar&x=10%2f20&plus=a+b"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, args);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "bar", http_get_param(args, "foo"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "10/20", http_get_param(args, "x"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "a b", http_get_param(args, "plus"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, http_get_param(args, "none") != NULL);
    http_args_free(args);

    args = http_get_args(NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, args);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, alligator_ht_count(args));
    http_args_free(args);

    args = http_get_args("/x?foo=1&foo=2&bar=3", strlen("/x?foo=1&foo=2&bar=3"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, args);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "1", http_get_param(args, "foo"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "3", http_get_param(args, "bar"));
    http_args_free(args);

    string *body = string_init(32);
    string_cat(body, "{\"ok\":1}", strlen("{\"ok\":1}"));
    char *req = gen_http_query(
        HTTP_POST,
        "/api",
        "v1",
        "example.org",
        "ut-agent",
        "YWJj",
        "1.1",
        NULL,
        NULL,
        body
    );
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "POST /apiv1 HTTP/1.1\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "User-Agent: ut-agent\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "Host: example.org\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "Authorization: Basic YWJj\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "{\"ok\":1}") != NULL);
    free(req);
    string_free(body);

    req = gen_http_query(HTTP_GET, "/", "metrics", "/tmp/socket", "ua", NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "GET /metrics HTTP/1.0\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "Host: localhost\r\n") != NULL);
    free(req);

    req = gen_http_query(HTTP_HEAD, "/", NULL, "example.org", "ua", NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "HEAD / HTTP/") != NULL);
    free(req);
    req = gen_http_query(HTTP_PATCH, "/", NULL, "example.org", "ua", NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "PATCH / HTTP/") != NULL);
    free(req);
    req = gen_http_query(HTTP_DELETE, "/", NULL, "example.org", "ua", NULL, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "DELETE / HTTP/") != NULL);
    free(req);

    alligator_ht *env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    env_struct_push_alloc(env, "X-Test", "yes");
    req = gen_http_query(HTTP_GET, "/", "p", "example.org", "ua2", NULL, "1.1", env, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "X-Test: yes\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req, "HTTP/1.1\r\n") != NULL);
    free(req);
    env_free(env);
}

void test_config_hashfunc_serialization()
{
    ac->metrictree_hashfunc = murmurhash;
    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "murmur", json_string_value(json_object_get(root, "metrictree_hashfunc")));
    json_decref(root);

    ac->metrictree_hashfunc = crc32;
    root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "crc32", json_string_value(json_object_get(root, "metrictree_hashfunc")));
    json_decref(root);

    ac->metrictree_hashfunc = xxh3_run;
    root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "XXH3", json_string_value(json_object_get(root, "metrictree_hashfunc")));
    json_decref(root);

    ac->metrictree_hashfunc = alligator_ht_strhash;
}

void test_config_system_serialization_paths()
{
    ac->system_base = 1;
    ac->system_disk = 1;
    ac->system_network = 1;
    ac->system_firewall = 1;
    ac->system_ipset_entries = 1;
    ac->system_packages = 1;
    ac->system_services = 1;
    ac->system_process = 1;
    ac->system_cpuavg = 1;
    ac->system_sysfs = "/sys-ut";
    ac->system_procfs = "/proc-ut";
    ac->system_rundir = "/run-ut";
    ac->system_usrdir = "/usr-ut";
    ac->system_etcdir = "/etc-ut";

    unsetenv("UV_THREADPOOL_SIZE");
    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "base"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "disk"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "network"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "packages"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "services"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "process"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "cpuavg"));

    json_t *fw = json_object_get(system, "firewall");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fw);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "entries", json_string_value(json_object_get(fw, "ipset")));

    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/sys-ut", json_string_value(json_object_get(system, "sysfs")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/proc-ut", json_string_value(json_object_get(system, "procfs")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/run-ut", json_string_value(json_object_get(system, "rundir")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/usr-ut", json_string_value(json_object_get(system, "usrdir")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/etc-ut", json_string_value(json_object_get(system, "etcdir")));

    /* default worker count path when env is not set */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, json_integer_value(json_object_get(root, "workers")));
    json_decref(root);

    ac->system_base = 0;
    ac->system_disk = 0;
    ac->system_network = 0;
    ac->system_firewall = 0;
    ac->system_ipset_entries = 0;
    ac->system_packages = 0;
    ac->system_services = 0;
    ac->system_process = 0;
    ac->system_cpuavg = 0;
    ac->system_sysfs = NULL;
    ac->system_procfs = NULL;
    ac->system_rundir = NULL;
    ac->system_usrdir = NULL;
    ac->system_etcdir = NULL;
}

void test_env_struct_helper_paths()
{
    alligator_ht *env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);

    env_struct_push_alloc(env, "K1", "V1");
    env_struct_push_alloc(env, "K1", "V2"); /* duplicate key ignored */
    env_struct_push_alloc(env, "K2", "V2");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(env));

    json_t *dump = env_struct_dump(env);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dump);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "V1", json_string_value(json_object_get(dump, "K1")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "V2", json_string_value(json_object_get(dump, "K2")));
    json_decref(dump);

    alligator_ht *dup = env_struct_duplicate(env);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(dup));
    env_free(dup);

    json_t *root = json_object();
    json_t *jenv = json_object();
    json_array_object_insert(jenv, "A", json_string("1"));
    json_array_object_insert(jenv, "B", json_string("2"));
    json_array_object_insert(root, "env", jenv);
    alligator_ht *parsed = env_struct_parser(root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, parsed);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, alligator_ht_count(parsed));
    env_free(parsed);
    json_decref(root);

    env_free(env);
}

void test_entrypoint_key_and_parse_add_label()
{
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        entrypoint_key_match_transport("tcp:0:0.0.0.0:19101", "tcp", "0.0.0.0", 19101));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        entrypoint_key_match_transport("tcp:3:127.0.0.1:8080", "tcp", "127.0.0.1", 8080));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        entrypoint_key_match_transport("tcp:0:0.0.0.0:19101", "tcp", "127.0.0.1", 19101));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        entrypoint_key_match_transport("udp:2:10.0.0.1:53", "udp", "10.0.0.1", 53));

    context_arg *carg = calloc(1, sizeof(*carg));
    json_t *root = json_object();
    parse_add_label(carg, root);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->labels);
    json_decref(root);
    free(carg);
}

void test_hash_and_rtime_helpers()
{
    const char *s = "alligator";
    uint64_t m1 = murmurhash(s, strlen(s), 0);
    uint64_t m2 = murmurhash_get(s);
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, m1, m2);

    uint64_t c1 = crc32(s, strlen(s), 0);
    uint64_t c2 = crc32_get(s);
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, c1, c2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, c1 != 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, crc32("", 0, 0));

    /* keep deltas within signed 32-bit math used in implementation */
    r_time t1 = {1, 100};
    r_time t2 = {2, 200};
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1000000100ULL, getrtime_ns(t1, t2));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1000000ULL, getrtime_mcs(t1, t2, 0));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1000ULL, getrtime_ms(t1, t2));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 2000ULL, getrtime_now_ms(t2));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, getrtime_sec_float(t2, t1) > 0.9);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, getrtime_msec_float(t2, t1) >= 1000.0);
}

void test_config_serializer_edge_paths()
{
    int saved_log_level = ac->log_level;
    ac->log_level = 9999;
    ac->metrictree_hashfunc = alligator_ht_strhash;
    unsetenv("UV_THREADPOOL_SIZE");

    json_t *root = json_object();
    config_global_get(root);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9999, json_integer_value(json_object_get(root, "log_level")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "lookup3", json_string_value(json_object_get(root, "metrictree_hashfunc")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, json_integer_value(json_object_get(root, "workers")));
    json_decref(root);

    setenv("UV_THREADPOOL_SIZE", "0", 1);
    root = json_object();
    config_global_get(root);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_integer_value(json_object_get(root, "workers")));
    json_decref(root);
    unsetenv("UV_THREADPOOL_SIZE");

    ac->system_firewall = 1;
    ac->system_ipset_entries = 0;
    ac->system_ipset = 1;
    root = json_object();
    system_config_get(root);
    json_t *system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    json_t *fw = json_object_get(system, "firewall");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fw);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(fw, "ipset")));
    json_decref(root);
    ac->system_firewall = 0;
    ac->system_ipset = 0;

    struct {
        void *arg;
        json_t *dst;
    } cgarg = {0};
    cgarg.arg = "process";
    cgarg.dst = json_object();
    match_string ms1 = {.s = "nginx", .count = 1};
    match_string ms2 = {.s = "redis", .count = 1};
    system_mapper_generate_conf(&cgarg, &ms1);
    system_mapper_generate_conf(&cgarg, &ms2);
    system = json_object_get(cgarg.dst, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    json_t *process = json_object_get(system, "process");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, process);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(process));
    json_decref(cgarg.dst);

    pidfile_node n2 = {.pidfile = "/tmp/cgroup.slice", .type = 1, .next = NULL};
    pidfile_node n1 = {.pidfile = "/tmp/alligator.pid", .type = 0, .next = &n2};
    pidfile_list plist = {.head = &n1, .tail = &n2};
    pidfile_list *old_plist = ac->system_pidfile;
    ac->system_pidfile = &plist;

    root = json_object();
    system_pidfile_generate_conf(root);
    system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    json_t *pidfile = json_object_get(system, "pidfile");
    json_t *cgroup = json_object_get(system, "cgroup");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pidfile);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cgroup);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/alligator.pid", json_string_value(json_array_get(pidfile, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/cgroup.slice", json_string_value(json_array_get(cgroup, 0)));
    json_decref(root);

    ac->system_pidfile = old_plist;
    ac->log_level = saved_log_level;
}

void test_config_generators_batch()
{
    json_t *dst = json_object();

    lang_options lo1 = {0};
    lo1.key = "so_test";
    lo1.lang = "so";
    lo1.method = "run";
    lo1.arg = "safe-arg";
    lo1.file = "/tmp/script.txt";
    lo1.module = "mod1";
    lo1.query = "sum(metric)";
    lo1.log_level = L_INFO;
    lo1.serializer = METRIC_SERIALIZER_DSV;
    lo1.conf = 1;
    lang_generate_conf(dst, &lo1);

    lang_options lo2 = {0};
    lo2.key = "so_hidden";
    lo2.lang = "so";
    lo2.hidden_arg = 1;
    lo2.arg = "should-not-be-exported";
    lo2.serializer = 999;
    lang_generate_conf(dst, &lo2);

    json_t *lang = json_object_get(dst, "lang");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lang);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(lang));
    json_t *lang0 = json_array_get(lang, 0);
    json_t *lang1 = json_array_get(lang, 1);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "so_test", json_string_value(json_object_get(lang0, "key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dsv", json_string_value(json_object_get(lang0, "serializer")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(lang0, "conf")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_true(json_object_get(lang1, "hidden_arg")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(lang1, "arg") != NULL);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "none", json_string_value(json_object_get(lang1, "serializer")));

    action_node an = {0};
    an.expr = "up == 0";
    an.name = "alert_web";
    an.ns = "prod";
    an.follow_redirects = 1;
    an.dry_run = 1;
    an.serializer = METRIC_SERIALIZER_INFLUXDB;
    an.tls_cert_file = "/secrets/tls.crt";
    an.tls_key_file = "/secrets/tls.key";
    an.tls_ca_file = "/secrets/ca.crt";
    an.tls_verify = 0;
    an.tls_verify_defined = 1;
    action_generate_conf(dst, &an);

    json_t *action = json_object_get(dst, "action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(action));
    json_t *action0 = json_array_get(action, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "alert_web", json_string_value(json_object_get(action0, "name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "influxdb", json_string_value(json_object_get(action0, "serializer")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_true(json_object_get(action0, "dry_run")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", json_string_value(json_object_get(action0, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", json_string_value(json_object_get(action0, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", json_string_value(json_object_get(action0, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "off", json_string_value(json_object_get(action0, "tls_verify")));

    probe_node pn = {0};
    char *statuses[] = {"200", "302"};
    pn.name = "http_probe";
    pn.source_ip_address = "127.0.0.2";
    pn.body = "ok";
    pn.prober_str = "http";
    pn.http_proxy_url = "http://proxy.local:3128";
    pn.ca_file = "/tmp/ca.pem";
    pn.cert_file = "/tmp/cert.pem";
    pn.key_file = "/tmp/key.pem";
    pn.server_name = "example.org";
    pn.follow_redirects = 1;
    pn.tls_verify = 1;
    pn.timeout = 2500;
    pn.tls = 1;
    pn.loop = 3;
    pn.percent_success = 99.5;
    pn.method = HTTP_POST;
    pn.valid_status_codes = statuses;
    pn.valid_status_codes_size = 2;
    probe_generate_conf(dst, &pn);

    json_t *probe = json_object_get(dst, "probe");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(probe));
    json_t *probe0 = json_array_get(probe, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "POST", json_string_value(json_object_get(probe0, "method")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(probe0, "tls")));
    json_t *valid_status_codes = json_object_get(probe0, "valid_status_codes");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, valid_status_codes);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(valid_status_codes));

    module_t mod = {0};
    mod.key = "soext";
    mod.path = "/tmp/soext.so";
    modules_generate_conf(dst, &mod);
    json_t *modules = json_object_get(dst, "modules");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, modules);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/soext.so", json_string_value(json_object_get(modules, "soext")));

    userprocess_node up = {0};
    up.name = "nginx";
    userprocess_generate_conf(dst, &up);
    groupprocess_generate_conf(dst, &up);
    json_t *system = json_object_get(dst, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    json_t *userprocess = json_object_get(system, "userprocess");
    json_t *groupprocess = json_object_get(system, "groupprocess");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, userprocess);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, groupprocess);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nginx", json_string_value(json_array_get(userprocess, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nginx", json_string_value(json_array_get(groupprocess, 0)));

    sysctl_node sc = {0};
    sc.name = "vm.max_map_count";
    sysctl_generate_conf(dst, &sc);
    json_t *sysctl = json_object_get(system, "sysctl");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sysctl);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "vm.max_map_count", json_string_value(json_array_get(sysctl, 0)));

    query_node qn = {0};
    qn.expr = "sum(rate(http_requests_total[5m]))";
    qn.make = "http_qps";
    qn.action = "store";
    qn.ns = "prod";
    qn.datasource = "prometheus";
    query_node_generate_conf(dst, &qn);
    json_t *query = json_object_get(dst, "query");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, query);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(query));
    json_t *query0 = json_array_get(query, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http_qps", json_string_value(json_object_get(query0, "make")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prometheus", json_string_value(json_object_get(query0, "datasource")));

    json_decref(dst);
}

void test_config_generators_batch2()
{
    json_t *dst = json_object();

    labels_container lc = {0};
    lc.name = "service";
    lc.key = "api";
    labels_kv_deserialize(dst, &lc);
    json_t *add_label = json_object_get(dst, "add_label");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "api", json_string_value(json_object_get(add_label, "service")));

    env_struct es = {0};
    es.k = "K_ENV";
    es.v = "V_ENV";
    env_struct_conf_deserialize(dst, &es);
    json_t *env = json_object_get(dst, "env");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "V_ENV", json_string_value(json_object_get(env, "K_ENV")));
    json_decref(dst);

    dst = json_object();
    context_arg carg = {0};
    char *pquery_arr[] = {"$.a", "$.b"};
    carg.url = "https://user:pass@example.org/metrics";
    carg.parser_name = "json";
    carg.follow_redirects = 1;
    carg.period = 7;
    carg.pquery = pquery_arr;
    carg.pquery_size = 2;
    aggregator_generate_conf(dst, &carg);
    json_t *aggregate = json_object_get(dst, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate));
    json_t *agg0 = json_array_get(aggregate, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "https://*******@example.org/metrics", json_string_value(json_object_get(agg0, "url")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(agg0, "follow_redirects")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, json_integer_value(json_object_get(agg0, "period")));
    json_t *pquery = json_object_get(agg0, "pquery");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pquery);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(pquery));
    json_decref(dst);

    dst = json_object();
    x509_fs_t xfs = {0};
    xfs.path = "/etc/ssl/certs";
    xfs.name = "certscan";
    xfs.match = string_tokens_new();
    string_tokens_push_dupn(xfs.match, "crt", 3);
    string_tokens_push_dupn(xfs.match, "pem", 3);
    fs_x509_generate_conf(dst, &xfs);
    json_t *x509 = json_object_get(dst, "x509");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, x509);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(x509));
    json_t *x0 = json_array_get(x509, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/etc/ssl/certs", json_string_value(json_object_get(x0, "path")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "certscan", json_string_value(json_object_get(x0, "name")));
    string_tokens_free(xfs.match);
    json_decref(dst);

    dst = json_object();
    cluster_server_oplog servers[2] = {{0}};
    servers[0].name = "srv-a";
    servers[0].is_me = 1;
    servers[1].name = "srv-b";
    servers[1].is_me = 0;
    cluster_node cn = {0};
    cn.name = "main";
    cn.servers = servers;
    cn.servers_size = 2;
    cn.replica_factor = 2;
    cluster_generate_conf(dst, &cn);
    json_t *cluster = json_object_get(dst, "cluster");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cluster);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "main", json_string_value(json_object_get(cluster, "name")));
    json_t *srv = json_object_get(cluster, "servers");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, srv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(srv));
    json_decref(dst);

    dst = json_object();
    context_arg ep = {0};
    ep.ttl = 15;
    ep.pingloop = 9;
    ep.threads = 3;
    ep.api_enable = 1;
    ep.key = "ep1";
    ep.cluster = "main";
    ep.instance = "node-a";
    ep.lang = "en";
    ep.metric_aggregation = ENTRYPOINT_AGGREGATION_COUNT;
    entrypoints_generate_conf(dst, &ep);
    json_t *entrypoint = json_object_get(dst, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(entrypoint));
    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "count", json_string_value(json_object_get(ep0, "metric_aggregation")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 15, json_integer_value(json_object_get(ep0, "ttl")));
    json_decref(dst);

    resolver_data rdata = {0};
    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("8.8.8.8");
    hi->url = strdup("udp://8.8.8.8:53");
    hi->user = strdup("");
    hi->transport_string = strdup("udp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->url);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->user);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->transport_string);
    snprintf(hi->port, sizeof(hi->port), "%s", "53");
    rdata.hi = hi;

    resolver_data *old_srv_resolver[255] = {0};
    uint8_t old_resolver_size = ac->resolver_size;
    for (uint16_t i = 0; i < 255; ++i) {
        old_srv_resolver[i] = ac->srv_resolver[i];
    }
    ac->srv_resolver[0] = &rdata;
    ac->resolver_size = 1;

    dst = json_object();
    resolver_generate_conf(dst);
    json_t *resolver = json_object_get(dst, "resolver");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resolver);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(resolver));
    json_t *rs0 = json_array_get(resolver, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8.8.8.8", json_string_value(json_object_get(rs0, "host")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "udp", json_string_value(json_object_get(rs0, "transport")));
    json_decref(dst);

    for (uint16_t i = 0; i < 255; ++i) {
        ac->srv_resolver[i] = old_srv_resolver[i];
    }
    ac->resolver_size = old_resolver_size;
    free(hi->host);
    free(hi->url);
    free(hi->user);
    free(hi->transport_string);
    free(hi);
}

void test_config_generators_serializer_matrix()
{
    json_t *dst = json_object();

    /* lang serializer matrix */
    lang_options lo = {0};
    lo.key = "lang-json";
    lo.serializer = METRIC_SERIALIZER_JSON;
    lang_generate_conf(dst, &lo);
    lo.key = "lang-openmetrics";
    lo.serializer = METRIC_SERIALIZER_OPENMETRICS;
    lang_generate_conf(dst, &lo);
    lo.key = "lang-unknown";
    lo.serializer = 12345;
    lang_generate_conf(dst, &lo);
    json_t *lang = json_object_get(dst, "lang");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lang);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "json", json_string_value(json_object_get(json_array_get(lang, 0), "serializer")));
    /* serializer=0 (OPENMETRICS) does not enter `if (lo->serializer)` branch */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(json_array_get(lang, 1), "serializer") != NULL);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "none", json_string_value(json_object_get(json_array_get(lang, 2), "serializer")));

    /* action serializer matrix */
    const int serializers[] = {
        METRIC_SERIALIZER_JSON, METRIC_SERIALIZER_OTLP, METRIC_SERIALIZER_OTLP_PROTOBUF,
        METRIC_SERIALIZER_OTLP_GRPC,
        METRIC_SERIALIZER_OPENMETRICS, METRIC_SERIALIZER_CLICKHOUSE, METRIC_SERIALIZER_ELASTICSEARCH,
        METRIC_SERIALIZER_DSV, METRIC_SERIALIZER_CARBON2, METRIC_SERIALIZER_GRAPHITE,
        METRIC_SERIALIZER_STATSD, METRIC_SERIALIZER_DOGSTATSD, METRIC_SERIALIZER_DYNATRACE,
        METRIC_SERIALIZER_INFLUXDB, METRIC_SERIALIZER_PG, METRIC_SERIALIZER_CASSANDRA, 9999
    };
    const char *expected[] = {
        "json", "otlp", "otlp_protobuf", "otlp_grpc",
        "openmetrics", "clickhouse", "elasticsearch",
        "dsv", "carbon2", "graphite",
        "statsd", "dogstatsd", "dynatrace",
        "influxdb", "postgresql", "cassandra", "none"
    };

    for (size_t i = 0; i < sizeof(serializers) / sizeof(serializers[0]); ++i) {
        action_node an = {0};
        an.name = "matrix";
        an.serializer = serializers[i];
        action_generate_conf(dst, &an);
    }

    json_t *action = json_object_get(dst, "action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)(sizeof(serializers) / sizeof(serializers[0])), json_array_size(action));
    for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        json_t *a = json_array_get(action, i);
        if (serializers[i] == METRIC_SERIALIZER_OPENMETRICS) {
            /* serializer=0 is skipped by current implementation */
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(a, "serializer") != NULL);
        } else {
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, (char*)expected[i], json_string_value(json_object_get(a, "serializer")));
        }
    }

    /* probe method fallback branch */
    probe_node pn = {0};
    pn.name = "probe-none";
    pn.method = 77;
    probe_generate_conf(dst, &pn);
    json_t *probe = json_object_get(dst, "probe");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "none", json_string_value(json_object_get(json_array_get(probe, 0), "method")));

    /* no-op branches: query_generate_conf(NULL hash) and resolver_generate_conf(size=0) */
    query_ds qds = {0};
    qds.hash = NULL;
    query_generate_conf(dst, &qds);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(dst, "query") != NULL);

    resolver_data *old_srv_resolver[255] = {0};
    uint8_t old_resolver_size = ac->resolver_size;
    for (uint16_t i = 0; i < 255; ++i) {
        old_srv_resolver[i] = ac->srv_resolver[i];
    }
    ac->resolver_size = 0;
    resolver_generate_conf(dst);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(dst, "resolver") != NULL);
    for (uint16_t i = 0; i < 255; ++i) {
        ac->srv_resolver[i] = old_srv_resolver[i];
    }
    ac->resolver_size = old_resolver_size;

    json_decref(dst);
}

void test_config_generators_more_edges()
{
    json_t *dst = json_object();

    /* puppeteer: valid JSON value and invalid JSON fallback */
    puppeteer_node pn = {0};
    pn.url = string_init_dupn("https://example.org", strlen("https://example.org"));
    pn.value = "{\"headers\":{\"X\":1}}";
    puppeteer_generate_conf(dst, &pn);
    json_t *puppeteer = json_object_get(dst, "puppeteer");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, puppeteer);
    json_t *u1 = json_object_get(puppeteer, "https://example.org");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, u1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(u1, "headers"));

    puppeteer_node pn2 = {0};
    pn2.url = string_init_dupn("https://fallback.local", strlen("https://fallback.local"));
    pn2.value = "{broken-json";
    puppeteer_generate_conf(dst, &pn2);
    json_t *u2 = json_object_get(puppeteer, "https://fallback.local");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, u2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_size(u2));
    string_free(pn.url);
    string_free(pn2.url);

    /* modules: ignore entries without full key/path */
    module_t m1 = {0};
    m1.key = "ok";
    m1.path = "/tmp/ok.so";
    modules_generate_conf(dst, &m1);
    module_t m2 = {0};
    m2.key = "missing-path";
    modules_generate_conf(dst, &m2);
    module_t m3 = {0};
    m3.path = "/tmp/missing-key.so";
    modules_generate_conf(dst, &m3);
    json_t *modules = json_object_get(dst, "modules");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, modules);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_object_size(modules));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ok.so", json_string_value(json_object_get(modules, "ok")));

    /* query field serializer helper */
    query_field qf = {0};
    qf.field = "latency_p99";
    json_t *field = json_array();
    query_node_generate_field_conf(field, &qf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(field));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "latency_p99", json_string_value(json_array_get(field, 0)));
    json_decref(field);

    json_decref(dst);
}

void test_config_query_and_x509_branches()
{
    json_t *dst = json_object();

    /* qf_hash branch in query_node_generate_conf */
    alligator_ht *qh = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qh);
    query_field *qf = calloc(1, sizeof(*qf));
    qf->field = "status";
    alligator_ht_insert(qh, &qf->node, qf, alligator_ht_strhash(qf->field, strlen(qf->field), 0));

    query_node qn = {0};
    qn.make = "with_fields";
    qn.qf_hash = qh;
    query_node_generate_conf(dst, &qn);

    json_t *query = json_object_get(dst, "query");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, query);
    json_t *q0 = json_array_get(query, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q0);
    json_t *fields = json_object_get(q0, "field");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fields);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(fields));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "status", json_string_value(json_array_get(fields, 0)));

    alligator_ht_done(qh);
    free(qh);
    free(qf);
    json_decref(dst);

    /* x509 match branch behavior */
    dst = json_object();
    x509_fs_t xfs = {0};
    xfs.path = "/x509/path";
    xfs.match = string_tokens_new();
    string_tokens_push_dupn(xfs.match, "crt", 3);
    fs_x509_generate_conf(dst, &xfs);
    json_t *x509 = json_object_get(dst, "x509");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, x509);
    json_t *x0 = json_array_get(x509, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, x0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(x0, "match"));
    string_tokens_free(xfs.match);
    json_decref(dst);
}

void test_config_generators_labels_env_branches()
{
    labels_container *lc = calloc(1, sizeof(*lc));
    lc->name = "role";
    lc->key = "backend";
    alligator_ht *labels = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, labels);
    alligator_ht_insert(labels, &lc->node, lc, alligator_ht_strhash(lc->name, strlen(lc->name), 0));

    alligator_ht *env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    env_struct_push_alloc(env, "X-Env", "prod");

    json_t *dst = json_object();

    context_arg carg = {0};
    carg.url = "http://example.org/metrics";
    carg.labels = labels;
    carg.env = env;
    aggregator_generate_conf(dst, &carg);
    json_t *aggregate = json_object_get(dst, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    json_t *agg0 = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg0);
    json_t *add_label = json_object_get(agg0, "add_label");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "backend", json_string_value(json_object_get(add_label, "role")));
    json_t *jenv = json_object_get(agg0, "env");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jenv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod", json_string_value(json_object_get(jenv, "X-Env")));

    action_node an = {0};
    an.name = "act";
    an.labels = labels;
    action_generate_conf(dst, &an);
    json_t *action = json_object_get(dst, "action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
    json_t *a0 = json_array_get(action, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a0);
    add_label = json_object_get(a0, "add_label");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "backend", json_string_value(json_object_get(add_label, "role")));

    probe_node pn = {0};
    pn.name = "p";
    pn.method = HTTP_GET;
    pn.labels = labels;
    pn.env = env;
    probe_generate_conf(dst, &pn);
    json_t *probe = json_object_get(dst, "probe");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe);
    json_t *p0 = json_array_get(probe, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);
    add_label = json_object_get(p0, "add_label");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "backend", json_string_value(json_object_get(add_label, "role")));
    jenv = json_object_get(p0, "env");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jenv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod", json_string_value(json_object_get(jenv, "X-Env")));

    context_arg ep = {0};
    ep.key = "ep";
    ep.labels = labels;
    ep.env = env;
    entrypoints_generate_conf(dst, &ep);
    json_t *entrypoint = json_object_get(dst, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *e0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, e0);
    add_label = json_object_get(e0, "add_label");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "backend", json_string_value(json_object_get(add_label, "role")));
    jenv = json_object_get(e0, "env");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jenv);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod", json_string_value(json_object_get(jenv, "X-Env")));

    json_decref(dst);
    env_free(env);
    alligator_ht_done(labels);
    free(labels);
    free(lc);
}

void test_config_generators_iteration_paths()
{
    json_t *dst = json_object();

    /* query_generate_conf with populated hash -> iterates and serializes nodes */
    alligator_ht *qhash = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qhash);
    query_node *qn1 = calloc(1, sizeof(*qn1));
    query_node *qn2 = calloc(1, sizeof(*qn2));
    qn1->make = "m1";
    qn1->datasource = "ds1";
    qn2->make = "m2";
    qn2->datasource = "ds2";
    alligator_ht_insert(qhash, &qn1->node, qn1, alligator_ht_strhash("m1", 2, 0));
    alligator_ht_insert(qhash, &qn2->node, qn2, alligator_ht_strhash("m2", 2, 0));

    query_ds qds = {0};
    qds.hash = qhash;
    query_generate_conf(dst, &qds);

    json_t *query = json_object_get(dst, "query");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, query);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(query));

    alligator_ht_done(qhash);
    free(qhash);
    free(qn1);
    free(qn2);
    json_decref(dst);

    /* resolver_generate_conf with two entries */
    resolver_data rd1 = {0}, rd2 = {0};
    host_aggregator_info *hi1 = calloc(1, sizeof(*hi1));
    host_aggregator_info *hi2 = calloc(1, sizeof(*hi2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi2);
    hi1->host = strdup("1.1.1.1");
    hi1->url = strdup("udp://1.1.1.1:53");
    hi1->user = strdup("");
    hi1->transport_string = strdup("udp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi1->host);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi1->url);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi1->user);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi1->transport_string);
    snprintf(hi1->port, sizeof(hi1->port), "%s", "53");
    rd1.hi = hi1;

    hi2->host = strdup("8.8.4.4");
    hi2->url = strdup("tcp://8.8.4.4:53");
    hi2->user = strdup("");
    hi2->transport_string = strdup("tcp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi2->host);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi2->url);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi2->user);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi2->transport_string);
    snprintf(hi2->port, sizeof(hi2->port), "%s", "53");
    rd2.hi = hi2;

    resolver_data *old_srv_resolver[255] = {0};
    uint8_t old_resolver_size = ac->resolver_size;
    for (uint16_t i = 0; i < 255; ++i) {
        old_srv_resolver[i] = ac->srv_resolver[i];
    }
    ac->srv_resolver[0] = &rd1;
    ac->srv_resolver[1] = &rd2;
    ac->resolver_size = 2;

    dst = json_object();
    resolver_generate_conf(dst);
    json_t *resolver = json_object_get(dst, "resolver");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resolver);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(resolver));
    json_decref(dst);

    for (uint16_t i = 0; i < 255; ++i) {
        ac->srv_resolver[i] = old_srv_resolver[i];
    }
    ac->resolver_size = old_resolver_size;
    free(hi1->host);
    free(hi1->url);
    free(hi1->user);
    free(hi1->transport_string);
    free(hi1);
    free(hi2->host);
    free(hi2->url);
    free(hi2->user);
    free(hi2->transport_string);
    free(hi2);

    /* puppeteer branch when value is NULL */
    dst = json_object();
    puppeteer_node pn = {0};
    pn.url = string_init_dupn("https://null-value.local", strlen("https://null-value.local"));
    pn.value = NULL;
    puppeteer_generate_conf(dst, &pn);
    json_t *puppeteer = json_object_get(dst, "puppeteer");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, puppeteer);
    json_t *node = json_object_get(puppeteer, "https://null-value.local");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, node);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_size(node));
    string_free(pn.url);
    json_decref(dst);
}

void test_config_aggregator_and_lang_extra_paths()
{
    json_t *dst = json_object();

    context_arg carg = {0};
    char dns_query[] = "example.org";
    carg.url = "https://user:pass@example.org/path";
    carg.tls_ca_file = "/tmp/ca.crt";
    carg.tls_cert_file = "/tmp/client.crt";
    carg.tls_key_file = "/tmp/client.key";
    carg.tls_server_name = "example.org";
    carg.parser_name = "dns";
    carg.parser_handler = dns_handler;
    carg.data = dns_query;
    carg.key = "agg-key";
    carg.threaded_loop_name = "loop-a";
    carg.log_level = 9999;
    carg.log_level_defined = 1;
    aggregator_generate_conf(dst, &carg);

    json_t *aggregate = json_object_get(dst, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate));
    json_t *a0 = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ca.crt", json_string_value(json_object_get(a0, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/client.crt", json_string_value(json_object_get(a0, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/client.key", json_string_value(json_object_get(a0, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", json_string_value(json_object_get(a0, "tls_server_name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dns", json_string_value(json_object_get(a0, "handler")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", json_string_value(json_object_get(a0, "resolve")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "agg-key", json_string_value(json_object_get(a0, "key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "loop-a", json_string_value(json_object_get(a0, "threaded_loop_name")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9999, json_integer_value(json_object_get(a0, "log_level")));

    lang_options lo = {0};
    lo.key = "lang-log-level-int";
    lo.log_level = 9999;
    lo.log_level_defined = 1;
    lo.serializer = METRIC_SERIALIZER_JSON;
    lang_generate_conf(dst, &lo);
    json_t *lang = json_object_get(dst, "lang");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lang);
    json_t *l0 = json_array_get(lang, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, l0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9999, json_integer_value(json_object_get(l0, "log_level")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "json", json_string_value(json_object_get(l0, "serializer")));

    json_decref(dst);
}

void test_config_generators_additional_scalars()
{
    json_t *dst = json_object();

    cluster_server_oplog servers[2] = {{0}};
    servers[0].name = "node-1";
    servers[0].is_me = 1;
    servers[1].name = "node-2";
    servers[1].is_me = 0;
    cluster_node cn = {0};
    cn.name = "cluster-a";
    cn.servers = servers;
    cn.servers_size = 2;
    cn.size = 100000;
    cn.replica_factor = 3;
    cluster_generate_conf(dst, &cn);
    json_t *cluster = json_object_get(dst, "cluster");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cluster);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, json_integer_value(json_object_get(cluster, "replica_factor")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100000, json_integer_value(json_object_get(cluster, "size")));
    json_t *srv = json_object_get(cluster, "servers");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, srv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(srv));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(json_array_get(srv, 0), "is_me")));

    context_arg ep = {0};
    ep.ttl = 120;
    ep.pingloop = 2;
    ep.threads = 4;
    ep.api_enable = 1;
    ep.key = "entry-a";
    ep.cluster = "cluster-a";
    ep.instance = "inst-a";
    ep.lang = "ru";
    entrypoints_generate_conf(dst, &ep);
    json_t *entrypoint = json_object_get(dst, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *e0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, e0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_integer_value(json_object_get(e0, "pingloop")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, json_integer_value(json_object_get(e0, "threads")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(e0, "api")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "inst-a", json_string_value(json_object_get(e0, "instance")));

    probe_node pn = {0};
    char *statuses[] = {"200", "204", "301"};
    pn.name = "probe-scalar";
    pn.method = HTTP_GET;
    pn.follow_redirects = 1;
    pn.tls_verify = 1;
    pn.timeout = 9000;
    pn.loop = 5;
    pn.percent_success = 97.5;
    pn.valid_status_codes = statuses;
    pn.valid_status_codes_size = 3;
    probe_generate_conf(dst, &pn);
    json_t *probe = json_object_get(dst, "probe");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe);
    json_t *p0 = json_array_get(probe, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "GET", json_string_value(json_object_get(p0, "method")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(p0, "follow_redirects")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_integer_value(json_object_get(p0, "tls_verify")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 9000, json_integer_value(json_object_get(p0, "timeout")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, json_integer_value(json_object_get(p0, "loop")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, json_array_size(json_object_get(p0, "valid_status_codes")));

    resolver_data rd = {0};
    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("9.9.9.9");
    hi->url = strdup("udp://9.9.9.9:5353");
    hi->user = strdup("u");
    hi->transport_string = strdup("udp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->url);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->user);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->transport_string);
    snprintf(hi->port, sizeof(hi->port), "%s", "5353");
    rd.hi = hi;

    resolver_data *old_srv_resolver[255] = {0};
    uint8_t old_resolver_size = ac->resolver_size;
    for (uint16_t i = 0; i < 255; ++i) {
        old_srv_resolver[i] = ac->srv_resolver[i];
    }
    ac->srv_resolver[0] = &rd;
    ac->resolver_size = 1;

    resolver_generate_conf(dst);
    json_t *resolver = json_object_get(dst, "resolver");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resolver);
    json_t *r0 = json_array_get(resolver, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, r0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "5353", json_string_value(json_object_get(r0, "port")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "udp://9.9.9.9:5353", json_string_value(json_object_get(r0, "url")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "u", json_string_value(json_object_get(r0, "user")));

    for (uint16_t i = 0; i < 255; ++i) {
        ac->srv_resolver[i] = old_srv_resolver[i];
    }
    ac->resolver_size = old_resolver_size;
    free(hi->host);
    free(hi->url);
    free(hi->user);
    free(hi->transport_string);
    free(hi);
    json_decref(dst);
}

void test_metricstransform_plain_and_ingest()
{
    /* One plain-to-JSON run per top-level block: a single multi-block string can leave the
     * tokenizer index misaligned between contexts, so metricstransform would be missing on later blocks. */
    const char *frag_ep =
        "entrypoint { tcp 19101; metricstransform { include ut_metric_transform_total match_type strict label source regex '^https?://(example\\.org).*$' replacement '$1'; }; }\n";
    const char *frag_agg =
        "aggregate { json http://127.0.0.1:18080/metrics metricstransform { include ut_metric_transform_total match_type strict label source regex '^https?://(example\\.org).*$' replacement '$1'; }; }\n";
    const char *frag_act =
        "action { name t1 expr exec://true metricstransform { include ut_metric_transform_total match_type strict label source regex '^https?://(example\\.org).*$' replacement '$1'; }; }\n";
    const char *frag_pup =
        "puppeteer { https://example.org metricstransform { include puppeteer_eventSourceResponseStatus match_type strict label source regex '^https?://(example\\.org).*$' replacement '$1'; }; }\n";
    const char *fragments[4] = { frag_ep, frag_agg, frag_act, frag_pup };
    const char *keys[4] = { "entrypoint", "aggregate", "action", "puppeteer" };

    json_error_t error;
    json_t *root = json_object();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    for (int f = 0; f < 4; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        json_object_set(root, keys[f], child);
        json_decref(part);
    }

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(ep0, "metricstransform"));

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    json_t *agg0 = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(agg0, "metricstransform"));

    json_t *action = json_object_get(root, "action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
    json_t *act0 = json_array_get(action, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(act0, "metricstransform"));

    json_t *puppeteer = json_object_get(root, "puppeteer");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, puppeteer);
    json_t *pup0 = json_object_get(puppeteer, "https://example.org");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(pup0, "metricstransform"));

    json_t *mtx_ctxs[4] = { ep0, agg0, act0, pup0 };
    for (int c = 0; c < 4; c++) {
        json_t *mtx = json_object_get(mtx_ctxs[c], "metricstransform");
        json_t *txf0 = json_array_get(json_object_get(mtx, "transforms"), 0);
        json_t *op0 = json_array_get(json_object_get(txf0, "operations"), 0);
        json_t *va0 = json_array_get(json_object_get(op0, "value_actions"), 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(va0, "replacement"));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "$1", json_string_value(json_object_get(va0, "replacement")));
    }

    {
        const char *frag_repl_active =
            "action { name regexpr expr exec://true metricstransform { include ci12312312.memory_usage_cgroup_bytes match_type regexp label type regex '^total$' replacement 'active'; }; }\n";
        string *sx = string_new();
        string_cat(sx, (char *)frag_repl_active, strlen(frag_repl_active));
        char *jsx = config_plain_to_json(sx);
        string_free(sx);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jsx);
        json_t *partx = json_loads(jsx, 0, &error);
        free(jsx);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, partx);
        json_t *ax = json_object_get(partx, "action");
        json_t *ax0 = json_array_get(ax, 0);
        json_t *mtxx = json_object_get(ax0, "metricstransform");
        json_t *tx0 = json_array_get(json_object_get(mtxx, "transforms"), 0);
        json_t *opx = json_array_get(json_object_get(tx0, "operations"), 0);
        json_t *vax = json_array_get(json_object_get(opx, "value_actions"), 0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "active", json_string_value(json_object_get(vax, "replacement")));
        json_decref(partx);
    }

    {
        const char *frag_nl =
            "action { name nl1 expr exec://true metricstransform { include ut_metric_transform_total match_type strict label source new_label src_norm; }; }\n";
        string *sn = string_new();
        string_cat(sn, (char *)frag_nl, strlen(frag_nl));
        char *jsn = config_plain_to_json(sn);
        string_free(sn);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jsn);
        json_t *partn = json_loads(jsn, 0, &error);
        free(jsn);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, partn);
        json_t *an0 = json_array_get(json_object_get(partn, "action"), 0);
        json_t *mtn = json_object_get(an0, "metricstransform");
        json_t *txn = json_array_get(json_object_get(mtn, "transforms"), 0);
        json_t *opn = json_array_get(json_object_get(txn, "operations"), 0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "src_norm", json_string_value(json_object_get(opn, "new_label")));
        char *nk = metric_transform_label_key(
            "ut_metric_transform_total", NULL, "source", "v1", mtn, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nk);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "src_norm", nk);
        free(nk);
        json_decref(partn);
    }

    context_arg carg = {0};
    carg.metricstransform = json_incref(json_object_get(ep0, "metricstransform"));
    carg.namespace = strdup("ut_metricstransform_plain_ns");
    carg.namespace_allocated = 1;
    insert_namespace(carg.namespace, 0, UINT64_MAX);

    int64_t val = 1;
    metric_add_labels("ut_metric_transform_total", &val, DATATYPE_INT, &carg, "source", "https://example.org/path?id=11");

    metric_query_context *mqc = promql_parser(NULL, "ut_metric_transform_total", strlen("ut_metric_transform_total"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mqc);
    string *body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, 0, carg.namespace, NULL, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);

    json_t *metrics = json_loads(body->s, 0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, metrics);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(metrics) > 0);
    json_t *m0 = json_array_get(metrics, 0);
    json_t *labels = json_object_get(m0, "labels");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, labels);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "example.org", json_string_value(json_object_get(labels, "source")));

    json_decref(metrics);
    string_free(body);
    query_context_free(mqc);

    free(carg.namespace);
    json_decref(carg.metricstransform);
    json_decref(root);
}

static int ut_metric_filter_query_count(const char *ns, const char *name)
{
    metric_query_context *mqc = promql_parser(NULL, (char *)name, strlen(name));
    if (!mqc)
        return -1;
    string *body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, 0, (char *)ns, NULL, NULL, NULL, NULL);
    query_context_free(mqc);
    if (!body)
        return -1;
    json_error_t error;
    json_t *metrics = json_loads(body->s, 0, &error);
    string_free(body);
    if (!metrics)
        return -1;
    int n = (int)json_array_size(metrics);
    json_decref(metrics);
    return n;
}

void test_metric_filter_plain_and_ingest()
{
    const char *frag_ep =
        "entrypoint { tcp 19111; metric_filter { include ^ut_mf_app_.*$ match_type regexp; include ut_mf_keep_total match_type strict; exclude ^ut_mf_app_debug_.*$ match_type regexp; }; }\n";
    const char *frag_agg =
        "aggregate { prometheus_metrics http://127.0.0.1:19110/metrics metric_filter { include ^ut_mf_node_.*$ match_type regexp; exclude ^ut_mf_node_net_.*$ match_type regexp; }; }\n";
    const char *frag_oneliner =
        "entrypoint { tcp 19112; metric_include ^ut_mf_one_.*$ match_type regexp; metric_exclude ut_mf_one_drop match_type strict; }\n";

    json_error_t error;
    json_t *root = json_object();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    const char *fragments[3] = { frag_ep, frag_agg, frag_oneliner };
    const char *keys[3] = { "entrypoint", "aggregate", "entrypoint" };
    for (int f = 0; f < 3; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        if (f == 2) {
            json_t *merged = json_object_get(root, "entrypoint");
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, merged);
            json_array_append(merged, json_array_get(child, 0));
        } else {
            json_object_set(root, keys[f], child);
        }
        json_decref(part);
    }

    json_t *ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
    json_t *mf = json_object_get(ep0, "metric_filter");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(json_object_get(mf, "include")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)json_array_size(json_object_get(mf, "exclude")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^ut_mf_app_.*$",
        json_string_value(json_object_get(json_array_get(json_object_get(mf, "include"), 0), "metric")));

    json_t *agg0 = json_array_get(json_object_get(root, "aggregate"), 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(agg0, "metric_filter"));

    json_t *ep1 = json_array_get(json_object_get(root, "entrypoint"), 1);
    json_t *mf1 = json_object_get(ep1, "metric_filter");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mf1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)json_array_size(json_object_get(mf1, "include")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)json_array_size(json_object_get(mf1, "exclude")));

    const char *ns = "ut_metric_filter_plain_ns";
    context_arg carg = {0};
    parse_metric_filter(&carg, ep0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg.metric_filter_rules);
    carg.namespace = strdup(ns);
    carg.namespace_allocated = 1;
    insert_namespace(carg.namespace, 0, UINT64_MAX);

    double v = 1.0;
    metric_add("ut_mf_app_requests", NULL, &v, DATATYPE_DOUBLE, &carg);
    metric_add("ut_mf_keep_total", NULL, &v, DATATYPE_DOUBLE, &carg);
    metric_add("ut_mf_app_debug_trace", NULL, &v, DATATYPE_DOUBLE, &carg);
    metric_add("ut_mf_other_total", NULL, &v, DATATYPE_DOUBLE, &carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "ut_mf_app_requests") > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "ut_mf_keep_total") > 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_app_debug_trace"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_other_total"));

    /* Empty filter → no-op (accept all). */
    context_arg carg_empty = {0};
    carg_empty.namespace = carg.namespace;
    metric_add("ut_mf_empty_ok", NULL, &v, DATATYPE_DOUBLE, &carg_empty);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "ut_mf_empty_ok") > 0);

    /* StatsD-style update path also gated. */
    metric_update("ut_mf_app_requests", NULL, &v, DATATYPE_DOUBLE, &carg);
    metric_update("ut_mf_other_total", NULL, &v, DATATYPE_DOUBLE, &carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_other_total"));

    if (carg.metric_filter)
        json_decref(carg.metric_filter);
    if (carg.metric_filter_rules)
        metric_filter_free(carg.metric_filter_rules);
    free(carg.namespace);
    json_decref(root);
}

void test_metric_filter_semantics_extra()
{
    /* exclude-only */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"exclude\":[{\"metric\":\"^drop_.*$\",\"match_type\":\"regexp\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "keep_me", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "drop_me", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* exclude wins over include */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{"
            "\"include\":[{\"metric\":\"^app_.*$\",\"match_type\":\"regexp\"}],"
            "\"exclude\":[{\"metric\":\"^app_debug_.*$\",\"match_type\":\"regexp\"}]"
            "}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "app_requests", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "app_debug_trace", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* bad regexp skipped; remaining rules still apply */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{"
            "\"include\":["
            "{\"metric\":\"[invalid\",\"match_type\":\"regexp\"},"
            "{\"metric\":\"good_metric\",\"match_type\":\"strict\"}"
            "]"
            "}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "good_metric", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "other", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* all rules bad → allow-all and JSON cleared */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include\":[{\"metric\":\"[bad\",\"match_type\":\"regexp\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "anything", NULL));
        json_decref(root);
        free(carg);
    }

    /* missing match_type defaults to strict */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include\":[{\"metric\":\"exact_only\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "exact_only", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "exact_only_extra", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* metric_add_labels2 gated when carg has filter */
    {
        const char *ns = "ut_metric_filter_labels2_ns";
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include\":[{\"metric\":\"^lbl2_ok_.*$\",\"match_type\":\"regexp\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        carg->namespace = strdup(ns);
        carg->namespace_allocated = 1;
        insert_namespace(carg->namespace, 0, UINT64_MAX);
        double v = 1.0;
        metric_add_labels2("lbl2_ok_a", &v, DATATYPE_DOUBLE, carg, "a", "1", "b", "2");
        metric_add_labels2("lbl2_drop", &v, DATATYPE_DOUBLE, carg, "a", "1", "b", "2");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "lbl2_ok_a") > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "lbl2_drop"));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        free(carg->namespace);
        json_decref(root);
        free(carg);
    }

    /* unknown match_type treated as strict */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include\":[{\"metric\":\"exact_unk\",\"match_type\":\"glob\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "exact_unk", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "exact_unk_extra", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* first-wins: one-liner then later metric_filter { } — block ignored */
    {
        const char *frag =
            "entrypoint { tcp 19113; metric_include ut_mf_first_wins match_type strict; "
            "metric_filter { include ^ut_mf_block_.*$ match_type regexp; }; }\n";
        string *s = string_new();
        string_cat(s, (char *)frag, strlen(frag));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_error_t error;
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *ep = json_array_get(json_object_get(part, "entrypoint"), 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ep);
        json_t *mf = json_object_get(ep, "metric_filter");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mf);
        json_t *inc = json_object_get(mf, "include");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, inc);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)json_array_size(inc));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_mf_first_wins",
            json_string_value(json_object_get(json_array_get(inc, 0), "metric")));
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, ep);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "ut_mf_first_wins", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "ut_mf_block_kept", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(part);
        free(carg);
    }

    /* carg_copy preserves filter behavior via metric_filter_dup */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include\":[{\"metric\":\"^copy_ok_.*$\",\"match_type\":\"regexp\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *src = calloc(1, sizeof(*src));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src);
        parse_metric_filter(src, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, src->metric_filter_rules);
        context_arg *dup = carg_copy(src);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(dup, "copy_ok_a", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(dup, "copy_drop", NULL));
        carg_free(dup);
        carg_free(src);
        json_decref(root);
    }

    /* exclude_label drops matching sample; non-matching kept */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"exclude_label\":["
            "{\"label\":\"http_response_code\",\"value\":\"404\",\"match_type\":\"strict\"}"
            "]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        alligator_ht *ok = alligator_ht_init(NULL);
        alligator_ht *bad = alligator_ht_init(NULL);
        labels_hash_insert(ok, "http_response_code", "200");
        labels_hash_insert(bad, "http_response_code", "404");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "http_requests", ok));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "http_requests", bad));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "http_requests", NULL));
        labels_hash_free(ok);
        labels_hash_free(bad);
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* exclude_label with no value drops any value for that label */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"exclude_label\":[{\"label\":\"role\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        alligator_ht *with = alligator_ht_init(NULL);
        alligator_ht *without = alligator_ht_init(NULL);
        labels_hash_insert(with, "role", "anything");
        labels_hash_insert(without, "env", "prod");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "m", with));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "m", without));
        labels_hash_free(with);
        labels_hash_free(without);
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* include_label gate */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"include_label\":["
            "{\"label\":\"env\",\"value\":\"prod\",\"match_type\":\"strict\"}"
            "]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        alligator_ht *prod = alligator_ht_init(NULL);
        alligator_ht *dev = alligator_ht_init(NULL);
        labels_hash_insert(prod, "env", "prod");
        labels_hash_insert(dev, "env", "dev");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "m", prod));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "m", dev));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "m", NULL));
        labels_hash_free(prod);
        labels_hash_free(dev);
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* name+label combined: exclude_label wins after name include */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{"
            "\"include\":[{\"metric\":\"^app_.*$\",\"match_type\":\"regexp\"}],"
            "\"exclude_label\":[{\"label\":\"name\",\"value\":\"bot\",\"match_type\":\"strict\"}]"
            "}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        alligator_ht *ok = alligator_ht_init(NULL);
        alligator_ht *bot = alligator_ht_init(NULL);
        labels_hash_insert(ok, "name", "web");
        labels_hash_insert(bot, "name", "bot");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "app_requests", ok));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "app_requests", bot));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "other", ok));
        labels_hash_free(ok);
        labels_hash_free(bot);
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* plain parse of exclude_label / include_label */
    {
        const char *frag =
            "entrypoint { tcp 19114; metric_filter {"
            " exclude_label http_response_code 404 match_type strict;"
            " exclude_label role;"
            " include_label env prod match_type strict;"
            "}; }\n";
        string *s = string_new();
        string_cat(s, (char *)frag, strlen(frag));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_error_t error;
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *ep = json_array_get(json_object_get(part, "entrypoint"), 0);
        json_t *mf = json_object_get(ep, "metric_filter");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mf);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2,
            (int)json_array_size(json_object_get(mf, "exclude_label")));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            (int)json_array_size(json_object_get(mf, "include_label")));
        json_t *ex0 = json_array_get(json_object_get(mf, "exclude_label"), 0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http_response_code",
            json_string_value(json_object_get(ex0, "label")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "404",
            json_string_value(json_object_get(ex0, "value")));
        json_t *ex1 = json_array_get(json_object_get(mf, "exclude_label"), 1);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "role",
            json_string_value(json_object_get(ex1, "label")));
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(ex1, "value"));
        /* one-liner form */
        const char *frag2 =
            "entrypoint { tcp 19115; metric_exclude_label name bot; metric_include_label env prod; }\n";
        s = string_new();
        string_cat(s, (char *)frag2, strlen(frag2));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part2 = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part2);
        json_t *mf2 = json_object_get(json_array_get(json_object_get(part2, "entrypoint"), 0), "metric_filter");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mf2);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            (int)json_array_size(json_object_get(mf2, "exclude_label")));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            (int)json_array_size(json_object_get(mf2, "include_label")));
        json_decref(part);
        json_decref(part2);
    }

    /* reject key in JSON → ignored; no crash; no carg->reject field */
    {
        json_error_t error;
        json_t *root = json_loads(
            "{\"tcp\":[\"19116\"],\"reject\":[{\"http_response_code\":\"404\"}],"
            "\"metric_filter\":{\"exclude\":[{\"metric\":\"drop_me\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metric_filter_rules);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, metric_filter_allow(carg, "drop_me", NULL));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, metric_filter_allow(carg, "keep_me", NULL));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        json_decref(root);
        free(carg);
    }

    /* metric_add_labels path with label filter */
    {
        const char *ns = "ut_metric_filter_excl_lbl_ns";
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"exclude_label\":["
            "{\"label\":\"http_response_code\",\"value\":\"404\",\"match_type\":\"strict\"}"
            "]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        carg->namespace = strdup(ns);
        carg->namespace_allocated = 1;
        insert_namespace(carg->namespace, 0, UINT64_MAX);
        double v = 1.0;
        metric_add_labels("ut_mf_lbl_ok", &v, DATATYPE_DOUBLE, carg, "http_response_code", "200");
        metric_add_labels("ut_mf_lbl_drop", &v, DATATYPE_DOUBLE, carg, "http_response_code", "404");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "ut_mf_lbl_ok") > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_lbl_drop"));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        free(carg->namespace);
        json_decref(root);
        free(carg);
    }

    /*
     * Ownership on filter deny: metric_add / metric_update take ownership of a
     * non-NULL labels HT. On deny they free it (same as success via labels_initiate).
     * Callers must NOT labels_hash_free after either path. Under ASAN a forgotten
     * free on deny shows as a leak; a double-free here would crash.
     */
    {
        const char *ns = "ut_metric_filter_ht_own_ns";
        json_error_t error;
        json_t *root = json_loads(
            "{\"metric_filter\":{\"exclude\":[{\"metric\":\"^ut_mf_own_drop\",\"match_type\":\"regexp\"}]}}",
            0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        context_arg *carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        parse_metric_filter(carg, root);
        carg->namespace = strdup(ns);
        carg->namespace_allocated = 1;
        insert_namespace(carg->namespace, 0, UINT64_MAX);
        double v = 1.0;

        /* Seed one accepted series so query helpers see a live namespace. */
        alligator_ht *lbl_keep = alligator_ht_init(NULL);
        labels_hash_insert_nocache(lbl_keep, "k", "v");
        metric_add("ut_mf_own_keep", lbl_keep, &v, DATATYPE_DOUBLE, carg);

        alligator_ht *lbl_add = alligator_ht_init(NULL);
        labels_hash_insert_nocache(lbl_add, "k", "v");
        metric_add("ut_mf_own_drop_add", lbl_add, &v, DATATYPE_DOUBLE, carg);
        /* lbl_add consumed+freed on deny — do not labels_hash_free(lbl_add) */

        alligator_ht *lbl_upd = alligator_ht_init(NULL);
        labels_hash_insert_nocache(lbl_upd, "k", "v");
        metric_update("ut_mf_own_drop_upd", lbl_upd, &v, DATATYPE_DOUBLE, carg);
        /* lbl_upd consumed+freed on deny — do not labels_hash_free(lbl_upd) */

        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ut_metric_filter_query_count(ns, "ut_mf_own_keep") > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_own_drop_add"));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ut_metric_filter_query_count(ns, "ut_mf_own_drop_upd"));
        if (carg->metric_filter)
            json_decref(carg->metric_filter);
        if (carg->metric_filter_rules)
            metric_filter_free(carg->metric_filter_rules);
        free(carg->namespace);
        json_decref(root);
        free(carg);
    }

    /* plain reject keyword → still parses; WARN emitted (best-effort), no crash */
    {
        const char *frag =
            "entrypoint { tcp 19117; reject http_response_code 404; "
            "metric_exclude drop_via_mf match_type strict; }\n";
        string *s = string_new();
        string_cat(s, (char *)frag, strlen(frag));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_error_t error;
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *ep = json_array_get(json_object_get(part, "entrypoint"), 0);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ep);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(ep, "reject"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(ep, "metric_filter"));
        json_decref(part);
    }
}

void test_aggregate_multi_block_plain_parse()
{
    const char *conf =
        "aggregate {\n"
        "  dns udp://9.9.9.9:5353 resolve=yahoo.com type=a add_label=check:dns bind_address=1112;\n"
        "  dns udp://9.9.9.9:5353 resolve=yahoo.com type=a add_label=check:dns bind_address=1113;\n"
        "  dns udp://9.9.9.9:5353 resolve=yahoo.com type=a add_label=check:dns bind_address=1114;\n"
        "  wazuh file:///var/ossec/var/run/wazuh-agentd.state;\n"
        "}\n"
        "aggregate {\n"
        "  rabbitmq http://user:pass@127.0.0.1:8080;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, json_array_size(aggregate));

    json_t *a0 = json_array_get(aggregate, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dns", json_string_value(json_object_get(a0, "handler")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "udp://9.9.9.9:5353", json_string_value(json_object_get(a0, "url")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "yahoo.com", json_string_value(json_object_get(a0, "resolve")));

    json_t *a4 = json_array_get(aggregate, 4);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq", json_string_value(json_object_get(a4, "handler")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://user:pass@127.0.0.1:8080", json_string_value(json_object_get(a4, "url")));

    json_decref(root);
}

void test_entrypoint_log_channel_plain_parse()
{
    const char *conf =
        "log_channel {\n"
        "  name entrypoint-tcp;\n"
        "  dest file:///var/log/alligator-entrypoint.log;\n"
        "}\n"
        "entrypoint {\n"
        "  log_level trace;\n"
        "  log_channel entrypoint-tcp;\n"
        "  handler prometheus;\n"
        "  allow 127.0.0.1;\n"
        "  allow 10.99.10.0/24;\n"
        "  tcp 1111;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(entrypoint));

    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ep0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "trace", json_string_value(json_object_get(ep0, "log_level")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "entrypoint-tcp", json_string_value(json_object_get(ep0, "log_channel")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prometheus", json_string_value(json_object_get(ep0, "handler")));

    json_t *allow = json_object_get(ep0, "allow");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, allow);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(allow));

    json_t *tcp = json_object_get(ep0, "tcp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(tcp));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "1111", json_string_value(json_array_get(tcp, 0)));

    json_t *log_channels = json_object_get(root, "log_channel");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, log_channels);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(log_channels));
    json_t *lc0 = json_array_get(log_channels, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "entrypoint-tcp", json_string_value(json_object_get(lc0, "name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "file:///var/log/alligator-entrypoint.log", json_string_value(json_object_get(lc0, "dest")));

    json_decref(root);
}

void test_log_channel_raw_plain_parse()
{
    const char *conf =
        "log_channel {\n"
        "  name kafka-raw;\n"
        "  dest kafka://127.0.0.1:9092/alligator-raw;\n"
        "}\n"
        "entrypoint {\n"
        "  handler log;\n"
        "  tcp 1514;\n"
        "  log_channel_raw kafka-raw;\n"
        "}\n"
        "aggregate {\n"
        "  log \"file:///var/log/app.log\" log_channel_raw=kafka-raw;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kafka-raw",
        json_string_value(json_object_get(ep0, "log_channel_raw")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "log",
        json_string_value(json_object_get(ep0, "handler")));

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    json_t *ag0 = json_array_get(aggregate, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kafka-raw",
        json_string_value(json_object_get(ag0, "log_channel_raw")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "log",
        json_string_value(json_object_get(ag0, "handler")));

    json_decref(root);
}

void test_log_channel_out_plain_parse()
{
    const char *conf =
        "log_channel {\n"
        "  name pg-json;\n"
        "  dest kafka://127.0.0.1:9092/pg-transformed;\n"
        "  log_format json;\n"
        "}\n"
        "aggregate {\n"
        "  vrl \"file:///var/log/postgresql.csv\" name=pg log_channel_out=pg-json;\n"
        "}\n"
        "entrypoint {\n"
        "  handler mtail;\n"
        "  tcp 3903;\n"
        "  log_channel_out pg-json;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    json_t *ag0 = json_array_get(aggregate, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pg-json",
        json_string_value(json_object_get(ag0, "log_channel_out")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "vrl",
        json_string_value(json_object_get(ag0, "handler")));

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pg-json",
        json_string_value(json_object_get(ep0, "log_channel_out")));

    json_decref(root);
}

void test_log_channel_multi_sink_plain_parse()
{
    const char *conf =
        "log_channel {\n"
        "  name raw-a;\n"
        "  dest file:///tmp/a.log;\n"
        "}\n"
        "log_channel {\n"
        "  name raw-b;\n"
        "  dest file:///tmp/b.log;\n"
        "}\n"
        "log_channel {\n"
        "  name out-a;\n"
        "  dest file:///tmp/oa.log;\n"
        "}\n"
        "log_channel {\n"
        "  name out-b;\n"
        "  dest file:///tmp/ob.log;\n"
        "}\n"
        "entrypoint {\n"
        "  handler log;\n"
        "  tcp 1514;\n"
        "  log_channel_raw raw-a,raw-b;\n"
        "  log_channel_out out-a;\n"
        "  log_channel_out out-b;\n"
        "}\n"
        "aggregate {\n"
        "  log \"file:///var/log/app.log\" log_channel_raw=raw-a,raw-b log_channel_out=out-a,out-b;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
    json_t *raw_ep = json_object_get(ep0, "log_channel_raw");
    json_t *out_ep = json_object_get(ep0, "log_channel_out");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JSON_ARRAY, json_typeof(raw_ep));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(raw_ep));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "raw-a", json_string_value(json_array_get(raw_ep, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "raw-b", json_string_value(json_array_get(raw_ep, 1)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JSON_ARRAY, json_typeof(out_ep));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(out_ep));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "out-a", json_string_value(json_array_get(out_ep, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "out-b", json_string_value(json_array_get(out_ep, 1)));

    json_t *ag0 = json_array_get(json_object_get(root, "aggregate"), 0);
    json_t *raw_ag = json_object_get(ag0, "log_channel_raw");
    json_t *out_ag = json_object_get(ag0, "log_channel_out");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JSON_ARRAY, json_typeof(raw_ag));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(raw_ag));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JSON_ARRAY, json_typeof(out_ag));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(out_ag));

    json_decref(root);
}

void test_log_channel_multi_sink_json_bind_and_fanout()
{
    const char *path_a = "/tmp/alligator-ut2-multi-raw-a.log";
    const char *path_b = "/tmp/alligator-ut2-multi-raw-b.log";
    const char *path_out_a = "/tmp/alligator-ut2-multi-out-a.log";
    const char *path_out_b = "/tmp/alligator-ut2-multi-out-b.log";
    unlink(path_a);
    unlink(path_b);
    unlink(path_out_a);
    unlink(path_out_b);

    log_channel *ch_a = log_channel_upsert("multi-raw-a", "file:///tmp/alligator-ut2-multi-raw-a.log",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    log_channel *ch_b = log_channel_upsert("multi-raw-b", "file:///tmp/alligator-ut2-multi-raw-b.log",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    log_channel *out_a = log_channel_upsert("multi-out-a", "file:///tmp/alligator-ut2-multi-out-a.log",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    log_channel *out_b = log_channel_upsert("multi-out-b", "file:///tmp/alligator-ut2-multi-out-b.log",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_a);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_b);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out_a);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out_b);

    /* JSON string (back-compat) */
    {
        context_arg carg = {0};
        json_t *node = json_string("multi-raw-a");
        carg_bind_log_channel_raw(&carg, node);
        json_decref(node);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)carg.log_ch_raw_n);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_raw[0] == ch_a);
        free(carg.log_ch_raw);
    }

    /* JSON array + unknown name skipped */
    {
        context_arg carg = {0};
        json_t *arr = json_array();
        json_array_append_new(arr, json_string("multi-raw-a"));
        json_array_append_new(arr, json_string("no-such-channel"));
        json_array_append_new(arr, json_string("multi-raw-b"));
        json_array_append_new(arr, json_string("multi-raw-a")); /* dedup */
        carg_bind_log_channel_raw(&carg, arr);
        json_decref(arr);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)carg.log_ch_raw_n);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_raw[0] == ch_a);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_raw[1] == ch_b);

        json_t *out_arr = json_array();
        json_array_append_new(out_arr, json_string("multi-out-a"));
        json_array_append_new(out_arr, json_string("multi-out-b"));
        carg_bind_log_channel_out(&carg, out_arr);
        json_decref(out_arr);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)carg.log_ch_out_n);

        carg.transport = APROTO_FILE;
        carg.key = "file://multi";
        carglog_raw(&carg, "hello multi\n", 12);
        carg_emit_log(&carg, "out multi\n", 10);

        free(carg.log_ch_raw);
        free(carg.log_ch_out);
    }

    if (ch_a->socket > 2) close(ch_a->socket);
    if (ch_b->socket > 2) close(ch_b->socket);
    if (out_a->socket > 2) close(out_a->socket);
    if (out_b->socket > 2) close(out_b->socket);

    {
        char buf[64] = {0};
        FILE *f = fopen(path_a, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "hello multi") != NULL);

        memset(buf, 0, sizeof(buf));
        f = fopen(path_b, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "hello multi") != NULL);

        memset(buf, 0, sizeof(buf));
        f = fopen(path_out_a, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "out multi") != NULL);

        memset(buf, 0, sizeof(buf));
        f = fopen(path_out_b, "r");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
        n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "out multi") != NULL);
    }

    unlink(path_a);
    unlink(path_b);
    unlink(path_out_a);
    unlink(path_out_b);
}

/* Accept memcpy must not share owned log_ch_raw/out arrays with the listener.
 * Simulate tcp_server_connected / unix_connect: memcpy then carg_accept_dup_log_channels. */
void test_log_channel_accept_dup_independent()
{
    log_channel *ch_a = log_channel_upsert("accept-dup-raw", "file:///dev/null",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    log_channel *ch_b = log_channel_upsert("accept-dup-out", "file:///dev/null",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_a);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_b);

    context_arg listener = {0};
    log_channel **raw = malloc(sizeof(*raw));
    log_channel **out = malloc(sizeof(*out));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, raw);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    raw[0] = ch_a;
    out[0] = ch_b;
    listener.log_ch_raw = raw;
    listener.log_ch_raw_n = 1;
    listener.log_ch_out = out;
    listener.log_ch_out_n = 1;

    context_arg client;
    memcpy(&client, &listener, sizeof(client));
    carg_accept_dup_log_channels(&client, &listener);

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, client.log_ch_raw);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, client.log_ch_out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, client.log_ch_raw != listener.log_ch_raw);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, client.log_ch_out != listener.log_ch_out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)client.log_ch_raw_n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)client.log_ch_out_n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, client.log_ch_raw[0] == ch_a);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, client.log_ch_out[0] == ch_b);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, client.log_ch_raw_tail);

    /* Teardown client lists must leave listener arrays intact. */
    carg_accept_free_log_channels(&client);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, listener.log_ch_raw[0] == ch_a);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, listener.log_ch_out[0] == ch_b);

    free(listener.log_ch_raw);
    free(listener.log_ch_out);
}

/* JSON string "a, b" and whitespace trim resolve like plain comma lists. */
void test_log_channel_list_resolve_comma_and_trim()
{
    log_channel *ch_a = log_channel_upsert("resolve-comma-a", "file:///dev/null",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    log_channel *ch_b = log_channel_upsert("resolve-comma-b", "file:///dev/null",
        -1, 0, NULL, LOG_FORMAT_PLAIN, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_a);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch_b);

    {
        context_arg carg = {0};
        json_t *node = json_string(" resolve-comma-a , resolve-comma-b ");
        carg_bind_log_channel_raw(&carg, node);
        json_decref(node);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)carg.log_ch_raw_n);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_raw[0] == ch_a);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_raw[1] == ch_b);
        free(carg.log_ch_raw);
    }

    {
        context_arg carg = {0};
        json_t *node = json_string("  resolve-comma-a  ");
        carg_bind_log_channel_out(&carg, node);
        json_decref(node);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)carg.log_ch_out_n);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.log_ch_out[0] == ch_a);
        free(carg.log_ch_out);
    }
}

void test_puppeteer_option_kv_plain_parse()
{
    const char *conf =
        "puppeteer {\n"
        "  https://example.org;\n"
        "  headers=Authorization:Bearer abc;\n"
        "  env=NODE_ENV:prod;\n"
        "  add_label=team:qa;\n"
        "  screenshot=fullPage:true;\n"
        "  screenshot=minimum_code:207;\n"
        "  metricstransform={\"include\":\"puppeteer_eventSourceResponseStatus\",\"match_type\":\"strict\",\"transforms\":[{\"label\":\"source\",\"operations\":[{\"type\":\"replace_all\",\"value_actions\":[{\"regex\":\"^https?://(example\\\\.org).*$\",\"replacement\":\"$1\"}]}]}]};\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *puppeteer = json_object_get(root, "puppeteer");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, puppeteer);
    json_t *p0 = json_object_get(puppeteer, "https://example.org");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, p0);

    json_t *headers = json_object_get(p0, "headers");
    json_t *env = json_object_get(p0, "env");
    json_t *add_label = json_object_get(p0, "add_label");
    json_t *screenshot = json_object_get(p0, "screenshot");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, headers);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, add_label);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, screenshot);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_object_size(headers) > 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prod",
        json_string_value(json_object_get(env, "NODE_ENV")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "qa",
        json_string_value(json_object_get(add_label, "team")));
    json_t *full_page = json_object_get(screenshot, "fullPage");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, full_page);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        json_is_true(full_page) || (json_is_string(full_page) && !strcmp("true", json_string_value(full_page))));

    json_t *min_code = json_object_get(screenshot, "minimum_code");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, min_code);
    if (json_is_integer(min_code))
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 207, json_integer_value(min_code));
    else
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "207", json_string_value(min_code));

    json_decref(root);
}

void test_entrypoint_plain_rich_parse()
{
    const char *conf =
        "entrypoint {\n"
        "  log_level debug;\n"
        "  handler prometheus;\n"
        "  deny 192.168.1.0/24;\n"
        "  allow 10.0.0.0/8;\n"
        "  allow 127.0.0.1;\n"
        "  tcp 8080;\n"
        "  udp 514;\n"
        "  tls 8443;\n"
        "  unix /tmp/alligator.sock;\n"
        "  unixgram /tmp/alligator.gram;\n"
        "  namespace ut_ep_rich;\n"
        "  ttl 30s;\n"
        "  read_metric_interval 5s;\n"
        "  mtail_full_export_interval 60s;\n"
        "  cluster ut-cluster;\n"
        "  instance host1;\n"
        "  threads 2;\n"
        "  metric_aggregation true;\n"
        "  key ep-main;\n"
        "  auth_header Authorization;\n"
        "  return 403;\n"
        "  mapping path1;\n"
        "  api v1;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *ep0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ep0);

    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "debug",
        json_string_value(json_object_get(ep0, "log_level")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prometheus",
        json_string_value(json_object_get(ep0, "handler")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_ep_rich",
        json_string_value(json_object_get(ep0, "namespace")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ep-main",
        json_string_value(json_object_get(ep0, "key")));

    json_t *allow = json_object_get(ep0, "allow");
    json_t *deny = json_object_get(ep0, "deny");
    json_t *tcp = json_object_get(ep0, "tcp");
    json_t *udp = json_object_get(ep0, "udp");
    json_t *tls = json_object_get(ep0, "tls");
    json_t *unix_ep = json_object_get(ep0, "unix");
    json_t *unixgram = json_object_get(ep0, "unixgram");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, allow);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, deny);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, udp);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tls);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, unix_ep);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, unixgram);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(allow));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(deny));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8080",
        json_string_value(json_array_get(tcp, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "514",
        json_string_value(json_array_get(udp, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8443",
        json_string_value(json_array_get(tls, 0)));

    json_decref(root);
}

void test_action_tls_plain_parse()
{
    const char *conf =
        "action {\n"
        "  name to-otlp;\n"
        "  serializer otlp_protobuf;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_certificate /secrets/tls.crt;\n"
        "  tls_key /secrets/tls.key;\n"
        "  tls_ca /secrets/ca.crt;\n"
        "  tls_verify off;\n"
        "}\n";
    string *s = string_new();
    json_error_t error;
    json_t *root;
    json_t *action;
    json_t *a0;
    char *json_s;

    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    action = json_object_get(root, "action");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
    a0 = json_array_get(action, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "to-otlp", json_string_value(json_object_get(a0, "name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "https://collector.example:4318/v1/metrics", json_string_value(json_object_get(a0, "expr")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", json_string_value(json_object_get(a0, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", json_string_value(json_object_get(a0, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", json_string_value(json_object_get(a0, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "off", json_string_value(json_object_get(a0, "tls_verify")));
    json_decref(root);
}

static void ut_action_apply_plain(const char *conf)
{
    string *s = string_new();
    char *json_s;

    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    http_api_v1(NULL, NULL, json_s);
    free(json_s);
}

void test_action_tls_empty_plain_reject(void)
{
    alligator_ht *saved_action = ac->action;
    action_node *an;
    json_t *del;

    ac->action = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->action);

    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-keep;\n"
        "  serializer otlp_protobuf;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_certificate /secrets/tls.crt;\n"
        "  tls_key /secrets/tls.key;\n"
        "  tls_ca /secrets/ca.crt;\n"
        "  tls_verify on;\n"
        "}\n");
    an = action_get("to-otlp-keep");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", an->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", an->tls_key_file);

    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-keep;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_certificate \"\";\n"
        "  tls_key \"\";\n"
        "}\n");
    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-keep;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_certificate \"\";\n"
        "  tls_key /secrets/other.key;\n"
        "}\n");
    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-keep;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_certificate /secrets/other.crt;\n"
        "  tls_key \"\";\n"
        "}\n");
    an = action_get("to-otlp-keep");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", an->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", an->tls_key_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", an->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->tls_verify);

    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-ca-only;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_ca /secrets/ca.crt;\n"
        "}\n");
    an = action_get("to-otlp-ca-only");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_cert_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_key_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", an->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->tls_verify_defined);

    /* Quoted "" arrives as an empty JSON string and is unset, not a CA. */
    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-empty-ca;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_ca \"\";\n"
        "}\n");
    an = action_get("to-otlp-empty-ca");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_cert_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_key_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, an->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, an->tls_verify_defined);

    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-empty-ca-verify;\n"
        "  expr https://collector.example:4318/v1/metrics;\n"
        "  tls_ca \"\";\n"
        "  tls_verify on;\n"
        "}\n");
    an = action_get("to-otlp-empty-ca-verify");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, an->tls_verify_defined);

    /* Empty CA is a valid update, so it replaces the previous CA-only action. */
    ut_action_apply_plain(
        "action {\n"
        "  name to-otlp-ca-only;\n"
        "  expr https://replaced.example/v1/metrics;\n"
        "  tls_ca \"\";\n"
        "}\n");
    an = action_get("to-otlp-ca-only");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "https://replaced.example/v1/metrics", an->expr);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, an->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, an->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, an->tls_verify_defined);

    del = json_object();
    json_array_object_insert(del, "name", json_string("to-otlp-keep"));
    action_del(del);
    json_decref(del);
    del = json_object();
    json_array_object_insert(del, "name", json_string("to-otlp-ca-only"));
    action_del(del);
    json_decref(del);
    del = json_object();
    json_array_object_insert(del, "name", json_string("to-otlp-empty-ca"));
    action_del(del);
    json_decref(del);
    del = json_object();
    json_array_object_insert(del, "name", json_string("to-otlp-empty-ca-verify"));
    action_del(del);
    json_decref(del);
    alligator_ht_done(ac->action);
    free(ac->action);
    ac->action = saved_action;
}

/* Inner object of the document http_follow_redirect posts. TLS is copied
   inside that builder; calling the copy helper directly would not lock it. */
static json_t *ut_http_follow_redirect_obj(context_arg *src)
{
    http_reply_data hrdata = {0};
    json_t *root;
    json_t *arr;
    json_t *obj;
    const char *url = "https://next.example/v1/metrics";

    src->follow_redirects = 2;
    src->parser_name = "otlp";
    src->url = "https://origin.example/v1";
    hrdata.http_code = 302;
    hrdata.location = (char *)url;
    root = http_follow_redirect_aggregate(src, &hrdata);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root))
        return NULL;
    arr = json_object_get(root, "aggregate");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr)) {
        json_decref(root);
        return NULL;
    }
    obj = json_array_get(arr, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, obj)) {
        json_decref(root);
        return NULL;
    }
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, (char *)url, json_string_value(json_object_get(obj, "url")));
    json_incref(obj);
    json_decref(root);
    return obj;
}

void test_http_follow_redirect_rejects_exec(void)
{
    context_arg src = {0};
    http_reply_data hrdata = {0};
    json_t *root;

    src.follow_redirects = 2;
    src.parser_name = "prometheus_metrics";
    src.url = "https://origin.example/v1";
    hrdata.http_code = 302;
    hrdata.location = (char *)"exec:///bin/true";
    root = http_follow_redirect_aggregate(&src, &hrdata);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, root);

    hrdata.location = (char *)"file:///etc/passwd";
    root = http_follow_redirect_aggregate(&src, &hrdata);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, root);

    hrdata.location = (char *)"http://unix:/var/run/docker.sock:/containers/json";
    root = http_follow_redirect_aggregate(&src, &hrdata);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, root);

    hrdata.location = (char *)"http://127.0.0.1/metrics";
    root = http_follow_redirect_aggregate(&src, &hrdata);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_decref(root);
}

void test_url_scheme_unix_transport_in_scheme(void)
{
    static const char *dockersock = "http://unix:/var/run/docker.sock:/containers/json";
    static const char *scheme_urls[] = {
        "http://unix:/var/run/docker.sock:/containers/json",
        "https://unix:/var/run/docker.sock:/containers/json",
        "tcp://unix:/var/run/docker.sock:/containers/json",
        "tls://unix:/var/run/docker.sock:/containers/json",
        "udp://unix:/var/run/docker.sock:/containers/json",
        "dtls://unix:/var/run/docker.sock:/containers/json",
        "fastcgi://unix:/var/run/docker.sock:/containers/json",
        NULL
    };
    size_t i;
    host_aggregator_info *hi;
    http_reply_data hd = {0};

    url_scheme_allow_init_default();
    for (i = 0; scheme_urls[i]; i++)
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed(scheme_urls[i]));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("unix:///var/run/docker.sock"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("unixgram:///tmp/sock"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("http://127.0.0.1/metrics"));

    hi = parse_url((char *)dockersock, strlen(dockersock));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_UNIX, hi->transport);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/run/docker.sock", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/containers/json", hi->query);
    url_free(hi);

    http_api_v1(NULL, NULL, "{\"url_scheme_allow\":[\"http\",\"https\",\"tcp\",\"tls\",\"udp\",\"dtls\",\"fastcgi\",\"unix\"]}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed(dockersock));

    hd.method = HTTP_METHOD_POST;
    hd.body = "{\"url_scheme_allow\":[\"exec\"]}";
    {
        string *resp = string_init(64);
        http_api_v1(resp, &hd, NULL);
        string_free(resp);
    }
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed(dockersock));

    url_scheme_allow_init_default();

#ifdef __linux__
    {
        uint64_t agg_n = alligator_ht_count(ac->aggregators);
        http_api_v1_untrusted("{\"system\":{\"cadvisor\":{}}}");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)agg_n, (int)alligator_ht_count(ac->aggregators));
    }
#endif
}

void test_url_scheme_allow_default_and_api(void)
{
    http_reply_data hd = {0};
    string *resp;
    json_t *arr;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("http://127.0.0.1/metrics"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("https://example/x"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("jmx://127.0.0.1:19191/jmxrmi"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("exec:///bin/true"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("EXEC://id"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("file:///etc/passwd"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("unix:///var/run/docker.sock"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("unixgram:///tmp/sock"));

    hd.method = HTTP_METHOD_POST;
    hd.body = "{\"aggregate\":[{\"handler\":\"blackbox\",\"url\":\"exec:///bin/true\"}]}";
    resp = string_init(256);
    http_api_v1(resp, &hd, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(resp->s, "url scheme not allowed"));
    string_free(resp);

    /* Local (trusted) config can still create exec:// and can reconfigure the allowlist. */
    http_api_v1(NULL, NULL, "{\"aggregate\":[{\"handler\":\"blackbox\",\"url\":\"exec:///bin/true\"}]}");
    http_api_v1(NULL, NULL, "{\"url_scheme_allow\":[\"http\",\"https\",\"exec\"]}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("exec:///bin/true"));

    /* Remote/API cannot change the allowlist. */
    hd.body = "{\"url_scheme_allow\":[\"exec\"]}";
    resp = string_init(256);
    http_api_v1(resp, &hd, NULL);
    string_free(resp);
    /* Still has http/https/exec from the trusted set above — not replaced by remote ["exec"]. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_allowed("http://x"));

    url_scheme_allow_init_default();
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_allowed("exec://x"));

    arr = string_tokens_json(ac->url_scheme_allow);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(arr) > 0);
    json_decref(arr);
}

void test_filesystem_path_is_safe_paths(void)
{
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filesystem_path_is_safe("/proc"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filesystem_path_is_safe("/proc/"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, filesystem_path_is_safe("/sys/class/net/eth0"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filesystem_path_is_safe("; id #"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filesystem_path_is_safe("/proc;id"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filesystem_path_is_safe("tests/mock/linux/proc/"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filesystem_path_is_safe("/tmp/$(id)"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, filesystem_path_is_safe(NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, url_scheme_is_http_family("http://compute.example/v2.1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, url_scheme_is_http_family("exec://;id;"));
}

void test_http_api_v1_system_path_roots_hardened(void)
{
    char *saved_procfs = ac->system_procfs ? strdup(ac->system_procfs) : NULL;
    char *saved_sysfs = ac->system_sysfs ? strdup(ac->system_sysfs) : NULL;
    const char *before_procfs = ac->system_procfs ? ac->system_procfs : "";
    const char *before_sysfs = ac->system_sysfs ? ac->system_sysfs : "";

    http_api_v1_untrusted("{\"system\":{\"procfs\":\"; id #\",\"sysfs\":\"/evil/sys\"}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        strcmp(before_procfs, ac->system_procfs ? ac->system_procfs : ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        strcmp(before_sysfs, ac->system_sysfs ? ac->system_sysfs : ""));

    http_api_v1(NULL, NULL, "{\"system\":{\"procfs\":\"; id #\"}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        strcmp(before_procfs, ac->system_procfs ? ac->system_procfs : ""));

    http_api_v1(NULL, NULL, "{\"system\":{\"procfs\":\"/proc/ut-safe\"}}");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_procfs);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/proc/ut-safe", ac->system_procfs);

    if (saved_procfs) {
        free(ac->system_procfs);
        ac->system_procfs = saved_procfs;
    }
    if (saved_sysfs) {
        free(ac->system_sysfs);
        ac->system_sysfs = saved_sysfs;
    }
}

void test_openstack_catalog_skips_exec_endpoints(void)
{
    static const char body[] =
        "HTTP/1.1 201 Created\r\n"
        "X-Subject-Token: tok-exec-skip\r\n"
        "Content-Type: application/json\r\n"
        "\r\n"
        "{\"token\":{\"catalog\":[{\"type\":\"compute\",\"name\":\"nova\","
        "\"endpoints\":[{\"interface\":\"public\",\"region\":\"RegionOne\","
        "\"url\":\"exec://;id;\"}]}]}}";
    context_arg carg = {0};
    uv_loop_t loop;
    uint64_t n_before;
    uint64_t n_after;

    if (!ac->aggregators)
        ac->aggregators = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, uv_loop_init(&loop));
    carg.loop = &loop;
    n_before = alligator_ht_count(ac->aggregators);
    openstack_auth_handler((char *)body, strlen(body), &carg);
    n_after = alligator_ht_count(ac->aggregators);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)n_before, (int)n_after);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg.parser_status);
    uv_loop_close(&loop);
}

void test_http_api_v1_untrusted_spawn_keys_blocked(void)
{
    http_reply_data hd = {0};
    json_error_t error;
    uint64_t pup_n;
    uint64_t mod_n;
    uint64_t lang_n;
    uint64_t cdp_n;
    uint64_t probe_n;
    char *saved_cdp_exec = ac->chromecdp_exec;

    if (!ac->puppeteer)
        ac->puppeteer = alligator_ht_init(NULL);
    if (!ac->probe)
        ac->probe = alligator_ht_init(NULL);
    if (!ac->modules)
        ac->modules = alligator_ht_init(NULL);
    if (!ac->lang_aggregator)
        ac->lang_aggregator = alligator_ht_init(NULL);
    if (!ac->chromecdp)
        ac->chromecdp = alligator_ht_init(NULL);

    pup_n = alligator_ht_count(ac->puppeteer);
    mod_n = alligator_ht_count(ac->modules);
    lang_n = alligator_ht_count(ac->lang_aggregator);
    cdp_n = alligator_ht_count(ac->chromecdp);
    probe_n = alligator_ht_count(ac->probe);

    hd.method = HTTP_METHOD_POST;
    hd.body = "{\"puppeteer\":{\"https://remote-pup.example/\":\"{}\"},"
        "\"modules\":{\"ut-remote-mod\":\"/tmp/evil.so\"},"
        "\"lang\":[{\"key\":\"ut-remote-lang\",\"lang\":\"so\",\"module\":\"m\",\"script\":\"s\",\"method\":\"main\"}],"
        "\"chromecdp\":{\"executable\":\"/tmp/evil-chrome\",\"https://remote-cdp.example/\":\"{}\"},"
        "\"probe\":[{\"name\":\"ut-remote-dns-exec\",\"prober\":\"dns\",\"url\":\"exec:///bin/true\"}]}";
    http_api_v1(NULL, &hd, NULL);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)pup_n,
        (int)alligator_ht_count(ac->puppeteer));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)mod_n,
        (int)alligator_ht_count(ac->modules));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)lang_n,
        (int)alligator_ht_count(ac->lang_aggregator));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)cdp_n,
        (int)alligator_ht_count(ac->chromecdp));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)probe_n,
        (int)alligator_ht_count(ac->probe));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, probe_get("ut-remote-dns-exec"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, lang_get("ut-remote-lang"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        alligator_ht_search(ac->modules, module_compare, "ut-remote-mod",
            tommy_strhash_u32(0, "ut-remote-mod")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        saved_cdp_exec ? saved_cdp_exec : "", ac->chromecdp_exec ? ac->chromecdp_exec : "");

    http_api_v1_untrusted("{\"puppeteer\":{\"https://etcd-pup.example/\":\"{}\"}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)pup_n,
        (int)alligator_ht_count(ac->puppeteer));

    http_api_v1(NULL, NULL, "{\"puppeteer\":{\"https://trusted-pup-ut.example/\":\"{}\"}}");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)pup_n + 1,
        (int)alligator_ht_count(ac->puppeteer));
    {
        json_t *pdel = json_loads("{\"https://trusted-pup-ut.example/\":null}", 0, &error);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pdel);
        puppeteer_delete(pdel);
        json_decref(pdel);
    }
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)pup_n,
        (int)alligator_ht_count(ac->puppeteer));

    {
        json_t *jdns_qn = json_loads(
            "{\"name\":\"ut-probe-dns-scheme\",\"prober\":\"dns\",\"query_name\":\"example.com\",\"type\":\"a\"}",
            0, &error);
        http_reply_data pr = {0};
        string *resp;
        context_arg prcarg = {0};
        char uri_exec[] = "/probe?module=ut-probe-dns-scheme&target=exec:///bin/true";

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdns_qn);
        probe_push_json(jdns_qn);

        pr.uri = uri_exec;
        pr.uri_size = strlen(uri_exec);
        resp = string_new();
        probe_router(resp, &pr, &prcarg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            strstr(resp->s, "400 Bad Request") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            strstr(resp->s, "url scheme not allowed") != NULL);
        string_free(resp);

        probe_del_json(jdns_qn);
        json_decref(jdns_qn);
    }

    {
        json_t *jdns_url = json_loads(
            "{\"name\":\"ut-probe-dns-url-exec\",\"prober\":\"dns\",\"url\":\"exec:///bin/true\"}",
            0, &error);
        http_reply_data pr = {0};
        string *resp;
        context_arg prcarg = {0};
        char uri_any[] = "/probe?module=ut-probe-dns-url-exec&target=anything";

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jdns_url);
        probe_push_json(jdns_url);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, probe_get("ut-probe-dns-url-exec"));

        pr.uri = uri_any;
        pr.uri_size = strlen(uri_any);
        resp = string_new();
        probe_router(resp, &pr, &prcarg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            strstr(resp->s, "400 Bad Request") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            strstr(resp->s, "url scheme not allowed") != NULL);
        string_free(resp);

        probe_del_json(jdns_url);
        json_decref(jdns_url);
    }

#ifdef __linux__
    {
        uint64_t sp_n = alligator_ht_count(ac->process_spawner);

        http_api_v1_untrusted("{\"system\":{\"cadvisor\":{\"docker\":\"exec:///bin/true\"}}}");
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)sp_n,
            (int)alligator_ht_count(ac->process_spawner));
    }
#endif
}

void test_config_plain_url_scheme_allow(void)
{
    const char *plain = "url_scheme_allow http https exec;\n";
    string *s = string_new();
    char *json;
    json_t *root;
    json_t *schemes;
    json_error_t err;

    string_cat(s, (char *)plain, strlen(plain));
    json = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json);
    root = json_loads(json, 0, &err);
    free(json);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    schemes = json_object_get(root, "url_scheme_allow");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, schemes);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)json_array_size(schemes));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "exec",
        json_string_value(json_array_get(schemes, 2)));
    json_decref(root);
}

void test_kubernetes_annotation_proto_exec_rejected(void)
{
    json_t *annotations = json_object();
    alligator_ht hash = {0};
    context_arg carg = {0};
    kubernetes_endpoint_port *kubeport;

    alligator_ht_init(&hash);
    json_object_set_new(annotations, "alligator/http-handler", json_string("prometheus"));
    json_object_set_new(annotations, "alligator/http-proto", json_string("exec"));
    json_object_set_new(annotations, "alligator/http-path", json_string("/metrics"));
    kubernetes_ports_from_annotations(annotations, &hash, &carg);
    kubeport = alligator_ht_search(&hash, kubernetes_endpoint_port_compare, "http",
        tommy_strhash_u32(0, "http"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kubeport);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, kubeport->proto);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "prometheus", kubeport->handler);
    alligator_ht_foreach_arg(&hash, kubernetes_endpoint_port_free, &hash);
    alligator_ht_done(&hash);
    json_decref(annotations);
}

static json_t *ut_kubernetes_pod_scrape_fixture(const char *handler, const char *proto, const char *path)
{
    json_t *pod = json_object();
    json_t *metadata = json_object();
    json_t *annotations = json_object();
    json_t *spec = json_object();
    json_t *containers = json_array();
    json_t *container = json_object();
    json_t *ports = json_array();
    json_t *port = json_object();
    json_t *status = json_object();

    json_object_set_new(annotations, "alligator/scrape", json_string("true"));
    json_object_set_new(annotations, "alligator/metrics-handler", json_string(handler));
    json_object_set_new(annotations, "alligator/metrics-proto", json_string(proto));
    if (path)
        json_object_set_new(annotations, "alligator/metrics-path", json_string(path));
    json_object_set_new(metadata, "namespace", json_string("default"));
    json_object_set_new(metadata, "name", json_string("ut-k8s-pod"));
    json_object_set_new(metadata, "uid", json_string("ut-k8s-uid"));
    json_object_set_new(metadata, "annotations", annotations);
    json_object_set_new(port, "name", json_string("metrics"));
    json_object_set_new(port, "containerPort", json_integer(8080));
    json_array_append_new(ports, port);
    json_object_set_new(container, "name", json_string("app"));
    json_object_set_new(container, "ports", ports);
    json_array_append_new(containers, container);
    json_object_set_new(spec, "containers", containers);
    json_object_set_new(status, "phase", json_string("Running"));
    json_object_set_new(status, "podIP", json_string("10.0.0.8"));
    json_object_set_new(pod, "metadata", metadata);
    json_object_set_new(pod, "spec", spec);
    json_object_set_new(pod, "status", status);
    return pod;
}

void test_kubernetes_reconcile_pod_scrape_url_hardening(void)
{
    context_arg carg = {0};
    uint64_t before;
    json_t *pod;
    char url[255];
    host_aggregator_info *hi;

    url_scheme_allow_init_default();
    snprintf(url, sizeof(url), "http://%s:%u%s", "10.0.0.8", 8080, "/metrics");
    hi = parse_url(url, strlen(url));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "10.0.0.8", hi->host);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8080", hi->port);
    url_free(hi);

    before = alligator_ht_count(ac->aggregators);

    pod = ut_kubernetes_pod_scrape_fixture("prometheus_metrics", "http", "@203.0.113.5:9/x");
    kubernetes_reconcile_pod(pod, &carg, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)before, (int)alligator_ht_count(ac->aggregators));
    json_decref(pod);

    pod = ut_kubernetes_pod_scrape_fixture("prometheus_metrics", "http://203.0.113.5", "/metrics");
    kubernetes_reconcile_pod(pod, &carg, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)before, (int)alligator_ht_count(ac->aggregators));
    json_decref(pod);

    pod = ut_kubernetes_pod_scrape_fixture("kubernetes_endpoint", "http", "/metrics");
    kubernetes_reconcile_pod(pod, &carg, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)before, (int)alligator_ht_count(ac->aggregators));
    json_decref(pod);

    {
        alligator_ht hash = {0};
        kubernetes_endpoint_port *kubeport;

        alligator_ht_init(&hash);
        pod = ut_kubernetes_pod_scrape_fixture("http", "http", "/metrics");
        kubernetes_ports_from_annotations(json_object_get(json_object_get(pod, "metadata"), "annotations"),
            &hash, &carg);
        kubeport = alligator_ht_search(&hash, kubernetes_endpoint_port_compare, "metrics",
            tommy_strhash_u32(0, "metrics"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kubeport);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http", kubeport->handler);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http", kubeport->proto);
        alligator_ht_foreach_arg(&hash, kubernetes_endpoint_port_free, &hash);
        alligator_ht_done(&hash);
        json_decref(pod);
    }

    pod = ut_kubernetes_pod_scrape_fixture("prometheus_metrics", "http", "/metrics");
    kubernetes_reconcile_pod(pod, &carg, NULL);
    json_decref(pod);
}

static void ut_process_test_teardown(context_arg *carg)
{
    if (!carg)
        return;
    if (carg->process_spawner_registered)
        alligator_ht_remove_existing(ac->process_spawner, &(carg->node));
    carg->process_spawner_registered = 0;
    free(carg->exec_script);
    carg->exec_script = NULL;
    if (carg->args) {
        free(carg->args[1]);
        free(carg->args);
        carg->args = NULL;
    }
    free(carg->key);
    free(carg);
}

void test_process_exec_script_shell_quoting(void)
{
    context_arg *carg;
    char payload[] = "hello'world";
    char lone[] = "'";
    char plain[] = "hello";
    alligator_ht *env;

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    strlcpy(carg->host, "probebin", sizeof(carg->host));
    carg->key = strdup("ut-proc-quote-stdin");
    carg->stdin_s = payload;
    carg->stdin_l = strlen(payload);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, process_client(carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->exec_script);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "echo 'hello\047\134\047\047world' | 'probebin\n", carg->exec_script);
    ut_process_test_teardown(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    strlcpy(carg->host, "probebin", sizeof(carg->host));
    carg->key = strdup("ut-proc-quote-lone");
    carg->stdin_s = lone;
    carg->stdin_l = 1;
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, process_client(carg));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "echo '\047\134\047\047' | 'probebin\n", carg->exec_script);
    ut_process_test_teardown(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    strlcpy(carg->host, "probebin", sizeof(carg->host));
    carg->key = strdup("ut-proc-quote-plain");
    carg->stdin_s = plain;
    carg->stdin_l = strlen(plain);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, process_client(carg));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "echo 'hello' | 'probebin\n", carg->exec_script);
    ut_process_test_teardown(carg);

    env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    env_struct_push_alloc(env, "UT_ENV", "a'b");
    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    strlcpy(carg->host, "probebin", sizeof(carg->host));
    carg->key = strdup("ut-proc-quote-env");
    carg->env = env;
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, process_client(carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(carg->exec_script, "export UT_ENV="));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        strstr(carg->exec_script, "export UT_ENV='a'b'") != NULL);
    ut_process_test_teardown(carg);
    env_free(env);
}

void test_http_follow_redirect_copy_tls(void)
{
    context_arg src = {0};
    json_t *obj;
    host_aggregator_info *hi;
    context_arg *next;
    const char *url = "https://next.example/v1/metrics";

    src.tls_cert_file = "/secrets/tls.crt";
    src.tls_key_file = "/secrets/tls.key";
    src.tls_ca_file = "/secrets/ca.crt";
    src.tls_verify = 0;
    src.tls_verify_defined = 1;
    src.tls_server_name = "keystone.example";
    obj = ut_http_follow_redirect_obj(&src);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", json_string_value(json_object_get(obj, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", json_string_value(json_object_get(obj, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", json_string_value(json_object_get(obj, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "off", json_string_value(json_object_get(obj, "tls_verify")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_server_name"));

    hi = parse_url((char *)url, strlen(url));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    next = context_arg_json_fill(obj, hi, NULL, "otlp", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 1, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, next);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", next->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", next->tls_key_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", next->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, next->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, next->tls_verify_defined);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_server_name);
    carg_free(next);
    url_free(hi);
    json_decref(obj);

    /* CA without an explicit flag must not invent tls_verify. */
    memset(&src, 0, sizeof(src));
    src.tls_ca_file = "/secrets/ca.crt";
    obj = ut_http_follow_redirect_obj(&src);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", json_string_value(json_object_get(obj, "tls_ca")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_certificate"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_key"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_verify"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_server_name"));
    hi = parse_url((char *)url, strlen(url));
    next = context_arg_json_fill(obj, hi, NULL, "otlp", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 1, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, next);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", next->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, next->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, next->tls_verify_defined);
    carg_free(next);
    url_free(hi);
    json_decref(obj);

    /* No TLS on the parent: redirect aggregate gains no TLS keys. */
    memset(&src, 0, sizeof(src));
    obj = ut_http_follow_redirect_obj(&src);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_certificate"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_key"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_ca"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_verify"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_server_name"));
    json_decref(obj);

    memset(&src, 0, sizeof(src));
    src.tls_cert_file = "/secrets/tls.crt";
    src.tls_key_file = "/secrets/tls.key";
    src.tls_verify = 1;
    src.tls_verify_defined = 1;
    src.tls_server_name = "keystone.example";
    obj = ut_http_follow_redirect_obj(&src);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", json_string_value(json_object_get(obj, "tls_certificate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", json_string_value(json_object_get(obj, "tls_key")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(obj, "tls_verify")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_ca"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_server_name"));
    hi = parse_url((char *)url, strlen(url));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    next = context_arg_json_fill(obj, hi, NULL, "otlp", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 1, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, next);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.crt", next->tls_cert_file);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/tls.key", next->tls_key_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_ca_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, next->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, next->tls_verify_defined);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_server_name);
    carg_free(next);
    url_free(hi);
    json_decref(obj);

    /* CA plus verify already implied on the parent (defined, on, no client cert). */
    memset(&src, 0, sizeof(src));
    src.tls_ca_file = "/secrets/ca.crt";
    src.tls_verify = 1;
    src.tls_verify_defined = 1;
    obj = ut_http_follow_redirect_obj(&src);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", json_string_value(json_object_get(obj, "tls_ca")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(obj, "tls_verify")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_certificate"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_key"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(obj, "tls_server_name"));
    hi = parse_url((char *)url, strlen(url));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    next = context_arg_json_fill(obj, hi, NULL, "otlp", NULL, 0, NULL, NULL, 0, ac->loop, NULL, 1, NULL, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, next);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/secrets/ca.crt", next->tls_ca_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_cert_file);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_key_file);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, next->tls_verify);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, next->tls_verify_defined);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, next->tls_server_name);
    carg_free(next);
    url_free(hi);
    json_decref(obj);
}

void test_config_plain_top_level_blocks()
{
    const char *fragments[] = {
        "resolver { udp://8.8.8.8:53; udp://9.9.9.9:53; }\n",
        "scheduler { name ut_tick action ut_action expr count(up) period 30s datasource internal; }\n",
        "action { name ut_plain_action expr http://127.0.0.1:18080 serializer json dry_run; }\n",
        "lang { key ut_lang expr http://127.0.0.1:18080 lang so method main module go; }\n",
        "query { make socket_match expr process_match datasource internal action ut_action; }\n",
        "system { sysctl vm.overcommit_memory firewall; }\n",
        "x509 { name ut-x509 path /tmp/certs match .pem password secret type pem; }\n",
        "modules { jvm /usr/lib/libjvm.so; }\n"
    };
    const char *keys[] = { "resolver", "scheduler", "action", "lang", "query", "system", "x509", "modules" };

    json_error_t error;
    for (int f = 0; f < 8; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            json_is_array(child) ? json_array_size(child) > 0 : json_object_size(child) > 0);
        json_decref(part);
    }
}

void test_config_plain_globals_and_channels()
{
    const char *conf =
        "log_level 4;\n"
        "grok_patterns /patterns/a.grok /patterns/b.grok;\n"
        "log_channel {\n"
        "  name global-ch;\n"
        "  dest file:///var/log/alligator-global.log;\n"
        "}\n"
        "system {\n"
        "  base;\n"
        "  network;\n"
        "  log_level info;\n"
        "  log_channel global-ch;\n"
        "  firewall;\n"
        "  cadvisor add_label=team:infra;\n"
        "}\n"
        "aggregate {\n"
        "  json http://127.0.0.1:9100/metrics log_level=debug log_channel=global-ch;\n"
        "  redis tcp://127.0.0.1:6379 log_level=info;\n"
        "  blackbox tcp://127.0.0.1:80;\n"
        "  log \"/var/log/messages\";\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, json_integer_value(json_object_get(root, "log_level")));
    json_t *grok = json_object_get(root, "grok_patterns");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, grok);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(grok));

    json_t *system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "global-ch",
        json_string_value(json_object_get(system, "log_channel")));

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, json_array_size(aggregate));

    json_decref(root);
}

void test_config_plain_persistence_block()
{
    const char *conf = "persistence { directory /tmp/alligator-ut; }\n";
    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *persistence = json_object_get(root, "persistence");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, persistence);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/alligator-ut",
        json_string_value(json_object_get(persistence, "directory")));
    json_decref(root);
}

void test_config_plain_persistence_promql()
{
    const char *conf =
        "persistence {\n"
        " directory /tmp/alligator-ut;\n"
        " promql 'metric_name{label=\"x\"}';\n"
        " promql other_metric;\n"
        "}\n";
    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *persistence = json_object_get(root, "persistence");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, persistence);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/alligator-ut",
        json_string_value(json_object_get(persistence, "directory")));
    json_t *promql = json_object_get(persistence, "promql");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, promql);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_array(promql));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(promql));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "metric_name{label=\"x\"}",
        json_string_value(json_array_get(promql, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "other_metric",
        json_string_value(json_array_get(promql, 1)));
    json_decref(root);
}

void test_config_plain_persistence_promql_unquoted()
{
    const char *conf =
        "persistence {\n"
        "    promql node_cpu_seconds_total{mode=\"idle\"};\n"
        "    directory /var/lib/alligator;\n"
        "    period 30;\n"
        "}\n";
    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *persistence = json_object_get(root, "persistence");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, persistence);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/var/lib/alligator",
        json_string_value(json_object_get(persistence, "directory")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 30,
        (int)json_integer_value(json_object_get(persistence, "period")));
    json_t *promql = json_object_get(persistence, "promql");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, promql);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_array(promql));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(promql));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "node_cpu_seconds_total{mode=\"idle\"}",
        json_string_value(json_array_get(promql, 0)));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "directory"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "period"));
    json_decref(root);
}

void test_config_plain_more_top_level_blocks()
{
    const char *fragments[] = {
        "cluster { name ut-cluster size 1000 replica_factor 2 sharding_key __name__ servers localhost:1111 localhost:1112; }\n",
        "probe { name ut-icmp prober icmp timeout 5000 loop 10 percent 0.5; }\n",
        "namespace { name ut-ns-plain max_emit 3; }\n",
        "threaded_loop { name ut-loop threads 4; }\n",
        "instance { name ut-instance-host; }\n"
    };
    const char *keys[] = { "cluster", "probe", "namespace", "threaded_loop", "instance" };

    json_error_t error;
    for (int f = 0; f < 5; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            json_is_array(child) ? json_array_size(child) > 0 : json_object_size(child) > 0);
        json_decref(part);
    }
}

void test_config_plain_grok_mtail_chromecdp_blocks()
{
    const char *fragments[] = {
        "grok { key dmesg; name dmesg_event; type gauge; value process; match '%{TIMESTAMP}] %{WORD:process} %{NUMBER:size}'; "
        "counter dmesg_counter process; gauge dmesg_size size; quantiles dmesg_q response_time 0.99 0.5; "
        "splited_tags \", \" upstream_status upstream_addr; splited_inherit_tag server_name; }\n",
        "mtail { name nginx_mtail; script /etc/alligator/mtail/nginx.mtail; log_level_vm debug; }\n",
        "chromecdp { executable /usr/bin/chromium-browser; port 9222; https://example.com; "
        "log_level debug; timeout 30s; }\n",
        "aggregate { grok file:///var/log/nginx-access.log name=nginx log_level=off; "
        "blackbox https://example.com threaded_loop_name=small; }\n",
        "grok { key customword; name customword; type constant; value 1; match '%{WORD:word}'; }\n",
        "grok { key logonly; name logonly; type none; match '%{GREEDYDATA:message}'; }\n"
    };
    const char *keys[] = { "grok", "mtail", "chromecdp", "aggregate", "grok", "grok" };

    json_error_t error;
    for (int f = 0; f < 6; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            json_is_array(child) ? json_array_size(child) > 0 : json_object_size(child) > 0);
        if (f == 0) {
            json_t *g0 = json_array_get(child, 0);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, g0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "gauge",
                json_string_value(json_object_get(g0, "type")));
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(g0, "gauge"));
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
                json_is_array(json_object_get(g0, "gauge")));
        }
        if (f == 4) {
            json_t *g0 = json_array_get(child, 0);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, g0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "constant",
                json_string_value(json_object_get(g0, "type")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "1",
                json_string_value(json_object_get(g0, "value")));
        }
        if (f == 5) {
            json_t *g0 = json_array_get(child, 0);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, g0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "none",
                json_string_value(json_object_get(g0, "type")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "logonly",
                json_string_value(json_object_get(g0, "name")));
        }
        json_decref(part);
    }
}

void test_config_plain_aggregate_url_with_equals()
{
    const char *conf =
        "aggregate {\n"
        "  kafka kafka://127.0.0.1:9093?security.protocol=SSL&ssl.ca.location=/etc/kafka/ca.crt;\n"
        "}\n";
    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate));

    json_t *agg = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "kafka://127.0.0.1:9093?security.protocol=SSL&ssl.ca.location=/etc/kafka/ca.crt",
        json_string_value(json_object_get(agg, "url")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        json_object_get(agg, "kafka://127.0.0.1:9093?security.protocol"));
    json_decref(root);

    /* url followed by options, then a url-only entry (semicolon on the url token) */
    const char *conf2 =
        "aggregate {\n"
        "  kafka kafka://127.0.0.1:9093?security.protocol=SSL log_level=info;\n"
        "  kafka kafka://127.0.0.1:9094?security.protocol=SSL;\n"
        "}\n";
    s = string_new();
    string_cat(s, (char *)conf2, strlen(conf2));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(aggregate));

    agg = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "kafka://127.0.0.1:9093?security.protocol=SSL",
        json_string_value(json_object_get(agg, "url")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "info",
        json_string_value(json_object_get(agg, "log_level")));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        json_object_get(agg, "kafka://127.0.0.1:9093?security.protocol"));

    agg = json_array_get(aggregate, 1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "kafka://127.0.0.1:9094?security.protocol=SSL",
        json_string_value(json_object_get(agg, "url")));
    json_decref(root);
}

void test_config_plain_jmx_colon_and_rules(void)
{
    const char *conf =
        "aggregate {\n"
        "  jmx jmx://127.0.0.1:19191/jmxrmi username=monitorRole password='sec:ret' "
        "jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose "
        "jmx_include_object_attributes='{\"java.lang:type=Memory\":[\"HeapMemoryUsage\"]}' "
        "jmx_rules='[{\"pattern\":\"java.lang<type=Memory><used>HeapMemoryUsage: (.*)\",\"name\":\"jvm_memory_heap\"}]' "
        "jmx_exporter_names=on jmx_lowercase_output_name=on;\n"
        "}\n";
    string *s = string_new();
    char *json_s;
    json_error_t error;
    json_t *root;
    json_t *agg;
    json_t *rules;

    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    agg = json_array_get(json_object_get(root, "aggregate"), 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "monitorRole",
        json_string_value(json_object_get(agg, "username")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "sec:ret",
        json_string_value(json_object_get(agg, "password")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java.lang:type=Memory",
        json_string_value(json_object_get(agg, "jmx_include_object_name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "Verbose",
        json_string_value(json_object_get(agg, "jmx_exclude_attribute")));
    rules = json_object_get(agg, "jmx_rules");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rules);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_array(rules));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jvm_memory_heap",
        json_string_value(json_object_get(json_array_get(rules, 0), "name")));
    {
        json_t *amap = json_object_get(agg, "jmx_include_object_attributes");
        json_t *attrs;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amap);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_object(amap));
        attrs = json_object_get(amap, "java.lang:type=Memory");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, attrs);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "HeapMemoryUsage",
            json_string_value(json_array_get(attrs, 0)));
    }
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on",
        json_string_value(json_object_get(agg, "jmx_exporter_names")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on",
        json_string_value(json_object_get(agg, "jmx_lowercase_output_name")));
    json_decref(root);

    conf =
        "aggregate {\n"
        "  jmx jmx://127.0.0.1:19191/jmxrmi password=sec:ret "
        "jmx_include_object_name=java.lang:type=Memory;\n"
        "}\n";
    s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    agg = json_array_get(json_object_get(root, "aggregate"), 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, agg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "sec:ret",
        json_string_value(json_object_get(agg, "password")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java.lang:type=Memory",
        json_string_value(json_object_get(agg, "jmx_include_object_name")));
    json_decref(root);
}

void test_config_plain_long_word_tokenizer_bounds(void)
{
    const size_t inner_len = 1198;
    size_t conf_sz = inner_len + 96;
    char *conf = calloc(1, conf_sz);
    size_t pos;
    string *s;
    char *json_s;
    json_error_t error;
    json_t *root;
    json_t *system;
    json_t *pf;
    json_t *funcs;
    const char *name;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, conf);
    pos = (size_t)snprintf(conf, conf_sz, "system {\n  perf_functions [");
    memset(conf + pos, 'a', inner_len);
    pos += inner_len;
    snprintf(conf + pos, conf_sz - pos, "];\n}\n");

    s = string_new();
    string_cat(s, conf, strlen(conf));
    free(conf);
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    pf = json_object_get(system, "perf_functions");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pf);
    funcs = json_object_get(pf, "functions");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, funcs);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(funcs));
    name = json_string_value(json_array_get(funcs, 0));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)inner_len, (int)strlen(name));
    json_decref(root);

    /* glued ';' on a 1002-byte url (delimiter past tmp copy) still closes the entry */
    conf_sz = 1200;
    conf = calloc(1, conf_sz);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, conf);
    pos = (size_t)snprintf(conf, conf_sz,
        "aggregate {\n  kafka http://127.0.0.1/");
    memset(conf + pos, 'b', 990);
    pos += 990;
    snprintf(conf + pos, conf_sz - pos,
        ";\n  kafka http://127.0.0.2/;\n}\n");

    s = string_new();
    string_cat(s, conf, strlen(conf));
    free(conf);
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2,
        json_array_size(json_object_get(root, "aggregate")));
    json_decref(root);
}

void test_config_plain_aggregate_rich_variants()
{
    const char *conf =
        "aggregate {\n"
        "  snmp udp://public@192.0.2.1:161/1.3.6.1.2.1.1.3.0;\n"
        "  beanstalkd tcp://127.0.0.1:11300;\n"
        "  consul-configuration http://127.0.0.1:8500;\n"
        "  consul-discovery http://127.0.0.1:8500;\n"
        "  parser http://127.0.0.1:9100/metrics;\n"
        "  redis tcp://127.0.0.1:6379 add_label=team:core tls_certificate=/tmp/c.crt tls_key=/tmp/c.key tls_ca=/tmp/ca.crt;\n"
        "  https https://example.com follow_redirects=5;\n"
        "  mongodb mongodb://127.0.0.1:27017;\n"
        "  mtail file:///var/log/syslog name=syslog_mtail;\n"
        "  blackbox https://example.org period=30s;\n"
        "  json http://127.0.0.1:9200/_nodes/stats;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate) >= 8);
    json_decref(root);
}

void test_config_plain_mega_document()
{
    const char *conf =
        "log_level 3;\n"
        "grok_patterns /patterns/a.grok /patterns/b.grok;\n"
        "log_channel { name mega-ch; dest file:///var/log/mega.log; }\n"
        "persistence { directory /var/lib/alligator; }\n"
        "ttl 120;\n"
        "cluster { name mega-cluster size 10 replica_factor 2 sharding_key __name__ servers h1:1111 h2:1112; }\n"
        "instance { name mega-inst; }\n"
        "namespace { name mega-ns max_emit 0; }\n"
        "threaded_loop { name mega-loop threads 6; }\n"
        "resolver { udp://8.8.8.8:53; tcp://9.9.9.9:53; }\n"
        "scheduler { name mega_sched action mega_act expr count(x) period 60s datasource internal; }\n"
        "action { name mega_act expr http://127.0.0.1:8080 serializer openmetrics dry_run add_label=team:mega; }\n"
        "lang { key mega_lang expr http://127.0.0.1:8080/lang lang so method run module go; }\n"
        "query { make mega_q expr process_match datasource internal action mega_act; }\n"
        "probe { name mega_probe prober http valid_status_codes 2xx tls on; }\n"
        "system { base network firewall cadvisor add_label=host:mega; }\n"
        "x509 { name mega-x509 path /tmp/certs match .pem password x type pem; }\n"
        "modules { jvm /usr/lib/libjvm.so; }\n"
        "grok { key mega_grok; name mega_grok_name; match '%{WORD:w}'; counter mega_c w; }\n"
        "mtail { name mega_mtail script /tmp/mega.mtail log_level_vm debug; }\n"
        "chromecdp { executable /usr/bin/chromium port 9223 https://example.com timeout 30s; }\n"
        "puppeteer { https://example.org headers=Auth:tok env=K:V add_label=l:v; }\n"
        "entrypoint {\n"
        "  handler prometheus;\n"
        "  tcp 8080 udp 514 tls 8443;\n"
        "  unix /tmp/mega.sock unixgram /tmp/mega.g;\n"
        "  namespace mega-ns cluster mega-cluster instance mega-inst;\n"
        "  allow 10.0.0.0/8 deny 192.168.0.0/16;\n"
        "  mapping path1 api v1;\n"
        "  log_level debug log_channel mega-ch;\n"
        "  ttl 30s threads 4 metric_aggregation true key mega-ep;\n"
        "}\n"
        "aggregate {\n"
        "  json http://127.0.0.1:9100/metrics log_level=info log_channel=mega-ch;\n"
        "  redis tcp://127.0.0.1:6379 add_label=db:redis;\n"
        "  snmp udp://public@127.0.0.1:161/1.3.6.1.2.1.1.1.0;\n"
        "  parser http://127.0.0.1:8080/status;\n"
        "  https https://example.com follow_redirects=3;\n"
        "  blackbox https://google.com period=60s;\n"
        "  log \"/var/log/syslog\" log_channel_raw=mega-ch;\n"
        "  grok file:///var/log/nginx.log name=nginx;\n"
        "  mtail file:///var/log/app.log name=mega_mtail;\n"
        "  beanstalkd tcp://127.0.0.1:11300;\n"
        "  mongodb mongodb://127.0.0.1:27017;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, json_integer_value(json_object_get(root, "log_level")));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "entrypoint"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "aggregate"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "grok"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "mtail"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "chromecdp"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "puppeteer"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "cluster"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        json_array_size(json_object_get(root, "aggregate")) >= 8);
    json_decref(root);
}

void test_config_plain_probe_scheduler_variants()
{
    const char *fragments[] = {
        "probe { name ut_probe_http prober http valid_status_codes 2xx tls on timeout 5s; }\n",
        "probe { name ut_probe_tcp prober tcp valid_status_codes 200,404; }\n",
        "probe { name ut_probe_grpc; prober grpc; service foo; }\n",
        "probe { name ut_probe_ns; prober icmp; namespace ut_probe_plain_ns; timeout 2s; }\n",
        "scheduler { name ut_sched_probe action ut_action expr count(up) period 15s datasource internal; }\n",
        "query { make ut_q_match expr process_match datasource internal action ut_action; }\n"
    };
    const char *keys[] = { "probe", "probe", "probe", "probe", "scheduler", "query" };

    json_error_t error;
    for (int f = 0; f < 6; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(child) > 0);
        if (f == 2) {
            json_t *p0 = json_array_get(child, 0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_grpc", json_string_value(json_object_get(p0, "name")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "grpc", json_string_value(json_object_get(p0, "prober")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "foo", json_string_value(json_object_get(p0, "service")));
        }
        if (f == 3) {
            json_t *p0 = json_array_get(child, 0);
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_ns", json_string_value(json_object_get(p0, "name")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "icmp", json_string_value(json_object_get(p0, "prober")));
            assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_probe_plain_ns", json_string_value(json_object_get(p0, "namespace")));
        }
        json_decref(part);
    }
}

void test_config_plain_log_scalars_block()
{
    const char *conf =
        "log_level debug;\n"
        "log_dest stderr;\n"
        "log_form json;\n"
        "log_time 1;\n"
        "log_time_format rfc3339;\n"
        "aggregate_period 45s;\n"
        "process_shell /bin/sh;\n"
        "metrictree_hashfunc crc32;\n";
    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "log_level"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "log_dest"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "metrictree_hashfunc"));
    json_decref(root);
}

void test_config_plain_extra_blocks_batch()
{
    const char *fragments[] = {
        "instance { name ut-inst-plain; }\n",
        "namespace { name ut-ns-a max_emit 1; }\nnamespace { name ut-ns-b max_emit 0; }\n",
        "probe { name ut-probe-http prober http valid_status_codes 2xx timeout 3s; }\n",
        "probe { name ut-probe-icmp prober icmp timeout 2000; }\n",
        "cluster { name ut-cl-plain size 500 replica_factor 1 servers s1:1111 s2:1112; }\n",
        "x509 { name ut-x509-b path /tmp/pem match .crt password p type pem; }\n",
        "modules { mod_a /lib/a.so; mod_b /lib/b.so; }\n",
        "puppeteer { https://example.com env=K:V; }\n",
        "chromecdp { executable /usr/bin/chromium port 9222 https://page.example timeout 10s; }\n"
    };
    const char *keys[] = {
        "instance", "namespace", "probe", "probe",
        "cluster", "x509", "modules", "puppeteer", "chromecdp"
    };

    json_error_t error;
    for (int f = 0; f < 9; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            json_is_array(child) ? json_array_size(child) > 0 : json_object_size(child) > 0);
        json_decref(part);
    }
}

void test_config_plain_action_query_lang_batch()
{
    const char *fragments[] = {
        "action { name ut_pq_a1 expr http://127.0.0.1:1 serializer json dry_run content_type_json; }\n",
        "action { name ut_pq_a2 expr udp://127.0.0.1:2 serializer openmetrics dry_run add_label=team:core; }\n",
        "action { name ut_pq_a3 expr http://127.0.0.1:3 serializer influxdb dry_run follow_redirects 2; }\n",
        "action { name ut_pq_a4 expr http://127.0.0.1:4 serializer graphite dry_run namespace ut_pq_ns; }\n",
        "action { name ut_pq_a5 expr cassandra://127.0.0.1:9042 serializer cassandra dry_run; }\n",
        "action { name ut_pq_a6 expr http://127.0.0.1:6 serializer clickhouse dry_run; }\n",
        "action { name ut_pq_a7 expr http://127.0.0.1:7 serializer postgresql dry_run; }\n",
        "action { name ut_pq_a8 expr http://127.0.0.1:8 serializer elasticsearch dry_run; }\n",
        "query { make ut_pq_q1 expr up datasource internal action ut_pq_a1; }\n",
        "query { make ut_pq_q2 expr process_match datasource internal action ut_pq_a2; }\n",
        "query { make ut_pq_q3 expr count(x) datasource internal action ut_pq_a3; }\n",
        "scheduler { name ut_pq_sched action ut_pq_a1 expr sum(up) period 30s datasource internal; }\n",
        "lang { key ut_pq_lang expr http://127.0.0.1/lang lang so method run module go file /tmp/ut.txt; }\n",
        "resolver { udp://8.8.4.4:53; tcp://1.1.1.1:53; }\n"
    };
    const char *keys[] = {
        "action", "action", "action", "action", "action", "action", "action", "action",
        "query", "query", "query", "scheduler", "lang", "resolver"
    };

    json_error_t error;
    for (int f = 0; f < 14; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            json_is_array(child) ? json_array_size(child) > 0 : json_object_size(child) > 0);
        json_decref(part);
    }
}

void test_config_plain_entrypoint_batch2()
{
    const char *fragments[] = {
        "entrypoint { handler prometheus tcp 8080 namespace ut_ep_ns; }\n",
        "entrypoint { handler json udp 514 allow 10.0.0.0/8 deny 192.168.0.0/16; }\n",
        "entrypoint { handler openmetrics format prometheus tls 8443 unix /tmp/ut.sock key ut_ep_key; }\n",
        "entrypoint { handler graphite unixgram /tmp/ut.g mapping path1 api v1 threads 2; }\n",
        "entrypoint { handler influxdb tcp 8086 log_level debug metric_aggregation true ttl 60s; }\n"
    };

    json_error_t error;
    for (int f = 0; f < 5; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, "entrypoint");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(child) > 0);
        json_decref(part);
    }
}

void test_config_plain_timing_repeat_globals()
{
    const char *conf =
        "synchronization_period 120s;\n"
        "tls_collect_period 300s;\n"
        "query_repeat 5;\n"
        "cluster_repeat 2;\n"
        "aggregator_repeat 3;\n"
        "workers auto;\n"
        "ttl 900;\n"
        "system_collect_period 75;\n"
        "query_period 20s;\n"
        "grok_patterns /tmp/a.grok /tmp/b.grok;\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "synchronization_period"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "query_repeat"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "grok_patterns"));
    json_decref(root);
}

void test_config_plain_aggregate_more_subtypes()
{
    const char *conf =
        "aggregate {\n"
        "  log \"/var/log/messages\" log_channel_raw=raw-ch;\n"
        "  consul-configuration http://127.0.0.1:8500/v1/kv/;\n"
        "  consul-discovery http://127.0.0.1:8500/v1/catalog/services;\n"
        "  parser http://127.0.0.1:9100/metrics period=30s;\n"
        "  https https://example.com follow_redirects=2 tls_verify=off;\n"
        "  mongodb mongodb://127.0.0.1:27017/?authSource=admin;\n"
        "  mtail file:///var/log/nginx-access.log name=nginx_mtail;\n"
        "  beanstalkd tcp://127.0.0.1:11300;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate) >= 6);
    json_decref(root);
}

static void test_config_plain_mega_document_v2()
{
    const char *conf =
        "log_level info;\n"
        "log_dest syslog;\n"
        "log_form plain;\n"
        "workers 8;\n"
        "ttl 240;\n"
        "synchronization_period 90s;\n"
        "tls_collect_period 600s;\n"
        "query_repeat 4;\n"
        "cluster_repeat 1;\n"
        "aggregator_repeat 2;\n"
        "grok_patterns /opt/grok/a.grok;\n"
        "log_channel { name v2-ch; dest file:///var/log/v2.log; }\n"
        "persistence { directory /var/lib/alligator-v2; }\n"
        "cluster { name v2-cluster size 20 replica_factor 3 servers n1:1111 n2:1112 n3:1113; }\n"
        "instance { name v2-inst; }\n"
        "namespace { name v2-ns max_emit 1; }\n"
        "threaded_loop { name v2-loop threads 8; }\n"
        "resolver { udp://1.0.0.1:53; }\n"
        "scheduler { name v2_sched action v2_act expr avg(cpu) period 45s datasource internal; }\n"
        "action { name v2_act expr http://127.0.0.1:9090 serializer prometheus dry_run; }\n"
        "lang { key v2_lang expr http://127.0.0.1:9090/lang lang so method run module go; }\n"
        "query { make v2_q expr present(up) datasource internal action v2_act; }\n"
        "probe { name v2_probe prober tcp valid_status_codes 200 timeout 1s; }\n"
        "system { base disk smart interrupts load add_label=site:v2; }\n"
        "x509 { name v2-x509 path /etc/ssl match .key password z type pem; }\n"
        "modules { custom /opt/libcustom.so; }\n"
        "entrypoint { tcp 19190; metric_filter { exclude_label dc us match_type strict; }; }\n"
        "metricstransform { include v2_.* match_type regexp label dc regex '^(.+)$' replacement 'dc-$1'; }\n"
        "grok { key v2_grok; name v2_grok_name; match '%{NUMBER:n}'; counter v2_c n; }\n"
        "mtail { name v2_mtail script /tmp/v2.mtail; }\n"
        "chromecdp { executable /usr/bin/chrome port 9224 https://v2.example timeout 20s; }\n"
        "puppeteer { https://v2.example headers=H:V env=E:1; }\n"
        "entrypoint {\n"
        "  handler influxdb;\n"
        "  tcp 9091 udp 5514;\n"
        "  namespace v2-ns cluster v2-cluster instance v2-inst;\n"
        "  allow 172.16.0.0/12;\n"
        "  mapping metrics prom v2;\n"
        "  log_channel v2-ch;\n"
        "}\n"
        "aggregate {\n"
        "  json http://127.0.0.1:9200/_cluster/health;\n"
        "  redis tcp://127.0.0.1:6380;\n"
        "  snmp udp://public@127.0.0.1:161/1.3.6.1.2.1.1.5.0;\n"
        "  parser http://127.0.0.1:8080/status;\n"
        "  https https://v2.example follow_redirects=1;\n"
        "  blackbox https://example.net period=45s;\n"
        "  log \"/var/log/v2.log\";\n"
        "  grok file:///var/log/v2-nginx.log name=v2nginx;\n"
        "  mtail file:///var/log/v2-app.log name=v2_mtail;\n"
        "  beanstalkd tcp://127.0.0.1:11301;\n"
        "  mongodb mongodb://127.0.0.1:27018;\n"
        "  consul-configuration http://127.0.0.1:8500;\n"
        "  consul-discovery http://127.0.0.1:8500;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "entrypoint"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "metricstransform"));
    {
        json_t *eps = json_object_get(root, "entrypoint");
        int found_mf = 0;
        size_t ei;
        for (ei = 0; eps && json_is_array(eps) && ei < json_array_size(eps); ei++) {
            if (json_object_get(json_array_get(eps, ei), "metric_filter")) {
                found_mf = 1;
                break;
            }
        }
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, found_mf);
    }
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        json_array_size(json_object_get(root, "aggregate")) >= 10);
    json_decref(root);
}

void test_config_plain_reject_transform_batch()
{
    const char *fragments[] = {
        "entrypoint { tcp 19191; metric_filter { exclude_label env prod match_type strict; exclude_label role; }; }\n",
        "metricstransform { include ut_mt_.* match_type regexp label host regex '^(.+)$' replacement 'h-$1'; }\n",
        "query { make ut_rej_q expr up datasource internal action ut_rej_a; }\n"
        "action { name ut_rej_a expr http://127.0.0.1:9 serializer json dry_run; }\n"
    };
    const char *keys[] = { "entrypoint", "metricstransform", "query" };

    json_error_t error;
    for (int f = 0; f < 3; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        json_decref(part);
    }
}

void test_config_plain_action_serializer_plain_batch()
{
    const char *serializers[] = {
        "json", "openmetrics", "graphite", "influxdb", "statsd",
        "dogstatsd", "dynatrace", "carbon2", "dsv", "elasticsearch",
        "cassandra", "clickhouse", "postgresql", "mongodb", "otlp"
    };
    json_error_t error;
    for (int i = 0; i < 15; i++) {
        char conf[256];
        snprintf(conf, sizeof(conf),
            "action { name ut_ser_plain_%d expr http://127.0.0.1:%d serializer %s dry_run; }\n",
            i, 20000 + i, serializers[i]);
        string *s = string_new();
        string_cat(s, conf, strlen(conf));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *action = json_object_get(part, "action");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, action);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(action) > 0);
        json_decref(part);
    }
}

void test_config_plain_fragment_library()
{
    const char *fragments[] = {
        "log_channel { name frag-ch1; dest stderr; }\n",
        "log_channel { name frag-ch2; dest file:///tmp/f.log; }\n",
        "persistence { directory /tmp/frag-persist; }\n",
        "resolver { udp://8.8.8.8:53; }\n",
        "resolver { tcp://9.9.9.9:53; }\n",
        "instance { name frag-inst-1; }\n",
        "instance { name frag-inst-2; }\n",
        "namespace { name frag-ns-1 max_emit 0; }\n",
        "namespace { name frag-ns-2 max_emit 5; }\n",
        "threaded_loop { name frag-loop-1 threads 2; }\n",
        "threaded_loop { name frag-loop-2 threads 6; }\n",
        "cluster { name frag-cl size 100 replica_factor 1 servers a:1 b:2; }\n",
        "probe { name frag-probe-http prober http timeout 3s; }\n",
        "probe { name frag-probe-icmp prober icmp timeout 1000; }\n",
        "scheduler { name frag-sched action frag-act expr count(x) period 10s datasource internal; }\n",
        "action { name frag-act expr http://127.0.0.1:1 serializer json dry_run; }\n",
        "query { make frag-q expr up datasource internal action frag-act; }\n",
        "lang { key frag-lang expr http://127.0.0.1/l lang so method run module go; }\n",
        "x509 { name frag-x509 path /tmp/p match .pem type pem password p; }\n",
        "modules { m1 /lib/m1.so; m2 /lib/m2.so; }\n",
        "puppeteer { https://frag.example env=K:V; }\n",
        "chromecdp { executable /usr/bin/chromium port 9222 https://frag.example timeout 5s; }\n",
        "grok { key frag-grok; name frag_grok_n; match '%{WORD:w}'; counter frag_c w; }\n",
        "mtail { name frag-mtail script /tmp/frag.mtail; }\n",
        "system { base network firewall cadvisor; }\n",
        "entrypoint { tcp 19192; metric_exclude_label team ops match_type strict; }\n",
        "metricstransform { include frag_.* match_type strict label k regex '^(.+)$' replacement '$1'; }\n",
        "entrypoint { handler prometheus tcp 19999; }\n",
        "aggregate { json http://127.0.0.1:9100/metrics; }\n",
        "aggregate { snmp udp://public@127.0.0.1:161/1.3.6.1.2.1.1.1.0; }\n"
    };
    const char *keys[] = {
        "log_channel", "log_channel", "persistence", "resolver", "resolver",
        "instance", "instance", "namespace", "namespace", "threaded_loop",
        "threaded_loop", "cluster", "probe", "probe", "scheduler",
        "action", "query", "lang", "x509", "modules",
        "puppeteer", "chromecdp", "grok", "mtail", "system",
        "entrypoint", "metricstransform", "entrypoint", "aggregate", "aggregate"
    };

    json_error_t error;
    for (int f = 0; f < 30; f++) {
        string *s = string_new();
        string_cat(s, (char *)fragments[f], strlen(fragments[f]));
        char *json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        json_t *part = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
        json_t *child = json_object_get(part, keys[f]);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, child);
        json_decref(part);
    }
}

void test_config_generators_amtail_grok_paths()
{
    json_t *dst = json_object();

    amtail_node an = {0};
    an.name = "ut_mtail_gen";
    an.script = "/tmp/ut.mtail";
    an.key = "ut_mtail_key";
    amtail_generate_conf(dst, &an);

    json_t *mtail = json_object_get(dst, "mtail");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mtail);
    json_t *m0 = json_array_get(mtail, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_mtail_gen",
        json_string_value(json_object_get(m0, "name")));

    grok_node gn = {0};
    gn.name = "ut_grok_name";
    gn.value = "bytes";
    gn.match = string_init_dup("%{WORD:word}");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gn.match);

    grok_ds gps = {0};
    gps.key = "ut_grok_key";
    gps.hash = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gps.hash);
    alligator_ht_insert(gps.hash, &gn.node, &gn, tommy_strhash_u32(0, gn.name));
    grok_generate_conf(dst, &gps);

    json_t *grok = json_object_get(dst, "grok");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, grok);
    json_t *g0 = json_array_get(grok, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, g0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "ut_grok_key",
        json_string_value(json_object_get(g0, "key")));

    string_free(gn.match);
    alligator_ht_done(gps.hash);
    free(gps.hash);
    json_decref(dst);
}

void test_config_get_amtail_grok_runtime_paths()
{
    alligator_ht *saved_amtail = ac->amtail;
    alligator_ht *saved_grok = ac->grok;

    ac->amtail = alligator_ht_init(NULL);
    ac->grok = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->amtail);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->grok);

    amtail_node *an = calloc(1, sizeof(*an));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, an);
    an->name = strdup("ut_runtime_mtail");
    an->script = strdup("/tmp/runtime.mtail");
    alligator_ht_insert(ac->amtail, &an->node, an, tommy_strhash_u32(0, an->name));

    grok_node *gn = calloc(1, sizeof(*gn));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gn);
    gn->name = strdup("ut_runtime_grok");
    gn->value = strdup("value");
    gn->match = string_init_dup("%{NUMBER:n}");
    grok_ds *gps = calloc(1, sizeof(*gps));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gps);
    gps->key = strdup("runtime_grok_key");
    gps->hash = alligator_ht_init(NULL);
    alligator_ht_insert(gps->hash, &gn->node, gn, tommy_strhash_u32(0, gn->name));
    alligator_ht_insert(ac->grok, &gps->node, gps, tommy_strhash_u32(0, gps->key));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "mtail"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "grok"));
    json_decref(root);

    alligator_ht_done(ac->amtail);
    alligator_ht_done(ac->grok);
    free(an->name);
    free(an->script);
    free(an);
    string_free(gn->match);
    free(gn->name);
    free(gn->value);
    free(gn);
    alligator_ht_done(gps->hash);
    free(gps->hash);
    free(gps->key);
    free(gps);
    free(ac->amtail);
    free(ac->grok);
    ac->amtail = saved_amtail;
    ac->grok = saved_grok;
}

void test_config_get_cluster_chromecdp_runtime_paths()
{
    alligator_ht *saved_cluster = ac->cluster;
    alligator_ht *saved_puppeteer = ac->puppeteer;
    alligator_ht *saved_chromecdp = ac->chromecdp;
    char *saved_exec = ac->chromecdp_exec;

    ac->cluster = alligator_ht_init(NULL);
    ac->puppeteer = alligator_ht_init(NULL);
    ac->chromecdp = alligator_ht_init(NULL);
    ac->chromecdp_exec = "/usr/bin/chromium";
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->cluster);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->puppeteer);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->chromecdp);

    cluster_node *cn = calloc(1, sizeof(*cn));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cn);
    cn->name = "ut-runtime-cluster";
    cn->servers_size = 2;
    cn->replica_factor = 2;
    cn->servers = calloc(2, sizeof(*cn->servers));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cn->servers);
    cn->servers[0].name = "h1:1111";
    cn->servers[1].name = "h2:1112";
    alligator_ht_insert(ac->cluster, &cn->node, cn, tommy_strhash_u32(0, cn->name));

    puppeteer_node *pn = calloc(1, sizeof(*pn));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pn);
    pn->url = string_init_dup("https://ut.example");
    pn->value = "{\"timeout\":30}";
    alligator_ht_insert(ac->puppeteer, &pn->node, pn, tommy_strhash_u32(0, pn->url->s));

    cdp_node *cdp = calloc(1, sizeof(*cdp));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cdp);
    cdp->url = string_init_dup("https://page.example");
    cdp->value = "{\"wait\":1}";
    alligator_ht_insert(ac->chromecdp, &cdp->node, cdp, tommy_strhash_u32(0, cdp->url->s));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "cluster"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "puppeteer"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "chromecdp"));
    json_decref(root);

    string_free(pn->url);
    free(pn);
    string_free(cdp->url);
    free(cdp);
    free(cn->servers);
    free(cn);

    alligator_ht_done(ac->cluster);
    alligator_ht_done(ac->puppeteer);
    alligator_ht_done(ac->chromecdp);
    free(ac->cluster);
    free(ac->puppeteer);
    free(ac->chromecdp);
    ac->cluster = saved_cluster;
    ac->puppeteer = saved_puppeteer;
    ac->chromecdp = saved_chromecdp;
    ac->chromecdp_exec = saved_exec;
}

void test_config_get_aggregator_rich_runtime_paths()
{
    alligator_ht *saved_aggr = ac->aggregators;
    ac->aggregators = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->key = strdup("json:https://user:secret@127.0.0.1:9100/metrics");
    carg->url = "https://user:secret@127.0.0.1:9100/metrics";
    carg->tls_ca_file = "/tmp/ca.pem";
    carg->tls_cert_file = "/tmp/cert.pem";
    carg->tls_key_file = "/tmp/key.pem";
    carg->tls_server_name = "metrics.local";
    carg->parser_name = "json";
    carg->follow_redirects = 3;
    carg->period = 60;
    carg->threaded_loop_name = "mega-loop";
    carg->log_level = L_DEBUG;
    carg->state = FILESTAT_STATE_SAVE;
    carg->notify = 1;
    carg->script = "/tmp/script.sh";
    carg->bind_address = strdup("10.0.0.1");
    carg->bind_port = 8080;
    carg->buffer_request_size = 4096;
    carg->buffer_response_size = 8192;
    carg->labels = alligator_ht_init(NULL);
    labels_hash_insert_nocache(carg->labels, "team", "core");
    carg->log_ch = log_channel_upsert("agg-ch", "file:///tmp/agg.log", -1, -1, NULL, -1, NULL);
    carg->pquery = calloc(1, sizeof(char *));
    carg->pquery[0] = strdup("sum(up)");
    carg->pquery_size = 1;
    carg->metricstransform = json_loads(
        "{\"transforms\":[{\"include\":\"up\",\"match_type\":\"strict\",\"operations\":"
        "[{\"action\":\"update_label\",\"label\":\"instance\",\"value_actions\":"
        "[{\"regex\":\".*\",\"replacement\":\"local\",\"replace_all\":true}]}]}]}",
        0, NULL);

    alligator_ht_insert(ac->aggregators, &(carg->context_node), carg, tommy_strhash_u32(0, carg->key));

    context_arg *carg2 = calloc(1, sizeof(*carg2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg2);
    carg2->key = strdup("grok:file:///var/log/app.log");
    carg2->url = "file:///var/log/app.log";
    carg2->parser_name = "grok";
    carg2->state = FILESTAT_STATE_STREAM;
    carg2->notify = 2;
    carg2->period = 120;
    alligator_ht_insert(ac->aggregators, &(carg2->context_node), carg2, tommy_strhash_u32(0, carg2->key));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(aggregate));
    json_decref(root);

    if (carg->metricstransform)
        json_decref(carg->metricstransform);
    free(carg->pquery[0]);
    free(carg->pquery);
    labels_hash_free(carg->labels);
    free(carg->bind_address);
    free(carg->key);
    free(carg);
    free(carg2->key);
    free(carg2);

    alligator_ht_done(ac->aggregators);
    free(ac->aggregators);
    ac->aggregators = saved_aggr;
}

void test_config_get_scheduler_x509_lang_runtime_paths()
{
    alligator_ht *saved_sched = ac->scheduler;
    alligator_ht *saved_x509 = ac->fs_x509;
    alligator_ht *saved_lang = ac->lang_aggregator;

    ac->scheduler = alligator_ht_init(NULL);
    ac->fs_x509 = alligator_ht_init(NULL);
    ac->lang_aggregator = alligator_ht_init(NULL);

    scheduler_node *sn = calloc(1, sizeof(*sn));
    sn->name = "ut_sched_rt";
    sn->action = "ut_action";
    sn->lang = "ut_lang";
    sn->datasource = "internal";
    sn->period = 30;
    sn->expr = string_init_dup("count(up)");
    alligator_ht_insert(ac->scheduler, &sn->node, sn, tommy_strhash_u32(0, sn->name));

    x509_fs_t *xf = calloc(1, sizeof(*xf));
    xf->name = "ut-x509-rt";
    xf->path = "/tmp/certs";
    xf->password = "secret";
    xf->type = X509_TYPE_PEM;
    xf->period = 3600;
    xf->match = string_tokens_new();
    string_tokens_push_dupn(xf->match, ".pem", 4);
    alligator_ht_insert(ac->fs_x509, &xf->node, xf, tommy_strhash_u32(0, xf->name));

    lang_options *lo = calloc(1, sizeof(*lo));
    lo->key = "ut_lang_rt";
    lo->lang = "so";
    lo->method = "main";
    lo->arg = "safe";
    lo->file = "/tmp/lang.txt";
    lo->serializer = METRIC_SERIALIZER_JSON;
    alligator_ht_insert(ac->lang_aggregator, &lo->node, lo, tommy_strhash_u32(0, lo->key));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "scheduler"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "x509"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "lang"));
    json_decref(root);

    string_free(sn->expr);
    free(sn);
    if (xf->match)
        string_tokens_free(xf->match);
    free(xf);
    free(lo);

    alligator_ht_done(ac->scheduler);
    alligator_ht_done(ac->fs_x509);
    alligator_ht_done(ac->lang_aggregator);
    free(ac->scheduler);
    free(ac->fs_x509);
    free(ac->lang_aggregator);
    ac->scheduler = saved_sched;
    ac->fs_x509 = saved_x509;
    ac->lang_aggregator = saved_lang;
}

void test_config_get_system_modules_runtime_paths()
{
    alligator_ht *saved_up = ac->system_userprocess;
    alligator_ht *saved_gp = ac->system_groupprocess;
    alligator_ht *saved_sc = ac->system_sysctl;
    alligator_ht *saved_mod = ac->modules;

    ac->system_userprocess = alligator_ht_init(NULL);
    ac->system_groupprocess = alligator_ht_init(NULL);
    ac->system_sysctl = alligator_ht_init(NULL);
    ac->modules = alligator_ht_init(NULL);

    userprocess_node *up = calloc(1, sizeof(*up));
    up->name = "nginx";
    alligator_ht_insert(ac->system_userprocess, &up->node, up, tommy_strhash_u32(0, up->name));

    userprocess_node *gp = calloc(1, sizeof(*gp));
    gp->name = "www-data";
    alligator_ht_insert(ac->system_groupprocess, &gp->node, gp, tommy_strhash_u32(0, gp->name));

    sysctl_node *sc = calloc(1, sizeof(*sc));
    sc->name = "vm.swappiness";
    alligator_ht_insert(ac->system_sysctl, &sc->node, sc, tommy_strhash_u32(0, sc->name));

    module_t *mod = calloc(1, sizeof(*mod));
    mod->key = "utmod";
    mod->path = "/tmp/utmod.so";
    alligator_ht_insert(ac->modules, &mod->node, mod, tommy_strhash_u32(0, mod->key));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "userprocess"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "sysctl"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "modules"));
    json_decref(root);

    free(up);
    free(gp);
    free(sc);
    free(mod);
    alligator_ht_done(ac->system_userprocess);
    alligator_ht_done(ac->system_groupprocess);
    alligator_ht_done(ac->system_sysctl);
    alligator_ht_done(ac->modules);
    free(ac->system_userprocess);
    free(ac->system_groupprocess);
    free(ac->system_sysctl);
    free(ac->modules);
    ac->system_userprocess = saved_up;
    ac->system_groupprocess = saved_gp;
    ac->system_sysctl = saved_sc;
    ac->modules = saved_mod;
}

void test_config_get_action_probe_query_runtime_paths()
{
    alligator_ht *saved_action = ac->action;
    alligator_ht *saved_probe = ac->probe;

    ac->action = alligator_ht_init(NULL);
    ac->probe = alligator_ht_init(NULL);

    action_node *an = calloc(1, sizeof(*an));
    an->name = strdup("ut_action_rt");
    an->expr = strdup("up == 0");
    an->expr_len = strlen(an->expr);
    an->serializer = METRIC_SERIALIZER_JSON;
    an->dry_run = 1;
    alligator_ht_insert(ac->action, &an->node, an, tommy_strhash_u32(0, an->name));

    probe_node *pn = calloc(1, sizeof(*pn));
    pn->name = strdup("ut_probe_rt");
    pn->prober_str = "http";
    pn->timeout = 1000;
    pn->method = HTTP_GET;
    alligator_ht_insert(ac->probe, &pn->node, pn, tommy_strhash_u32(0, pn->name));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "action"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(root, "probe"));
    json_decref(root);

    free(an->name);
    free(an->expr);
    free(an);
    free(pn->name);
    free(pn);
    alligator_ht_done(ac->action);
    alligator_ht_done(ac->probe);
    free(ac->action);
    free(ac->probe);
    ac->action = saved_action;
    ac->probe = saved_probe;
}

void test_config_get_system_flags_runtime_paths()
{
    uint8_t saved_base = ac->system_base;
    uint8_t saved_disk = ac->system_disk;
    uint8_t saved_network = ac->system_network;
    uint8_t saved_smart = ac->system_smart;
    uint8_t saved_ipmi = ac->system_ipmi;
    uint8_t saved_nvml = ac->system_nvml;
    uint8_t saved_dcgm = ac->system_dcgm;
    uint8_t saved_amdgpu = ac->system_amdgpu;
    uint8_t saved_macos_gpu = ac->system_macos_gpu;
    uint8_t saved_nfs = ac->system_nfs;
    uint8_t saved_wifi = ac->system_wifi;
    uint8_t saved_wireguard = ac->system_wireguard;
    uint8_t saved_zfs = ac->system_zfs;
    uint8_t saved_interrupts = ac->system_interrupts;
    uint8_t saved_memory = ac->system_memory;
    uint8_t saved_firewall = ac->system_firewall;
    uint8_t saved_ipset = ac->system_ipset;
    uint8_t saved_ipset_entries = ac->system_ipset_entries;
    uint8_t saved_cadvisor = ac->system_cadvisor;
    uint8_t saved_packages = ac->system_packages;
    uint8_t saved_services = ac->system_services;
    uint8_t saved_services_process = ac->system_services_process;
    uint8_t saved_process = ac->system_process;
    uint8_t saved_cpuavg = ac->system_cpuavg;
    char *saved_sysfs = ac->system_sysfs;
    char *saved_procfs = ac->system_procfs;
    char *saved_rundir = ac->system_rundir;

    ac->system_base = 1;
    ac->system_disk = 1;
    ac->system_network = 1;
    ac->system_smart = 1;
    ac->system_ipmi = 1;
    ac->system_nvml = 1;
    ac->system_dcgm = 1;
    ac->system_amdgpu = 1;
    ac->system_macos_gpu = 1;
    ac->system_nfs = 1;
    ac->system_wifi = 1;
    ac->system_wireguard = 1;
    ac->system_zfs = 1;
    ac->system_interrupts = 1;
    ac->system_memory = 1;
    ac->system_firewall = 1;
    ac->system_ipset = 1;
    ac->system_cadvisor = 1;
    ac->system_packages = 1;
    ac->system_services = 1;
    ac->system_services_process = 1;
    ac->system_process = 1;
    ac->system_cpuavg = 1;
    ac->system_sysfs = "/sys";
    ac->system_procfs = "/proc";
    ac->system_rundir = "/run";

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "base"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "network"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "firewall"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "cadvisor"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "nvml"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "dcgm"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "amdgpu"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "macos_gpu"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "nfs"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "wifi"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "wireguard"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_object_get(system, "zfs"));
    json_decref(root);

    ac->system_ipset_entries = 1;
    root = config_get();
    system = json_object_get(root, "system");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
    json_decref(root);

    ac->system_base = saved_base;
    ac->system_disk = saved_disk;
    ac->system_network = saved_network;
    ac->system_smart = saved_smart;
    ac->system_ipmi = saved_ipmi;
    ac->system_nvml = saved_nvml;
    ac->system_dcgm = saved_dcgm;
    ac->system_amdgpu = saved_amdgpu;
    ac->system_macos_gpu = saved_macos_gpu;
    ac->system_nfs = saved_nfs;
    ac->system_wifi = saved_wifi;
    ac->system_wireguard = saved_wireguard;
    ac->system_zfs = saved_zfs;
    ac->system_interrupts = saved_interrupts;
    ac->system_memory = saved_memory;
    ac->system_firewall = saved_firewall;
    ac->system_ipset = saved_ipset;
    ac->system_ipset_entries = saved_ipset_entries;
    ac->system_cadvisor = saved_cadvisor;
    ac->system_packages = saved_packages;
    ac->system_services = saved_services;
    ac->system_services_process = saved_services_process;
    ac->system_process = saved_process;
    ac->system_cpuavg = saved_cpuavg;
    ac->system_sysfs = saved_sysfs;
    ac->system_procfs = saved_procfs;
    ac->system_rundir = saved_rundir;
}

void test_config_get_entrypoint_rich_runtime_paths()
{
    alligator_ht *saved_ep = ac->entrypoints;
    ac->entrypoints = alligator_ht_init(NULL);

    context_arg *ep = calloc(1, sizeof(*ep));
    ep->key = strdup("ep-rich-rt");
    ep->ttl = 60;
    ep->threads = 8;
    ep->pingloop = 5;
    ep->api_enable = 1;
    ep->cluster = "ut-cluster";
    ep->instance = "ut-inst";
    ep->lang = "ut_lang";
    ep->name = "prometheus";
    ep->metric_aggregation = ENTRYPOINT_AGGREGATION_COUNT;
    ep->buffer_request_size = 2048;
    ep->buffer_response_size = 4096;
    ep->labels = alligator_ht_init(NULL);
    labels_hash_insert_nocache(ep->labels, "role", "front");
    alligator_ht_insert(ac->entrypoints, &(ep->context_node), ep, tommy_strhash_u32(0, ep->key));

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(entrypoint) > 0);
    json_decref(root);

    labels_hash_free(ep->labels);
    free(ep->key);
    free(ep);
    alligator_ht_done(ac->entrypoints);
    free(ac->entrypoints);
    ac->entrypoints = saved_ep;
}

void test_config_get_resolver_runtime_paths()
{
    resolver_data rd1 = {0}, rd2 = {0};
    host_aggregator_info *hi1 = calloc(1, sizeof(*hi1));
    host_aggregator_info *hi2 = calloc(1, sizeof(*hi2));
    hi1->host = strdup("1.1.1.1");
    hi1->url = strdup("udp://1.1.1.1:53");
    hi1->user = strdup("");
    hi1->transport_string = strdup("udp");
    snprintf(hi1->port, sizeof(hi1->port), "%s", "53");
    rd1.hi = hi1;
    hi2->host = strdup("8.8.8.8");
    hi2->url = strdup("tcp://8.8.8.8:53");
    hi2->user = strdup("");
    hi2->transport_string = strdup("tcp");
    snprintf(hi2->port, sizeof(hi2->port), "%s", "53");
    rd2.hi = hi2;

    resolver_data *old_srv_resolver[255] = {0};
    uint8_t old_resolver_size = ac->resolver_size;
    for (uint16_t i = 0; i < 255; ++i)
        old_srv_resolver[i] = ac->srv_resolver[i];
    ac->srv_resolver[0] = &rd1;
    ac->srv_resolver[1] = &rd2;
    ac->resolver_size = 2;

    json_t *root = config_get();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    json_t *resolver = json_object_get(root, "resolver");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resolver);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, json_array_size(resolver));
    json_decref(root);

    ac->resolver_size = old_resolver_size;
    for (uint16_t i = 0; i < 255; ++i)
        ac->srv_resolver[i] = old_srv_resolver[i];
    free(hi1->host);
    free(hi1->url);
    free(hi1->user);
    free(hi1->transport_string);
    free(hi1);
    free(hi2->host);
    free(hi2->url);
    free(hi2->user);
    free(hi2->transport_string);
    free(hi2);
}

void test_match_rules_regex_paths()
{
    match_rules *mr = calloc(1, sizeof(*mr));
    mr->hash = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mr->hash);

    /* exact-string hash path */
    match_push(mr, "postgres", strlen("postgres"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, match_mapper(mr, "postgres", strlen("postgres"), "n"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, match_mapper(mr, "postgre", strlen("postgre"), "n"));

    match_push(mr, "/foo.*/", strlen("/foo.*/"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mr->head != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, match_mapper(mr, "foobar", strlen("foobar"), "n"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, match_mapper(mr, "bar", strlen("bar"), "n"));

    /* broken regex should not crash and should not replace existing regex chain */
    match_push(mr, "/[/", strlen("/[/"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mr->head != NULL);

    /* too-short regex must not crash (no VLA wrap on "/") */
    match_push(mr, "/", strlen("/"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, match_mapper(mr, "foobar", strlen("foobar"), "n"));

    /* hash deletion path */
    match_del(mr, "postgres", strlen("postgres"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, match_mapper(mr, "postgres", strlen("postgres"), "n"));

    match_free(mr);
}

static void ut_cadvisor_copy_field(char *dst, size_t dstsz, const char *src, size_t token_len)
{
    size_t n = token_len;

    if (n > dstsz - 1)
        n = dstsz - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void test_cadvisor_field_token_bounds()
{
    char disk_id[41];
    char readbuf[128];
    size_t read_size;
    size_t i;

    /* blkio line: disk id is only the major:minor token */
    snprintf(readbuf, sizeof(readbuf), "8:0 Read 123\n");
    read_size = strcspn(readbuf, " \t");
    ut_cadvisor_copy_field(disk_id, sizeof(disk_id), readbuf, read_size);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "8:0", disk_id);

    /* mountpoint / device name token stops at whitespace */
    {
        char mountpoint[1000];
        const char *buf = "dm-0 rest-of-diskstats-line";

        read_size = strcspn(buf, " \t");
        ut_cadvisor_copy_field(mountpoint, sizeof(mountpoint), buf, read_size);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dm-0", mountpoint);
    }
    {
        char devname[1000];
        char tmp[1000];
        size_t devsize;

        strlcpy(devname, "/dev/", 6);
        snprintf(tmp, sizeof(tmp), "nvme0n1 p1 w2");
        devsize = strcspn(tmp, " \t");
        if (devsize > sizeof(devname) - 5 - 1)
            devsize = sizeof(devname) - 5 - 1;
        memcpy(devname + 5, tmp, devsize);
        devname[5 + devsize] = '\0';
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/dev/nvme0n1", devname);
    }

    /* overlong id: cap at dest-1, do not swallow trailing fields after a space */
    memset(readbuf, 'A', 60);
    readbuf[60] = ' ';
    memcpy(readbuf + 61, "BBB", 4);
    read_size = strcspn(readbuf, " \t");
    ut_cadvisor_copy_field(disk_id, sizeof(disk_id), readbuf, read_size);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 40, (int)strlen(disk_id));
    for (i = 0; i < 40; ++i)
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 'A', disk_id[i]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, disk_id[40]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 'B', readbuf[61]);
}

void test_query_except_parse_match_dump()
{
    const char *conf =
        "query {\n"
        "    expr SELECT 1;\n"
        "    field postgresql_pgss_top_total_ms;\n"
        "    datasource pg/*;\n"
        "    except db1 db2 /db[0-9]/;\n"
        "    make postgresql_pgss_top_total_ms;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *query = json_object_get(root, "query");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, query);
    json_t *q0 = json_array_get(query, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, q0);
    json_t *except = json_object_get(q0, "except");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, except);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, json_array_size(except));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "db1", json_string_value(json_array_get(except, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "db2", json_string_value(json_array_get(except, 1)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/db[0-9]/", json_string_value(json_array_get(except, 2)));
    json_decref(root);

    query_node empty_qn = {0};
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match(&empty_qn, "db1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match(NULL, "db1"));

    if (!ac->query)
        ac->query = alligator_ht_init(NULL);

    json_t *jpush = json_object();
    json_object_set_new(jpush, "make", json_string("ut_except_q"));
    json_object_set_new(jpush, "expr", json_string("SELECT 1"));
    json_object_set_new(jpush, "datasource", json_string("ut_pg/*"));
    json_t *jex = json_array();
    json_array_append_new(jex, json_string("db1"));
    json_array_append_new(jex, json_string("db2"));
    json_array_append_new(jex, json_string("/db[0-9]/"));
    json_object_set_new(jpush, "except", jex);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_push(jpush));
    json_decref(jpush);

    query_ds *qds = query_get("ut_pg/*");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qds);
    query_node *qn = query_get_node(qds, "ut_except_q");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qn);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_except_match(qn, "db1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_except_match(qn, "db2"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_except_match(qn, "db7"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match(qn, "app"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_ds_except_db(qds, "db1"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_ds_except_db(qds, "app"));

    json_t *dst = json_object();
    query_node_generate_conf(dst, qn);
    json_t *dumped = json_object_get(dst, "query");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dumped);
    json_t *d0 = json_array_get(dumped, 0);
    json_t *dexcept = json_object_get(d0, "except");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dexcept);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(dexcept) >= 3);
    int saw_db1 = 0, saw_db2 = 0, saw_re = 0;
    size_t n = json_array_size(dexcept);
    for (size_t i = 0; i < n; i++) {
        const char *item = json_string_value(json_array_get(dexcept, i));
        if (item && !strcmp(item, "db1"))
            saw_db1 = 1;
        if (item && !strcmp(item, "db2"))
            saw_db2 = 1;
        if (item && item[0] == '/')
            saw_re = 1;
    }
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_db1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_db2);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, saw_re);
    json_decref(dst);

    json_t *jpush_row = json_object();
    json_object_set_new(jpush_row, "make", json_string("ut_except_row"));
    json_object_set_new(jpush_row, "expr", json_string("SELECT 1"));
    json_object_set_new(jpush_row, "datasource", json_string("ut_pg"));
    json_t *jex_row = json_array();
    json_array_append_new(jex_row, json_string("template0"));
    json_array_append_new(jex_row, json_string("template1"));
    json_array_append_new(jex_row, json_string("postgres"));
    json_object_set_new(jpush_row, "except", jex_row);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_push(jpush_row));
    json_decref(jpush_row);

    query_ds *qds_row = query_get("ut_pg");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qds_row);
    query_node *qn_row = query_get_node(qds_row, "ut_except_row");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, qn_row);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match_row(qn_row));

    alligator_ht *lbl_row = alligator_ht_init(NULL);
    qn_row->labels = lbl_row;
    labels_hash_insert_nocache(lbl_row, "dbname", "template1");
    labels_hash_insert_nocache(lbl_row, "psql_database", "template1");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_except_match_row(qn_row));
    labels_hash_free(lbl_row);

    lbl_row = alligator_ht_init(NULL);
    qn_row->labels = lbl_row;
    labels_hash_insert_nocache(lbl_row, "dbname", "app");
    labels_hash_insert_nocache(lbl_row, "psql_database", "app");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match_row(qn_row));
    labels_hash_free(lbl_row);

    lbl_row = alligator_ht_init(NULL);
    qn_row->labels = lbl_row;
    labels_hash_insert_nocache(lbl_row, "psql_database", "postgres");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, query_except_match_row(qn_row));
    labels_hash_free(lbl_row);

    lbl_row = alligator_ht_init(NULL);
    qn_row->labels = lbl_row;
    labels_hash_insert_nocache(lbl_row, "psql_queryid", "postgres");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, query_except_match_row(qn_row));
    labels_hash_free(lbl_row);
    qn_row->labels = NULL;
}

void test_config_tls_revocation_keys()
{
    const char *conf =
        "aggregate {\n"
        "  https https://example.com tls_verify=on tls_crl=/tmp/ca.crl tls_crl_scope=leaf tls_ocsp=on tls_ocsp_responder=http://127.0.0.1:8888 tls_ocsp_proxy=http://user:secret@127.0.0.1:3128 tls_ocsp_timeout=2s tls_revocation_mode=hard tls_ocsp_fetch=inline;\n"
        "}\n"
        "entrypoint {\n"
        "  tls 8443;\n"
        "  tls_certificate /tmp/s.crt;\n"
        "  tls_key /tmp/s.key;\n"
        "  tls_ca /tmp/ca.crt;\n"
        "  tls_verify on;\n"
        "  tls_verify_client require;\n"
        "  tls_crl /tmp/ca.crl;\n"
        "  tls_ocsp on;\n"
        "  tls_ocsp_proxy socks5://127.0.0.1:1080;\n"
        "}\n"
        "x509 {\n"
        "  name ut-rev;\n"
        "  path /tmp/certs;\n"
        "  match .pem;\n"
        "  ca_file /tmp/ca.crt;\n"
        "  crl_file /tmp/ca.crl;\n"
        "  ocsp on;\n"
        "  ocsp_responder http://127.0.0.1:8888;\n"
        "  ocsp_proxy http://proxy:8080;\n"
        "}\n";

    string *s = string_new();
    string_cat(s, (char *)conf, strlen(conf));
    char *json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    json_error_t error;
    json_t *root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    json_t *aggregate = json_object_get(root, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    json_t *a0 = json_array_get(aggregate, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, a0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(a0, "tls_verify")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ca.crl", json_string_value(json_object_get(a0, "tls_crl")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://127.0.0.1:8888", json_string_value(json_object_get(a0, "tls_ocsp_responder")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://user:secret@127.0.0.1:3128", json_string_value(json_object_get(a0, "tls_ocsp_proxy")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hard", json_string_value(json_object_get(a0, "tls_revocation_mode")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "inline", json_string_value(json_object_get(a0, "tls_ocsp_fetch")));

    json_t *entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    json_t *e0 = json_array_get(entrypoint, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, e0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(e0, "tls_verify")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "require", json_string_value(json_object_get(e0, "tls_verify_client")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ca.crl", json_string_value(json_object_get(e0, "tls_crl")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "socks5://127.0.0.1:1080", json_string_value(json_object_get(e0, "tls_ocsp_proxy")));

    json_t *x509 = json_object_get(root, "x509");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, x509);
    json_t *x0 = json_array_get(x509, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, x0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ca.crl", json_string_value(json_object_get(x0, "crl_file")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(x0, "ocsp")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://proxy:8080", json_string_value(json_object_get(x0, "ocsp_proxy")));
    json_decref(root);

    context_arg carg = {0};
    revocation_policy_init(&carg.rev);
    carg.tls_verify = 1;
    carg.rev.crl_enabled = 1;
    carg.rev.crl_file = "/tmp/ca.crl";
    carg.rev.ocsp_enabled = 1;
    carg.rev.ocsp_responder = "http://127.0.0.1:8888";
    carg.rev.ocsp_proxy = "http://user:secret@127.0.0.1:3128";
    carg.rev.mode = REV_MODE_HARD;
    json_t *dst = json_object();
    aggregator_generate_conf(dst, &carg);
    json_t *ag = json_object_get(dst, "aggregate");
    json_t *g0 = json_array_get(ag, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on", json_string_value(json_object_get(g0, "tls_verify")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/tmp/ca.crl", json_string_value(json_object_get(g0, "tls_crl")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hard", json_string_value(json_object_get(g0, "tls_revocation_mode")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://*******@127.0.0.1:3128", json_string_value(json_object_get(g0, "tls_ocsp_proxy")));
    json_decref(dst);

    json_error_t perr;
    json_t *polj = json_loads("{\"tls_ocsp_proxy\":\"socks5h://10.0.0.1:1080\",\"tls_ocsp\":\"on\"}", 0, &perr);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, polj);
    revocation_policy pol;
    revocation_policy_init(&pol);
    revocation_policy_parse_json(&pol, polj, 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pol.ocsp_enabled);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "socks5h://10.0.0.1:1080", pol.ocsp_proxy);
    revocation_policy_free(&pol);
    json_decref(polj);
}

void test_entrypoint_authorize_plain_parse(void)
{
    const char *conf =
        "entrypoint {\n"
        "  auth basic user:pass;\n"
        "  satisfy all;\n"
        "  authorize {\n"
        "    secret master-secret;\n"
        "    period 10s;\n"
        "    set json;\n"
        "    validate header;\n"
        "    cookie_name alligator_auth;\n"
        "    header_name X-Alligator-Auth;\n"
        "    bind remote_addr;\n"
        "    bind header X-Client;\n"
        "    bind cookie sid;\n"
        "  }\n"
        "  tcp 9091;\n"
        "}\n";
    string *s = string_new();
    char *json_s;
    json_error_t error;
    json_t *root;
    json_t *entrypoint;
    json_t *ep0;
    json_t *auth;
    json_t *authorize;
    json_t *tcp;

    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);

    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);

    entrypoint = json_object_get(root, "entrypoint");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entrypoint);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(entrypoint));
    ep0 = json_array_get(entrypoint, 0);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "all", json_string_value(json_object_get(ep0, "satisfy")));

    auth = json_object_get(ep0, "auth");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, auth);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(auth));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "basic", json_string_value(json_object_get(json_array_get(auth, 0), "type")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "user:pass", json_string_value(json_object_get(json_array_get(auth, 0), "data")));

    authorize = json_object_get(ep0, "authorize");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, authorize);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "master-secret", json_string_value(json_object_get(authorize, "secret")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, (int)json_integer_value(json_object_get(authorize, "period")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "json", json_string_value(json_object_get(authorize, "set")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "header", json_string_value(json_object_get(authorize, "validate")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "alligator_auth", json_string_value(json_object_get(authorize, "cookie_name")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "X-Alligator-Auth", json_string_value(json_object_get(authorize, "header_name")));
    {
        json_t *bind = json_object_get(authorize, "bind");
        json_t *b0;
        json_t *b1;
        json_t *b2;

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bind);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, json_array_size(bind));
        b0 = json_array_get(bind, 0);
        b1 = json_array_get(bind, 1);
        b2 = json_array_get(bind, 2);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "remote_addr", json_string_value(json_object_get(b0, "type")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "header", json_string_value(json_object_get(b1, "type")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "X-Client", json_string_value(json_object_get(b1, "name")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "cookie", json_string_value(json_object_get(b2, "type")));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "sid", json_string_value(json_object_get(b2, "name")));
    }

    tcp = json_object_get(ep0, "tcp");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tcp);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "9091", json_string_value(json_array_get(tcp, 0)));

    json_decref(root);

    {
        const char *bad =
            "entrypoint {\n"
            "  authorize {\n"
            "    secret master-secret;\n"
            "    period 10s;\n"
            "    bind header X-Client X-User;\n"
            "  }\n"
            "}\n";
        json_t *bad_bind;
        json_t *bad_one;

        s = string_new();
        string_cat(s, (char *)bad, strlen(bad));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        root = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
        authorize = json_object_get(ep0, "authorize");
        bad_bind = json_object_get(authorize, "bind");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bad_bind);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(bad_bind));
        bad_one = json_array_get(bad_bind, 0);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "", json_string_value(json_object_get(bad_one, "type")));
        json_decref(root);
    }
}

void test_entrypoint_limit_plain_parse(void)
{
    const char *conf =
        "entrypoint {\n"
        "  limit { path /authorize; rps 100; }\n"
        "  limit {\n"
        "    path /authorize;\n"
        "    rps 10;\n"
        "    key remote_addr;\n"
        "    key header X-Client;\n"
        "    key cookie sid;\n"
        "  }\n"
        "  tcp 9091;\n"
        "}\n";
    string *s = string_new();
    char *json_s;
    json_error_t error;
    json_t *root;
    json_t *ep0;
    json_t *limit;
    json_t *l0;
    json_t *l1;
    json_t *keys;

    string_cat(s, (char *)conf, strlen(conf));
    json_s = config_plain_to_json(s);
    string_free(s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
    root = json_loads(json_s, 0, &error);
    free(json_s);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
    limit = json_object_get(ep0, "limit");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, limit);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)json_array_size(limit));
    l0 = json_array_get(limit, 0);
    l1 = json_array_get(limit, 1);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/authorize", json_string_value(json_object_get(l0, "path")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100, (int)json_integer_value(json_object_get(l0, "rps")));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/authorize", json_string_value(json_object_get(l1, "path")));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 10, (int)json_integer_value(json_object_get(l1, "rps")));
    keys = json_object_get(l1, "key");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, keys);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)json_array_size(keys));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "remote_addr", json_string_value(json_array_get(keys, 0)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "header:X-Client", json_string_value(json_array_get(keys, 1)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "cookie:sid", json_string_value(json_array_get(keys, 2)));
    json_decref(root);

    {
        const char *bad =
            "entrypoint {\n"
            "  limit { path /authorize; rps 0; }\n"
            "  limit { path /authorize; key header; }\n"
            "  limit { path /authorize; rps 10; key header X-Client extra; }\n"
            "}\n";

        s = string_new();
        string_cat(s, (char *)bad, strlen(bad));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        root = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, json_object_get(ep0, "limit") != NULL);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_true(json_object_get(ep0, "limit_error")));
        json_decref(root);
    }

    {
        const char *mixed =
            "entrypoint {\n"
            "  limit { path /authorize; rps 10; }\n"
            "  limit { path /stats; rps 0; }\n"
            "}\n";

        s = string_new();
        string_cat(s, (char *)mixed, strlen(mixed));
        json_s = config_plain_to_json(s);
        string_free(s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
        root = json_loads(json_s, 0, &error);
        free(json_s);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
        ep0 = json_array_get(json_object_get(root, "entrypoint"), 0);
        limit = json_object_get(ep0, "limit");
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, limit);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)json_array_size(limit));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_is_true(json_object_get(ep0, "limit_error")));
        json_decref(root);
    }
}

void test_config_system_ttl()
{
	int64_t saved_ttl;
	int64_t saved_global_ttl;
	uint8_t saved_system_ttl_set;
	json_error_t error;
	json_t *root;
	json_t *system;
	string *s;
	char *json_s;

	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->system_carg);
	saved_ttl = ac->system_carg->ttl;
	saved_global_ttl = ac->ttl;
	saved_system_ttl_set = ac->system_ttl_set;

	/* Global ttl still inherits into system_carg (with floor 600). */
	ac->system_ttl_set = 0;
	ac->system_carg->ttl = 600;
	ac->ttl = 0;
	http_api_v1(NULL, NULL, "{ \"ttl\": \"840h\" }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3024000, ac->ttl);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3024000, ac->system_carg->ttl);

	ac->system_ttl_set = 0;
	http_api_v1(NULL, NULL, "{ \"ttl\": \"11s\" }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 11, ac->ttl);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 600, ac->system_carg->ttl);

	s = string_new();
	string_cat(s, "system { ttl 10m; }\n", strlen("system { ttl 10m; }\n"));
	json_s = config_plain_to_json(s);
	string_free(s);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
	root = json_loads(json_s, 0, &error);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
	system = json_object_get(root, "system");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "10m", json_string_value(json_object_get(system, "ttl")));
	json_decref(root);
	http_api_v1(NULL, NULL, json_s);
	free(json_s);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 600, ac->system_carg->ttl);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_ttl_set);

	s = string_new();
	string_cat(s, "system { ttl 30s; }\n", strlen("system { ttl 30s; }\n"));
	json_s = config_plain_to_json(s);
	string_free(s);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
	http_api_v1(NULL, NULL, json_s);
	free(json_s);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 600, ac->system_carg->ttl);

	s = string_new();
	string_cat(s, "system { ttl 840h; }\n", strlen("system { ttl 840h; }\n"));
	json_s = config_plain_to_json(s);
	string_free(s);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
	http_api_v1(NULL, NULL, json_s);
	free(json_s);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3024000, ac->system_carg->ttl);

	http_api_v1(NULL, NULL, "{ \"system\": { \"ttl\": 900 } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 900, ac->system_carg->ttl);

	/* Explicit system.ttl wins over a later global ttl update. */
	http_api_v1(NULL, NULL, "{ \"ttl\": \"840h\" }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3024000, ac->ttl);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 900, ac->system_carg->ttl);

	http_api_v1(NULL, NULL, "{ \"system\": { \"ttl\": \"840h\" } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3024000, ac->system_carg->ttl);

	http_api_v1(NULL, NULL, "{ \"ttl\": \"840h\", \"system\": { \"ttl\": 0 } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 600, ac->system_carg->ttl);

	root = config_get();
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
	system = json_object_get(root, "system");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, system);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 600, json_integer_value(json_object_get(system, "ttl")));
	json_decref(root);

	ac->system_carg->ttl = saved_ttl;
	ac->ttl = saved_global_ttl;
	ac->system_ttl_set = saved_system_ttl_set;
}

void test_otlp_traces_config()
{
	json_error_t error;
	const char *frag =
		"otlp_traces {\n"
		"  name default;\n"
		"  forward http://jaeger.example:4318/v1/traces;\n"
		"  metrics {\n"
		"    enable on;\n"
		"    include_kind server client consumer producer;\n"
		"    exclude_kind internal;\n"
		"    label service.name;\n"
		"    label span.name;\n"
		"    label span.kind;\n"
		"    label status.code;\n"
		"    histogram traces_span_duration_seconds;\n"
		"    counter traces_span_calls_total;\n"
		"    counter traces_span_errors_total;\n"
		"  }\n"
		"  logs {\n"
		"    enable on;\n"
		"    emit span;\n"
		"    emit event;\n"
		"    when error;\n"
		"    slow 500ms;\n"
		"    exclude_attr db.statement;\n"
		"  }\n"
		"}\n"
		"entrypoint {\n"
		"  handler prometheus;\n"
		"  tcp 4318;\n"
		"  otlp_traces default;\n"
		"}\n";
	string *s = string_new();
	char *json_s;
	json_t *part, *arr, *one, *metrics, *logs, *root, *eps, *ep;
	otlp_traces_node *n;

	string_cat(s, (char *)frag, strlen(frag));
	json_s = config_plain_to_json(s);
	string_free(s);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
	part = json_loads(json_s, 0, &error);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, part);
	arr = json_object_get(part, "otlp_traces");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(arr) >= 1);
	one = json_array_get(arr, 0);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "default", json_string_value(json_object_get(one, "name")));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://jaeger.example:4318/v1/traces",
		json_string_value(json_object_get(one, "forward")));
	metrics = json_object_get(one, "metrics");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, metrics);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(json_object_get(metrics, "label")) >= 4);
	logs = json_object_get(one, "logs");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, logs);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "error", json_string_value(json_object_get(logs, "when")));
	eps = json_object_get(part, "entrypoint");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, eps);
	ep = json_array_get(eps, 0);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "default", json_string_value(json_object_get(ep, "otlp_traces")));
	json_decref(part);

	http_api_v1(NULL, NULL, json_s);
	free(json_s);
	n = otlp_traces_get("default");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, n);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "http://jaeger.example:4318/v1/traces", n->forward);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n->metrics_enable);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n->logs_when_error);

	root = config_get();
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
	arr = json_object_get(root, "otlp_traces");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr);
	one = json_array_get(arr, 0);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "on",
		json_string_value(json_object_get(one, "forward_enable")));
	json_decref(root);
}
