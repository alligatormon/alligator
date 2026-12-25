#define CMP_EQUAL 0
#define CMP_GREATER 1
#define CMP_LESSER 2
#include <jansson.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__linux__)
#include <sys/mman.h>
#endif
#include <utime.h>
#include <time.h>
#include "common/http.h"
#include "common/url.h"
#include "common/selector.h"
#include "parsers/elasticsearch.h"
#include <arpa/inet.h>
#include <math.h>
#include "parsers/mongodb_wire_bson.h"
#include "parsers/kafka.h"
#include "parsers/jmx.h"
#include "parsers/jmx_conf.h"
#include "parsers/jmx_rmi.h"
#include "parsers/postgresql.h"
#include "parsers/otlp_traces.h"
#include <uv.h>
#include "main.h"
#include "events/metrics.h"
#include "events/kafka_consumer.h"
#include "resolver/dns.h"
#include "resolver/resolver.h"
#include "metric/metric_types.h"
#include "dstructures/ngram/ngram.h"
#include "common/protobuf_wire.h"
#include "parsers/pushgateway.h"
#include "parsers/pushgateway_proto.h"
#include "cluster/type.h"
void memcached_stats_items(char *metrics, size_t size, context_arg *carg);
void cluster_sync_handler(char *metrics, size_t size, context_arg *carg);
void tftp_handler(char *metrics, size_t size, context_arg *carg);
int8_t gearmand_validator(context_arg *carg, char *data, size_t size);
void log_handler(char *metrics, size_t size, context_arg *carg);
regex_match* regex_match_init(char *regexstring, regex_metric *metrics);
void regex_match_free(regex_match *rematch);
string* beanstalkd_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* beanstalkd_tubes_list_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nats_varz_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nats_connz_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nats_routez_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nats_subsz_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* unbound_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* zookeeper_mntr_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* zookeeper_isro_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* zookeeper_wchs_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* memcached_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* lighttpd_status_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* lighttpd_statistics_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* php_fpm_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* httpd_status_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
void ipmi_sel_info_handler(char *metrics, size_t size, context_arg *carg);
void ipmi_lan_print_handler(char *metrics, size_t size, context_arg *carg);
string* flower_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_overview_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_nodes_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_exchanges_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_connections_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_queues_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* rabbitmq_vhosts_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
int8_t beanstalkd_validator(context_arg *carg, char *data, size_t size);
string* gdnsd_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nsd_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* powerdns_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
string* nginx_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);
void dynatrace_metrics_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg);
void otlp_logs_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg);
void otlp_traces_ingest_handler(string *response, http_reply_data *http_data, const char *configbody, context_arg *carg);
void dynatrace_response_catch(char *metrics, size_t size, context_arg *carg);
void redis_query(char *metrics, size_t size, context_arg *carg);
void redis_handler(char *metrics, size_t size, context_arg *carg);
void redis_latency_stat_handler(char *metrics, size_t size, context_arg *carg);
void redis_keysdump(char *metrics, size_t size, context_arg *carg);
void clickhouse_custom_execute_handler(char *metrics, size_t size, context_arg *carg);
void patroni_cluster_handler(char *metrics, size_t size, context_arg *carg);
void json_handler(char *metrics, size_t size, context_arg *carg);
void named_handler(char *metrics, size_t size, context_arg *carg);
void squid_counters_handler(char *metrics, size_t size, context_arg *carg);
void squid_info_handler(char *metrics, size_t size, context_arg *carg);
void squid_forward_handler(char *metrics, size_t size, context_arg *carg);
void squid_fqdncache_handler(char *metrics, size_t size, context_arg *carg);
void squid_mem_handler(char *metrics, size_t size, context_arg *carg);
void mogilefs_fsck_status(char *metrics, size_t size, context_arg *carg);
void elasticsearch_nodes_handler(char *metrics, size_t size, context_arg *carg);
void elasticsearch_cluster_settings_handler(char *metrics, size_t size, context_arg *carg);

void api_test_parser_ntp() {
    char *msg = "\34\3\3\350\0\0j\243\0\0\22\202\n\3464#\352y\33\263\16\25\"$\0\0\0\0\0\0\0\0\352y Qo\353\277d\352y Qo\355\2z";
    context_arg *carg = calloc(1, sizeof(*carg));
    ntp_handler(msg, 48, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "ntp_stratum", "ntp_stratum", 3);
    metric_test_run(CMP_EQUAL, "ntp_leap", "ntp_leap", 0);
    metric_test_run(CMP_GREATER, "ntp_root_dispersion_seconds", "ntp_root_dispersion_seconds", 0);
    metric_test_run(CMP_GREATER, "ntp_root_delay_seconds", "ntp_root_delay_seconds", 0);
    metric_test_run(CMP_GREATER, "ntp_precision_seconds", "ntp_precision_seconds", 0);
    metric_test_run(CMP_GREATER, "ntp_reference_timestamp_seconds", "ntp_reference_timestamp_seconds", 1000);
    metric_test_run(CMP_GREATER, "ntp_rtt_seconds", "ntp_rtt_seconds", 1000);
    metric_test_run(CMP_GREATER, "ntp_root_distance_seconds", "ntp_root_distance_seconds", 1000);

    context_arg *short_carg = calloc(1, sizeof(*short_carg));
    ntp_handler(msg, 8, short_carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, short_carg->parser_status);
    free(short_carg);
}

static void parser_push_roundtrip_n(const char *key, void (*push)(void), int handlers, const char *handler0_key)
{
    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    push();
    aggregate_context *ctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, (char *)key, tommy_strhash_u32(0, key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, handlers, ctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, (char *)handler0_key, ctx->handler[0].key);
    aggregate_context *rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, (char *)key, tommy_strhash_u32(0, key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

static void parser_push_roundtrip(const char *key, void (*push)(void))
{
    parser_push_roundtrip_n(key, push, 1, key);
}

void api_test_parser_nginx_stub_status()
{
    char *msg =
        "Active connections: 3\n"
        "server accepts handled requests\n"
        " 10 9 25\n"
        "Reading: 1 Writing: 2 Waiting: 0\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    nginx_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_connections{state=\"active\"}", "nginx_connections", 3);
    metric_test_run(CMP_EQUAL, "nginx_connections{state=\"reading\"}", "nginx_connections", 1);
    metric_test_run(CMP_EQUAL, "nginx_connections{state=\"writing\"}", "nginx_connections", 2);
    metric_test_run(CMP_EQUAL, "nginx_connections{state=\"waiting\"}", "nginx_connections", 0);
    metric_test_run(CMP_EQUAL, "nginx_accepts_total", "nginx_accepts_total", 10);
    metric_test_run(CMP_EQUAL, "nginx_handled_total", "nginx_handled_total", 9);
    metric_test_run(CMP_EQUAL, "nginx_requests_total", "nginx_requests_total", 25);
    metric_test_run(CMP_EQUAL, "nginx_up", "nginx_up", 1);
    free(carg);

    context_arg *bad = calloc(1, sizeof(*bad));
    nginx_handler("not stub_status", 15, bad);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, bad->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_up", "nginx_up", 0);
    free(bad);

    context_arg *empty = calloc(1, sizeof(*empty));
    nginx_handler(NULL, 0, empty);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, empty->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_up", "nginx_up", 0);
    free(empty);

    parser_push_roundtrip("nginx", nginx_parser_push);
}

void api_test_parser_nginx_upstream_check()
{
    /* Two upstream groups: last group must be flushed after EOF. */
    char *msg =
        "0,A,10.0.0.1:80,up,2,3,http,0\n"
        "1,A,10.0.0.2:80,up,2,3,http,0\n"
        "2,B,10.0.0.3:80,up,1,2,http,0\n"
        "3,B,10.0.0.4:80,down,1,2,http,0\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    nginx_upstream_check_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_upstream_check_up", "nginx_upstream_check_up", 1);
    metric_test_run(CMP_EQUAL, "nginx_upstream_live{upstream=\"A\"}", "nginx_upstream_live", 2);
    metric_test_run(CMP_EQUAL, "nginx_upstream_dead{upstream=\"A\"}", "nginx_upstream_dead", 0);
    metric_test_run(CMP_EQUAL, "nginx_upstream_live_percent{upstream=\"A\"}", "nginx_upstream_live_percent", 100);
    metric_test_run(CMP_EQUAL, "nginx_upstream_live{upstream=\"B\"}", "nginx_upstream_live", 1);
    metric_test_run(CMP_EQUAL, "nginx_upstream_dead{upstream=\"B\"}", "nginx_upstream_dead", 1);
    metric_test_run(CMP_EQUAL, "nginx_upstream_live_percent{upstream=\"B\"}", "nginx_upstream_live_percent", 50);
    metric_test_run(CMP_EQUAL, "nginx_upstream_dead_percent{upstream=\"B\"}", "nginx_upstream_dead_percent", 50);
    metric_test_run(CMP_EQUAL,
        "nginx_upstream_check_status{upstream=\"B\",server=\"10.0.0.4:80\",status=\"down\",type=\"http\"}",
        "nginx_upstream_check_status", 1);
    metric_test_run(CMP_EQUAL,
        "nginx_upstream_check_rise_count{upstream=\"A\",server=\"10.0.0.1:80\",type=\"http\"}",
        "nginx_upstream_check_rise_count", 2);
    metric_test_run(CMP_EQUAL,
        "nginx_upstream_check_fall_count{upstream=\"A\",server=\"10.0.0.1:80\",type=\"http\"}",
        "nginx_upstream_check_fall_count", 3);
    free(carg);

    /* Single upstream still emits group gauges (post-loop flush). */
    char *one =
        "0,solo,10.1.1.1:80,up,1,1,http,0\n"
        "1,solo,10.1.1.2:80,down,1,1,http,0\n";
    context_arg *one_carg = calloc(1, sizeof(*one_carg));
    nginx_upstream_check_handler(one, strlen(one), one_carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, one_carg->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_upstream_live{upstream=\"solo\"}", "nginx_upstream_live", 1);
    metric_test_run(CMP_EQUAL, "nginx_upstream_dead{upstream=\"solo\"}", "nginx_upstream_dead", 1);
    free(one_carg);

    context_arg *bad = calloc(1, sizeof(*bad));
    nginx_upstream_check_handler("not-csv", 7, bad);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, bad->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_upstream_check_up", "nginx_upstream_check_up", 0);
    free(bad);

    context_arg *empty = calloc(1, sizeof(*empty));
    nginx_upstream_check_handler(NULL, 0, empty);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, empty->parser_status);
    metric_test_run(CMP_EQUAL, "nginx_upstream_check_up", "nginx_upstream_check_up", 0);
    free(empty);

    parser_push_roundtrip("nginx_upstream_check", nginx_upstream_check_parser_push);
}

void api_test_parser_fail2ban()
{
    char *msg =
        "Status for the jail: sshd\n"
        "|- Filter\n"
        "|  |- Currently failed: 4\n"
        "|  `- File list:        /var/log/auth.log\n"
        "`- Actions\n"
        "   |- Currently banned: 2\n"
        "   `- Banned IP list:   1.2.3.4\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    fail2ban_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "fail2ban_failed{jail=\"sshd\"}", "fail2ban_failed", 4);
    metric_test_run(CMP_EQUAL, "fail2ban_banned{jail=\"sshd\"}", "fail2ban_banned", 2);
    free(carg);

    char *overview =
        "Status\n"
        "|- Number of jail:      3\n"
        "`- Jail list:           sshd, postfix, dovecot\n";
    carg = calloc(1, sizeof(*carg));
    fail2ban_handler(overview, strlen(overview), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "fail2ban_jails", "fail2ban_jails", 3);
    free(carg);
    parser_push_roundtrip("fail2ban", fail2ban_parser_push);
}

void api_test_parser_openvpn()
{
    char *v2 =
        ">INFO:OpenVPN Management Interface Version 3\n"
        "SUCCESS: nclients=2,bytesin=999,bytesout=888\n"
        "TITLE,OpenVPN 2.5.9\n"
        "TIME,Thu Sep  8 23:00:00 2026,1694200000\n"
        "HEADER,CLIENT_LIST,Common Name,Real Address,Virtual Address,Virtual IPv6 Address,Bytes Received,Bytes Sent,Connected Since,Connected Since (time_t),Username,Client ID,Peer ID,Data Channel Cipher\n"
        "CLIENT_LIST,ovpn_ut_alice,1.2.3.4:1194,10.8.0.2,,12345,67890,Thu Sep  8 22:00:00 2026,1694196000,alice,0,0,AES-256-GCM\n"
        "CLIENT_LIST,ovpn_ut_bob,5.6.7.8:1194,10.8.0.3,,100,200,Thu Sep  8 22:10:00 2026,1694196600,UNDEF,1,1,AES-256-GCM\n"
        "HEADER,ROUTING_TABLE,Virtual Address,Common Name,Real Address,Last Ref,Last Ref (time_t)\n"
        "ROUTING_TABLE,10.8.0.2,ovpn_ut_alice,1.2.3.4:1194,Thu Sep  8 22:55:00 2026,1694199900\n"
        "GLOBAL_STATS,Max bcast/mcast queue length,3\n"
        "END\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    openvpn_handler(v2, strlen(v2), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openvpn_connected_clients", "openvpn_connected_clients", 2);
    metric_test_run(CMP_EQUAL, "openvpn_status_updated_seconds", "openvpn_status_updated_seconds", 1694200000);
    metric_test_run(CMP_EQUAL, "openvpn_max_bcast_mcast_queue_length", "openvpn_max_bcast_mcast_queue_length", 3);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_in_total", "openvpn_bytes_in_total", 999);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_out_total", "openvpn_bytes_out_total", 888);
    metric_test_run(CMP_EQUAL, "openvpn_client_received_bytes_total{common_name=\"ovpn_ut_alice\"}", "openvpn_client_received_bytes_total", 12345);
    metric_test_run(CMP_EQUAL, "openvpn_client_sent_bytes_total{common_name=\"ovpn_ut_alice\"}", "openvpn_client_sent_bytes_total", 67890);
    metric_test_run(CMP_EQUAL, "openvpn_client_connected_since_seconds{common_name=\"ovpn_ut_alice\"}", "openvpn_client_connected_since_seconds", 1694196000);
    metric_test_run(CMP_EQUAL, "openvpn_client_received_bytes_total{common_name=\"ovpn_ut_bob\",username=\"UNDEF\"}", "openvpn_client_received_bytes_total", 100);
    metric_test_run(CMP_EQUAL, "openvpn_route_last_ref_seconds{common_name=\"ovpn_ut_alice\",virtual_address=\"10.8.0.2\"}", "openvpn_route_last_ref_seconds", 1694199900);
    free(carg);

    char *v3 =
        "TITLE\tOpenVPN 2.6.0\n"
        "TIME\tThu Sep  8 23:00:00 2026\t1694201111\n"
        "HEADER\tCLIENT_LIST\tCommon Name\tReal Address\tVirtual Address\tVirtual IPv6 Address\tBytes Received\tBytes Sent\tConnected Since\tConnected Since (time_t)\tUsername\tClient ID\tPeer ID\tData Channel Cipher\n"
        "CLIENT_LIST\tovpn_ut_tab\t9.9.9.9:1194\t10.8.0.9\t\t42\t43\tThu Sep  8 22:00:00 2026\t1694197000\tcarol\t0\t0\tAES-256-GCM\n"
        "GLOBAL_STATS\tMax bcast/mcast queue length\t1\n"
        "END\n";
    carg = calloc(1, sizeof(*carg));
    openvpn_handler(v3, strlen(v3), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openvpn_connected_clients", "openvpn_connected_clients", 1);
    metric_test_run(CMP_EQUAL, "openvpn_status_updated_seconds", "openvpn_status_updated_seconds", 1694201111);
    metric_test_run(CMP_EQUAL, "openvpn_client_received_bytes_total{common_name=\"ovpn_ut_tab\"}", "openvpn_client_received_bytes_total", 42);
    metric_test_run(CMP_EQUAL, "openvpn_client_sent_bytes_total{common_name=\"ovpn_ut_tab\",username=\"carol\"}", "openvpn_client_sent_bytes_total", 43);
    free(carg);

    char *v1 =
        "OpenVPN CLIENT LIST\n"
        "Updated,Thu Sep  8 23:00:00 2026\n"
        "Common Name,Real Address,Bytes Received,Bytes Sent,Connected Since\n"
        "ovpn_ut_v1,10.0.0.1:1194,11,22,Thu Sep  8 22:00:00 2026\n"
        "ROUTING TABLE\n"
        "Virtual Address,Common Name,Real Address,Last Ref\n"
        "10.8.0.4,ovpn_ut_v1,10.0.0.1:1194,Thu Sep  8 22:55:00 2026\n"
        "GLOBAL STATS\n"
        "Max bcast/mcast queue length,7\n"
        "END\n";
    carg = calloc(1, sizeof(*carg));
    openvpn_handler(v1, strlen(v1), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openvpn_connected_clients", "openvpn_connected_clients", 1);
    metric_test_run(CMP_EQUAL, "openvpn_client_received_bytes_total{common_name=\"ovpn_ut_v1\"}", "openvpn_client_received_bytes_total", 11);
    metric_test_run(CMP_EQUAL, "openvpn_client_sent_bytes_total{common_name=\"ovpn_ut_v1\"}", "openvpn_client_sent_bytes_total", 22);
    metric_test_run(CMP_EQUAL, "openvpn_max_bcast_mcast_queue_length", "openvpn_max_bcast_mcast_queue_length", 7);
    free(carg);

    char *cli =
        "OpenVPN STATISTICS\n"
        "Updated,Thu Sep  8 23:00:00 2026\n"
        "TUN/TAP read bytes,100\n"
        "TUN/TAP write bytes,200\n"
        "TCP/UDP read bytes,300\n"
        "TCP/UDP write bytes,400\n"
        "Auth read bytes,50\n"
        "pre-compress bytes,1\n"
        "post-compress bytes,2\n"
        "pre-decompress bytes,3\n"
        "post-decompress bytes,4\n"
        "END\n";
    carg = calloc(1, sizeof(*carg));
    openvpn_handler(cli, strlen(cli), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"tun_tap_read\"}", "openvpn_bytes_total", 100);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"tun_tap_write\"}", "openvpn_bytes_total", 200);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"tcp_udp_read\"}", "openvpn_bytes_total", 300);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"tcp_udp_write\"}", "openvpn_bytes_total", 400);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"auth_read\"}", "openvpn_bytes_total", 50);
    metric_test_run(CMP_EQUAL, "openvpn_bytes_total{kind=\"post_decompress\"}", "openvpn_bytes_total", 4);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    openvpn_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    openvpn_handler("not a status dump", 17, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, openvpn_validator(carg, v2, strlen(v2)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, openvpn_validator(carg, "partial", 7));
    free(carg);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    hi->proto = APROTO_FILE;
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, openvpn_mesg(hi, NULL, NULL, NULL));
    hi->proto = APROTO_TCP;
    string *msg = openvpn_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "load-stats\nstatus 2\nquit\n", msg->s);
    string_free(msg);
    hi->pass = "secret";
    msg = openvpn_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "secret\nload-stats\nstatus 2\nquit\n", msg->s);
    string_free(msg);
    free(hi);

    parser_push_roundtrip("openvpn", openvpn_parser_push);
}

void api_test_parser_opennebula()
{
    char *hosts =
        "<HOST_POOL>"
        "<HOST><ID>0</ID><NAME>one_ut_hv1</NAME><STATE>2</STATE><CLUSTER>prod</CLUSTER>"
        "<HOST_SHARE><TOTAL_CPU>400</TOTAL_CPU><MAX_CPU>400</MAX_CPU><CPU_USAGE>150</CPU_USAGE>"
        "<FREE_CPU>250</FREE_CPU><TOTAL_MEM>8192</TOTAL_MEM><MEM_USAGE>2048</MEM_USAGE><MAX_MEM>8192</MAX_MEM>"
        "</HOST_SHARE></HOST>"
        "<HOST><ID>1</ID><NAME>one_ut_hv2</NAME><STATE>3</STATE><CLUSTER_ID>7</CLUSTER_ID>"
        "<HOST_SHARE><TOTAL_CPU>800</TOTAL_CPU><MAX_CPU>700</MAX_CPU><CPU_USAGE>10</CPU_USAGE>"
        "<FREE_CPU>690</FREE_CPU><TOTAL_MEM>16384</TOTAL_MEM><MEM_USAGE>100</MEM_USAGE><MAX_MEM>15000</MAX_MEM>"
        "</HOST_SHARE></HOST>"
        "</HOST_POOL>";
    context_arg *carg = calloc(1, sizeof(*carg));
    opennebula_hosts_handler(hosts, strlen(hosts), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_host_status{hostname=\"one_ut_hv1\",cluster=\"prod\"}", "opennebula_monitoring_host_status", 2);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_cpu_total{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_cpu_total", 400);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_cpu_max{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_cpu_max", 400);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_cpu_used{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_cpu_used", 150);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_host_free_cpu{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_host_free_cpu", 250);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_memory_total_bytes{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_memory_total_bytes", 8388608);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_memory_allocated_bytes{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_memory_allocated_bytes", 2097152);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_memory_max_bytes{hostname=\"one_ut_hv1\"}", "opennebula_monitoring_memory_max_bytes", 8388608);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_host_status{hostname=\"one_ut_hv2\",cluster=\"7\"}", "opennebula_monitoring_host_status", 3);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_cpu_max{hostname=\"one_ut_hv2\"}", "opennebula_monitoring_cpu_max", 700);
    free(carg);

    char *hosts_rpc =
        "<?xml version='1.0'?><methodResponse><params><param><value><array><data>"
        "<value><boolean>1</boolean></value><value><string>"
        "&lt;HOST_POOL&gt;&lt;HOST&gt;&lt;NAME&gt;one_ut_rpc&lt;/NAME&gt;&lt;STATE&gt;2&lt;/STATE&gt;"
        "&lt;CLUSTER&gt;lab&lt;/CLUSTER&gt;&lt;HOST_SHARE&gt;&lt;TOTAL_CPU&gt;100&lt;/TOTAL_CPU&gt;"
        "&lt;MAX_CPU&gt;100&lt;/MAX_CPU&gt;&lt;CPU_USAGE&gt;25&lt;/CPU_USAGE&gt;&lt;FREE_CPU&gt;75&lt;/FREE_CPU&gt;"
        "&lt;TOTAL_MEM&gt;1024&lt;/TOTAL_MEM&gt;&lt;MEM_USAGE&gt;128&lt;/MEM_USAGE&gt;&lt;MAX_MEM&gt;1024&lt;/MAX_MEM&gt;"
        "&lt;/HOST_SHARE&gt;&lt;/HOST&gt;&lt;/HOST_POOL&gt;"
        "</string></value><value><i4>0</i4></value>"
        "</data></array></value></param></params></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    opennebula_hosts_handler(hosts_rpc, strlen(hosts_rpc), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_host_status{hostname=\"one_ut_rpc\",cluster=\"lab\"}", "opennebula_monitoring_host_status", 2);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_host_free_cpu{hostname=\"one_ut_rpc\"}", "opennebula_monitoring_host_free_cpu", 75);
    free(carg);

    char *vms =
        "<VM_POOL><VM><ID>5</ID><UNAME>oneadmin</UNAME><NAME>one_ut_vm1</NAME><STATE>3</STATE>"
        "<TEMPLATE><CPU><![CDATA[2.5]]></CPU><MEMORY>4096</MEMORY></TEMPLATE></VM></VM_POOL>";
    carg = calloc(1, sizeof(*carg));
    opennebula_vms_handler(vms, strlen(vms), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_vm_status{hostname=\"one_ut_vm1\"}", "opennebula_monitoring_vm_status", 3);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_vm_cpu{hostname=\"one_ut_vm1\"}", "opennebula_monitoring_vm_cpu", 2.5);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_vm_memory_bytes{hostname=\"one_ut_vm1\"}", "opennebula_monitoring_vm_memory_bytes", 4294967296);
    free(carg);

    char *vnets =
        "<VNET_POOL><VNET><NAME>one_ut_net</NAME><USED_LEASES>3</USED_LEASES>"
        "<AR_POOL><AR><SIZE>256</SIZE></AR><AR><SIZE>16</SIZE></AR></AR_POOL></VNET></VNET_POOL>";
    carg = calloc(1, sizeof(*carg));
    opennebula_vnets_handler(vnets, strlen(vnets), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_vnet_total{vnet=\"one_ut_net\"}", "opennebula_monitoring_vnet_total", 272);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_vnet_leases{vnet=\"one_ut_net\"}", "opennebula_monitoring_vnet_leases", 3);
    free(carg);

    char *ds =
        "<DATASTORE_POOL><DATASTORE><NAME>one_ut_ds</NAME><STATE>0</STATE>"
        "<TOTAL_MB>100000</TOTAL_MB><FREE_MB>40000</FREE_MB><USED_MB>60000</USED_MB></DATASTORE></DATASTORE_POOL>";
    carg = calloc(1, sizeof(*carg));
    opennebula_datastores_handler(ds, strlen(ds), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_datastore_status{name=\"one_ut_ds\"}", "opennebula_monitoring_datastore_status", 0);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_datastore_total_bytes{name=\"one_ut_ds\"}", "opennebula_monitoring_datastore_total_bytes", 104857600000);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_datastore_free_bytes{name=\"one_ut_ds\"}", "opennebula_monitoring_datastore_free_bytes", 41943040000);
    metric_test_run(CMP_EQUAL, "opennebula_monitoring_datastore_used_bytes{name=\"one_ut_ds\"}", "opennebula_monitoring_datastore_used_bytes", 62914560000);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    opennebula_hosts_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    opennebula_hosts_handler("not xml-rpc", 11, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    host_aggregator_info *hi = parse_url("https://oneadmin:secret@127.0.0.1:2633", strlen("https://oneadmin:secret@127.0.0.1:2633"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *msg = opennebula_hosts_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "POST ") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "/RPC2") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "one.hostpool.info") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "oneadmin:secret") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Content-Type: text/xml") != NULL);
    string_free(msg);
    msg = opennebula_vms_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "one.vmpool.info") != NULL);
    string_free(msg);
    msg = opennebula_vnets_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "one.vnpool.info") != NULL);
    string_free(msg);
    msg = opennebula_datastores_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "one.datastorepool.info") != NULL);
    string_free(msg);
    url_free(hi);

    parser_push_roundtrip_n("opennebula", opennebula_parser_push, 4, "opennebula_hosts");
}

void api_test_parser_supervisor()
{
    /* Real supervisord 4.x system.multicall response: each result is the raw
     * value, not wrapped in a single-item array. */
    const char *multicall =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><params><param><value><array><data>"
        "<value><array><data>"
        "<value><struct>"
        "<member><name>name</name><value><string>web</string></value></member>"
        "<member><name>group</name><value><string>g1</string></value></member>"
        "<member><name>start</name><value><int>1000</int></value></member>"
        "<member><name>stop</name><value><int>0</int></value></member>"
        "<member><name>now</name><value><int>1100</int></value></member>"
        "<member><name>state</name><value><int>20</int></value></member>"
        "<member><name>pid</name><value><int>123</int></value></member>"
        "<member><name>exitstatus</name><value><int>0</int></value></member>"
        "<member><name>spawnerr</name><value><string></string></value></member>"
        "</struct></value>"
        "<value><struct>"
        "<member><name>name</name><value><string>worker</string></value></member>"
        "<member><name>group</name><value><string>g2</string></value></member>"
        "<member><name>start</name><value><int>0</int></value></member>"
        "<member><name>stop</name><value><int>1090</int></value></member>"
        "<member><name>now</name><value><int>1100</int></value></member>"
        "<member><name>state</name><value><int>200</int></value></member>"
        "<member><name>pid</name><value><int>0</int></value></member>"
        "<member><name>exitstatus</name><value><int>1</int></value></member>"
        "<member><name>spawnerr</name><value><string>boom</string></value></member>"
        "</struct></value>"
        "</data></array></value>"
        "<value><struct>"
        "<member><name>statecode</name><value><int>1</int></value></member>"
        "<member><name>statename</name><value><string>RUNNING</string></value></member>"
        "</struct></value>"
        "<value><int>4242</int></value>"
        "<value><string>3.0</string></value>"
        "<value><string>4.2.5</string></value>"
        "<value><string>supervisor</string></value>"
        "</data></array></value></param></params></methodResponse>";

    context_arg *carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)multicall, strlen(multicall), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 1);
    metric_test_run(CMP_EQUAL, "supervisor_state_code", "supervisor_state_code", 1);
    metric_test_run(CMP_EQUAL, "supervisor_pid", "supervisor_pid", 4242);
    metric_test_run(CMP_EQUAL, "supervisor_processes_total", "supervisor_processes_total", 2);
    metric_test_run(CMP_EQUAL, "supervisor_processes{state=\"RUNNING\"}", "supervisor_processes", 1);
    metric_test_run(CMP_EQUAL, "supervisor_processes{state=\"FATAL\"}", "supervisor_processes", 1);
    metric_test_run(CMP_EQUAL, "supervisor_processes{state=\"STOPPED\"}", "supervisor_processes", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_state{group=\"g1\",process=\"web\"}", "supervisor_process_state", 20);
    metric_test_run(CMP_EQUAL, "supervisor_process_running{group=\"g1\",process=\"web\"}", "supervisor_process_running", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_start_time_seconds{group=\"g1\",process=\"web\"}", "supervisor_process_start_time_seconds", 1000);
    metric_test_run(CMP_EQUAL, "supervisor_process_last_stop_time_seconds{group=\"g1\",process=\"web\"}", "supervisor_process_last_stop_time_seconds", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_uptime_seconds{group=\"g1\",process=\"web\"}", "supervisor_process_uptime_seconds", 100);
    metric_test_run(CMP_EQUAL, "supervisor_process_last_stop_age_seconds{group=\"g1\",process=\"web\"}", "supervisor_process_last_stop_age_seconds", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_pid{group=\"g1\",process=\"web\"}", "supervisor_process_pid", 123);
    metric_test_run(CMP_EQUAL, "supervisor_process_exit_status{group=\"g1\",process=\"web\"}", "supervisor_process_exit_status", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_spawn_error{group=\"g1\",process=\"web\"}", "supervisor_process_spawn_error", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_running{group=\"g2\",process=\"worker\"}", "supervisor_process_running", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_uptime_seconds{group=\"g2\",process=\"worker\"}", "supervisor_process_uptime_seconds", 0);
    metric_test_run(CMP_EQUAL, "supervisor_process_last_stop_age_seconds{group=\"g2\",process=\"worker\"}", "supervisor_process_last_stop_age_seconds", 10);
    metric_test_run(CMP_EQUAL, "supervisor_process_spawn_error{group=\"g2\",process=\"worker\"}", "supervisor_process_spawn_error", 1);
    metric_test_run(CMP_EQUAL, "supervisor_group_processes{group=\"g1\",state=\"RUNNING\"}", "supervisor_group_processes", 1);
    metric_test_run(CMP_EQUAL, "supervisor_group_processes{group=\"g2\",state=\"FATAL\"}", "supervisor_group_processes", 1);
    metric_test_run(CMP_EQUAL, "supervisor_info{version=\"4.2.5\",api_version=\"3.0\",identifier=\"supervisor\"}", "supervisor_info", 1);
    carg_free(carg);

    /* Wrapped single-item arrays (older docs / proxies) are still accepted. */
    const char *wrapped =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><params><param><value><array><data>"
        "<value><array><data><value><array><data>"
        "<value><struct>"
        "<member><name>name</name><value><string>wrapped</string></value></member>"
        "<member><name>group</name><value><string>gw</string></value></member>"
        "<member><name>start</name><value><int>10</int></value></member>"
        "<member><name>now</name><value><int>25</int></value></member>"
        "<member><name>state</name><value><int>20</int></value></member>"
        "</struct></value>"
        "</data></array></value></data></array></value>"
        "<value><array><data><value><struct>"
        "<member><name>statecode</name><value><int>1</int></value></member>"
        "</struct></value></data></array></value>"
        "<value><array><data><value><int>77</int></value></data></array></value>"
        "<value><array><data><value><string>3.0</string></value></data></array></value>"
        "<value><array><data><value><string>4.2.5</string></value></data></array></value>"
        "<value><array><data><value><string>wrapped-id</string></value></data></array></value>"
        "</data></array></value></param></params></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)wrapped, strlen(wrapped), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 1);
    metric_test_run(CMP_EQUAL, "supervisor_state_code", "supervisor_state_code", 1);
    metric_test_run(CMP_EQUAL, "supervisor_pid", "supervisor_pid", 77);
    metric_test_run(CMP_EQUAL, "supervisor_processes_total", "supervisor_processes_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_state{group=\"gw\",process=\"wrapped\"}", "supervisor_process_state", 20);
    metric_test_run(CMP_EQUAL, "supervisor_process_uptime_seconds{group=\"gw\",process=\"wrapped\"}", "supervisor_process_uptime_seconds", 15);
    metric_test_run(CMP_EQUAL, "supervisor_info{version=\"4.2.5\",api_version=\"3.0\",identifier=\"wrapped-id\"}", "supervisor_info", 1);
    carg_free(carg);

    /* Empty process list is a successful scrape, not an error. */
    const char *empty =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><params><param><value><array><data>"
        "<value><array><data></data></array></value>"
        "<value><struct><member><name>statecode</name><value><int>1</int></value></member></struct></value>"
        "</data></array></value></param></params></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)empty, strlen(empty), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 1);
    metric_test_run(CMP_EQUAL, "supervisor_state_code", "supervisor_state_code", 1);
    metric_test_run(CMP_EQUAL, "supervisor_processes_total", "supervisor_processes_total", 0);
    metric_test_run(CMP_EQUAL, "supervisor_processes{state=\"RUNNING\"}", "supervisor_processes", 0);
    carg_free(carg);

    /* Per-item multicall fault: state result still emitted, up=0 because process list failed. */
    const char *fault_call =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><params><param><value><array><data>"
        "<value><struct><member><name>faultCode</name><value><int>1</int></value></member>"
        "<member><name>faultString</name><value><string>denied</string></value></member></struct></value>"
        "<value><struct>"
        "<member><name>statecode</name><value><int>0</int></value></member>"
        "</struct></value>"
        "</data></array></value></param></params></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)fault_call, strlen(fault_call), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 0);
    metric_test_run(CMP_EQUAL, "supervisor_state_code", "supervisor_state_code", 0);
    carg_free(carg);

    /* Top-level XML-RPC fault. */
    const char *top_fault =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><fault><value><struct>"
        "<member><name>faultCode</name><value><int>1</int></value></member>"
        "<member><name>faultString</name><value><string>boom</string></value></member>"
        "</struct></value></fault></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)top_fault, strlen(top_fault), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 0);
    carg_free(carg);

    /* Invalid response. */
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler("not xml", 7, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 0);
    carg_free(carg);

    /* Direct getAllProcessInfo array, with named and numeric XML entities. */
    const char *direct =
        "<?xml version=\"1.0\"?>"
        "<methodResponse><params><param><value><array><data>"
        "<value><struct>"
        "<member><name>name</name><value><string>direct&#39;s</string></value></member>"
        "<member><name>group</name><value><string>g&amp;3</string></value></member>"
        "<member><name>start</name><value><int>100</int></value></member>"
        "<member><name>stop</name><value><int>0</int></value></member>"
        "<member><name>now</name><value><int>150</int></value></member>"
        "<member><name>state</name><value><int>20</int></value></member>"
        "<member><name>pid</name><value><int>55</int></value></member>"
        "<member><name>exitstatus</name><value><int>0</int></value></member>"
        "<member><name>spawnerr</name><value><string></string></value></member>"
        "</struct></value>"
        "</data></array></value></param></params></methodResponse>";
    carg = calloc(1, sizeof(*carg));
    carg->proto = APROTO_HTTP;
    carg->transport = APROTO_TCP;
    supervisor_handler((char *)direct, strlen(direct), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_up", "supervisor_up", 1);
    metric_test_run(CMP_EQUAL, "supervisor_processes_total", "supervisor_processes_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_state{group=\"g&3\",process=\"direct's\"}", "supervisor_process_state", 20);
    metric_test_run(CMP_EQUAL, "supervisor_process_uptime_seconds{group=\"g&3\",process=\"direct's\"}", "supervisor_process_uptime_seconds", 50);
    carg_free(carg);

    /* Log tailing with chunk split in the middle of a line, CRLF, and a
     * message-body false positive that must not be counted. */
    const char *chunk1 =
        "2026-01-01 10:00:00,001 INFO spawned: 'web' with pid 123\r\n"
        "2026-01-01 10:00:01,000 INFO success: web entered RUNNING state, proc";
    const char *chunk2 =
        "ess has stayed up for > than 1 seconds (startsecs)\n"
        "2026-01-01 10:00:02,000 INFO exited: web (exit status 1; not expected)\n"
        "2026-01-01 10:00:02,001 INFO spawned: 'web' with pid 124\n"
        "2026-01-01 10:00:02,002 WARN gave up: web entered FATAL state, too many start retries too quickly\n"
        "2026-01-01 10:00:03,000 INFO stopped: web (exit status 0)\n"
        "2026-01-01 10:00:04,000 INFO note: exited: web (exit status 9; not expected)\n";
    carg = calloc(1, sizeof(*carg));
    carg->transport = APROTO_FILE;
    carg->proto = APROTO_FILE;
    supervisor_handler((char *)chunk1, strlen(chunk1), carg);
    supervisor_handler((char *)chunk2, strlen(chunk2), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_process_starts_total{process=\"web\"}", "supervisor_process_starts_total", 2);
    metric_test_run(CMP_EQUAL, "supervisor_process_restarts_total{process=\"web\"}", "supervisor_process_restarts_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_stable_starts_total{process=\"web\"}", "supervisor_process_stable_starts_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_exits_total{process=\"web\"}", "supervisor_process_exits_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_unexpected_exits_total{process=\"web\"}", "supervisor_process_unexpected_exits_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_gave_up_total{process=\"web\"}", "supervisor_process_gave_up_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_stops_total{process=\"web\"}", "supervisor_process_stops_total", 1);
    metric_test_run(CMP_EQUAL, "supervisor_process_last_exit_status{process=\"web\"}", "supervisor_process_last_exit_status", 0);
    carg_free(carg);

    /* Log state lives on carg->supervisor_log_state; carg->data stays independent. */
    carg = calloc(1, sizeof(*carg));
    carg->transport = APROTO_FILE;
    carg->proto = APROTO_FILE;
    carg->data = strdup("foreign");
    carg->data_allocated = 1;
    supervisor_handler((char *)chunk1, strlen(chunk1), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "supervisor_process_starts_total{process=\"web\"}", "supervisor_process_starts_total", 1);
    carg_free(carg);

    /* XML-RPC request generation. */
    host_aggregator_info *hi = parse_url("http://user:pass@127.0.0.1:9001", strlen("http://user:pass@127.0.0.1:9001"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *msg = supervisor_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "POST /RPC2 HTTP/1.0\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Content-Type: text/xml\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Authorization: Basic dXNlcjpwYXNz\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "system.multicall") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "supervisor.getAllProcessInfo") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "supervisor.getIdentification") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "</methodCall>") != NULL);
    char *sep = strstr(msg->s, "\r\n\r\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sep);
    size_t body_len = msg->l - ((size_t)(sep - msg->s) + 4);
    char *clh = strstr(msg->s, "Content-Length: ");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, clh);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)body_len,
        (int)strtol(clh + strlen("Content-Length: "), NULL, 10));
    string_free(msg);
    url_free(hi);

    hi = parse_url("http://unix:/var/run/supervisor.sock:/RPC2", strlen("http://unix:/var/run/supervisor.sock:/RPC2"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    msg = supervisor_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "POST /RPC2 HTTP/1.0\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Host: localhost\r\n") != NULL);
    string_free(msg);
    url_free(hi);

    hi = parse_url("http://127.0.0.1:9001/custom", strlen("http://127.0.0.1:9001/custom"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    msg = supervisor_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "POST /custom HTTP/1.0\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "/RPC2") == NULL);
    string_free(msg);
    url_free(hi);

    alligator_ht *env = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, env);
    env_struct_push_alloc(env, (char *)"X-Test", (char *)"1");
    env_struct_push_alloc(env, (char *)"Content-Type", (char *)"application/foo");
    env_struct_push_alloc(env, (char *)"Content-Length", (char *)"999");
    hi = parse_url("http://127.0.0.1:9001/RPC2", strlen("http://127.0.0.1:9001/RPC2"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    msg = supervisor_mesg(hi, NULL, env, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "X-Test: 1\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Content-Type: text/xml\r\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "application/foo") == NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Content-Length: 999") == NULL);
    string_free(msg);
    url_free(hi);
    env_free(env);

    hi = parse_url("file:///var/log/supervisor/supervisord.log", strlen("file:///var/log/supervisor/supervisord.log"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, supervisor_mesg(hi, NULL, NULL, NULL));
    url_free(hi);

    parser_push_roundtrip("supervisor", supervisor_parser_push);
}

static string *os_mock_file(char *binary, char *pathbuf, const char *name)
{
    char extra[PATH_MAX];

    snprintf(extra, sizeof(extra), "tests/mock/openstack/%s", name);
    get_local_directory(pathbuf, binary, extra);
    return get_file_content(pathbuf, 0);
}

void api_test_parser_openstack(char *binary)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    char *pathbuf = malloc(PATH_MAX + 1);
    string *msg;
    host_aggregator_info *hi;
    json_t *cfg;
    void *settings;
    aggregate_context actx;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pathbuf);

    msg = os_mock_file(binary, pathbuf, "identity_domains.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_identity_domains_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "identity_users.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_identity_users_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "identity_groups.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_identity_groups_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "identity_projects.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_identity_projects_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "identity_regions.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_identity_regions_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_flavors.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_flavors_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_availability_zones.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_az_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_security_groups.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_secgroups_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_services.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_services_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_hypervisors.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_hypervisors_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "nova_os_servers.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_nova_servers_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_networks.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_networks_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_subnets.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_subnets_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_ports.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_ports_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_floating_ips.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_floatingips_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_routers.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_routers_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_security_groups.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_secgroups_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "neutron_agents.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_neutron_agents_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "cinder_volumes.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_cinder_volumes_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "cinder_snapshots.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_cinder_snapshots_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "cinder_backups.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_cinder_backups_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "cinder_os_services.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_cinder_services_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "cinder_scheduler_stats_pools.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_cinder_pools_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "glance_images.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    openstack_glance_images_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    msg = os_mock_file(binary, pathbuf, "auth_token.json");
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto os_done;
    carg->parser_status = 0;
    openstack_auth_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);

    metric_test_run(CMP_EQUAL, "openstack_identity_domains", "openstack_identity_domains", 1);
    metric_test_run(CMP_EQUAL, "openstack_identity_domain_info{id=\"default\",name=\"Default\"}", "openstack_identity_domain_info", 1);
    metric_test_run(CMP_EQUAL, "openstack_identity_users", "openstack_identity_users", 2);
    metric_test_run(CMP_EQUAL, "openstack_identity_groups", "openstack_identity_groups", 2);
    metric_test_run(CMP_EQUAL, "openstack_identity_projects", "openstack_identity_projects", 8);
    metric_test_run(CMP_EQUAL, "openstack_identity_regions", "openstack_identity_regions", 1);
    metric_test_run(CMP_EQUAL, "openstack_identity_catalog_services", "openstack_identity_catalog_services", 5);
    metric_test_run(CMP_EQUAL, "openstack_identity_up", "openstack_identity_up", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_flavors", "openstack_nova_flavors", 8);
    metric_test_run(CMP_EQUAL, "openstack_nova_flavor{id=\"1\",name=\"m1.tiny\"}", "openstack_nova_flavor", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_availability_zones", "openstack_nova_availability_zones", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_security_groups", "openstack_nova_security_groups", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_total_vms", "openstack_nova_total_vms", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_server_status{name=\"new-server-test\"}", "openstack_nova_server_status", 0);
    metric_test_run(CMP_EQUAL, "openstack_nova_running_vms{hostname=\"fake-mini\"}", "openstack_nova_running_vms", 1);
    metric_test_run(CMP_EQUAL, "openstack_nova_vcpus_available{hostname=\"host1\"}", "openstack_nova_vcpus_available", 4);
    metric_test_run(CMP_EQUAL, "openstack_nova_vcpus_used{hostname=\"host1\"}", "openstack_nova_vcpus_used", 0);
    metric_test_run(CMP_EQUAL, "openstack_nova_memory_available_bytes{hostname=\"host1\"}", "openstack_nova_memory_available_bytes", 8589934592);
    metric_test_run(CMP_EQUAL, "openstack_nova_memory_used_bytes{hostname=\"host1\"}", "openstack_nova_memory_used_bytes", 536870912);
    metric_test_run(CMP_EQUAL, "openstack_nova_up", "openstack_nova_up", 1);
    metric_test_run(CMP_EQUAL, "openstack_neutron_networks", "openstack_neutron_networks", 2);
    metric_test_run(CMP_EQUAL, "openstack_neutron_subnets", "openstack_neutron_subnets", 4);
    metric_test_run(CMP_EQUAL, "openstack_neutron_ports", "openstack_neutron_ports", 3);
    metric_test_run(CMP_EQUAL, "openstack_neutron_ports_no_ips", "openstack_neutron_ports_no_ips", 1);
    metric_test_run(CMP_EQUAL, "openstack_neutron_ports_lb_not_active", "openstack_neutron_ports_lb_not_active", 1);
    metric_test_run(CMP_EQUAL, "openstack_neutron_floating_ips", "openstack_neutron_floating_ips", 4);
    metric_test_run(CMP_EQUAL, "openstack_neutron_routers", "openstack_neutron_routers", 2);
    metric_test_run(CMP_EQUAL, "openstack_neutron_routers_not_active", "openstack_neutron_routers_not_active", 1);
    metric_test_run(CMP_EQUAL, "openstack_neutron_security_groups", "openstack_neutron_security_groups", 1);
    metric_test_run(CMP_EQUAL, "openstack_neutron_up", "openstack_neutron_up", 1);
    metric_test_run(CMP_EQUAL, "openstack_cinder_volumes", "openstack_cinder_volumes", 2);
    metric_test_run(CMP_EQUAL, "openstack_cinder_volume_bytes{name=\"test-volume-attachments\"}", "openstack_cinder_volume_bytes", 2147483648);
    metric_test_run(CMP_EQUAL, "openstack_cinder_volume_status_counter{status=\"in-use\"}", "openstack_cinder_volume_status_counter", 1);
    metric_test_run(CMP_EQUAL, "openstack_cinder_volume_status_counter{status=\"available\"}", "openstack_cinder_volume_status_counter", 1);
    metric_test_run(CMP_EQUAL, "openstack_cinder_snapshots", "openstack_cinder_snapshots", 1);
    metric_test_run(CMP_EQUAL, "openstack_cinder_backups", "openstack_cinder_backups", 2);
    metric_test_run(CMP_GREATER, "openstack_cinder_pool_capacity_free_bytes{name=\"i666testhost@FastPool01\"}", "openstack_cinder_pool_capacity_free_bytes", 644245094400);
    metric_test_run(CMP_GREATER, "openstack_cinder_pool_capacity_total_bytes{name=\"i666testhost@FastPool01\"}", "openstack_cinder_pool_capacity_total_bytes", 1717986918400);
    metric_test_run(CMP_EQUAL, "openstack_cinder_up", "openstack_cinder_up", 1);
    metric_test_run(CMP_EQUAL, "openstack_glance_images", "openstack_glance_images", 2);
    metric_test_run(CMP_EQUAL, "openstack_glance_image_bytes{name=\"cirros-0.3.2-x86_64-disk\"}", "openstack_glance_image_bytes", 13167616);
    metric_test_run(CMP_EQUAL, "openstack_glance_up", "openstack_glance_up", 1);

    carg->parser_status = 0;
    openstack_auth_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    openstack_identity_domains_handler("not-json", 8, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    hi = parse_url("http://admin:secret@127.0.0.1:5000", strlen("http://admin:secret@127.0.0.1:5000"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    cfg = json_loads("{\"project\":\"demo\",\"user_domain\":\"Default\",\"project_domain\":\"Default\"}", 0, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
    settings = openstack_data_func(hi, NULL, cfg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, settings);
    memset(&actx, 0, sizeof(actx));
    actx.data = settings;
    msg = openstack_auth_mesg(hi, &actx, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "POST ") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "/v3/auth/tokens") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "application/json") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "\"name\":\"demo\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "\"name\":\"admin\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "\"password\":\"secret\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "Authorization: Basic") == NULL);
    string_free(msg);
    free(settings);
    json_decref(cfg);
    url_free(hi);

    hi = parse_url("http://admin:secret@127.0.0.1:5000/v3", strlen("http://admin:secret@127.0.0.1:5000/v3"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    msg = openstack_auth_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(msg->s, "/v3/auth/tokens") != NULL);
    string_free(msg);
    url_free(hi);

    parser_push_roundtrip("openstack", openstack_parser_push);

os_done:
    free(pathbuf);
    free(carg);
}

extern string* chrony_mesg(host_aggregator_info *hi, void *arg, void *env, void *proxy_settings);

static uint32_t test_chrony_float_hton(double x)
{
	int32_t exp, coef, neg;
	const int32_t exp_bits = 7;
	const int32_t coef_bits = 25;
	const int32_t exp_min = -(1 << (exp_bits - 1));
	const int32_t exp_max = -exp_min - 1;
	const int32_t coef_max = (1 << (coef_bits - 1)) - 1;

	if (x < 0.0) {
		x = -x;
		neg = 1;
	} else {
		neg = 0;
	}

	if (x < 1.0e-100) {
		exp = coef = 0;
	} else if (x > 1.0e100) {
		exp = exp_max;
		coef = coef_max + neg;
	} else {
		exp = (int32_t)(log(x) / log(2.0) + 1);
		coef = (int32_t)(x * pow(2.0, -exp + coef_bits) + 0.5);
		if (coef < 1)
			coef = 1;
		while (coef > coef_max + neg) {
			coef >>= 1;
			exp++;
		}
		if (exp > exp_max) {
			exp = exp_max;
			coef = coef_max + neg;
		} else if (exp < exp_min) {
			exp = coef = 0;
		}
	}
	if (neg)
		coef = (int32_t)((uint32_t)-coef << exp_bits >> exp_bits);
	return htonl(((uint32_t)exp << coef_bits) | (uint32_t)coef);
}

static void test_chrony_put_u16(char *p, uint16_t v)
{
	uint16_t n = htons(v);
	memcpy(p, &n, sizeof(n));
}

static void test_chrony_put_u32(char *p, uint32_t v)
{
	memcpy(p, &v, sizeof(v));
}

void api_test_parser_chrony()
{
    char *msg =
        "Reference ID    : 8.8.8.8 (dns.google)\n"
        "Stratum         : 2\n"
        "Last offset     : +0.0015 seconds\n"
        "RMS offset      : 0.0004 seconds\n"
        "Frequency       : 10.5 ppm slow\n"
        "Skew            : 0.05 ppm\n"
        "Root delay      : 0.02 seconds\n"
        "Root dispersion : 0.001 seconds\n"
        "Update interval : 64.0 seconds\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    chrony_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "chrony_stratum", "chrony_stratum", 2);
    metric_test_run(CMP_EQUAL, "chrony_last_offset_seconds", "chrony_last_offset_seconds", 0.0015);
    metric_test_run(CMP_EQUAL, "chrony_rms_offset_seconds", "chrony_rms_offset_seconds", 0.0004);
    metric_test_run(CMP_EQUAL, "chrony_frequency_ppm", "chrony_frequency_ppm", -10.5);
    metric_test_run(CMP_EQUAL, "chrony_skew_ppm", "chrony_skew_ppm", 0.05);
    metric_test_run(CMP_EQUAL, "chrony_root_delay_seconds", "chrony_root_delay_seconds", 0.02);
    metric_test_run(CMP_EQUAL, "chrony_root_dispersion_seconds", "chrony_root_dispersion_seconds", 0.001);
    metric_test_run(CMP_EQUAL, "chrony_update_interval_seconds", "chrony_update_interval_seconds", 64.0);
    free(carg);

    char cmd[104];
    memset(cmd, 0, sizeof(cmd));
    cmd[0] = 6;
    cmd[1] = 2;
    test_chrony_put_u16(cmd + 4, 33);
    test_chrony_put_u16(cmd + 6, 5);
    test_chrony_put_u16(cmd + 8, 0);
    test_chrony_put_u16(cmd + 52, 2);
    test_chrony_put_u32(cmd + 72, test_chrony_float_hton(1.0));
    test_chrony_put_u32(cmd + 80, test_chrony_float_hton(-10.0));
    test_chrony_put_u32(cmd + 100, test_chrony_float_hton(64.0));
    carg = calloc(1, sizeof(*carg));
    chrony_handler(cmd, sizeof(cmd), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "chrony_stratum", "chrony_stratum", 2);
    metric_test_run(CMP_EQUAL, "chrony_last_offset_seconds", "chrony_last_offset_seconds", 1);
    metric_test_run(CMP_EQUAL, "chrony_frequency_ppm", "chrony_frequency_ppm", -10);
    metric_test_run(CMP_EQUAL, "chrony_update_interval_seconds", "chrony_update_interval_seconds", 64);
    free(carg);

    host_aggregator_info hi;
    memset(&hi, 0, sizeof(hi));
    hi.transport = APROTO_UNIXGRAM;
    hi.proto = APROTO_UDP;
    string *req = chrony_mesg(&hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 104, req->l);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6, (unsigned char)req->s[0]);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (unsigned char)req->s[1]);
    string_free(req);

    parser_push_roundtrip("chrony", chrony_parser_push);
}

void api_test_parser_frr(char *binary)
{
    context_arg *carg;
    char *pathbuf = malloc(PATH_MAX + 1);
    string *msg;
    char framed[4096];
    size_t n;
    const char *payload;
    size_t payload_len;
    char version[64];
    char os[128];
    host_aggregator_info hi;
    string *req;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pathbuf);

    /* Validator: trailing NUL + at least two NULs (enable + command). */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_validator(NULL, "a\0", 2));
    n = 0;
    framed[n++] = 'o';
    framed[n++] = 'k';
    framed[n++] = 0;
    framed[n++] = '{';
    framed[n++] = '}';
    /* incomplete: no trailing NUL yet */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_validator(NULL, framed, n));
    framed[n++] = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, frr_validator(NULL, framed, n));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_extract_command_body(framed, n, &payload, &payload_len));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)payload_len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, '{', payload[0]);
    /* Intermediate NUL in command body is stripped by frr_command_body_dup. */
    {
        char split[16];
        char *dup;
        size_t dlen = 0;
        size_t sn = 0;
        split[sn++] = 'e';
        split[sn++] = 0;
        split[sn++] = '{';
        split[sn++] = 0;
        split[sn++] = '}';
        split[sn++] = 0;
        dup = frr_command_body_dup(split, sn, &dlen);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dup);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)dlen);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "{}", dup);
        free(dup);
    }

    memset(&hi, 0, sizeof(hi));
    hi.transport = APROTO_UNIX;
    req = frr_mesg(&hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req->l >= 14);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(req->s, "enable", 6));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, req->s[6]);
    string_free(req);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_version.txt");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        frr_parse_status_version(msg->s, msg->l, version, sizeof(version), os, sizeof(os)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "10.3.1", version);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(os, "Linux") != NULL);
    carg = calloc(1, sizeof(*carg));
    frr_parse_status(msg->s, msg->l, carg);
    metric_test_run(CMP_EQUAL, "frr_status_up{version=\"10.3.1\"}", "frr_status_up", 1);
    free(carg);
    string_free(msg);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_bgp_vrf_all_ipv4_summary.json");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_parse_bgp_summary(msg->s, msg->l, carg, "ipv4"));
    metric_test_run(CMP_EQUAL, "frr_bgp_rib_count{afi=\"ipv4\",local_as=\"64512\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_rib_count", 1);
    metric_test_run(CMP_EQUAL, "frr_bgp_peers_count{afi=\"ipv4\",local_as=\"64512\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peers_count", 2);
    metric_test_run(CMP_EQUAL, "frr_bgp_peer_state{afi=\"ipv4\",local_as=\"64512\",peer=\"192.168.0.2\",peer_as=\"64513\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peer_state", 1);
    metric_test_run(CMP_EQUAL, "frr_bgp_peer_state{afi=\"ipv4\",local_as=\"64512\",peer=\"192.168.0.4\",peer_as=\"64515\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peer_state", 2);
    metric_test_run(CMP_EQUAL, "frr_bgp_peer_message_received_total{afi=\"ipv4\",local_as=\"64512\",peer=\"192.168.0.2\",peer_as=\"64513\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peer_message_received_total", 100);
    metric_test_run(CMP_EQUAL, "frr_bgp_peer_uptime_seconds{afi=\"ipv4\",local_as=\"64512\",peer=\"192.168.0.2\",peer_as=\"64513\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peer_uptime_seconds", 10);
    metric_test_run(CMP_EQUAL, "frr_bgp_peer_prefixes_received{afi=\"ipv4\",local_as=\"64512\",peer=\"192.168.0.3\",peer_as=\"64514\",safi=\"unicast\",vrf=\"default\"}", "frr_bgp_peer_prefixes_received", 2);
    free(carg);
    string_free(msg);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_bfd_peers.json");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_parse_bfd_peers(msg->s, msg->l, carg));
    metric_test_run(CMP_EQUAL, "frr_bfd_peer_count", "frr_bfd_peer_count", 3);
    metric_test_run(CMP_EQUAL, "frr_bfd_peer_state{iface=\"eth0\",local=\"10.10.141.81\",peer=\"10.10.141.61\",vrf=\"default\"}", "frr_bfd_peer_state", 1);
    metric_test_run(CMP_EQUAL, "frr_bfd_peer_uptime_seconds{iface=\"eth0\",local=\"10.10.141.81\",peer=\"10.10.141.61\",vrf=\"default\"}", "frr_bfd_peer_uptime_seconds", 847716);
    free(carg);
    string_free(msg);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_ip_route_vrf_all_summary.json");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_parse_route_summary(msg->s, msg->l, carg, "ipv4"));
    metric_test_run(CMP_EQUAL, "frr_routes{afi=\"ipv4\",vrf=\"default\"}", "frr_routes", 3);
    metric_test_run(CMP_EQUAL, "frr_routes_fib{afi=\"ipv4\",vrf=\"red\"}", "frr_routes_fib", 1000511);
    free(carg);
    string_free(msg);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_ip_ospf_vrf_all.json");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_parse_ospf(msg->s, msg->l, carg));
    metric_test_run(CMP_EQUAL, "frr_ospf_lsa_external_counter{vrf=\"default\"}", "frr_ospf_lsa_external_counter", 109);
    metric_test_run(CMP_EQUAL, "frr_ospf_area_lsa_number{area=\"0.0.0.0\",vrf=\"default\"}", "frr_ospf_area_lsa_number", 17);
    free(carg);
    string_free(msg);

    get_local_directory(pathbuf, binary, "tests/mock/frr/show_ip_ospf_vrf_all_neighbors.json");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    carg = calloc(1, sizeof(*carg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, frr_parse_ospf_neighbor(msg->s, msg->l, carg));
    metric_test_run(CMP_EQUAL, "frr_ospf_neighbor_state{iface=\"eth0\",local_address=\"192.168.1.2\",neighbor=\"0.0.35.148\",remote_address=\"192.168.1.3\",vrf=\"default\"}", "frr_ospf_neighbor_state", 7);
    metric_test_run(CMP_EQUAL, "frr_ospf_neighbor_state{iface=\"eth1\",local_address=\"192.168.2.2\",neighbor=\"0.0.35.148\",remote_address=\"192.168.2.3\",vrf=\"default\"}", "frr_ospf_neighbor_state", 4);
    free(carg);
    string_free(msg);

    /* Framed handler path: enable reply + show version. */
    get_local_directory(pathbuf, binary, "tests/mock/frr/show_version.txt");
    msg = get_file_content(pathbuf, 0);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg);
    n = 0;
    memcpy(framed + n, "enable ok", 9);
    n += 9;
    framed[n++] = 0;
    memcpy(framed + n, msg->s, msg->l);
    n += msg->l;
    framed[n++] = 0;
    carg = calloc(1, sizeof(*carg));
    strlcpy(carg->host, "/var/run/frr/zebra.vty", sizeof(carg->host));
    /* Disable optional collectors so handler does not oneshot real sockets. */
    carg->env = alligator_ht_init(NULL);
    env_struct_push_alloc(carg->env, "collect.bgp", "0");
    env_struct_push_alloc(carg->env, "collect.bfd", "0");
    env_struct_push_alloc(carg->env, "collect.ospf", "0");
    env_struct_push_alloc(carg->env, "collect.route", "0");
    frr_handler(framed, n, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "frr_status_up{version=\"10.3.1\"}", "frr_status_up", 1);
    metric_test_run(CMP_EQUAL, "frr_collector_up{collector=\"status\"}", "frr_collector_up", 1);
    env_free(carg->env);
    free(carg);
    string_free(msg);

    free(pathbuf);
    parser_push_roundtrip("frr", frr_parser_push);
}

static int test_dnsmasq_pack_txt(char *buf, int buflen, const char *qname, const char *txt)
{
    dns_t pkt;
    dns_rr_t question;
    dns_rr_t answer;
    char rdata[256];
    size_t tlen;

    memset(&pkt, 0, sizeof(pkt));
    memset(&question, 0, sizeof(question));
    memset(&answer, 0, sizeof(answer));
    tlen = strlen(txt);
    if (tlen > 255)
        tlen = 255;
    rdata[0] = (char)tlen;
    memcpy(rdata + 1, txt, tlen);

    pkt.hdr.transaction_id = 7;
    pkt.hdr.qr = DNS_RESPONSE;
    pkt.hdr.rd = 1;
    pkt.hdr.ra = 1;
    pkt.hdr.nquestion = 1;
    pkt.hdr.nanswer = 1;
    strlcpy(question.name, qname, DNS_NAME_MAXLEN);
    question.rtype = DNS_TYPE_TXT;
    question.rclass = DNS_CLASS_CHAOS;
    strlcpy(answer.name, qname, DNS_NAME_MAXLEN);
    answer.rtype = DNS_TYPE_TXT;
    answer.rclass = DNS_CLASS_CHAOS;
    answer.ttl = 0;
    answer.data = rdata;
    answer.datalen = (uint16_t)(tlen + 1);
    pkt.questions = &question;
    pkt.answers = &answer;
    return dns_pack(&pkt, buf, buflen);
}

void api_test_parser_dnsmasq()
{
    char buf[512];
    int n;
    context_arg *carg;
    host_aggregator_info hi;

    n = test_dnsmasq_pack_txt(buf, (int)sizeof(buf), "hits.bind", "42");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n > (int)sizeof(dnshdr_t));
    carg = calloc(1, sizeof(*carg));
    dnsmasq_handler(buf, (size_t)n, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "dnsmasq_hits_total", "dnsmasq_hits_total", 42);
    free(carg);

    n = test_dnsmasq_pack_txt(buf, (int)sizeof(buf), "cachesize.bind", "150");
    carg = calloc(1, sizeof(*carg));
    dnsmasq_handler(buf, (size_t)n, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "dnsmasq_cachesize", "dnsmasq_cachesize", 150);
    free(carg);

    n = test_dnsmasq_pack_txt(buf, (int)sizeof(buf), "servers.bind", "8.8.8.8#53 10 2");
    carg = calloc(1, sizeof(*carg));
    dnsmasq_handler(buf, (size_t)n, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "dnsmasq_servers_queries_total{server=\"8.8.8.8#53\"}", "dnsmasq_servers_queries_total", 10);
    metric_test_run(CMP_EQUAL, "dnsmasq_servers_queries_failed_total{server=\"8.8.8.8#53\"}", "dnsmasq_servers_queries_failed_total", 2);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    dnsmasq_handler("not dns", 7, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    memset(&hi, 0, sizeof(hi));
    hi.proto = APROTO_UDP;
    hi.transport = APROTO_UDP;
    {
        string *req = dnsmasq_mesg(&hi, NULL, NULL, NULL);
        dns_t parsed;
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dns_unpack(req->s, (int)req->l, &parsed) == (int)req->l);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DNS_QUERY, parsed.hdr.qr);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, parsed.hdr.nquestion);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "cachesize.bind", parsed.questions[0].name);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DNS_TYPE_TXT, parsed.questions[0].rtype);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, DNS_CLASS_CHAOS, parsed.questions[0].rclass);
        dns_free(&parsed);
        string_free(req);
    }

    parser_push_roundtrip_n("dnsmasq", dnsmasq_parser_push, 7, "dnsmasq_cachesize");
}

void api_test_parser_dnsmasq_dhcp()
{
    char *leases =
        "duid 00:01:00:01:aa:bb\n"
        "2000000000 00:11:22:33:44:55 192.168.1.10 host1 *\n"
        "10 aa:bb:cc:dd:ee:ff 192.168.1.11 host2 *\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    dnsmasq_dhcp_handler(leases, strlen(leases), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "dnsmasq_dhcp_leases", "dnsmasq_dhcp_leases", 2);
    metric_test_run(CMP_EQUAL, "dnsmasq_dhcp_leases_active", "dnsmasq_dhcp_leases_active", 1);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    dnsmasq_dhcp_handler("not a lease file", 16, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    parser_push_roundtrip("dnsmasq_dhcp", dnsmasq_dhcp_parser_push);
}

static void test_freeradius_put_u16(unsigned char *p, uint16_t v)
{
    uint16_t n = htons(v);
    memcpy(p, &n, sizeof(n));
}

static void test_freeradius_put_u32(unsigned char *p, uint32_t v)
{
    uint32_t n = htonl(v);
    memcpy(p, &n, sizeof(n));
}

void api_test_parser_freeradius()
{
    char *radmin =
        "Statistics\n"
        "  Authentication:\n"
        "    requests = 12\n"
        "    responses = 11\n"
        "    accepts = 10\n"
        "    rejects = 1\n"
        "    challenges = 0\n"
        "    dup = 2\n"
        "  Accounting:\n"
        "    requests = 4\n"
        "    responses = 4\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    freeradius_handler(radmin, strlen(radmin), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "freeradius_access_requests_total", "freeradius_access_requests_total", 12);
    metric_test_run(CMP_EQUAL, "freeradius_access_accepts_total", "freeradius_access_accepts_total", 10);
    metric_test_run(CMP_EQUAL, "freeradius_access_rejects_total", "freeradius_access_rejects_total", 1);
    metric_test_run(CMP_EQUAL, "freeradius_auth_duplicate_requests_total", "freeradius_auth_duplicate_requests_total", 2);
    metric_test_run(CMP_EQUAL, "freeradius_accounting_requests_total", "freeradius_accounting_requests_total", 4);
    free(carg);

    {
        char *dump =
            "Received response ID 1, code 2, length 80\n"
            "\tFreeRADIUS-Total-Access-Requests = 99\n"
            "\tFreeRADIUS-Total-Access-Accepts = 80\n"
            "\tFreeRADIUS-Queue-Len-Auth = 3\n";
        carg = calloc(1, sizeof(*carg));
        freeradius_handler(dump, strlen(dump), carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        metric_test_run(CMP_EQUAL, "freeradius_access_requests_total", "freeradius_access_requests_total", 99);
        metric_test_run(CMP_EQUAL, "freeradius_access_accepts_total", "freeradius_access_accepts_total", 80);
        metric_test_run(CMP_EQUAL, "freeradius_queue_len_auth", "freeradius_queue_len_auth", 3);
        free(carg);
    }

    {
        unsigned char pkt[40];
        memset(pkt, 0, sizeof(pkt));
        pkt[0] = 2;
        pkt[1] = 1;
        test_freeradius_put_u16(pkt + 2, 32);
        pkt[20] = 26;
        pkt[21] = 12;
        test_freeradius_put_u32(pkt + 22, 24757);
        pkt[26] = 128;
        pkt[27] = 6;
        test_freeradius_put_u32(pkt + 28, 7);
        carg = calloc(1, sizeof(*carg));
        freeradius_handler((char *)pkt, 32, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        metric_test_run(CMP_EQUAL, "freeradius_access_requests_total", "freeradius_access_requests_total", 7);
        free(carg);
    }

    carg = calloc(1, sizeof(*carg));
    freeradius_handler("hello world", 11, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    {
        host_aggregator_info hi;
        memset(&hi, 0, sizeof(hi));
        hi.proto = APROTO_UDP;
        hi.transport = APROTO_UDP;
        hi.user = (char *)"adminsecret";
        string *req = freeradius_mesg(&hi, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 50, req->l);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12, (unsigned char)req->s[0]);
        string_free(req);
    }

    parser_push_roundtrip("freeradius", freeradius_parser_push);
}

void api_test_parser_ldap()
{
    static const unsigned char fixture[] = {
        0x30, 0x0c, 0x02, 0x01, 0x01, 0x61, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x00,
        0x30, 0x45, 0x02, 0x01, 0x02, 0x64, 0x40, 0x04, 0x22, 0x63, 0x6e, 0x3d, 0x54, 0x6f,
        0x74, 0x61, 0x6c, 0x2c, 0x63, 0x6e, 0x3d, 0x43, 0x6f, 0x6e, 0x6e, 0x65, 0x63, 0x74,
        0x69, 0x6f, 0x6e, 0x73, 0x2c, 0x63, 0x6e, 0x3d, 0x4d, 0x6f, 0x6e, 0x69, 0x74, 0x6f,
        0x72, 0x30, 0x1a, 0x30, 0x18, 0x04, 0x0e, 0x6d, 0x6f, 0x6e, 0x69, 0x74, 0x6f, 0x72,
        0x43, 0x6f, 0x75, 0x6e, 0x74, 0x65, 0x72, 0x31, 0x06, 0x04, 0x04, 0x31, 0x35, 0x35,
        0x33, 0x30, 0x41, 0x02, 0x01, 0x02, 0x64, 0x3c, 0x04, 0x1c, 0x63, 0x6e, 0x3d, 0x55,
        0x70, 0x74, 0x69, 0x6d, 0x65, 0x2c, 0x63, 0x6e, 0x3d, 0x54, 0x69, 0x6d, 0x65, 0x2c,
        0x63, 0x6e, 0x3d, 0x4d, 0x6f, 0x6e, 0x69, 0x74, 0x6f, 0x72, 0x30, 0x1c, 0x30, 0x1a,
        0x04, 0x0d, 0x6d, 0x6f, 0x6e, 0x69, 0x74, 0x6f, 0x72, 0x65, 0x64, 0x49, 0x6e, 0x66,
        0x6f, 0x31, 0x09, 0x04, 0x07, 0x33, 0x33, 0x35, 0x31, 0x34, 0x31, 0x34, 0x30, 0x48,
        0x02, 0x01, 0x02, 0x64, 0x43, 0x04, 0x20, 0x63, 0x6e, 0x3d, 0x42, 0x69, 0x6e, 0x64,
        0x2c, 0x63, 0x6e, 0x3d, 0x4f, 0x70, 0x65, 0x72, 0x61, 0x74, 0x69, 0x6f, 0x6e, 0x73,
        0x2c, 0x63, 0x6e, 0x3d, 0x4d, 0x6f, 0x6e, 0x69, 0x74, 0x6f, 0x72, 0x30, 0x1f, 0x30,
        0x1d, 0x04, 0x12, 0x6d, 0x6f, 0x6e, 0x69, 0x74, 0x6f, 0x72, 0x4f, 0x70, 0x43, 0x6f,
        0x6d, 0x70, 0x6c, 0x65, 0x74, 0x65, 0x64, 0x31, 0x07, 0x04, 0x05, 0x35, 0x37, 0x36,
        0x39, 0x38, 0x30, 0x0c, 0x02, 0x01, 0x02, 0x65, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00,
        0x04, 0x00
    };
    context_arg *carg;
    host_aggregator_info hi;
    string *req;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        ldap_validator(NULL, (char *)fixture, sizeof(fixture)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        ldap_validator(NULL, (char *)fixture, 20));

    /* BindResponse-only (28 bytes) must NOT complete — wait for SearchResultDone. */
    {
        static const unsigned char bind_only_28[] = {
            0x30, 0x1a, 0x02, 0x01, 0x01, 0x61, 0x15, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x0e,
            0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78, 0x78
        };
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
            ldap_validator(NULL, (char *)bind_only_28, sizeof(bind_only_28)));
    }

    /* Bind success + SearchResultDone insufficientAccessRights (50) → complete, up=0. */
    {
        static const unsigned char bind_ok_search_deny[] = {
            0x30, 0x0c, 0x02, 0x01, 0x01, 0x61, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x00,
            0x30, 0x0c, 0x02, 0x01, 0x02, 0x65, 0x07, 0x0a, 0x01, 0x32, 0x04, 0x00, 0x04, 0x00
        };
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            ldap_validator(NULL, (char *)bind_ok_search_deny, sizeof(bind_ok_search_deny)));
        carg = calloc(1, sizeof(*carg));
        ldap_handler((char *)bind_ok_search_deny, sizeof(bind_ok_search_deny), carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
        metric_test_run(CMP_EQUAL, "openldap_up", "openldap_up", 0);
        metric_test_run(CMP_EQUAL, "openldap_bind_result_code", "openldap_bind_result_code", 0);
        metric_test_run(CMP_EQUAL, "openldap_search_result_code", "openldap_search_result_code", 50);
        free(carg);
    }

    carg = calloc(1, sizeof(*carg));
    ldap_handler((char *)fixture, sizeof(fixture), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openldap_up", "openldap_up", 1);
    metric_test_run(CMP_EQUAL,
        "openldap_monitor_counter_object{dn=\"cn=Total,cn=Connections,cn=Monitor\"}",
        "openldap_monitor_counter_object", 1553);
    metric_test_run(CMP_EQUAL,
        "openldap_monitored_object{dn=\"cn=Uptime,cn=Time,cn=Monitor\"}",
        "openldap_monitored_object", 3351414);
    metric_test_run(CMP_EQUAL,
        "openldap_monitor_operation{dn=\"cn=Bind,cn=Operations,cn=Monitor\"}",
        "openldap_monitor_operation", 57698);
    free(carg);

    {
        host_aggregator_info *phi = parse_url("tls://cn=Manager,dc=example,dc=com:secret@ldap.example:636",
            strlen("tls://cn=Manager,dc=example,dc=com:secret@ldap.example:636"));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, phi);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, APROTO_TCP, phi->transport);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, phi->tls);
        req = ldap_mesg(phi, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, req->l > 20);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x30, (unsigned char)req->s[0]);
        string_free(req);
        url_free(phi);
    }

    /* Password bind over tcp:// is allowed. */
    memset(&hi, 0, sizeof(hi));
    hi.transport = APROTO_TCP;
    hi.proto = APROTO_TCP;
    hi.user = (char *)"cn=Manager,dc=example,dc=com";
    hi.pass = (char *)"secret";
    req = ldap_mesg(&hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    string_free(req);

    /* Password over unix:// (ldapi) is allowed. */
    memset(&hi, 0, sizeof(hi));
    hi.transport = APROTO_UNIX;
    hi.proto = APROTO_UNIX;
    hi.user = (char *)"cn=Manager,dc=example,dc=com";
    hi.pass = (char *)"secret";
    req = ldap_mesg(&hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    string_free(req);

    /* Anonymous bind over tcp:// remains allowed. */
    memset(&hi, 0, sizeof(hi));
    hi.transport = APROTO_TCP;
    hi.proto = APROTO_TCP;
    req = ldap_mesg(&hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    string_free(req);

    /* SearchResultDone with non-success resultCode → openldap_up=0. */
    {
        static const unsigned char fail_search[] = {
            0x30, 0x0c, 0x02, 0x01, 0x01, 0x61, 0x07, 0x0a, 0x01, 0x00, 0x04, 0x00, 0x04, 0x00,
            /* SearchResultDone msgid=2 resultCode=50 (insufficientAccessRights) */
            0x30, 0x0c, 0x02, 0x01, 0x02, 0x65, 0x07, 0x0a, 0x01, 0x32, 0x04, 0x00, 0x04, 0x00
        };
        carg = calloc(1, sizeof(*carg));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            ldap_validator(NULL, (char *)fail_search, sizeof(fail_search)));
        ldap_handler((char *)fail_search, sizeof(fail_search), carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
        metric_test_run(CMP_EQUAL, "openldap_up", "openldap_up", 0);
        free(carg);
    }

    /* Bind failure completes validator even with trailing incomplete bytes. */
    {
        static const unsigned char bind_fail_trail[] = {
            0x30, 0x0c, 0x02, 0x01, 0x01, 0x61, 0x07, 0x0a, 0x01, 0x31, 0x04, 0x00, 0x04, 0x00,
            0x30, 0x82
        };
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            ldap_validator(NULL, (char *)bind_fail_trail, sizeof(bind_fail_trail)));
    }

    /* Indefinite BER length is a framing error → validator completes. */
    {
        static const unsigned char bad_len[] = { 0x30, 0x80, 0x02, 0x01, 0x01 };
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            ldap_validator(NULL, (char *)bad_len, sizeof(bad_len)));
    }

    {
        context_arg scarg;
        memset(&scarg, 0, sizeof(scarg));
        memset(&hi, 0, sizeof(hi));
        scarg.tls = 1;
        hi.pass = (char *)"secret";
        hi.tls = 1;
        ldap_carg_secure(&scarg, &hi);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, scarg.tls_verify);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, scarg.tls_verify_defined);
    }

    carg = calloc(1, sizeof(*carg));
    ldap_handler("not-ldap", 8, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    parser_push_roundtrip("ldap", ldap_parser_push);
}

void api_test_parser_postfix()
{
    char tmpl[] = "/tmp/alligator-postfix-XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dir);
    char qdir[512];
    snprintf(qdir, sizeof(qdir), "%s/active", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(qdir, 0755));
    char fpath[600];
    snprintf(fpath, sizeof(fpath), "%s/msg1", qdir);
    FILE *fp = fopen(fpath, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fwrite("hello", 1, 5, fp);
    fclose(fp);

    context_arg *carg = calloc(1, sizeof(*carg));
    strlcpy(carg->host, dir, sizeof(carg->host));
    postfix_handler(dir, strlen(dir), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "postfix_queue_length{queue=\"active\"}", "postfix_queue_length", 1);
    metric_test_run(CMP_EQUAL, "postfix_queue_size_bytes{queue=\"active\"}", "postfix_queue_size_bytes", 5);
    metric_test_run(CMP_GREATER, "postfix_queue_oldest_seconds{queue=\"active\"}", "postfix_queue_oldest_seconds", -1);
    free(carg);

    unlink(fpath);
    rmdir(qdir);
    rmdir(dir);
    parser_push_roundtrip("postfix", postfix_parser_push);
}

void api_test_parser_proxysql()
{
    parser_push_roundtrip("proxysql", proxysql_parser_push);
}

void api_test_parser_openclaw()
{
    char tmpl[] = "/tmp/alligator-openclaw-XXXXXX";
    char *dir = mkdtemp(tmpl);
    char p[640], f1[700], f2[700], f3[700], f4[700], f5[700];
    FILE *fp;
    context_arg *carg;

    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dir);
    snprintf(p, sizeof(p), "%s/agents", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));
    snprintf(p, sizeof(p), "%s/agents/main", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));
    snprintf(p, sizeof(p), "%s/agents/main/sessions", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));
    snprintf(p, sizeof(p), "%s/cron", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));
    snprintf(p, sizeof(p), "%s/workspace", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));
    snprintf(p, sizeof(p), "%s/workspace/memory", dir);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, mkdir(p, 0755));

    snprintf(f1, sizeof(f1), "%s/agents/main/sessions/sessions.json", dir);
    fp = fopen(f1, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("{"
        "\"abc\":{\"sessionId\":\"abc\",\"label\":\"chat\",\"updatedAt\":2000000000000},"
        "\"cron1\":{\"sessionId\":\"cron1\",\"label\":\"Cron: daily-report\",\"updatedAt\":2000000000000}"
        "}", fp);
    fclose(fp);

    snprintf(f3, sizeof(f3), "%s/agents/main/sessions/cron1.jsonl", dir);
    fp = fopen(f3, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("{\"usage\":{\"input\":5,\"output\":7,\"cacheRead\":0,\"cacheWrite\":0,\"totalTokens\":12,\"cost\":2}}\n", fp);
    fclose(fp);

    /* Newest jsonl wins for agent_state; write the chat session last. */
    snprintf(f2, sizeof(f2), "%s/agents/main/sessions/abc.jsonl", dir);
    fp = fopen(f2, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("{\"message\":{\"role\":\"assistant\",\"content\":[{\"type\":\"toolCall\"}]},"
        "\"usage\":{\"input\":10,\"output\":20,\"cacheRead\":1,\"cacheWrite\":2,\"totalTokens\":33,\"cost\":{\"total\":1}}}\n", fp);
    fclose(fp);
    /* Coarse mtime filesystems (ext4 1s) otherwise tie cron1.jsonl and this file. */
    {
        struct utimbuf ub;
        time_t now = time(NULL);

        ub.actime = now + 2;
        ub.modtime = now + 2;
        utime(f2, &ub);
    }

    snprintf(f4, sizeof(f4), "%s/cron/jobs.json", dir);
    fp = fopen(f4, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("{\"jobs\":[{\"id\":\"1234567890abcdef\",\"name\":\"daily-report\",\"enabled\":true,"
        "\"createdAtMs\":1700000000000,\"state\":{\"lastRunAtMs\":1700000100000,\"nextRunAtMs\":1700000200000,"
        "\"consecutiveErrors\":0,\"lastDurationMs\":2000,\"lastDelivered\":true}}]}", fp);
    fclose(fp);

    snprintf(f5, sizeof(f5), "%s/workspace/SOUL.md", dir);
    fp = fopen(f5, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("hello", fp);
    fclose(fp);
    snprintf(p, sizeof(p), "%s/workspace/memory/notes.md", dir);
    fp = fopen(p, "w");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fp);
    fputs("abcdefghi", fp);
    fclose(fp);

    carg = calloc(1, sizeof(*carg));
    strlcpy(carg->host, dir, sizeof(carg->host));
    openclaw_handler(dir, strlen(dir), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "openclaw_active_sessions", "openclaw_active_sessions", 2);
    metric_test_run(CMP_EQUAL, "openclaw_agent_sessions{agent_name=\"main\"}", "openclaw_agent_sessions", 2);
    metric_test_run(CMP_EQUAL, "openclaw_agent_state{agent_name=\"main\"}", "openclaw_agent_state", 1);
    metric_test_run(CMP_GREATER, "openclaw_agent_last_activity_timestamp_seconds{agent_name=\"main\"}", "openclaw_agent_last_activity_timestamp_seconds", 1000000000);
    metric_test_run(CMP_EQUAL, "openclaw_cron_jobs", "openclaw_cron_jobs", 1);
    metric_test_run(CMP_EQUAL, "openclaw_cron_jobs_enabled", "openclaw_cron_jobs_enabled", 1);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_enabled{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_enabled", 1);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_last_run_at_seconds{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_last_run_at_seconds", 1700000100);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_next_run_at_seconds{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_next_run_at_seconds", 1700000200);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_consecutive_errors{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_consecutive_errors", 0);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_last_duration_seconds{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_last_duration_seconds", 2);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_last_delivered{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_last_delivered", 1);
    metric_test_run(CMP_EQUAL, "openclaw_cron_job_created_at_seconds{job_name=\"daily-report\",job_id=\"12345678\"}", "openclaw_cron_job_created_at_seconds", 1700000000);
    metric_test_run(CMP_EQUAL, "openclaw_cron_session_tokens_last{agent=\"main\",cron_name=\"daily-report\",token_type=\"input\"}", "openclaw_cron_session_tokens_last", 5);
    metric_test_run(CMP_EQUAL, "openclaw_cron_session_cost_last_usd{agent=\"main\",cron_name=\"daily-report\"}", "openclaw_cron_session_cost_last_usd", 2);
    metric_test_run(CMP_EQUAL, "openclaw_cron_session_total_tokens_last{agent=\"main\",cron_name=\"daily-report\"}", "openclaw_cron_session_total_tokens_last", 12);
    metric_test_run(CMP_EQUAL, "openclaw_agent_session_last_tokens{agent=\"main\",token_type=\"input\"}", "openclaw_agent_session_last_tokens", 10);
    metric_test_run(CMP_EQUAL, "openclaw_agent_session_last_cost_usd{agent=\"main\"}", "openclaw_agent_session_last_cost_usd", 1);
    metric_test_run(CMP_EQUAL, "openclaw_agent_session_avg_tokens{agent=\"main\",token_type=\"output\"}", "openclaw_agent_session_avg_tokens", 20);
    metric_test_run(CMP_EQUAL, "openclaw_md_file_bytes{workspace=\"main\",filename=\"SOUL.md\"}", "openclaw_md_file_bytes", 5);
    metric_test_run(CMP_EQUAL, "openclaw_md_file_tokens_estimated{workspace=\"main\",filename=\"SOUL.md\"}", "openclaw_md_file_tokens_estimated", 1);
    metric_test_run(CMP_EQUAL, "openclaw_md_file_bytes{workspace=\"main\",filename=\"memory/notes.md\"}", "openclaw_md_file_bytes", 9);
    metric_test_run(CMP_EQUAL, "openclaw_md_workspace_bytes{workspace=\"main\"}", "openclaw_md_workspace_bytes", 14);
    metric_test_run(CMP_EQUAL, "openclaw_md_workspace_tokens_estimated{workspace=\"main\"}", "openclaw_md_workspace_tokens_estimated", 4);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    openclaw_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, openclaw_mesg(hi, NULL, NULL, NULL));
    free(hi);

    unlink(f1);
    unlink(f2);
    unlink(f3);
    unlink(f4);
    unlink(f5);
    snprintf(p, sizeof(p), "%s/workspace/memory/notes.md", dir);
    unlink(p);
    snprintf(p, sizeof(p), "%s/workspace/memory", dir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/workspace", dir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/cron", dir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/agents/main/sessions", dir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/agents/main", dir);
    rmdir(p);
    snprintf(p, sizeof(p), "%s/agents", dir);
    rmdir(p);
    rmdir(dir);
    parser_push_roundtrip("openclaw", openclaw_parser_push);
}

void api_test_parser_nsd() {
    char *msg = "server0.queries=0\nnum.queries=0\ntime.boot=58.714724\ntime.elapsed=58.714724\nsize.db.disk=0\nsize.db.mem=903\nsize.xfrd.mem=83950728\nsize.config.disk=0\nsize.config.mem=948\nnum.type.A=0\nnum.type.NS=0\nnum.type.MD=0\nnum.type.MF=0\nnum.type.CNAME=0\nnum.type.SOA=0\nnum.type.MB=0\nnum.type.MG=0\nnum.type.MR=0\nnum.type.NULL=0\nnum.type.WKS=0\nnum.type.PTR=0\nnum.type.HINFO=0\nnum.type.MINFO=0\nnum.type.MX=0\nnum.type.TXT=0\nnum.type.RP=0\nnum.type.AFSDB=0\nnum.type.X25=0\nnum.type.ISDN=0\nnum.type.RT=0\nnum.type.NSAP=0\nnum.type.SIG=0\nnum.type.KEY=0\nnum.type.PX=0\nnum.type.AAAA=0\nnum.type.LOC=0\nnum.type.NXT=0\nnum.type.SRV=0\nnum.type.NAPTR=0\nnum.type.KX=0\nnum.type.CERT=0\nnum.type.DNAME=0\nnum.type.OPT=0\nnum.type.APL=0\nnum.type.DS=0\nnum.type.SSHFP=0\nnum.type.IPSECKEY=0\nnum.type.RRSIG=0\nnum.type.NSEC=0\nnum.type.DNSKEY=0\nnum.type.DHCID=0\nnum.type.NSEC3=0\nnum.type.NSEC3PARAM=0\nnum.type.TLSA=0\nnum.type.SMIMEA=0\nnum.type.CDS=0\nnum.type.CDNSKEY=0\nnum.type.OPENPGPKEY=0\nnum.type.CSYNC=0\nnum.type.SPF=0\nnum.type.NID=0\nnum.type.L32=0\nnum.type.L64=0\nnum.type.LP=0\nnum.type.EUI48=0\nnum.type.EUI64=0\nnum.opcode.QUERY=0\nnum.class.IN=0\nnum.rcode.NOERROR=0\nnum.rcode.FORMERR=0\nnum.rcode.SERVFAIL=0\nnum.rcode.NXDOMAIN=0\nnum.rcode.NOTIMP=0\nnum.rcode.REFUSED=0\nnum.rcode.YXDOMAIN=0\nnum.edns=0\nnum.ednserr=0\nnum.udp=0\nnum.udp6=0\nnum.tcp=0\nnum.tcp6=0\nnum.tls=0\nnum.tls6=0\nnum.answer_wo_aa=0\nnum.rxerr=0\nnum.txerr=0\nnum.raxfr=0\nnum.truncated=0\nnum.dropped=0\nzone.master=0\nzone.slave=0\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    nsd_handler(msg, strlen(msg), carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "nsd_queries_total", "nsd_queries_total", 0);
    metric_test_run(CMP_EQUAL, "nsd_num", "nsd_num", 0);
    metric_test_run(CMP_EQUAL, "nsd_num_rcode", "nsd_num_rcode", 0);
    metric_test_run(CMP_EQUAL, "nsd_server0", "nsd_server0", 0);
    metric_test_run(CMP_GREATER, "nsd_size_config", "nsd_size_config", -1);
    metric_test_run(CMP_GREATER, "nsd_size_db", "nsd_size_db", -1);
    metric_test_run(CMP_GREATER, "nsd_size_xfrd", "nsd_size_xfrd", 0);
    metric_test_run(CMP_GREATER, "nsd_time", "nsd_time", 0);
    metric_test_run(CMP_EQUAL, "nsd_zone", "nsd_zone", 0);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *nm = nsd_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nm);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "NSDCT1 stats_noreset\n", nm->s);
    string_free(nm);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    nsd_parser_push();
    aggregate_context *nctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "nsd", tommy_strhash_u32(0, "nsd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, nctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nsd", nctx->handler[0].key);
    aggregate_context *nrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "nsd", tommy_strhash_u32(0, "nsd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nrm);
    free(nrm->handler);
    free(nrm->key);
    free(nrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_unbound() {
    char *msg =
        "thread0.num.queries=10\n"
        "thread0.num.cachehits=4\n"
        "total.recursion.time.avg=0.5\n"
        "total.recursion.time.median=0.25\n"
        "histogram.000000.000000.to.000000.000001=2\n"
        "histogram.000000.000001.to.000000.000002=3\n"
        "time.up=100\n"
        "unwanted.queries=7\n"
        "num.rrset.bogus=1\n"
        "msg.cache.count=9\n"
        "key.cache.count=5\n"
        "mem.cache.message=1024\n"
        "num.answer.rcode.NOERROR=8\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    unbound_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "unbound_up", "unbound_up", 1);
    metric_test_run(CMP_EQUAL, "unbound_queries_total{thread=\"0\"}", "unbound_queries_total", 10);
    metric_test_run(CMP_EQUAL, "unbound_cache_hits_total{thread=\"0\"}", "unbound_cache_hits_total", 4);
    metric_test_run(CMP_EQUAL, "unbound_recursion_time_seconds_avg", "unbound_recursion_time_seconds_avg", 0.5);
    metric_test_run(CMP_EQUAL, "unbound_recursion_time_seconds_median", "unbound_recursion_time_seconds_median", 0.25);
    /* Non-cumulative 2+3 → cumulative 2 then 5; +Inf = count. */
    metric_test_run(CMP_EQUAL, "unbound_response_time_seconds_bucket{le=\"1e-06\"}", "unbound_response_time_seconds_bucket", 2);
    metric_test_run(CMP_EQUAL, "unbound_response_time_seconds_bucket{le=\"2e-06\"}", "unbound_response_time_seconds_bucket", 5);
    metric_test_run(CMP_EQUAL, "unbound_response_time_seconds_bucket{le=\"+Inf\"}", "unbound_response_time_seconds_bucket", 5);
    metric_test_run(CMP_EQUAL, "unbound_response_time_seconds_count", "unbound_response_time_seconds_count", 5);
    metric_test_run(CMP_EQUAL, "unbound_response_time_seconds_sum", "unbound_response_time_seconds_sum", 2.5);
    metric_test_run(CMP_EQUAL, "unbound_time_up_seconds_total", "unbound_time_up_seconds_total", 100);
    metric_test_run(CMP_EQUAL, "unbound_unwanted_queries_total", "unbound_unwanted_queries_total", 7);
    metric_test_run(CMP_EQUAL, "unbound_rrset_bogus_total", "unbound_rrset_bogus_total", 1);
    metric_test_run(CMP_EQUAL, "unbound_cache_count{cache=\"msg\"}", "unbound_cache_count", 9);
    metric_test_run(CMP_EQUAL, "unbound_memory_caches_bytes{cache=\"message\"}", "unbound_memory_caches_bytes", 1024);
    metric_test_run(CMP_EQUAL, "unbound_answer_rcodes_total{rcode=\"NOERROR\"}", "unbound_answer_rcodes_total", 8);

    string *out = string_init(8192);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE unbound_response_time_seconds histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "unbound_response_time_seconds_bucket{le=") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "unbound_duration_microseconds") == NULL);
    string_free(out);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *um = unbound_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, um);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "UBCT1 stats_noreset\n", um->s);
    string_free(um);
    free(hi);
    free(carg);
}

void api_test_parser_powerdns() {
    char *msg =
        "["
        "{\"name\":\"udp-answers-bytes\",\"type\":\"StatisticItem\",\"value\":\"12345\"},"
        "{\"name\":\"tcp-answers-bytes\",\"type\":\"StatisticItem\",\"value\":\"678\"},"
        "{\"name\":\"udp-queries\",\"type\":\"StatisticItem\",\"value\":\"99\"},"
        "{\"name\":\"packetcache-size\",\"type\":\"StatisticItem\",\"value\":\"100\"},"
        "{\"name\":\"packetcache-bytes\",\"type\":\"StatisticItem\",\"value\":\"2048\"},"
        "{\"name\":\"uptime\",\"type\":\"StatisticItem\",\"value\":\"3600\"},"
        "{\"name\":\"xfr-queue\",\"type\":\"StatisticItem\",\"value\":\"3\"},"
        "{\"name\":\"latency\",\"type\":\"StatisticItem\",\"value\":\"42\"}"
        "]";
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    powerdns_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    /* Cumulative *answers-bytes → COUNTER + _total (not blanket *_bytes gauge). */
    metric_test_run(CMP_EQUAL, "powerdns_udp_answers_bytes_total", "powerdns_udp_answers_bytes_total", 12345);
    metric_test_run(CMP_EQUAL, "powerdns_tcp_answers_bytes_total", "powerdns_tcp_answers_bytes_total", 678);
    metric_test_run(CMP_EQUAL, "powerdns_udp_queries_total", "powerdns_udp_queries_total", 99);
    /* True gauges stay without _total. */
    metric_test_run(CMP_EQUAL, "powerdns_packetcache_size", "powerdns_packetcache_size", 100);
    metric_test_run(CMP_EQUAL, "powerdns_packetcache_bytes", "powerdns_packetcache_bytes", 2048);
    metric_test_run(CMP_EQUAL, "powerdns_uptime", "powerdns_uptime", 3600);
    metric_test_run(CMP_EQUAL, "powerdns_xfr_queue", "powerdns_xfr_queue", 3);
    metric_test_run(CMP_EQUAL, "powerdns_latency", "powerdns_latency", 42);

    string *out = string_init(8192);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE powerdns_udp_answers_bytes_total counter\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE powerdns_packetcache_size gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE powerdns_packetcache_bytes gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE powerdns_xfr_queue gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE powerdns_uptime gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "powerdns_udp_answers_bytes ") == NULL);
    string_free(out);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *pm = powerdns_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(pm->s, "/api/v1/servers/localhost/statistics") != NULL);
    string_free(pm);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    powerdns_parser_push();
    aggregate_context *pctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "powerdns", tommy_strhash_u32(0, "powerdns"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "powerdns", pctx->handler[0].key);
    aggregate_context *prm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "powerdns", tommy_strhash_u32(0, "powerdns"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, prm);
    free(prm->handler);
    free(prm->key);
    free(prm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
    free(carg);
}

void api_test_parser_syslogng() {
    char *msg = "SourceName;SourceId;SourceInstance;State;Type;Number\ndst.http;d_elasticproj_S_http_proj_K#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_K#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_K#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_K#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_K#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\ndst.file;d_mesg#0;/var/log/messages;a;dropped;0\ndst.file;d_mesg#0;/var/log/messages;a;processed;43178060\ndst.file;d_mesg#0;/var/log/messages;a;queued;0\ndst.file;d_mesg#0;/var/log/messages;a;memory_usage;0\ndst.file;d_mesg#0;/var/log/messages;a;written;43178060\ndestination;d_proj_Y;;a;processed;0\nsrc.journald;s_sys#0;journal;a;processed;43223578\nsrc.journald;s_sys#0;journal;a;stamp;1724824846\ndestination;d_elasticproj_S_http_proj_Z;;a;processed;39615830\ndestination;d_kern;;a;processed;0\ndestination;d_mlal;;a;processed;0\ndestination;d_elasticproj_S_http_proj_G;;a;processed;39615830\nglobal;msg_allocated_bytes;;a;value;18446744073709550560\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\ndst.http;d_elasticproj_S_http_proj_S#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_S#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_S#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_S#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_S#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_H#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\nparser;#anon-parser0;;a;discarded;43223578\nsrc.internal;s_sys#1;;a;processed;5377\nsrc.internal;s_sys#1;;a;stamp;1724824645\nfilter;#anon-filter0;;a;matched;0\nfilter;#anon-filter0;;a;not_matched;43223578\nfilter;#anon-filter1;;a;matched;0\nfilter;#anon-filter1;;a;not_matched;43223578\nfilter;#anon-filter2;;a;matched;17\nfilter;#anon-filter2;;a;not_matched;43223561\nfilter;f_boot;;a;matched;0\nfilter;f_boot;;a;not_matched;43228955\nfilter;#anon-filter4;;a;matched;0\nfilter;#anon-filter4;;a;not_matched;43223561\ndestination;d_elasticproj_S_http_proj_S;;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_X#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_X#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_X#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_X#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_X#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\ncenter;;queued;a;processed;360155435\nfilter;#anon-filter3;;a;matched;17\nfilter;#anon-filter3;;a;not_matched;0\nfilter;f_kernel;;a;matched;0\nfilter;f_kernel;;a;not_matched;43228955\ndestination;d_auth;;a;processed;36815\nfilter;f_proj_Y;;a;matched;0\nfilter;f_proj_Y;;a;not_matched;43228955\ndestination;d_elasticproj_S_http_proj_A;;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_A#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_A#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_A#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_A#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_A#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\ndestination;d_elasticproj_S_http_proj_X;;a;processed;39615830\ndestination;d_cron;;a;processed;13920\ndst.file;d_cron#0;/var/log/cron;a;dropped;0\ndst.file;d_cron#0;/var/log/cron;a;processed;13920\ndst.file;d_cron#0;/var/log/cron;a;queued;0\ndst.file;d_cron#0;/var/log/cron;a;memory_usage;0\ndst.file;d_cron#0;/var/log/cron;a;written;13920\nparser;p_docker_metadata;;a;discarded;0\ndestination;d_elasticproj_S_http_proj_H;;a;processed;39615830\ndestination;d_elasticproj_S_http_proj_K;;a;processed;39615830\nglobal;internal_queue_length;;a;processed;0\nglobal;scratch_buffers_count;;a;queued;614949122474534\nfilter;f_dockerd;;a;matched;316926640\nfilter;f_dockerd;;a;not_matched;28905000\nglobal;sdata_updates;;a;processed;0\nfilter;f_news;;a;matched;0\nfilter;f_news;;a;not_matched;43228955\nglobal;scratch_buffers_bytes;;a;queued;5632\nfilter;f_emergency;;a;matched;0\nfilter;f_emergency;;a;not_matched;43228955\ndst.file;d_auth#0;/var/log/secure;a;dropped;0\ndst.file;d_auth#0;/var/log/secure;a;processed;36815\ndst.file;d_auth#0;/var/log/secure;a;queued;0\ndst.file;d_auth#0;/var/log/secure;a;memory_usage;0\ndst.file;d_auth#0;/var/log/secure;a;written;36815\nfilter;f_default;;a;matched;43178060\nfilter;f_default;;a;not_matched;50895\ndestination;d_mesg;;a;processed;43178060\nfilter;f_auth;;a;matched;36815\nfilter;f_auth;;a;not_matched;43192140\ndst.http;d_elasticproj_S_http_proj_Z#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_Z#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_Z#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_Z#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_Z#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\nsource;s_sys;;a;processed;43228955\ndestination;d_spol;;a;processed;0\ncenter;;received;a;processed;43228955\nfilter;f_cron;;a;matched;13920\nfilter;f_cron;;a;not_matched;43215035\ndestination;d_boot;;a;processed;0\ndestination;d_elasticproj_S_http_proj_H;;a;processed;39615830\nglobal;msg_clones;;a;processed;316926657\ndst.http;d_elasticproj_S_http_proj_G#0;http,http://srv1.es-example.com:80/_bulk;a;dropped;0\ndst.http;d_elasticproj_S_http_proj_G#0;http,http://srv1.es-example.com:80/_bulk;a;processed;39615830\ndst.http;d_elasticproj_S_http_proj_G#0;http,http://srv1.es-example.com:80/_bulk;a;queued;0\ndst.http;d_elasticproj_S_http_proj_G#0;http,http://srv1.es-example.com:80/_bulk;a;memory_usage;0\ndst.http;d_elasticproj_S_http_proj_G#0;http,http://srv1.es-example.com:80/_bulk;a;written;39615830\nglobal;payload_reallocs;;a;processed;127480221\n.\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    syslog_ng_handler(msg, strlen(msg), carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_GREATER, "syslogng_stats", "syslogng_stats", -2000);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    syslog_ng_parser_push();

    aggregate_context *sctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "syslog-ng", tommy_strhash_u32(0, "syslog-ng"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "syslog-ng", sctx->handler[0].key);

    aggregate_context *srm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "syslog-ng", tommy_strhash_u32(0, "syslog-ng"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, srm);
    free(srm->handler);
    free(srm->key);
    free(srm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_rsyslog()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    char *msg =
        "rsyslogd: origin=rsyslogd submitted=100 processed=200";
    carg->parser_status = 0;
    rsyslog_impstats_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_GREATER, "rsyslog_stats", "rsyslog_stats", 0);

    char *msg_action =
        "omfwd:action: origin=omfwd processed=42";
    carg->parser_status = 0;
    rsyslog_impstats_handler(msg_action, strlen(msg_action), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->parser_status = 0;
    rsyslog_impstats_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    string *out = string_init(65536);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE rsyslog_stats gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP rsyslog_stats Rsyslog impstats value by module, origin, action, and key.\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "key=\"submitted\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "key=\"processed\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "action=\"omfwd\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, " 42\n") != NULL);
    string_free(out);
    free(carg);
}

void api_test_parser_wazuh()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    char *agentd =
        "# agent state\n"
        "status='connected'\n"
        "queue_size=42\n";
    wazuh_stats_parser(agentd, strlen(agentd), carg, "wazuh-agentd.state");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    char *remoted = "connection_status='pending'\n";
    wazuh_stats_parser(remoted, strlen(remoted), carg, "wazuh-remoted.state");

    char *analysisd = "events_processed=1234\n";
    wazuh_stats_parser(analysisd, strlen(analysisd), carg, "wazuh-analysisd.state");

    wazuh_logcollector_parser_json("{}", 2, carg, "wazuh-logcollector.state");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    char *logcollector =
        "{"
        "\"global\":{"
        "\"start\":\"2021-01-27 12:07:29\","
        "\"end\":\"2021-01-27 12:09:29\","
        "\"files\":[{\"location\":\"/var/log/secure\",\"events\":12853,\"bytes\":1646360,"
        "\"targets\":[{\"name\":\"agent\",\"drops\":2808}]}]"
        "},"
        "\"interval\":{"
        "\"start\":\"2021-01-27 12:08:29\","
        "\"end\":\"2021-01-27 12:09:29\","
        "\"files\":[{\"location\":\"/var/log/secure\",\"events\":0,\"bytes\":0,"
        "\"targets\":[{\"name\":\"agent\",\"drops\":0}]}]"
        "}"
        "}";
    wazuh_logcollector_parser_json(logcollector, strlen(logcollector), carg, "wazuh-logcollector.state");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "wazuh_logcollector_global_files_events_total", "wazuh_logcollector_global_files_events_total{location=\"/var/log/secure\"}", 12853);
    metric_test_run(CMP_EQUAL, "wazuh_logcollector_global_files_targets_drops_total", "wazuh_logcollector_global_files_targets_drops_total{location=\"/var/log/secure\"}", 2808);

    metric_test_run(CMP_EQUAL, "wazuh_agentd_status", "wazuh_agentd_status", 1);
    metric_test_run(CMP_EQUAL, "wazuh_agentd_queue_size", "wazuh_agentd_queue_size", 42);
    metric_test_run(CMP_EQUAL, "wazuh_remoted_connection_status", "wazuh_remoted_connection_status", 2);
    metric_test_run(CMP_EQUAL, "wazuh_analysisd_events_processed", "wazuh_analysisd_events_processed", 1234);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE wazuh_agentd_status gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP wazuh_agentd_status Wazuh API exported metric value.\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE wazuh_logcollector_global_files_events_total counter\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP wazuh_logcollector_global_files_events_total Total log events collected since logcollector startup, by location.\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE wazuh_logcollector_interval_files_bytes gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP wazuh_logcollector_interval_files_bytes Bytes read from monitored log files during the last statistics interval, by location.\n") != NULL);
    string_free(out);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    wazuh_parser_push();
    aggregate_context *wctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "wazuh", tommy_strhash_u32(0, "wazuh"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, wctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "wazuh", wctx->handler[0].key);
    aggregate_context *wrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "wazuh", tommy_strhash_u32(0, "wazuh"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wrm);
    free(wrm->handler);
    free(wrm->key);
    free(wrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;

    free(carg);
}

void api_test_parser_ipmi_metric_normalization_metadata() {
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    char *sel_info = "Version : 2.0\n# of log entries : 7\nLast Add Time : ignored\n";
    ipmi_sel_info_handler(sel_info, strlen(sel_info), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_GREATER, "ipmi_version", "ipmi_version", 0);
    metric_test_run(CMP_GREATER, "ipmi_log_entries", "ipmi_log_entries", 0);

    char *lan_info =
        "IP Address Source : Static Address\n"
        "IP Address : 10.1.6.2\n"
        "Subnet Mask : 255.255.255.0\n"
        "MAC Address : cc:xx:ab:4b:74:1b\n"
        "Default Gateway IP : 10.1.6.1\n"
        "Default Gateway MAC : cc:xx:ab:4b:74:11\n"
        "Backup Gateway IP : 0.0.0.0\n"
        "Backup Gateway MAC : 00:00:00:00:00:00\n";
    ipmi_lan_print_handler(lan_info, strlen(lan_info), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_GREATER, "ipmi_lan", "ipmi_lan", 0);

    uint64_t uptime = 123;
    metric_add_auto("system_uptime_seconds", &uptime, DATATYPE_UINT, ac->system_carg);
    namespace_metric_family_set(NULL, ac->system_carg, "system_uptime_seconds", METRIC_TYPE_GAUGE, "System uptime in seconds.");
    namespace_metric_family_set(NULL, ac->system_carg, "ipmi_lan", METRIC_TYPE_GAUGE, "IPMI LAN configuration presence and attributes.");
    namespace_metric_family_set(NULL, ac->system_carg, "ipmi_version", METRIC_TYPE_GAUGE, "IPMI chassis or SEL information field converted to a numeric value.");

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP system_uptime_seconds System uptime in seconds.\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE system_uptime_seconds gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE ipmi_lan gauge\n") != NULL);
    /* ipmi_version may be absent depending on sel-info parser formatting in fixture output. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE uptime") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE IPMI_Lan") != NULL);

    string_free(out);
    free(carg);
}

void api_test_parser_log()
{
	context_arg *carg = calloc(1, sizeof(*carg));
	log_handler("abc", 3, carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	free(carg);
}

void api_test_parser_zookeeper_dont_work() {
    char *isro = "null";
    char *mntr = "This ZooKeeper instance is not currently serving requests\n";
    char *wchs = "This ZooKeeper instance is not currently serving requests\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    zookeeper_isro_handler(isro, strlen(isro), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    carg->parser_status = 0;
    zookeeper_mntr_handler(mntr, strlen(mntr), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    carg->parser_status = 0;
    zookeeper_wchs_handler(wchs, strlen(wchs), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
}

void api_test_parser_zookeeper() {
    char *isro = "rw";
    char *wchs = "2 connections watching 13 paths\nTotal watches:15\n";
    char *mntr =
        "zk_avg_latency\t5000\n"
        "zk_min_latency\t1000\n"
        "zk_max_latency\t9000\n"
        "zk_server_state\tleader\n";
    char *mntr_labels =
        "zk_avg_latency\t0.3539\n"
        "zk_server_state\tfollower\n"
        "zk_znode_count\t305\n"
        "zk_readlatency{quantile=\"0.5\"}\t0\n"
        "zk_readlatency{quantile=\"0.9\"}\t1\n"
        "zk_jvm_buffer_pool_capacity_bytes{pool=\"direct\"}\t385546\n"
        "zk_jvm_gc_collection_seconds_count{gc=\"PS MarkSweep\"}\t11\n"
        "zk_jvm_info{version=\"1.8.0_192-b12\",vendor=\"Oracle Corporation\",runtime=\"Java(TM) SE Runtime Environment\"}\t1\n"
        "zk_read_per_namespace_count{key=\"scafka\"}\t70844\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    zookeeper_isro_handler(isro, strlen(isro), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "zk_isro_status", "zk_isro_status", 1);

    carg->parser_status = 0;
    zookeeper_mntr_handler(mntr, strlen(mntr), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "zk_avg_latency_seconds", "zk_avg_latency_seconds", 5);
    metric_test_run(CMP_EQUAL, "zk_min_latency_seconds", "zk_min_latency_seconds", 1);
    metric_test_run(CMP_EQUAL, "zk_max_latency_seconds", "zk_max_latency_seconds", 9);
    metric_test_run(CMP_EQUAL, "zk_mode", "zk_mode", 1);

    carg->parser_status = 0;
    zookeeper_mntr_handler(mntr_labels, strlen(mntr_labels), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "zk_mode{mode=\"follower\"}", "zk_mode", 1);
    metric_test_run(CMP_EQUAL, "zk_znode_count", "zk_znode_count", 305);
    metric_test_run(CMP_EQUAL, "zk_readlatency{quantile=\"0.5\"}", "zk_readlatency", 0);
    metric_test_run(CMP_EQUAL, "zk_readlatency{quantile=\"0.9\"}", "zk_readlatency", 1);
    metric_test_run(CMP_EQUAL, "zk_jvm_buffer_pool_capacity_bytes{pool=\"direct\"}", "zk_jvm_buffer_pool_capacity_bytes", 385546);
    metric_test_run(CMP_EQUAL, "zk_jvm_gc_collection_seconds_count{gc=\"PS MarkSweep\"}", "zk_jvm_gc_collection_seconds_count", 11);
    metric_test_run(CMP_EQUAL, "zk_jvm_info{version=\"1.8.0_192-b12\"}", "zk_jvm_info", 1);
    metric_test_run(CMP_EQUAL, "zk_read_per_namespace_count{key=\"scafka\"}", "zk_read_per_namespace_count", 70844);

    carg->parser_status = 0;
    zookeeper_wchs_handler(wchs, strlen(wchs), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "zk_watches", "zk_watches", 15);

    string *out = string_init(16384);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE zk_mode gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP zk_avg_latency_seconds ZooKeeper exported metric value.\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_avg_latency_seconds") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_readlatency{quantile=\"0.5\"}") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_jvm_buffer_pool_capacity_bytes{pool=\"direct\"}") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_jvm_gc_collection_seconds_count{gc=\"PS MarkSweep\"}") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_read_per_namespace_count{key=\"scafka\"}") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_readlatency_quantile__0_5__") == NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "zk_jvm_buffer_pool_capacity_bytes_pool__direct__") == NULL);
    string_free(out);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *m1 = zookeeper_mntr_mesg(hi, NULL, NULL, NULL);
    string *m2 = zookeeper_isro_mesg(hi, NULL, NULL, NULL);
    string *m3 = zookeeper_wchs_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m2);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, m3);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "mntr", m1->s);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "isro", m2->s);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "wchs", m3->s);
    string_free(m1);
    string_free(m2);
    string_free(m3);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    zookeeper_parser_push();
    aggregate_context *zctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "zookeeper", tommy_strhash_u32(0, "zookeeper"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, zctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, zctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "zookeeper_mntr", zctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "zookeeper_isro", zctx->handler[1].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "zookeeper_wchs", zctx->handler[2].key);
    aggregate_context *zrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "zookeeper", tommy_strhash_u32(0, "zookeeper"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, zrm);
    free(zrm->handler);
    free(zrm->key);
    free(zrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_sentinel()
{
    char *info =
        "sentinel_masters:1\r\n"
        "sentinel_tilt:0\r\n"
        "master0:name=mymaster,status=ok,address=127.0.0.1:26379,slaves=2,sentinels=3\r\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    sentinel_handler(info, strlen(info), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "sentinel_sentinel_masters", "sentinel_sentinel_masters", 1);
    metric_test_run(CMP_EQUAL, "sentinel_slaves", "sentinel_slaves", 2);
    metric_test_run(CMP_EQUAL, "sentinel_sentinels", "sentinel_sentinels", 3);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE sentinel_slaves gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP sentinel_sentinel_masters Redis Sentinel exported metric value.\n") != NULL);
    string_free(out);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    sentinel_parser_push();
    aggregate_context *sctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "sentinel", tommy_strhash_u32(0, "sentinel"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sctx->handlers);
    aggregate_context *srm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "sentinel", tommy_strhash_u32(0, "sentinel"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, srm);
    free(srm->handler);
    free(srm->key);
    free(srm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
    free(carg);
}

void api_test_parser_aerospike()
{
    char stats[] = "\2\1\0\0\0\0\0\0statistics\tuptime=100;cluster_size=3;heap_active_kbytes=2048;heap_allocated_kbytes=4096;heap_mapped_kbytes=8192;\n";
    char status_resp[] = "\2\1\0\0\0\0\0\0status\tok\n";
    char namespace_resp[] = "\2\1\0\0\0\0\0\0namespace/test\tobjects=42;client_read_success=5;\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    aerospike_statistics_handler(stats, sizeof(stats) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "aerospike_uptime", "aerospike_uptime", 100);
    metric_test_run(CMP_EQUAL, "aerospike_cluster_size", "aerospike_cluster_size", 3);
    metric_test_run(CMP_EQUAL, "aerospike_heap_active_bytes", "aerospike_heap_active_bytes", 2097152);
    metric_test_run(CMP_EQUAL, "aerospike_heap_allocated_bytes", "aerospike_heap_allocated_bytes", 4194304);
    metric_test_run(CMP_EQUAL, "aerospike_heap_mapped_bytes", "aerospike_heap_mapped_bytes", 8388608);

    carg->parser_status = 0;
    aerospike_status_handler(status_resp, sizeof(status_resp) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "aerospike_status", "aerospike_status", 1);

    /* Timeout/empty notify used to pass a 0-length body (and a string
     * literal). The handler must not write before the buffer. */
    carg->parser_status = 0;
    aerospike_status_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    aerospike_namespace_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    aerospike_namespace_list_handler("", 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    carg->parser_status = 0;
    aerospike_namespace_handler(namespace_resp, sizeof(namespace_resp) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "aerospike_objects", "aerospike_objects", 42);
    metric_test_run(CMP_EQUAL, "aerospike_client", "aerospike_client", 5);

    /* Current Aerospike servers terminate the namespace list with '\n' and
     * do not append a trailing ';'. A single namespace therefore has no
     * separator at all; 3.0.0 required one and dropped every namespace-scoped
     * metric (client/query/migrate/scan/... plus the objects namespace split). */
    char ns_list_one[] = "\2\1\0\0\0\0\0\21namespaces\tcache\n";
    char ns_list_two[] = "\2\1\0\0\0\0\0\26namespaces\tcache;test\n";
    char ns_list_two_semi[] = "\2\1\0\0\0\0\0\27namespaces\tcache;test;\n";
    char ns_list_empty[] = "\2\1\0\0\0\0\0\14namespaces\t\n";
    size_t ns_cursor = 0;
    size_t ns_len = 0;
    char *ns_name = aerospike_namespace_list_next(ns_list_one, sizeof(ns_list_one) - 1, &ns_cursor, &ns_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)ns_len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ns_name, "cache", ns_len));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, aerospike_namespace_list_next(ns_list_one, sizeof(ns_list_one) - 1, &ns_cursor, &ns_len));

    ns_cursor = 0;
    ns_name = aerospike_namespace_list_next(ns_list_two, sizeof(ns_list_two) - 1, &ns_cursor, &ns_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, (int)ns_len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ns_name, "cache", ns_len));
    ns_name = aerospike_namespace_list_next(ns_list_two, sizeof(ns_list_two) - 1, &ns_cursor, &ns_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, (int)ns_len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ns_name, "test", ns_len));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, aerospike_namespace_list_next(ns_list_two, sizeof(ns_list_two) - 1, &ns_cursor, &ns_len));

    /* Older servers keep the trailing ';'; it must not produce an empty name. */
    ns_cursor = 0;
    ns_name = aerospike_namespace_list_next(ns_list_two_semi, sizeof(ns_list_two_semi) - 1, &ns_cursor, &ns_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ns_name, "cache", ns_len));
    ns_name = aerospike_namespace_list_next(ns_list_two_semi, sizeof(ns_list_two_semi) - 1, &ns_cursor, &ns_len);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns_name);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strncmp(ns_name, "test", ns_len));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, aerospike_namespace_list_next(ns_list_two_semi, sizeof(ns_list_two_semi) - 1, &ns_cursor, &ns_len));

    ns_cursor = 0;
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, aerospike_namespace_list_next(ns_list_empty, sizeof(ns_list_empty) - 1, &ns_cursor, &ns_len));

    /* Last field of a namespace body has no trailing ';' either. */
    char namespace_resp_lf[] = "\2\1\0\0\0\0\0\0namespace/cache\tobjects=42;client_read_success=5\n";
    carg->parser_status = 0;
    aerospike_namespace_handler(namespace_resp_lf, sizeof(namespace_resp_lf) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "aerospike_objects{namespace=\"cache\"}", "aerospike_objects", 42);
    metric_test_run(CMP_EQUAL, "aerospike_client{namespace=\"cache\",type=\"read_success\"}", "aerospike_client", 5);

    /* Framing: wait for the payload length announced in bytes 4..7 (big-endian)
     * instead of treating the first TCP segment as a complete response. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, aerospike_response_complete(carg, ns_list_one, 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, aerospike_response_complete(carg, ns_list_one, sizeof(ns_list_one) - 2));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, aerospike_response_complete(carg, ns_list_one, sizeof(ns_list_one) - 1));
    char empty_frame[] = "\2\1\0\0\0\0\0\0";
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, aerospike_response_complete(carg, empty_frame, sizeof(empty_frame) - 1));

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE aerospike_uptime gauge\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP aerospike_status Aerospike exported metric value.\n") != NULL);
    string_free(out);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    aerospike_parser_push();
    aggregate_context *actx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "aerospike", tommy_strhash_u32(0, "aerospike"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, actx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, actx->handlers);
    aggregate_context *arm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "aerospike", tommy_strhash_u32(0, "aerospike"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arm);
    free(arm->data);
    free(arm->handler);
    free(arm->key);
    free(arm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
    free(carg);
}

void api_test_parser_memcached() {
    char *msg = "STAT pid 4875\r\nSTAT uptime 28\r\nSTAT time 1724863166\r\nSTAT version 1.4.15\r\nSTAT libevent 2.0.21-stable\r\nSTAT pointer_size 64\r\nSTAT rusage_user 0.001855\r\nSTAT rusage_system 0.001650\r\nSTAT curr_connections 10\r\nSTAT total_connections 12\r\nSTAT connection_structures 11\r\nSTAT reserved_fds 20\r\nSTAT cmd_get 0\r\nSTAT cmd_set 0\r\nSTAT cmd_flush 0\r\nSTAT cmd_touch 0\r\nSTAT get_hits 0\r\nSTAT get_misses 0\r\nSTAT delete_misses 0\r\nSTAT delete_hits 0\r\nSTAT incr_misses 0\r\nSTAT incr_hits 0\r\nSTAT decr_misses 0\r\nSTAT decr_hits 0\r\nSTAT cas_misses 0\r\nSTAT cas_hits 0\r\nSTAT cas_badval 0\r\nSTAT touch_hits 0\r\nSTAT touch_misses 0\r\nSTAT auth_cmds 0\r\nSTAT auth_errors 0\r\nSTAT bytes_read 12\r\nSTAT bytes_written 1023\r\nSTAT limit_maxbytes 67108864\r\nSTAT accepting_conns 1\r\nSTAT listen_disabled_num 0\r\nSTAT threads 4\r\nSTAT conn_yields 0\r\nSTAT hash_power_level 16\r\nSTAT hash_bytes 524288\r\nSTAT hash_is_expanding 0\r\nSTAT bytes 0\r\nSTAT curr_items 0\r\nSTAT total_items 0\r\nSTAT expired_unfetched 0\r\nSTAT evicted_unfetched 0\r\nSTAT evictions 0\r\nSTAT reclaimed 0\r\nEND\r\n";
    context_arg *carg = calloc(1, sizeof(*carg));
    memcached_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "memcached_uptime_seconds", "memcached_uptime_seconds", 28);
    metric_test_run(CMP_GREATER, "memcached_time_seconds", "memcached_time_seconds", 0);
    metric_test_run(CMP_EQUAL, "memcached_pointer_size", "memcached_pointer_size", 64);
    metric_test_run(CMP_EQUAL, "memcached_rusage_seconds_total{type=\"user\"}", "memcached_rusage_seconds_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_rusage_seconds_total{type=\"system\"}", "memcached_rusage_seconds_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_current_connections", "memcached_current_connections", 10);
    metric_test_run(CMP_EQUAL, "memcached_connections_total", "memcached_connections_total", 12);
    metric_test_run(CMP_EQUAL, "memcached_connection_structures", "memcached_connection_structures", 11);
    metric_test_run(CMP_EQUAL, "memcached_reserved_fds", "memcached_reserved_fds", 20);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"get\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"get\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"set\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"flush\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"delete\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"delete\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"incr\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"incr\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"decr\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"decr\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"cas\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"cas\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"cas\",status=\"badval\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"touch\",status=\"hit\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_commands_total{command=\"touch\",status=\"miss\"}", "memcached_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_auth_commands_total", "memcached_auth_commands_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_auth_errors_total", "memcached_auth_errors_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_read_bytes_total", "memcached_read_bytes_total", 12);
    metric_test_run(CMP_GREATER, "memcached_written_bytes_total", "memcached_written_bytes_total", 0);
    metric_test_run(CMP_GREATER, "memcached_limit_bytes", "memcached_limit_bytes", 0);
    metric_test_run(CMP_EQUAL, "memcached_accepting_connections", "memcached_accepting_connections", 1);
    metric_test_run(CMP_EQUAL, "memcached_connections_listener_disabled_total", "memcached_connections_listener_disabled_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_threads", "memcached_threads", 4);
    metric_test_run(CMP_EQUAL, "memcached_connections_yielded_total", "memcached_connections_yielded_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_hash_power_level", "memcached_hash_power_level", 16);
    metric_test_run(CMP_GREATER, "memcached_hash_bytes", "memcached_hash_bytes", 0);
    metric_test_run(CMP_EQUAL, "memcached_hash_is_expanding", "memcached_hash_is_expanding", 0);
    metric_test_run(CMP_EQUAL, "memcached_current_bytes", "memcached_current_bytes", 0);
    metric_test_run(CMP_EQUAL, "memcached_current_items", "memcached_current_items", 0);
    metric_test_run(CMP_EQUAL, "memcached_items_total", "memcached_items_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_items_expired_unfetched_total", "memcached_items_expired_unfetched_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_items_evicted_unfetched_total", "memcached_items_evicted_unfetched_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_items_evicted_total", "memcached_items_evicted_total", 0);
    metric_test_run(CMP_EQUAL, "memcached_items_reclaimed_total", "memcached_items_reclaimed_total", 0);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *mm = memcached_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mm);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "stats\r\n", mm->s);
    string_free(mm);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    memcached_parser_push();
    aggregate_context *mctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "memcached", tommy_strhash_u32(0, "memcached"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "memcached", mctx->handler[0].key);
    aggregate_context *mrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "memcached", tommy_strhash_u32(0, "memcached"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mrm);
    free(mrm->handler);
    free(mrm->key);
    free(mrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_beanstalkd() {
    char *msg = strdup("OK 906\r\n---\ncurrent-jobs-urgent: 0\ncurrent-jobs-ready: 0\ncurrent-jobs-reserved: 0\ncurrent-jobs-delayed: 0\ncurrent-jobs-buried: 0\ncmd-put: 0\ncmd-peek: 0\ncmd-peek-ready: 0\ncmd-peek-delayed: 0\ncmd-peek-buried: 0\ncmd-reserve: 0\ncmd-reserve-with-timeout: 0\ncmd-delete: 0\ncmd-release: 0\ncmd-use: 0\ncmd-watch: 0\ncmd-ignore: 0\ncmd-bury: 0\ncmd-kick: 0\ncmd-touch: 0\ncmd-stats: 1\ncmd-stats-job: 0\ncmd-stats-tube: 0\ncmd-list-tubes: 0\ncmd-list-tube-used: 0\ncmd-list-tubes-watched: 0\ncmd-pause-tube: 0\njob-timeouts: 0\ntotal-jobs: 0\nmax-job-size: 65535\ncurrent-tubes: 1\ncurrent-connections: 1\ncurrent-producers: 0\ncurrent-workers: 0\ncurrent-waiting: 0\ntotal-connections: 1\npid: 6838\nversion: 1.10\nrusage-utime: 0.001983\nrusage-stime: 0.000000\nuptime: 395\nbinlog-oldest-index: 0\nbinlog-current-index: 0\nbinlog-records-migrated: 0\nbinlog-records-written: 0\nbinlog-max-size: 10485760\nid: 0d4f90d5687f11fb\nhostname: test\n\r\n");
    context_arg *carg = calloc(1, sizeof(*carg));
    beanstalkd_handler(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "beanstalkd_current_jobs_urgent", "beanstalkd_current_jobs_urgent", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_jobs_ready", "beanstalkd_current_jobs_ready", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_jobs_reserved", "beanstalkd_current_jobs_reserved", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_jobs_delayed", "beanstalkd_current_jobs_delayed", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_jobs_buried", "beanstalkd_current_jobs_buried", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_put_total", "beanstalkd_cmd_put_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_peek_total", "beanstalkd_cmd_peek_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_peek_ready_total", "beanstalkd_cmd_peek_ready_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_peek_delayed_total", "beanstalkd_cmd_peek_delayed_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_peek_buried_total", "beanstalkd_cmd_peek_buried_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_reserve_total", "beanstalkd_cmd_reserve_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_reserve_with_timeout_total", "beanstalkd_cmd_reserve_with_timeout_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_delete_total", "beanstalkd_cmd_delete_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_release_total", "beanstalkd_cmd_release_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_use_total", "beanstalkd_cmd_use_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_watch_total", "beanstalkd_cmd_watch_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_ignore_total", "beanstalkd_cmd_ignore_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_bury_total", "beanstalkd_cmd_bury_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_kick_total", "beanstalkd_cmd_kick_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_touch_total", "beanstalkd_cmd_touch_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_stats_total", "beanstalkd_cmd_stats_total", 1);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_stats_job_total", "beanstalkd_cmd_stats_job_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_stats_tube_total", "beanstalkd_cmd_stats_tube_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_list_tubes_total", "beanstalkd_cmd_list_tubes_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_list_tube_used_total", "beanstalkd_cmd_list_tube_used_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_list_tubes_watched_total", "beanstalkd_cmd_list_tubes_watched_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_cmd_pause_tube_total", "beanstalkd_cmd_pause_tube_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_job_timeouts_total", "beanstalkd_job_timeouts_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_total_jobs_total", "beanstalkd_total_jobs_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_max_job_size", "beanstalkd_max_job_size", 65535);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_tubes", "beanstalkd_current_tubes", 1);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_connections", "beanstalkd_current_connections", 1);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_producers", "beanstalkd_current_producers", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_workers", "beanstalkd_current_workers", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_current_waiting", "beanstalkd_current_waiting", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_total_connections_total", "beanstalkd_total_connections_total", 1);
    metric_test_run(CMP_EQUAL, "beanstalkd_rusage_utime", "beanstalkd_rusage_utime", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_rusage_stime", "beanstalkd_rusage_stime", 0);
    metric_test_run(CMP_GREATER, "beanstalkd_uptime_total", "beanstalkd_uptime_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_binlog_oldest_index", "beanstalkd_binlog_oldest_index", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_binlog_current_index", "beanstalkd_binlog_current_index", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_binlog_records_migrated", "beanstalkd_binlog_records_migrated", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_binlog_records_written", "beanstalkd_binlog_records_written", 0);
    metric_test_run(CMP_GREATER, "beanstalkd_binlog_max_size", "beanstalkd_binlog_max_size", 0);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *bm = beanstalkd_mesg(hi, NULL, NULL, NULL);
    string *btm = beanstalkd_tubes_list_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bm);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, btm);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "stats\r\n", bm->s);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "list-tubes\r\n", btm->s);
    string_free(bm);
    string_free(btm);
    free(hi);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, beanstalkd_validator(carg, "OK 1", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, beanstalkd_validator(carg, "ER 1", 4));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, beanstalkd_validator(carg, "OK 99", 4));

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    beanstalkd_parser_push();
    aggregate_context *bctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "beanstalkd", tommy_strhash_u32(0, "beanstalkd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, bctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, bctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "beanstalkd", bctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "beanstalkd_tubes_list", bctx->handler[1].key);
    aggregate_context *brm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "beanstalkd", tommy_strhash_u32(0, "beanstalkd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, brm);
    free(brm->handler);
    free(brm->key);
    free(brm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_beanstalkd_stats_tube() {
    char *msg = strdup(
        "OK 323\r\n"
        "---\n"
        "name: default\n"
        "current-jobs-urgent: 2\n"
        "current-jobs-ready: 5\n"
        "current-jobs-reserved: 1\n"
        "current-jobs-delayed: 0\n"
        "current-jobs-buried: 10\n"
        "total-jobs: 100\n"
        "current-using: 3\n"
        "current-watching: 4\n"
        "current-waiting: 0\n"
        "cmd-delete: 99\n"
        "cmd-pause-tube: 0\n"
        "pause: 0\n"
        "pause-time-left: 0\n"
        "\r\n");
    context_arg *carg = calloc(1, sizeof(*carg));
    beanstalkd_stats_tube(msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_jobs_urgent{tube_name=\"default\"}", "beanstalkd_stats_tube_current_jobs_urgent", 2);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_jobs_ready{tube_name=\"default\"}", "beanstalkd_stats_tube_current_jobs_ready", 5);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_jobs_reserved{tube_name=\"default\"}", "beanstalkd_stats_tube_current_jobs_reserved", 1);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_jobs_delayed{tube_name=\"default\"}", "beanstalkd_stats_tube_current_jobs_delayed", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_jobs_buried{tube_name=\"default\"}", "beanstalkd_stats_tube_current_jobs_buried", 10);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_total_jobs_total{tube_name=\"default\"}", "beanstalkd_stats_tube_total_jobs_total", 100);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_using{tube_name=\"default\"}", "beanstalkd_stats_tube_current_using", 3);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_watching{tube_name=\"default\"}", "beanstalkd_stats_tube_current_watching", 4);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_current_waiting{tube_name=\"default\"}", "beanstalkd_stats_tube_current_waiting", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_cmd_delete_total{tube_name=\"default\"}", "beanstalkd_stats_tube_cmd_delete_total", 99);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_cmd_pause_tube_total{tube_name=\"default\"}", "beanstalkd_stats_tube_cmd_pause_tube_total", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_pause{tube_name=\"default\"}", "beanstalkd_stats_tube_pause", 0);
    metric_test_run(CMP_EQUAL, "beanstalkd_stats_tube_pause_time_left{tube_name=\"default\"}", "beanstalkd_stats_tube_pause_time_left", 0);
}

void api_test_parser_uwsgi() {
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.0 200 OK\r\nConnection: close\r\nAccess-Control-Allow-Origin: *\r\nContent-Type: application/json\r\n\r\n{\n\t\"version\":\"2.0.18\",\n\t\"listen_queue\":0,\n\t\"listen_queue_errors\":0,\n\t\"signal_queue\":0,\n\t\"load\":0,\n\t\"pid\":7739,\n\t\"uid\":994,\n\t\"gid\":992,\n\t\"cwd\":\"/\",\n\t\"locks\":[\n\t\t{\n\t\t\t\"user 0\":0\n\t\t},\n\t\t{\n\t\t\t\"signal\":0\n\t\t},\n\t\t{\n\t\t\t\"filemon\":0\n\t\t},\n\t\t{\n\t\t\t\"timer\":0\n\t\t},\n\t\t{\n\t\t\t\"rbtimer\":0\n\t\t},\n\t\t{\n\t\t\t\"cron\":0\n\t\t},\n\t\t{\n\t\t\t\"rpc\":0\n\t\t},\n\t\t{\n\t\t\t\"snmp\":0\n\t\t}\n\t],\n\t\"sockets\":[\n\n\t],\n\t\"workers\":[\n\n\t]\n}");
    carg->parser_handler = uwsgi_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "uwsgi_listen_queue", "uwsgi_listen_queue", 0);
    metric_test_run(CMP_EQUAL, "uwsgi_listen_queue_errors_total", "uwsgi_listen_queue_errors_total", 0);
    metric_test_run(CMP_EQUAL, "uwsgi_signal_queue", "uwsgi_signal_queue", 0);
    metric_test_run(CMP_EQUAL, "uwsgi_load", "uwsgi_load", 0);
    metric_test_run(CMP_EQUAL, "uwsgi_worker_accepting", "uwsgi_worker_accepting", 0);
    metric_test_run(CMP_EQUAL, "uwsgi_up", "uwsgi_up", 1);
    metric_test_run(CMP_EQUAL, "uwsgi_workers", "uwsgi_workers", 0);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    uwsgi_handler("not-json{{{", 11, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    metric_test_run(CMP_EQUAL, "uwsgi_up", "uwsgi_up", 0);
    free(carg);
}

void api_test_parser_php_fpm() {
    context_arg *carg = calloc(1, sizeof(*carg));
    php_fpm_handler("not-json{{{", 11, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    metric_test_run(CMP_EQUAL, "php_fpm_up", "php_fpm_up", 0);
    free(carg);

    carg = calloc(1, sizeof(*carg));
    carg->is_http_query = 1;
    carg->full_body = string_init_dup(
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
        "{\"pool\":\"www\",\"process manager\":\"dynamic\",\"start time\":1700000000,"
        "\"start since\":100,\"accepted conn\":50,\"listen queue\":2,\"max listen queue\":5,"
        "\"listen queue len\":128,\"idle processes\":3,\"active processes\":1,"
        "\"total processes\":4,\"max active processes\":4,\"max children reached\":1,"
        "\"slow requests\":7,\"memory peak\":2097152,"
        "\"processes\":[{\"pid\":1,\"state\":\"Idle\"},{\"pid\":2,\"state\":\"Idle\"},"
        "{\"pid\":3,\"state\":\"Running\"}]}");
    carg->parser_handler = php_fpm_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "php_fpm_up", "php_fpm_up", 1);
    metric_test_run(CMP_EQUAL, "php_fpm_listen_queue", "php_fpm_listen_queue", 2);
    metric_test_run(CMP_EQUAL, "php_fpm_idle_processes", "php_fpm_idle_processes", 3);
    metric_test_run(CMP_EQUAL, "php_fpm_active_processes", "php_fpm_active_processes", 1);
    metric_test_run(CMP_EQUAL, "php_fpm_accepted_connections_total", "php_fpm_accepted_connections_total", 50);
    metric_test_run(CMP_EQUAL, "php_fpm_slow_requests_total", "php_fpm_slow_requests_total", 7);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"Idle\"}", "php_fpm_process_state", 2);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"Running\"}", "php_fpm_process_state", 1);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"Finishing\"}", "php_fpm_process_state", 0);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"Reading headers\"}", "php_fpm_process_state", 0);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"Waiting\"}", "php_fpm_process_state", 0);
    metric_test_run(CMP_EQUAL, "php_fpm_process_state{pool=\"www\",state=\"other\"}", "php_fpm_process_state", 0);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->proto = APROTO_HTTP;
    hi->host = strdup("127.0.0.1");
    hi->query = "/status?json";
    string *req = php_fpm_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, req);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req->s, "GET ") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(req->s, "show sess") == NULL);
    string_free(req);
    free(hi->host);
    free(hi);
    free(carg);
}

void api_test_parser_lighttpd() {
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\nContent-Type: application/javascript\r\nContent-Length: 145\r\nDate: Fri, 30 Aug 2024 07:13:12 GMT\r\nServer: lighttpd/1.4.54\r\n\r\n{\n\t\"RequestsTotal\": 14,\n\t\"TrafficTotal\": 9,\n\t\"Uptime\": 78,\n\t\"BusyServers\": 1,\n\t\"IdleServers\": 127,\n\t\"RequestAverage5s\":0,\n\t\"TrafficAverage5s\":0\n}");
    carg->parser_handler = lighttpd_status_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "lighttpd_RequestsTotal", "lighttpd_RequestsTotal", 14);
    metric_test_run(CMP_EQUAL, "lighttpd_TrafficAverage5s", "lighttpd_TrafficAverage5s", 0);
    metric_test_run(CMP_EQUAL, "lighttpd_Uptime", "lighttpd_Uptime", 78);
    metric_test_run(CMP_EQUAL, "lighttpd_TrafficTotal", "lighttpd_TrafficTotal", 9);
    metric_test_run(CMP_EQUAL, "lighttpd_RequestAverage5s", "lighttpd_RequestAverage5s", 0);
    metric_test_run(CMP_EQUAL, "lighttpd_IdleServers", "lighttpd_IdleServers", 127);

    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\nContent-Type: application/javascript\r\nContent-Length: 498\r\nDate: Fri, 30 Aug 2024 07:13:12 GMT\r\nServer: lighttpd/1.4.54\r\n\r\nfastcgi.active-requests: 0\n  fastcgi.backend.fcgi-php.0.connected: 10127\n  fastcgi.backend.fcgi-php.0.died: 0\n  fastcgi.backend.fcgi-php.0.disabled: 0\n  fastcgi.backend.fcgi-php.0.load: 0\n  fastcgi.backend.fcgi-php.0.overloaded: 0\n  fastcgi.backend.fcgi-php.1.connected: 93855\n  fastcgi.backend.fcgi-php.1.died: 0\n  fastcgi.backend.fcgi-php.1.disabled: 0\n  fastcgi.backend.fcgi-php.1.load: 0\n  fastcgi.backend.fcgi-php.1.overloaded: 0\n  fastcgi.backend.fcgi-php.load: 1\n  fastcgi.requests: 103982\n\n");
    carg->parser_handler = lighttpd_statistics_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "lighttpd_died", "lighttpd_died", 0);
    metric_test_run(CMP_EQUAL, "lighttpd_disabled", "lighttpd_disabled", 0);
    metric_test_run(CMP_EQUAL, "lighttpd_load", "lighttpd_load", 1);
    metric_test_run(CMP_GREATER, "lighttpd_connected", "lighttpd_connected", 1);
    metric_test_run(CMP_GREATER, "lighttpd_requests_total", "lighttpd_requests_total", 0);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *ls = lighttpd_status_mesg(hi, NULL, NULL, NULL);
    string *lstat = lighttpd_statistics_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ls);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lstat);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(ls->s, "?json") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(lstat->s, "GET ") != NULL);
    string_free(ls);
    string_free(lstat);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    lighttpd_parser_push();
    aggregate_context *sc = alligator_ht_search(ac->aggregate_ctx, actx_compare, "lighttpd_status", tommy_strhash_u32(0, "lighttpd_status"));
    aggregate_context *stc = alligator_ht_search(ac->aggregate_ctx, actx_compare, "lighttpd_statistics", tommy_strhash_u32(0, "lighttpd_statistics"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sc);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, stc);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "lighttpd_status", sc->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "lighttpd_statistics", stc->handler[0].key);
    aggregate_context *lrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "lighttpd_status", tommy_strhash_u32(0, "lighttpd_status"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lrm);
    free(lrm->handler);
    free(lrm->key);
    free(lrm);
    lrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "lighttpd_statistics", tommy_strhash_u32(0, "lighttpd_statistics"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, lrm);
    free(lrm->handler);
    free(lrm->key);
    free(lrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_httpd() {
    char *httpd_test_ns = "unit_parser_httpd";
    insert_namespace(httpd_test_ns, 0, UINT64_MAX);
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->namespace = httpd_test_ns;
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\nDate: Fri, 30 Aug 2024 11:14:04 GMT\r\nServer: Apache/2.4.6 (CentOS)\r\nContent-Length: 405\r\nContent-Type: text/plain; charset=ISO-8859-1\r\n\r\nTotal Accesses: 3\nTotal kBytes: 6\nUptime: 361\nReqPerSec: .00831025\nBytesPerSec: 17.0194\nBytesPerReq: 2048\nBusyWorkers: 1\nIdleWorkers: 4\nScoreboard: ___W_...........................................................................................................................................................................................................................................................\n");
    carg->parser_handler = httpd_status_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run_ns(CMP_EQUAL, "httpd_accesses_total", "httpd_accesses_total", 3, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_sent_bytes_total", "httpd_sent_bytes_total", 6144, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_uptime_seconds", "httpd_uptime_seconds", 361, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_request_rate", "httpd_request_rate", 0.008310, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_bytes_per_second", "httpd_bytes_per_second", 17.019400, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_bytes_per_request", "httpd_bytes_per_request", 2048, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_busy_workers", "httpd_busy_workers", 1, httpd_test_ns);
    metric_test_run_ns(CMP_EQUAL, "httpd_idle_workers", "httpd_idle_workers", 4, httpd_test_ns);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *hm = httpd_status_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(hm->s, "?auto") != NULL);
    string_free(hm);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    httpd_parser_push();
    aggregate_context *hctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "httpd", tommy_strhash_u32(0, "httpd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "httpd_status", hctx->handler[0].key);
    aggregate_context *hrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "httpd", tommy_strhash_u32(0, "httpd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hrm);
    free(hrm->handler);
    free(hrm->key);
    free(hrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_nats() {
    char *nats_test_ns = "unit_parser_nats";
    insert_namespace(nats_test_ns, 0, UINT64_MAX);
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->namespace = nats_test_ns;
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nDate: Thu, 29 Aug 2024 12:25:02 GMT\r\nContent-Length: 167\r\n\r\n{\n  \"num_subscriptions\": 0,\n  \"num_cache\": 0,\n  \"num_inserts\": 0,\n  \"num_removes\": 0,\n  \"num_matches\": 0,\n  \"cache_hit_rate\": 0,\n  \"max_fanout\": 0,\n  \"avg_fanout\": 0\n}");
    carg->parser_handler = nats_subsz_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg = calloc(1, sizeof(*carg));
    carg->namespace = nats_test_ns;
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nDate: Thu, 29 Aug 2024 12:25:02 GMT\r\nContent-Length: 1221\r\n\r\n{\n  \"server_id\": \"NDAY27ZGD7NBXUKEZWSUOYTFMIKNCJTGAQPMOLVUNC2LS3VVCRAST3NT\",\n  \"server_name\": \"NDAY27ZGD7NBXUKEZWSUOYTFMIKNCJTGAQPMOLVUNC2LS3VVCRAST3NT\",\n  \"version\": \"2.1.9\",\n  \"proto\": 1,\n  \"git_commit\": \"7c76626\",\n  \"go\": \"go1.14.10\",\n  \"host\": \"0.0.0.0\",\n  \"port\": 4222,\n  \"max_connections\": 65536,\n  \"ping_interval\": 120000000000,\n  \"ping_max\": 2,\n  \"http_host\": \"0.0.0.0\",\n  \"http_port\": 8222,\n  \"http_base_path\": \"\",\n  \"https_port\": 0,\n  \"auth_timeout\": 1,\n  \"max_control_line\": 4096,\n  \"max_payload\": 1048576,\n  \"max_pending\": 67108864,\n  \"cluster\": {},\n  \"gateway\": {},\n  \"leaf\": {},\n  \"tls_timeout\": 0.5,\n  \"write_deadline\": 2000000000,\n  \"start\": \"2024-08-29T15:24:52.528670435+03:00\",\n  \"now\": \"2024-08-29T15:25:02.275602149+03:00\",\n  \"uptime\": \"9s\",\n  \"mem\": 4251648,\n  \"cores\": 4,\n  \"gomaxprocs\": 4,\n  \"cpu\": 0,\n  \"connections\": 0,\n  \"total_connections\": 0,\n  \"routes\": 0,\n  \"remotes\": 0,\n  \"leafnodes\": 0,\n  \"in_msgs\": 0,\n  \"out_msgs\": 0,\n  \"in_bytes\": 0,\n  \"out_bytes\": 0,\n  \"slow_consumers\": 0,\n  \"subscriptions\": 0,\n  \"http_req_stats\": {\n    \"/\": 0,\n    \"/connz\": 0,\n    \"/gatewayz\": 0,\n    \"/routez\": 0,\n    \"/subsz\": 1,\n    \"/varz\": 1\n  },\n  \"config_load_time\": \"2024-08-29T15:24:52.528670435+03:00\"\n}");
    carg->parser_handler = nats_varz_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_server_id", "nats_varz_server_id", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_server_name", "nats_varz_server_name", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_version", "nats_varz_version", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_max_connections", "nats_varz_max_connections", 65536, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_ping_max", "nats_varz_ping_max", 2, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_mem", "nats_varz_mem", 4251648, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_http_req_stats_total{endpoint=\"/\"}", "nats_varz_http_req_stats_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_varz_http_req_stats_total{endpoint=\"/varz\"}", "nats_varz_http_req_stats_total", 1, nats_test_ns);


    carg = calloc(1, sizeof(*carg));
    carg->namespace = nats_test_ns;
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nDate: Fri, 30 Aug 2024 13:09:07 GMT\r\nContent-Length: 160\r\n\r\n{\n  \"server_id\": \"NDAY27ZGD7NBXUKEZWSUOYTFMIKNCJTGAQPMOLVUNC2LS3VVCRAST3NT\",\n  \"now\": \"2024-08-30T16:09:07.546824709+03:00\",\n  \"num_routes\": 1,\n  \"routes\": [ { \"rid\": 1, \"remote_id\": \"de475c0041418afc799bccf0fdd61b47\", \"did_solicit\": true, \"ip\": \"127.0.0.1\", \"port\": 61791, \"pending_size\": 0, \"in_msgs\": 0, \"out_msgs\": 0, \"in_bytes\": 0, \"out_bytes\": 0, \"subscriptions\": 0 } ]\n}");

    carg->parser_handler = nats_routez_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_server_id", "nats_routez_server_id", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_num_routes", "nats_routez_num_routes", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_remote_id", "nats_routez_routes_remote_id", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_ip", "nats_routez_routes_ip", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_port", "nats_routez_routes_port", 61791, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_in_msgs_total", "nats_routez_routes_in_msgs_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_out_msgs_total", "nats_routez_routes_out_msgs_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_in_bytes_total", "nats_routez_routes_in_bytes_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_out_bytes_total", "nats_routez_routes_out_bytes_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_subscriptions", "nats_routez_routes_subscriptions", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_routez_routes_did_solicit", "nats_routez_routes_did_solicit", 1, nats_test_ns);


    carg = calloc(1, sizeof(*carg));
    carg->namespace = nats_test_ns;
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.0 200 OK\r\nContent-Type: application/json\r\nDate: Fri, 30 Aug 2024 13:09:07 GMT\r\nContent-Length: 215\r\n\r\n{\n  \"server_id\": \"NDAY27ZGD7NBXUKEZWSUOYTFMIKNCJTGAQPMOLVUNC2LS3VVCRAST3NT\",\n  \"now\": \"2024-08-30T16:09:07.54696449+03:00\",\n  \"num_connections\": 1,\n  \"total\": 1,\n  \"offset\": 0,\n  \"limit\": 1024,\n  \"connections\": [    { \"cid\": 638, \"kind\": \"Client\", \"type\": \"nats\", \"ip\": \"35.203.112.31\", \"port\": 1539, \"start\": \"2024-08-29T22:26:57.891082495Z\", \"last_activity\": \"2024-08-29T22:26:58.036462427Z\", \"rtt\": \"41.395769ms\", \"uptime\": \"15h27m52s\", \"idle\": \"15h27m52s\", \"pending_bytes\": 0, \"in_msgs\": 0, \"out_msgs\": 0, \"in_bytes\": 0, \"out_bytes\": 0, \"subscriptions\": 1, \"lang\": \"nats.js\", \"version\": \"2.12.1\", \"tls_version\": \"1.3\", \"tls_cipher_suite\": \"TLS_AES_128_GCM_SHA256\" }]\n}");
    carg->parser_handler = nats_connz_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    /* Aggregated connz (no per-cid / string=1 junk like tls_version, lang, idle). */
    metric_test_run_ns(CMP_EQUAL, "nats_connz_num_connections", "nats_connz_num_connections", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_total", "nats_connz_total", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_offset", "nats_connz_offset", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_limit", "nats_connz_limit", 1024, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_subscriptions", "nats_connz_subscriptions", 1, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_out_bytes_total", "nats_connz_out_bytes_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_in_bytes_total", "nats_connz_in_bytes_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_out_msgs_total", "nats_connz_out_msgs_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_in_msgs_total", "nats_connz_in_msgs_total", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_pending_bytes", "nats_connz_pending_bytes", 0, nats_test_ns);
    metric_test_run_ns(CMP_EQUAL, "nats_connz_server_id", "nats_connz_server_id", 1, nats_test_ns);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *nv = nats_varz_mesg(hi, NULL, NULL, NULL);
    string *nc = nats_connz_mesg(hi, NULL, NULL, NULL);
    string *nr = nats_routez_mesg(hi, NULL, NULL, NULL);
    string *ns = nats_subsz_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nv);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nc);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nr);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ns);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(nv->s, "/varz") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(nc->s, "/connz") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(nr->s, "/routez") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(ns->s, "/subsz") != NULL);
    string_free(nv);
    string_free(nc);
    string_free(nr);
    string_free(ns);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    nats_parser_push();
    aggregate_context *nctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "nats", tommy_strhash_u32(0, "nats"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, nctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nats_varz", nctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nats_connz", nctx->handler[1].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nats_routez", nctx->handler[2].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nats_subsz", nctx->handler[3].key);
    aggregate_context *nrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "nats", tommy_strhash_u32(0, "nats"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nrm);
    free(nrm->handler);
    free(nrm->key);
    free(nrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
    fflush(stdout);
}

void api_test_parser_flower() {
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\nServer: TornadoServer/5.1.1\r\nContent-Type: text/html; charset=UTF-8\r\nDate: Sat, 31 Aug 2024 12:39:30 GMT\r\nEtag: \"ebe485c17ba96896f2b221a496312793930f68cc\"\r\nContent-Length: 8024\r\n\r\n\n<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n<title>Flower</title>\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1.0\">\n<meta name=\"description\" content=\"\">\n<meta name=\"author\" content=\"\">\n<!-- bootstap overwritable styles -->\n<style type=\"text/css\">\nbody { padding-top: 60px; }\n</style>\n<link href=\"/flower/static/css/bootstrap.css?v=7b4cd90ae3b1616f1cf0b93bf5a7769b\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/bootstrap-responsive.css?v=702e8485242b3ae5b4ce75a5ede13acb\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/rickshaw.min.css?v=48a108292e153ef3cfb53c32283b3d2c\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/jquery-ui.css?v=11ba5be990454fbbc957fcdf55e339ca\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/bootstrap-datetimepicker.min.css?v=7468d8a6368bc2a64ad76bce62b9beb2\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/flower.css?v=676cf30708e950453926054a5af05bbe\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/jquery.dataTables.select.min.css?v=fa68b752ad69e703d08bbbe796f25fdf\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/jquery.dataTables.buttons.min.css?v=01003ffa467d21831919dc93f51404c9\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/jquery.dataTables.colReorder.min.css?v=e8038cbcbc4aadc9d8aeb58bb794b87a\" rel=\"stylesheet\">\n<link href=\"/flower/static/css/jquery.dataTables.css?v=907cd83f576172fa694ca8c6250fe031\" rel=\"stylesheet\">\n\n\n<!--[if lt IE 9]>\n<script src=\"http://html5shim.googlecode.com/svn/trunk/html5.js\"></script>\n<![endif]-->\n<!-- Le fav and touch icons -->\n<link rel=\"shortcut icon\" href=\"/flower/static/favicon.ico?v=fcb9ede4815b4949f75cbead02450a72\">\n<link rel=\"apple-touch-icon-precomposed\" sizes=\"144x144\" href=\"/flower/static/img/apple-touch-icon-144-precomposed.png?v=e0359104c17d82f80853ad885bb4b639\">\n<link rel=\"apple-touch-icon-precomposed\" sizes=\"114x114\" href=\"/flower/static/img/apple-touch-icon-114-precomposed.png?v=70ad8b7557de8b38434cf48741358c32\">\n<link rel=\"apple-touch-icon-precomposed\" sizes=\"72x72\" href=\"/flower/static/img/apple-touch-icon-72-precomposed.png?v=38f0dd9f645b0d61f4a75ded55ee4270\">\n<link rel=\"apple-touch-icon-precomposed\" href=\"/flower/static/img/apple-touch-icon-57-precomposed.png?v=8657301384d4507abd75822c4a197c19\">\n</head>\n<body>\n\n<div class=\"navbar navbar-fixed-top\">\n<div class=\"navbar-inner\">\n<div class=\"container-fluid\">\n<a class=\"btn btn-navbar\" data-toggle=\"collapse\" data-target=\".nav-collapse\">\n<span class=\"icon-bar\"></span>\n<span class=\"icon-bar\"></span>\n<span class=\"icon-bar\"></span>\n</a>\n<a class=\"brand\" href=\"/flower/\">Flower</a>\n<div class=\"nav-collapse collapse\">\n<ul class=\"nav\">\n<li class=\"active\"><a href=\"/flower/dashboard\">Dashboard</a></li>\n<li ><a href=\"/flower/tasks\">Tasks</a></li>\n<li ><a href=\"/flower/broker\">Broker</a></li>\n<li ><a href=\"/flower/monitor\">Monitor</a></li>\n</ul>\n<ul class=\"nav pull-right\">\n<li><a href=\"/flower/logout\">Logout</a></li>\n<li><a href=\"https://flower.readthedocs.io\" target=\"_blank\">Docs</a></li>\n<li><a href=\"https://github.com/mher/flower\" target=\"_blank\">Code</a></li>\n</ul>\n</div>\n</div>\n</div>\n</div>\n\n\n<div class=\"container-fluid\">\n<div id=\"alert\" class=\"alert alert-success hide\">\n<a class=\"close\" onclick=\"flower.on_alert_close(event)\">\303\227</a>\n<p id=\"alert-message\"></p>\n</div>\n<input type=\"hidden\" value=\"flower\" id='url_prefix'>\n</div>\n\n<div class=\"container-fluid\">\n<div class=\"btn-group btn-group-justified\">\n<a id=\"btn-active\" class=\"btn btn-default btn-large\" href=\"/flower/tasks?state=STARTED\">Active: 0</a>\n<a id=\"btn-processed\" class=\"btn btn-default btn-large\" href=\"/flower/tasks\">Processed: 638229</a>\n<a id=\"btn-failed\" class=\"btn btn-default btn-large\" href=\"/flower/tasks?state=FAILURE\">Failed: 151</a>\n<a id=\"btn-succeeded\" class=\"btn btn-default btn-large\" href=\"/flower/tasks?state=SUCCESS\">Succeeded: 636849</a>\n<a id=\"btn-retried\" class=\"btn btn-default btn-large\" href=\"/flower/tasks?state=RETRY\">Retried: 0</a>\n</div>\n<div class=\"panel panel-default\">\n<div class=\"panel-body\">\n<table id=\"workers-table\" class=\"table table-bordered table-striped\">\n<thead>\n<tr>\n<th>Worker Name</th>\n<th>Status</th>\n<th>Active</th>\n<th>Processed</th>\n<th>Failed</th>\n<th>Succeeded</th>\n<th>Retried</th>\n<th>Load Average</th>\n</tr>\n</thead>\n<tbody>\n\n<tr id=\"celery%40low.2c6025d7b72f\">\n<td>celery@low.2c6025d7b72f</td>\n<td>True</td>\n<td>0</td>\n<td>160451</td>\n<td>0</td>\n<td>160386</td>\n<td>0</td>\n<td>3.2, 2.92, 2.96</td>\n</tr>\n\n<tr id=\"celery%40normal.2c6025d7b72f\">\n<td>celery@normal.2c6025d7b72f</td>\n<td>True</td>\n<td>0</td>\n<td>159460</td>\n<td>79</td>\n<td>158711</td>\n<td>0</td>\n<td>3.2, 2.92, 2.96</td>\n</tr>\n\n<tr id=\"celery%40high.2c6025d7b72f\">\n<td>celery@high.2c6025d7b72f</td>\n<td>True</td>\n<td>0</td>\n<td>4703</td>\n<td>3</td>\n<td>4700</td>\n<td>0</td>\n<td>3.2, 2.92, 2.96</td>\n</tr>\n\n<tr id=\"celery%40high.f4d1f082914f\">\n<td>celery@high.f4d1f082914f</td>\n<td>True</td>\n<td>0</td>\n<td>5020</td>\n<td>7</td>\n<td>5013</td>\n<td>0</td>\n<td>2.37, 2.68, 2.39</td>\n</tr>\n\n<tr id=\"celery%40low.f4d1f082914f\">\n<td>celery@low.f4d1f082914f</td>\n<td>True</td>\n<td>0</td>\n<td>155121</td>\n<td>2</td>\n<td>155054</td>\n<td>0</td>\n<td>2.37, 2.68, 2.39</td>\n</tr>\n\n<tr id=\"celery%40normal.f4d1f082914f\">\n<td>celery@normal.f4d1f082914f</td>\n<td>True</td>\n<td>0</td>\n<td>153474</td>\n<td>60</td>\n<td>152985</td>\n<td>0</td>\n<td>2.37, 2.68, 2.39</td>\n</tr>\n\n</tbody>\n</table>\n</div>\n</div>\n\n<!-- Le javascript\n================================================== -->\n<!-- Placed at the end of the document so the pages load faster -->\n<script src=\"/flower/static/js/jquery-1.7.2.min.js?v=b8d64d0bc142b3f670cc0611b0aebcae\"></script>\n<script src=\"/flower/static/js/jquery-ui-1-8-15.min.js?v=88d9f574687d11e3ee3c36b97ac37ffc\"></script>\n<script src=\"/flower/static/js/jquery.dataTables.min.js?v=892dc928d97d1288cc565627f9ccd8ab\"></script>\n<script src=\"/flower/static/js/jquery.dataTables.select.min.js?v=a309458cd0106b835b1535fcc3a00e44\"></script>\n<script src=\"/flower/static/js/jquery.dataTables.buttons.min.js?v=643600aade0c3622c3a0a3ab222b8d1b\"></script>\n<script src=\"/flower/static/js/jquery.dataTables.colReorder.min.js?v=4c00a0a570998b4075456d251456ea76\"></script>\n<script src=\"/flower/static/js/bootstrap-transition.js?v=871f492dffbee74e6a7134159ac6022b\"></script>\n<script src=\"/flower/static/js/bootstrap-alert.js?v=12586670237d66f7ddc0ba3c6565faff\"></script>\n<script src=\"/flower/static/js/bootstrap-modal.js?v=5fe4c14f9cbba0a03dfd2cf0a74bb812\"></script>\n<script src=\"/flower/static/js/bootstrap-dropdown.js?v=f0a761d953362eb3c150f6ac876a4638\"></script>\n<script src=\"/flower/static/js/bootstrap-scrollspy.js?v=f7f5435ab136c477b98c1cff0a09c749\"></script>\n<script src=\"/flower/static/js/bootstrap-tab.js?v=ca0b95948cc93f4ec18cc3013726a220\"></script>\n<script src=\"/flower/static/js/bootstrap-tooltip.js?v=cbba0d4d7ed3f007b8d287f1b5eee7e8\"></script>\n<script src=\"/flower/static/js/bootstrap-popover.js?v=69df927a7b524b87ca3badade4fa4e09\"></script>\n<script src=\"/flower/static/js/bootstrap-button.js?v=8b493affaa8e27831d3162d46807b624\"></script>\n<script src=\"/flower/static/js/bootstrap-collapse.js?v=e8ddac0b5dd49cfbcf7d3ca8b0098d7b\"></script>\n<script src=\"/flower/static/js/bootstrap-carousel.js?v=fc8cbc40f39316b8b567b3b96efe9044\"></script>\n<script src=\"/flower/static/js/bootstrap-typeahead.js?v=a71319e43efd22bf29161d0e75b892b7\"></script>\n<script src=\"/flower/static/js/d3.min.js?v=eb68d3d1035789d336b285373046b550\"></script>\n<script src=\"/flower/static/js/d3.layout.min.js?v=4d73dea16077b0d7d128ecf7a4c20752\"></script>\n<script src=\"/flower/static/js/rickshaw.min.js?v=fc927b6dd64118caa563b711bcb2f130\"></script>\n<script src=\"/flower/static/js/bootstrap-datetimepicker.min.js?v=8880b6a34ee02b5cb6a75f92b3a7ddc9\"></script>\n<script src=\"/flower/static/js/moment.min.js?v=677846fe11eefd33014c1ab6ba7d6e68\"></script>\n<script src=\"/flower/static/js/moment-timezone-with-data.min.js?v=86331f4c13096151a4d330320cbc1deb\"></script>\n<script src=\"/flower/static/js/flower.js?v=24b9764780721d1eed46fa6e344d7997\"></script>\n\n\n</body>\n</html>\n");
    carg->parser_handler = flower_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_GREATER, "flower_tasks_active", "flower_tasks_active", -1);
    metric_test_run(CMP_GREATER, "flower_tasks_failed_total", "flower_tasks_failed_total", -1);
    metric_test_run(CMP_GREATER, "flower_tasks_processed_total", "flower_tasks_processed_total", -1);
    metric_test_run(CMP_GREATER, "flower_tasks_retried_total", "flower_tasks_retried_total", -1);
    metric_test_run(CMP_GREATER, "flower_tasks_succeeded_total", "flower_tasks_succeeded_total", -1);
    metric_test_run(CMP_EQUAL, "flower_cluster_tasks_active", "flower_cluster_tasks_active", 0);
    metric_test_run(CMP_EQUAL, "flower_cluster_tasks_failed_total", "flower_cluster_tasks_failed_total", 151);
    metric_test_run(CMP_EQUAL, "flower_cluster_tasks_processed_total", "flower_cluster_tasks_processed_total", 638229);
    metric_test_run(CMP_EQUAL, "flower_cluster_tasks_retried_total", "flower_cluster_tasks_retried_total", 0);
    metric_test_run(CMP_EQUAL, "flower_cluster_tasks_succeeded_total", "flower_cluster_tasks_succeeded_total", 636849);
    metric_test_run(CMP_EQUAL, "flower_worker_up", "flower_worker_up", 1);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *fm = flower_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(fm->s, "GET ") != NULL);
    string_free(fm);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    flower_parser_push();
    aggregate_context *fctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "flower", tommy_strhash_u32(0, "flower"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "flower", fctx->handler[0].key);
    aggregate_context *frm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "flower", tommy_strhash_u32(0, "flower"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, frm);
    free(frm->handler);
    free(frm->key);
    free(frm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_rabbitmq() {
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->is_http_query = 1;
    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 12586\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n[{\"auth_mechanism\":\"PLAIN\",\"channel_max\":2047,\"channels\":1,\"client_properties\":{\"capabilities\":{\"authentication_failure_close\":true,\"basic.nack\":true,\"connection.blocked\":true,\"consumer_cancel_notify\":true,\"publisher_confirms\":true},\"information\":\"See https://github.com/mosquito/aiormq/\",\"platform\":\"CPython 3.12.5 (main build Sep  4 2024 23:14:26)\",\"product\":\"aiormq\",\"version\":\"6.8.0\"},\"connected_at\":1725890129747,\"frame_max\":131072,\"garbage_collection\":{\"fullsweep_after\":65535,\"max_heap_size\":0,\"min_bin_vheap_size\":46422,\"min_heap_size\":233,\"minor_gcs\":97},\"host\":\"192.168.0.137\",\"name\":\"192.168.0.130:53270 -> 192.168.0.137:5672\",\"node\":\"rabbit@srv1.example.com\",\"peer_cert_issuer\":null,\"peer_cert_subject\":null,\"peer_cert_validity\":null,\"peer_host\":\"192.168.0.130\",\"peer_port\":53270,\"port\":5672,\"protocol\":\"AMQP 0-9-1\",\"recv_cnt\":8324,\"recv_oct\":142334,\"recv_oct_details\":{\"rate\":1.6},\"reductions\":22233455,\"reductions_details\":{\"rate\":196.4},\"send_cnt\":8219,\"send_oct\":68101,\"send_oct_details\":{\"rate\":1.6},\"send_pend\":0,\"ssl\":false,\"ssl_cipher\":null,\"ssl_hash\":null,\"ssl_key_exchange\":null,\"ssl_protocol\":null,\"state\":\"running\",\"timeout\":60,\"type\":\"network\",\"user\":\"toolbox\",\"user_who_performed_action\":\"toolbox\",\"vhost\":\"editor\"}]");
    carg->parser_handler = rabbitmq_connections_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 1340\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n[{\"cluster_state\":{\"rabbit@srv1.example.com\":\"running\"},\"default_queue_type\":\"undefined\",\"description\":\"Default virtual host\",\"metadata\":{\"description\":\"Default virtual host\",\"tags\":[]},\"name\":\"/\",\"tags\":[],\"tracing\":false},{\"cluster_state\":{\"rabbit@srv1.example.com\":\"running\"},\"default_queue_type\":\"undefined\",\"description\":\"\",\"message_stats\":{\"ack\":45986,\"ack_details\":{\"rate\":0.0},\"confirm\":55483,\"confirm_details\":{\"rate\":0.0},\"deliver\":47510,\"deliver_details\":{\"rate\":0.0},\"deliver_get\":47581,\"deliver_get_details\":{\"rate\":0.0},\"deliver_no_ack\":0,\"deliver_no_ack_details\":{\"rate\":0.0},\"drop_unroutable\":0,\"drop_unroutable_details\":{\"rate\":0.0},\"get\":71,\"get_details\":{\"rate\":0.0},\"get_empty\":6,\"get_empty_details\":{\"rate\":0.0},\"get_no_ack\":0,\"get_no_ack_details\":{\"rate\":0.0},\"publish\":55484,\"publish_details\":{\"rate\":0.0},\"redeliver\":1465,\"redeliver_details\":{\"rate\":0.0},\"return_unroutable\":23,\"return_unroutable_details\":{\"rate\":0.0}},\"messages\":0,\"messages_details\":{\"rate\":0.0},\"messages_ready\":0,\"messages_ready_details\":{\"rate\":0.0},\"messages_unacknowledged\":0,\"messages_unacknowledged_details\":{\"rate\":0.0},\"metadata\":{\"description\":\"\",\"tags\":[]},\"name\":\"editor\",\"recv_oct\":406943686,\"recv_oct_details\":{\"rate\":8.0},\"send_oct\":333187900,\"send_oct_details\":{\"rate\":8.0},\"tags\":[],\"tracing\":false}]");
    carg->parser_handler = rabbitmq_vhosts_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 1804\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n[{\"arguments\":{\"x-dead-letter-exchange\":\"\",\"x-dead-letter-routing-key\":\"test1.dead_letter\"},\"auto_delete\":false,\"consumer_capacity\":0,\"consumer_utilisation\":0,\"consumers\":0,\"durable\":false,\"effective_policy_definition\":{},\"exclusive\":false,\"exclusive_consumer_tag\":null,\"garbage_collection\":{\"fullsweep_after\":65535,\"max_heap_size\":0,\"min_bin_vheap_size\":46422,\"min_heap_size\":233,\"minor_gcs\":133},\"head_message_timestamp\":null,\"idle_since\":\"2024-09-06T13:53:21.992+03:00\",\"memory\":10768,\"message_bytes\":0,\"message_bytes_paged_out\":0,\"message_bytes_persistent\":0,\"message_bytes_ram\":0,\"message_bytes_ready\":0,\"message_bytes_unacknowledged\":0,\"message_stats\":{\"ack\":3989,\"ack_details\":{\"rate\":0.0},\"deliver\":3989,\"deliver_details\":{\"rate\":0.0},\"deliver_get\":3989,\"deliver_get_details\":{\"rate\":0.0},\"deliver_no_ack\":0,\"deliver_no_ack_details\":{\"rate\":0.0},\"get\":0,\"get_details\":{\"rate\":0.0},\"get_empty\":0,\"get_empty_details\":{\"rate\":0.0},\"get_no_ack\":0,\"get_no_ack_details\":{\"rate\":0.0},\"publish\":3989,\"publish_details\":{\"rate\":0.0},\"redeliver\":0,\"redeliver_details\":{\"rate\":0.0}},\"messages\":0,\"messages_details\":{\"rate\":0.0},\"messages_paged_out\":0,\"messages_persistent\":0,\"messages_ram\":0,\"messages_ready\":0,\"messages_ready_details\":{\"rate\":0.0},\"messages_ready_ram\":0,\"messages_unacknowledged\":0,\"messages_unacknowledged_details\":{\"rate\":0.0},\"messages_unacknowledged_ram\":0,\"name\":\"test1\",\"node\":\"rabbit@srv1.example.com\",\"operator_policy\":null,\"policy\":null,\"recoverable_slaves\":null,\"reductions\":7477221,\"reductions_details\":{\"rate\":0.0},\"single_active_consumer_tag\":null,\"state\":\"running\",\"type\":\"classic\",\"vhost\":\"editor\"}]");
    carg->parser_handler = rabbitmq_queues_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 3494\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n{\"management_version\":\"3.12.13\",\"rates_mode\":\"basic\",\"sample_retention_policies\":{\"global\":[600,3600,28800,86400],\"basic\":[600,3600],\"detailed\":[600]},\"exchange_types\":[{\"name\":\"direct\",\"description\":\"AMQP direct exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"fanout\",\"description\":\"AMQP fanout exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"headers\",\"description\":\"AMQP headers exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"topic\",\"description\":\"AMQP topic exchange, as per the AMQP specification\",\"enabled\":true}],\"product_version\":\"3.12.13\",\"product_name\":\"RabbitMQ\",\"rabbitmq_version\":\"3.12.13\",\"cluster_name\":\"rabbit@rabbit01\",\"erlang_version\":\"25.3.2.9\",\"erlang_full_version\":\"Erlang/OTP 25 [erts-13.2.2.6] [source] [64-bit] [smp:24:24] [ds:24:24:10] [async-threads:1]\",\"release_series_support_status\":\"supported\",\"disable_stats\":false,\"is_op_policy_updating_enabled\":true,\"enable_queue_totals\":false,\"message_stats\":{\"ack\":45986,\"ack_details\":{\"rate\":0.0},\"confirm\":55483,\"confirm_details\":{\"rate\":0.0},\"deliver\":47510,\"deliver_details\":{\"rate\":0.0},\"deliver_get\":47581,\"deliver_get_details\":{\"rate\":0.0},\"deliver_no_ack\":0,\"deliver_no_ack_details\":{\"rate\":0.0},\"disk_reads\":33627,\"disk_reads_details\":{\"rate\":0.0},\"disk_writes\":44208,\"disk_writes_details\":{\"rate\":0.0},\"drop_unroutable\":0,\"drop_unroutable_details\":{\"rate\":0.0},\"get\":71,\"get_details\":{\"rate\":0.0},\"get_empty\":6,\"get_empty_details\":{\"rate\":0.0},\"get_no_ack\":0,\"get_no_ack_details\":{\"rate\":0.0},\"publish\":55484,\"publish_details\":{\"rate\":0.0},\"redeliver\":1465,\"redeliver_details\":{\"rate\":0.0},\"return_unroutable\":23,\"return_unroutable_details\":{\"rate\":0.0}},\"churn_rates\":{\"channel_closed\":34237,\"channel_closed_details\":{\"rate\":0.0},\"channel_created\":34247,\"channel_created_details\":{\"rate\":0.0},\"connection_closed\":35511,\"connection_closed_details\":{\"rate\":0.0},\"connection_created\":34169,\"connection_created_details\":{\"rate\":0.0},\"queue_created\":51,\"queue_created_details\":{\"rate\":0.0},\"queue_declared\":1893,\"queue_declared_details\":{\"rate\":0.0},\"queue_deleted\":39,\"queue_deleted_details\":{\"rate\":0.0}},\"queue_totals\":{\"messages\":0,\"messages_details\":{\"rate\":0.0},\"messages_ready\":0,\"messages_ready_details\":{\"rate\":0.0},\"messages_unacknowledged\":0,\"messages_unacknowledged_details\":{\"rate\":0.0}},\"object_totals\":{\"channels\":10,\"connections\":10,\"consumers\":4,\"exchanges\":18,\"queues\":12},\"statistics_db_event_queue\":0,\"node\":\"rabbit@rabbit01.example.com\",\"listeners\":[{\"node\":\"rabbit@rabbit01.example.com\",\"protocol\":\"amqp\",\"ip_address\":\"::\",\"port\":5672,\"socket_opts\":{\"send_timeout\":15000}},{\"node\":\"rabbit@rabbit01.example.com\",\"protocol\":\"clustering\",\"ip_address\":\"::\",\"port\":25672,\"socket_opts\":[]},{\"node\":\"rabbit@rabbit01.example.com\",\"protocol\":\"http\",\"ip_address\":\"::\",\"port\":8080,\"socket_opts\":{\"cowboy_opts\":{\"sendfile\":false},\"port\":8080}},{\"node\":\"rabbit@rabbit01.example.com\",\"protocol\":\"http/prometheus\",\"ip_address\":\"::\",\"port\":15692,\"socket_opts\":{\"cowboy_opts\":{\"sendfile\":false},\"port\":15692,\"protocol\":\"http/prometheus\"}}],\"contexts\":[{\"ssl_opts\":[],\"node\":\"rabbit@rabbit01.example.com\",\"description\":\"RabbitMQ Management\",\"path\":\"/\",\"cowboy_opts\":\"[{sendfile,false}]\",\"port\":\"8080\"},{\"ssl_opts\":[],\"node\":\"rabbit@rabbit01.example.com\",\"description\":\"RabbitMQ Prometheus\",\"path\":\"/\",\"cowboy_opts\":\"[{sendfile,false}]\",\"port\":\"15692\",\"protocol\":\"'http/prometheus'\"}]}");
    carg->parser_handler = rabbitmq_overview_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->full_body = string_init_dup("HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 7886\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n[{\"partitions\":[],\"os_pid\":\"13246\",\"fd_total\":32768,\"sockets_total\":29401,\"mem_limit\":3000000000,\"mem_alarm\":false,\"disk_free_limit\":50000000,\"disk_free_alarm\":false,\"proc_total\":1048576,\"rates_mode\":\"basic\",\"uptime\":1967711955,\"run_queue\":1,\"processors\":24,\"exchange_types\":[{\"name\":\"headers\",\"description\":\"AMQP headers exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"direct\",\"description\":\"AMQP direct exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"topic\",\"description\":\"AMQP topic exchange, as per the AMQP specification\",\"enabled\":true},{\"name\":\"fanout\",\"description\":\"AMQP fanout exchange, as per the AMQP specification\",\"enabled\":true}],\"auth_mechanisms\":[{\"name\":\"RABBIT-CR-DEMO\",\"description\":\"RabbitMQ Demo challenge-response authentication mechanism\",\"enabled\":false},{\"name\":\"AMQPLAIN\",\"description\":\"QPid AMQPLAIN mechanism\",\"enabled\":true},{\"name\":\"PLAIN\",\"description\":\"SASL PLAIN authentication mechanism\",\"enabled\":true}],\"applications\":[{\"name\":\"accept\",\"description\":\"Accept header(s) for Erlang/Elixir\",\"version\":\"0.3.5\"},{\"name\":\"amqp10_common\",\"description\":\"Modules shared by rabbitmq-amqp1.0 and rabbitmq-amqp1.0-client\",\"version\":\"3.12.13\"},{\"name\":\"amqp_client\",\"description\":\"RabbitMQ AMQP Client\",\"version\":\"3.12.13\"},{\"name\":\"asn1\",\"description\":\"The Erlang ASN1 compiler version 5.0.21.1\",\"version\":\"5.0.21.1\"},{\"name\":\"aten\",\"description\":\"Erlang node failure detector\",\"version\":\"0.5.8\"},{\"name\":\"compiler\",\"description\":\"ERTS  CXC 138 10\",\"version\":\"8.2.6.3\"},{\"name\":\"cowboy\",\"description\":\"Small, fast, modern HTTP server.\",\"version\":\"2.11.0\"},{\"name\":\"cowlib\",\"description\":\"Support library for manipulating Web protocols.\",\"version\":\"2.12.1\"},{\"name\":\"credentials_obfuscation\",\"description\":\"Helper library that obfuscates sensitive values in process state\",\"version\":\"3.4.0\"},{\"name\":\"crypto\",\"description\":\"CRYPTO\",\"version\":\"5.1.4.1\"},{\"name\":\"cuttlefish\",\"description\":\"cuttlefish configuration abstraction\",\"version\":\"3.1.0\"},{\"name\":\"enough\",\"description\":\"A gen_server implementation with additional, overload-protected call type\",\"version\":\"0.1.0\"},{\"name\":\"gen_batch_server\",\"description\":\"Generic batching server\",\"version\":\"0.8.8\"},{\"name\":\"inets\",\"description\":\"INETS  CXC 138 49\",\"version\":\"8.3.1.2\"},{\"name\":\"kernel\",\"description\":\"ERTS  CXC 138 10\",\"version\":\"8.5.4.2\"},{\"name\":\"mnesia\",\"description\":\"MNESIA  CXC 138 12\",\"version\":\"4.21.4.2\"},{\"name\":\"observer_cli\",\"description\":\"Visualize Erlang Nodes On The Command Line\",\"version\":\"1.7.3\"},{\"name\":\"os_mon\",\"description\":\"CPO  CXC 138 46\",\"version\":\"2.8.2\"},{\"name\":\"osiris\",\"description\":\"Foundation of the log-based streaming subsystem for RabbitMQ\",\"version\":\"1.7.2\"},{\"name\":\"prometheus\",\"description\":\"Prometheus.io client in Erlang\",\"version\":\"4.11.0\"},{\"name\":\"public_key\",\"description\":\"Public key infrastructure\",\"version\":\"1.13.3.2\"},{\"name\":\"ra\",\"description\":\"Raft library\",\"version\":\"2.6.3\"},{\"name\":\"rabbit\",\"description\":\"RabbitMQ\",\"version\":\"3.12.13\"},{\"name\":\"rabbit_common\",\"description\":\"Modules shared by rabbitmq-server and rabbitmq-erlang-client\",\"version\":\"3.12.13\"},{\"name\":\"rabbitmq_management\",\"description\":\"RabbitMQ Management Console\",\"version\":\"3.12.13\"},{\"name\":\"rabbitmq_management_agent\",\"description\":\"RabbitMQ Management Agent\",\"version\":\"3.12.13\"},{\"name\":\"rabbitmq_prelaunch\",\"description\":\"RabbitMQ prelaunch setup\",\"version\":\"3.12.13\"},{\"name\":\"rabbitmq_prometheus\",\"description\":\"Prometheus metrics for RabbitMQ\",\"version\":\"3.12.13\"},{\"name\":\"rabbitmq_web_dispatch\",\"description\":\"RabbitMQ Web Dispatcher\",\"version\":\"3.12.13\"},{\"name\":\"ranch\",\"description\":\"Socket acceptor pool for TCP protocols.\",\"version\":\"2.1.0\"},{\"name\":\"recon\",\"description\":\"Diagnostic tools for production use\",\"version\":\"2.5.3\"},{\"name\":\"redbug\",\"description\":\"Erlang Tracing Debugger\",\"version\":\"2.0.7\"},{\"name\":\"runtime_tools\",\"description\":\"RUNTIME_TOOLS\",\"version\":\"1.19\"},{\"name\":\"sasl\",\"description\":\"SASL  CXC 138 11\",\"version\":\"4.2\"},{\"name\":\"seshat\",\"description\":\"Counters registry\",\"version\":\"0.6.1\"},{\"name\":\"ssl\",\"description\":\"Erlang/OTP SSL application\",\"version\":\"10.9.1.3\"},{\"name\":\"stdlib\",\"description\":\"ERTS  CXC 138 10\",\"version\":\"4.3.1.3\"},{\"name\":\"stdout_formatter\",\"description\":\"Tools to format paragraphs, lists and tables as plain text\",\"version\":\"0.2.4\"},{\"name\":\"syntax_tools\",\"description\":\"Syntax tools\",\"version\":\"3.0.1\"},{\"name\":\"sysmon_handler\",\"description\":\"Rate-limiting system_monitor event handler\",\"version\":\"1.3.0\"},{\"name\":\"systemd\",\"description\":\"systemd integration for Erlang applications\",\"version\":\"0.6.1\"},{\"name\":\"thoas\",\"description\":\"A blazing fast JSON parser and generator in pure Erlang.\",\"version\":\"1.0.0\"},{\"name\":\"tools\",\"description\":\"DEVTOOLS  CXC 138 16\",\"version\":\"3.5.3\"},{\"name\":\"xmerl\",\"description\":\"XML parser\",\"version\":\"1.3.31.1\"}],\"contexts\":[{\"description\":\"RabbitMQ Prometheus\",\"path\":\"/\",\"cowboy_opts\":\"[{sendfile,false}]\",\"port\":\"15692\",\"protocol\":\"'http/prometheus'\"},{\"description\":\"RabbitMQ Management\",\"path\":\"/\",\"cowboy_opts\":\"[{sendfile,false}]\",\"port\":\"8080\"}],\"log_files\":[\"/var/log/rabbitmq/rabbit@rabbit01.example.com.log\",\"<stdout>\"],\"db_dir\":\"/var/lib/rabbitmq/mnesia/rabbit@rabbit01.example.com\",\"config_files\":[\"/etc/rabbitmq/rabbitmq.conf\"],\"net_ticktime\":60,\"enabled_plugins\":[\"rabbitmq_management\",\"rabbitmq_prometheus\"],\"mem_calculation_strategy\":\"rss\",\"ra_open_file_metrics\":{\"ra_log_wal\":0,\"ra_log_segment_writer\":0},\"name\":\"rabbit@rabbit01.example.com\",\"type\":\"disc\",\"running\":true,\"being_drained\":false,\"mem_used\":136110080,\"mem_used_details\":{\"rate\":38502.4},\"fd_used\":56,\"fd_used_details\":{\"rate\":0.0},\"sockets_used\":10,\"sockets_used_details\":{\"rate\":0.0},\"proc_used\":580,\"proc_used_details\":{\"rate\":0.0},\"disk_free\":96644370432,\"disk_free_details\":{\"rate\":0.0},\"gc_num\":52944994,\"gc_num_details\":{\"rate\":92.4},\"gc_bytes_reclaimed\":1017637643424,\"gc_bytes_reclaimed_details\":{\"rate\":2470484.8},\"context_switches\":131033404,\"context_switches_details\":{\"rate\":162.6},\"io_read_count\":25381,\"io_read_count_details\":{\"rate\":0.0},\"io_read_bytes\":628662853,\"io_read_bytes_details\":{\"rate\":0.0},\"io_read_avg_time\":0.15971782041684723,\"io_read_avg_time_details\":{\"rate\":0.0},\"io_write_count\":17914,\"io_write_count_details\":{\"rate\":0.0},\"io_write_bytes\":389663220,\"io_write_bytes_details\":{\"rate\":0.0},\"io_write_avg_time\":0.34728860109411636,\"io_write_avg_time_details\":{\"rate\":0.0},\"io_sync_count\":17584,\"io_sync_count_details\":{\"rate\":0.0},\"io_sync_avg_time\":69.21168027752502,\"io_sync_avg_time_details\":{\"rate\":0.0},\"io_seek_count\":4138,\"io_seek_count_details\":{\"rate\":0.0},\"io_seek_avg_time\":0.11539318511358145,\"io_seek_avg_time_details\":{\"rate\":0.0},\"io_reopen_count\":0,\"io_reopen_count_details\":{\"rate\":0.0},\"mnesia_ram_tx_count\":180531,\"mnesia_ram_tx_count_details\":{\"rate\":0.0},\"mnesia_disk_tx_count\":91,\"mnesia_disk_tx_count_details\":{\"rate\":0.0},\"msg_store_read_count\":31564,\"msg_store_read_count_details\":{\"rate\":0.0},\"msg_store_write_count\":41671,\"msg_store_write_count_details\":{\"rate\":0.0},\"queue_index_write_count\":327,\"queue_index_write_count_details\":{\"rate\":0.0},\"queue_index_read_count\":97,\"queue_index_read_count_details\":{\"rate\":0.0},\"connection_created\":34169,\"connection_created_details\":{\"rate\":0.0},\"connection_closed\":35511,\"connection_closed_details\":{\"rate\":0.0},\"channel_created\":34247,\"channel_created_details\":{\"rate\":0.0},\"channel_closed\":34237,\"channel_closed_details\":{\"rate\":0.0},\"queue_declared\":1893,\"queue_declared_details\":{\"rate\":0.0},\"queue_created\":51,\"queue_created_details\":{\"rate\":0.0},\"queue_deleted\":39,\"queue_deleted_details\":{\"rate\":0.0},\"cluster_links\":[],\"metrics_gc_queue_length\":{\"connection_closed\":0,\"channel_closed\":0,\"consumer_deleted\":0,\"exchange_deleted\":0,\"queue_deleted\":0,\"vhost_deleted\":0,\"node_node_deleted\":0,\"channel_consumer_deleted\":0}}]");
    carg->parser_handler = rabbitmq_nodes_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->full_body = string_init_dup( "HTTP/1.1 200 OK\r\ncache-control: no-cache\r\nconnection: close\r\ncontent-length: 2269\r\ncontent-security-policy: script-src 'self' 'unsafe-eval' 'unsafe-inline'; object-src 'self'\r\ncontent-type: application/json\r\ndate: Thu, 12 Sep 2024 10:05:52 GMT\r\nserver: Cowboy\r\nvary: accept, accept-encoding, origin\r\n\r\n[{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"\",\"type\":\"direct\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"amq.direct\",\"type\":\"direct\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"amq.fanout\",\"type\":\"fanout\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"amq.headers\",\"type\":\"headers\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"amq.match\",\"type\":\"headers\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":true,\"name\":\"amq.rabbitmq.trace\",\"type\":\"topic\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":true,\"internal\":false,\"name\":\"amq.topic\",\"type\":\"topic\",\"user_who_performed_action\":\"rmq-cli\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":false,\"internal\":false,\"message_stats\":{\"publish_in\":7455,\"publish_in_details\":{\"rate\":0.0},\"publish_out\":7445,\"publish_out_details\":{\"rate\":0.0}},\"name\":\"test.local\",\"type\":\"topic\",\"user_who_performed_action\":\"test\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":false,\"internal\":false,\"message_stats\":{\"publish_in\":11473,\"publish_in_details\":{\"rate\":0.0},\"publish_out\":11473,\"publish_out_details\":{\"rate\":0.0}},\"name\":\"test.stage\",\"type\":\"topic\",\"user_who_performed_action\":\"test\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":false,\"internal\":false,\"message_stats\":{\"publish_in\":4816,\"publish_in_details\":{\"rate\":0.0},\"publish_out\":4816,\"publish_out_details\":{\"rate\":0.0}},\"name\":\"test.stage1\",\"type\":\"topic\",\"user_who_performed_action\":\"test\",\"vhost\":\"editor\"},{\"arguments\":{},\"auto_delete\":false,\"durable\":false,\"internal\":false,\"message_stats\":{\"publish_in\":4804,\"publish_in_details\":{\"rate\":0.0},\"publish_out\":4804,\"publish_out_details\":{\"rate\":0.0}},\"name\":\"test.stage2\",\"type\":\"topic\",\"user_who_performed_action\":\"test\",\"vhost\":\"editor\"}]");
    carg->parser_handler = rabbitmq_exchanges_handler;

    alligator_multiparser(carg->full_body->s, carg->full_body->l, carg->parser_handler, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    hi->host = strdup("127.0.0.1");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi->host);
    hi->query = "";
    string *ro = rabbitmq_overview_mesg(hi, NULL, NULL, NULL);
    string *rn = rabbitmq_nodes_mesg(hi, NULL, NULL, NULL);
    string *re = rabbitmq_exchanges_mesg(hi, NULL, NULL, NULL);
    string *rc = rabbitmq_connections_mesg(hi, NULL, NULL, NULL);
    string *rq = rabbitmq_queues_mesg(hi, NULL, NULL, NULL);
    string *rv = rabbitmq_vhosts_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ro);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rn);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, re);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rc);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rq);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(ro->s, "/api/overview") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(rn->s, "/api/nodes") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(re->s, "/api/exchanges") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(rc->s, "/api/connections") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(rq->s, "/api/queues") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(rv->s, "/api/vhosts") != NULL);
    string_free(ro); string_free(rn); string_free(re); string_free(rc); string_free(rq); string_free(rv);
    free(hi->host);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    rabbitmq_parser_push();
    aggregate_context *rctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "rabbitmq", tommy_strhash_u32(0, "rabbitmq"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6, rctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_overview", rctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_nodes", rctx->handler[1].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_exchanges", rctx->handler[2].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_connections", rctx->handler[3].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_queues", rctx->handler[4].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "rabbitmq_vhosts", rctx->handler[5].key);
    aggregate_context *rrm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "rabbitmq", tommy_strhash_u32(0, "rabbitmq"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rrm);
    free(rrm->handler);
    free(rrm->key);
    free(rrm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;


    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_channel_closed", "rabbitmq_churn_rates_channel_closed", 34237);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_channel_closed_details_rate", "rabbitmq_churn_rates_channel_closed_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_channel_created", "rabbitmq_churn_rates_channel_created", 34247);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_channel_created_details_rate", "rabbitmq_churn_rates_channel_created_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_connection_closed", "rabbitmq_churn_rates_connection_closed", 35511);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_connection_closed_details_rate", "rabbitmq_churn_rates_connection_closed_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_connection_created", "rabbitmq_churn_rates_connection_created", 34169);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_connection_created_details_rate", "rabbitmq_churn_rates_connection_created_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_created", "rabbitmq_churn_rates_queue_created", 51);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_created_details_rate", "rabbitmq_churn_rates_queue_created_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_declared", "rabbitmq_churn_rates_queue_declared", 1893);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_declared_details_rate", "rabbitmq_churn_rates_queue_declared_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_deleted", "rabbitmq_churn_rates_queue_deleted", 39);
    metric_test_run(CMP_EQUAL, "rabbitmq_churn_rates_queue_deleted_details_rate", "rabbitmq_churn_rates_queue_deleted_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_channel_max", "rabbitmq_connection_channel_max", 2047);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_channels", "rabbitmq_connection_channels", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_connected_at", "rabbitmq_connection_connected_at", 1725890129747);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_frame_max", "rabbitmq_connection_frame_max", 131072);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_gc_fullsweep_after", "rabbitmq_connection_gc_fullsweep_after", 65535);
    metric_test_run(CMP_GREATER, "rabbitmq_connection_gc_max_heap_size", "rabbitmq_connection_gc_max_heap_size", -1);
    metric_test_run(CMP_GREATER, "rabbitmq_connection_gc_min_bin_vheap_size", "rabbitmq_connection_gc_min_bin_vheap_size", 232);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_gc_min_heap_size", "rabbitmq_connection_gc_min_heap_size", 233);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_gc_minor_gcs", "rabbitmq_connection_gc_minor_gcs", 97);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_peer_port", "rabbitmq_connection_peer_port", 53270);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_port", "rabbitmq_connection_port", 5672);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_recv_cnt", "rabbitmq_connection_recv_cnt", 8324);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_recv_oct", "rabbitmq_connection_recv_oct", 142334);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_reductions", "rabbitmq_connection_reductions", 22233455);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_send_cnt", "rabbitmq_connection_send_cnt", 8219);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_send_oct", "rabbitmq_connection_send_oct", 68101);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_send_pend", "rabbitmq_connection_send_pend", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_ssl", "rabbitmq_connection_ssl", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_up", "rabbitmq_connection_up", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_connection_timeout", "rabbitmq_connection_timeout", 60);
    metric_test_run(CMP_EQUAL, "rabbitmq_disable_stats", "rabbitmq_disable_stats", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_enable_queue_totals", "rabbitmq_enable_queue_totals", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_exchange_auto_delete", "rabbitmq_exchange_auto_delete", 0);
    metric_test_run(CMP_GREATER, "rabbitmq_exchange_durable", "rabbitmq_exchange_durable", -1);
    metric_test_run(CMP_GREATER, "rabbitmq_exchange_internal", "rabbitmq_exchange_internal", -1);
    metric_test_run(CMP_GREATER, "rabbitmq_exchange_messages_published_in_total", "rabbitmq_exchange_messages_published_in_total", 4803);
    metric_test_run(CMP_GREATER, "rabbitmq_exchange_messages_published_out_total", "rabbitmq_exchange_messages_published_out_total", 4803);
    metric_test_run(CMP_EQUAL, "rabbitmq_is_op_policy_updating_enabled", "rabbitmq_is_op_policy_updating_enabled", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_ack", "rabbitmq_message_stats_ack", 45986);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_ack_details_rate", "rabbitmq_message_stats_ack_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_confirm", "rabbitmq_message_stats_confirm", 55483);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_confirm_details_rate", "rabbitmq_message_stats_confirm_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver", "rabbitmq_message_stats_deliver", 47510);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver_details_rate", "rabbitmq_message_stats_deliver_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver_get", "rabbitmq_message_stats_deliver_get", 47581);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver_get_details_rate", "rabbitmq_message_stats_deliver_get_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver_no_ack", "rabbitmq_message_stats_deliver_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_deliver_no_ack_details_rate", "rabbitmq_message_stats_deliver_no_ack_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_disk_reads", "rabbitmq_message_stats_disk_reads", 33627);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_disk_reads_details_rate", "rabbitmq_message_stats_disk_reads_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_disk_writes", "rabbitmq_message_stats_disk_writes", 44208);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_disk_writes_details_rate", "rabbitmq_message_stats_disk_writes_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_drop_unroutable", "rabbitmq_message_stats_drop_unroutable", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_drop_unroutable_details_rate", "rabbitmq_message_stats_drop_unroutable_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get", "rabbitmq_message_stats_get", 71);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get_details_rate", "rabbitmq_message_stats_get_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get_empty", "rabbitmq_message_stats_get_empty", 6);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get_empty_details_rate", "rabbitmq_message_stats_get_empty_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get_no_ack", "rabbitmq_message_stats_get_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_get_no_ack_details_rate", "rabbitmq_message_stats_get_no_ack_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_publish", "rabbitmq_message_stats_publish", 55484);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_publish_details_rate", "rabbitmq_message_stats_publish_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_redeliver", "rabbitmq_message_stats_redeliver", 1465);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_redeliver_details_rate", "rabbitmq_message_stats_redeliver_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_return_unroutable", "rabbitmq_message_stats_return_unroutable", 23);
    metric_test_run(CMP_EQUAL, "rabbitmq_message_stats_return_unroutable_details_rate", "rabbitmq_message_stats_return_unroutable_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_being_drained", "rabbitmq_node_being_drained", 0);
    metric_test_run(CMP_GREATER, "rabbitmq_node_channel_closed", "rabbitmq_node_channel_closed", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_channel_created", "rabbitmq_node_channel_created", 34247);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_connection_closed", "rabbitmq_node_connection_closed", 35511);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_connection_created", "rabbitmq_node_connection_created", 34169);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_context_switches", "rabbitmq_node_context_switches", 131033404);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_disk_free", "rabbitmq_node_disk_free", 96644370432);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_disk_free_alarm", "rabbitmq_node_disk_free_alarm", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_disk_free_limit", "rabbitmq_node_disk_free_limit", 50000000);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_fd_total", "rabbitmq_node_fd_total", 32768);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_fd_used", "rabbitmq_node_fd_used", 56);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_bytes_reclaimed", "rabbitmq_node_gc_bytes_reclaimed", 1017637643424);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_num", "rabbitmq_node_gc_num", 52944994);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_channel_closed", "rabbitmq_node_gc_queue_length_channel_closed", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_channel_consumer_deleted", "rabbitmq_node_gc_queue_length_channel_consumer_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_connection_closed", "rabbitmq_node_gc_queue_length_connection_closed", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_consumer_deleted", "rabbitmq_node_gc_queue_length_consumer_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_exchange_deleted", "rabbitmq_node_gc_queue_length_exchange_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_node_node_deleted", "rabbitmq_node_gc_queue_length_node_node_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_queue_deleted", "rabbitmq_node_gc_queue_length_queue_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_gc_queue_length_vhost_deleted", "rabbitmq_node_gc_queue_length_vhost_deleted", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_read_avg_time", "rabbitmq_node_io_read_avg_time", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_read_bytes", "rabbitmq_node_io_read_bytes", 628662853);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_read_count", "rabbitmq_node_io_read_count", 25381);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_reopen_count", "rabbitmq_node_io_reopen_count", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_seek_avg_time", "rabbitmq_node_io_seek_avg_time", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_seek_count", "rabbitmq_node_io_seek_count", 4138);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_sync_avg_time", "rabbitmq_node_io_sync_avg_time", 69.211680);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_sync_count", "rabbitmq_node_io_sync_count", 17584);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_write_avg_time", "rabbitmq_node_io_write_avg_time", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_write_bytes", "rabbitmq_node_io_write_bytes", 389663220);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_io_write_count", "rabbitmq_node_io_write_count", 17914);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_mem_alarm", "rabbitmq_node_mem_alarm", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_mem_limit", "rabbitmq_node_mem_limit", 3000000000);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_mem_used", "rabbitmq_node_mem_used", 136110080);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_mnesia_disk_tx_count", "rabbitmq_node_mnesia_disk_tx_count", 91);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_mnesia_ram_tx_count", "rabbitmq_node_mnesia_ram_tx_count", 180531);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_msg_store_read_count", "rabbitmq_node_msg_store_read_count", 31564);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_msg_store_write_count", "rabbitmq_node_msg_store_write_count", 41671);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_net_ticktime", "rabbitmq_node_net_ticktime", 60);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_processors", "rabbitmq_node_processors", 24);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_proc_total", "rabbitmq_node_proc_total", 1048576);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_proc_used", "rabbitmq_node_proc_used", 580);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_queue_created", "rabbitmq_node_queue_created", 51);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_queue_declared", "rabbitmq_node_queue_declared", 1893);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_queue_deleted", "rabbitmq_node_queue_deleted", 39);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_queue_index_read_count", "rabbitmq_node_queue_index_read_count", 97);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_queue_index_write_count", "rabbitmq_node_queue_index_write_count", 327);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_running", "rabbitmq_node_running", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_run_queue", "rabbitmq_node_run_queue", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_sockets_total", "rabbitmq_node_sockets_total", 29401);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_sockets_used", "rabbitmq_node_sockets_used", 10);
    metric_test_run(CMP_EQUAL, "rabbitmq_node_uptime", "rabbitmq_node_uptime", 1967711955);
    metric_test_run(CMP_EQUAL, "rabbitmq_object_totals_channels", "rabbitmq_object_totals_channels", 10);
    metric_test_run(CMP_EQUAL, "rabbitmq_object_totals_connections", "rabbitmq_object_totals_connections", 10);
    metric_test_run(CMP_EQUAL, "rabbitmq_object_totals_consumers", "rabbitmq_object_totals_consumers", 4);
    metric_test_run(CMP_EQUAL, "rabbitmq_object_totals_exchanges", "rabbitmq_object_totals_exchanges", 18);
    metric_test_run(CMP_EQUAL, "rabbitmq_object_totals_queues", "rabbitmq_object_totals_queues", 12);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_auto_delete", "rabbitmq_queue_auto_delete", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_consumer_capacity", "rabbitmq_queue_consumer_capacity", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_consumers", "rabbitmq_queue_consumers", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_consumer_utilisation", "rabbitmq_queue_consumer_utilisation", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_durable", "rabbitmq_queue_durable", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_exclusive", "rabbitmq_queue_exclusive", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_gc_fullsweep_after", "rabbitmq_queue_gc_fullsweep_after", 65535);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_gc_max_heap_size", "rabbitmq_queue_gc_max_heap_size", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_gc_min_bin_vheap_size", "rabbitmq_queue_gc_min_bin_vheap_size", 46422);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_gc_min_heap_size", "rabbitmq_queue_gc_min_heap_size", 233);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_gc_minor_gcs", "rabbitmq_queue_gc_minor_gcs", 133);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_memory", "rabbitmq_queue_memory", 10768);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes", "rabbitmq_queue_message_bytes", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes_paged_out", "rabbitmq_queue_message_bytes_paged_out", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes_persistent", "rabbitmq_queue_message_bytes_persistent", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes_ram", "rabbitmq_queue_message_bytes_ram", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes_ready", "rabbitmq_queue_message_bytes_ready", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_message_bytes_unacknowledged", "rabbitmq_queue_message_bytes_unacknowledged", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages", "rabbitmq_queue_messages", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_paged_out", "rabbitmq_queue_messages_paged_out", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_persistent", "rabbitmq_queue_messages_persistent", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_ram", "rabbitmq_queue_messages_ram", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_ready", "rabbitmq_queue_messages_ready", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_ready_ram", "rabbitmq_queue_messages_ready_ram", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_ack", "rabbitmq_queue_messages_ack", 3989);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_deliver", "rabbitmq_queue_messages_deliver", 3989);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_deliver_get", "rabbitmq_queue_messages_deliver_get", 3989);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_deliver_no_ack", "rabbitmq_queue_messages_deliver_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_get", "rabbitmq_queue_messages_get", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_get_empty", "rabbitmq_queue_messages_get_empty", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_get_no_ack", "rabbitmq_queue_messages_get_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_publish", "rabbitmq_queue_messages_publish", 3989);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_redeliver", "rabbitmq_queue_messages_redeliver", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_unacknowledged", "rabbitmq_queue_messages_unacknowledged", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_messages_unacknowledged_ram", "rabbitmq_queue_messages_unacknowledged_ram", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_recoverable_slaves", "rabbitmq_queue_recoverable_slaves", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_reductions", "rabbitmq_queue_reductions", 7477221);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_slave_nodes", "rabbitmq_queue_slave_nodes", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_up", "rabbitmq_queue_up", 1);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_synchronised_slave_nodes", "rabbitmq_queue_synchronised_slave_nodes", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages", "rabbitmq_queue_totals_messages", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages_details_rate", "rabbitmq_queue_totals_messages_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages_ready", "rabbitmq_queue_totals_messages_ready", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages_ready_details_rate", "rabbitmq_queue_totals_messages_ready_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages_unacknowledged", "rabbitmq_queue_totals_messages_unacknowledged", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_queue_totals_messages_unacknowledged_details_rate", "rabbitmq_queue_totals_messages_unacknowledged_details_rate", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_statistics_db_event_queue", "rabbitmq_statistics_db_event_queue", 0);
    metric_test_run(CMP_GREATER, "rabbitmq_vhost_cluster_size", "rabbitmq_vhost_cluster_size", 0);
    metric_test_run(CMP_GREATER, "rabbitmq_vhost_cluster_state", "rabbitmq_vhost_cluster_state", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages", "rabbitmq_vhost_messages", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_ready", "rabbitmq_vhost_messages_ready", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_ack", "rabbitmq_vhost_messages_ack", 45986);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_confirm", "rabbitmq_vhost_messages_confirm", 55483);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_deliver", "rabbitmq_vhost_messages_deliver", 47510);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_deliver_get", "rabbitmq_vhost_messages_deliver_get", 47581);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_deliver_no_ack", "rabbitmq_vhost_messages_deliver_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_drop_unroutable", "rabbitmq_vhost_messages_drop_unroutable", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_get", "rabbitmq_vhost_messages_get", 71);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_get_empty", "rabbitmq_vhost_messages_get_empty", 6);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_get_no_ack", "rabbitmq_vhost_messages_get_no_ack", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_publish", "rabbitmq_vhost_messages_publish", 55484);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_redeliver", "rabbitmq_vhost_messages_redeliver", 1465);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_return_unroutable", "rabbitmq_vhost_messages_return_unroutable", 23);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_messages_unacknowledged", "rabbitmq_vhost_messages_unacknowledged", 0);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_recv_oct", "rabbitmq_vhost_recv_oct", 406943686);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_send_oct", "rabbitmq_vhost_send_oct", 333187900);
    metric_test_run(CMP_EQUAL, "rabbitmq_vhost_tracing", "rabbitmq_vhost_tracing", 0);
}

void api_test_parser_elasticsearch(char *binary) {
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->data = calloc(1, sizeof(elastic_settings));
    string *msg;
    char *nodes_json_path = malloc(PATH_MAX + 1);
    if (!nodes_json_path) {
        free(carg->data);
        free(carg);
        return;
    }

    get_local_directory(nodes_json_path, binary, "tests/mock/elasticsearch/nodes.json");
    msg = get_file_content(nodes_json_path, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto es_path_done;
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)msg->s))
        goto es_path_done;
    elasticsearch_nodes_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);
    carg->parser_status = 0;

    get_local_directory(nodes_json_path, binary, "tests/mock/elasticsearch/health.json");
    msg = get_file_content(nodes_json_path, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto es_path_done;
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)msg->s))
        goto es_path_done;
    elasticsearch_health_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);
    carg->parser_status = 0;

    get_local_directory(nodes_json_path, binary, "tests/mock/elasticsearch/index.json");
    msg = get_file_content(nodes_json_path, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto es_path_done;
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)msg->s))
        goto es_path_done;
    elasticsearch_index_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);
    carg->parser_status = 0;

    get_local_directory(nodes_json_path, binary, "tests/mock/elasticsearch/settings.json");
    msg = get_file_content(nodes_json_path, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto es_path_done;
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)msg->s))
        goto es_path_done;
    elasticsearch_settings_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);
    carg->parser_status = 0;

    get_local_directory(nodes_json_path, binary, "tests/mock/elasticsearch/cluster_settings.json");
    msg = get_file_content(nodes_json_path, 0);
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, msg))
        goto es_path_done;
    if (!assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)msg->s))
        goto es_path_done;
    elasticsearch_cluster_settings_handler(msg->s, msg->l, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    string_free(msg);
    carg->parser_status = 0;

    metric_test_run(CMP_EQUAL, "elasticsearch_active_primary_shards", "elasticsearch_active_primary_shards", 4);
    metric_test_run(CMP_EQUAL, "elasticsearch_active_shards", "elasticsearch_active_shards", 423);
    metric_test_run(CMP_EQUAL, "elasticsearch_active_shards_percent_as_number", "elasticsearch_active_shards_percent_as_number", 100);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_accounting", "elasticsearch_breakers_accounting", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_accounting_bytes", "elasticsearch_breakers_accounting_bytes", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_fielddata", "elasticsearch_breakers_fielddata", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_fielddata_bytes", "elasticsearch_breakers_fielddata_bytes", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_in_flight_requests", "elasticsearch_breakers_in_flight_requests", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_in_flight_requests_bytes", "elasticsearch_breakers_in_flight_requests_bytes", 27839);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_parent", "elasticsearch_breakers_parent", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_parent_bytes", "elasticsearch_breakers_parent_bytes", 33602900175);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_request", "elasticsearch_breakers_request", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_breakers_request_bytes", "elasticsearch_breakers_request_bytes", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_completion_size_in_bytes", "elasticsearch_cluster_indices_completion_size_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_count", "elasticsearch_cluster_indices_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_docs_count", "elasticsearch_cluster_indices_docs_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_docs_deleted", "elasticsearch_cluster_indices_docs_deleted", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_fielddata_evictions", "elasticsearch_cluster_indices_fielddata_evictions", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_fielddata_memory_size_in_bytes", "elasticsearch_cluster_indices_fielddata_memory_size_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_cache_count", "elasticsearch_cluster_indices_query_cache_cache_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_cache_size", "elasticsearch_cluster_indices_query_cache_cache_size", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_evictions", "elasticsearch_cluster_indices_query_cache_evictions", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_hit_count", "elasticsearch_cluster_indices_query_cache_hit_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_memory_size_in_bytes", "elasticsearch_cluster_indices_query_cache_memory_size_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_miss_count", "elasticsearch_cluster_indices_query_cache_miss_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_query_cache_total_count", "elasticsearch_cluster_indices_query_cache_total_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_count", "elasticsearch_cluster_indices_segments_count", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_doc_values_memory_in_bytes", "elasticsearch_cluster_indices_segments_doc_values_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_fixed_bit_set_memory_in_bytes", "elasticsearch_cluster_indices_segments_fixed_bit_set_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_index_writer_memory_in_bytes", "elasticsearch_cluster_indices_segments_index_writer_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_max_unsafe_auto_id_timestamp", "elasticsearch_cluster_indices_segments_max_unsafe_auto_id_timestamp", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_memory_in_bytes", "elasticsearch_cluster_indices_segments_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_norms_memory_in_bytes", "elasticsearch_cluster_indices_segments_norms_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_points_memory_in_bytes", "elasticsearch_cluster_indices_segments_points_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_stored_fields_memory_in_bytes", "elasticsearch_cluster_indices_segments_stored_fields_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_terms_memory_in_bytes", "elasticsearch_cluster_indices_segments_terms_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_term_vectors_memory_in_bytes", "elasticsearch_cluster_indices_segments_term_vectors_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_segments_version_map_memory_in_bytes", "elasticsearch_cluster_indices_segments_version_map_memory_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_primaries_avg", "elasticsearch_cluster_indices_shards_index_primaries_avg", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_primaries_max", "elasticsearch_cluster_indices_shards_index_primaries_max", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_primaries_min", "elasticsearch_cluster_indices_shards_index_primaries_min", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_replication_avg", "elasticsearch_cluster_indices_shards_index_replication_avg", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_replication_max", "elasticsearch_cluster_indices_shards_index_replication_max", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_replication_min", "elasticsearch_cluster_indices_shards_index_replication_min", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_shards_avg", "elasticsearch_cluster_indices_shards_index_shards_avg", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_shards_max", "elasticsearch_cluster_indices_shards_index_shards_max", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_index_shards_min", "elasticsearch_cluster_indices_shards_index_shards_min", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_primaries", "elasticsearch_cluster_indices_shards_primaries", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_replication", "elasticsearch_cluster_indices_shards_replication", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_shards_total", "elasticsearch_cluster_indices_shards_total", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_indices_store_size_in_bytes", "elasticsearch_cluster_indices_store_size_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_coordinating_only", "elasticsearch_cluster_nodes_count_coordinating_only", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_data", "elasticsearch_cluster_nodes_count_data", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_ingest", "elasticsearch_cluster_nodes_count_ingest", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_master", "elasticsearch_cluster_nodes_count_master", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_total", "elasticsearch_cluster_nodes_count_total", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_count_voting_only", "elasticsearch_cluster_nodes_count_voting_only", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_discovery_types_zen", "elasticsearch_cluster_nodes_discovery_types_zen", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_fs_available_in_bytes", "elasticsearch_cluster_nodes_fs_available_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_fs_free_in_bytes", "elasticsearch_cluster_nodes_fs_free_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_fs_total_in_bytes", "elasticsearch_cluster_nodes_fs_total_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_jvm_max_uptime_in_millis", "elasticsearch_cluster_nodes_jvm_max_uptime_in_millis", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_jvm_mem_heap_max_in_bytes", "elasticsearch_cluster_nodes_jvm_mem_heap_max_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_jvm_mem_heap_used_in_bytes", "elasticsearch_cluster_nodes_jvm_mem_heap_used_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_jvm_threads", "elasticsearch_cluster_nodes_jvm_threads", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_network_types_http_types_security4", "elasticsearch_cluster_nodes_network_types_http_types_security4", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_network_types_transport_types_security4", "elasticsearch_cluster_nodes_network_types_transport_types_security4", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_allocated_processors", "elasticsearch_cluster_nodes_os_allocated_processors", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_available_processors", "elasticsearch_cluster_nodes_os_available_processors", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_mem_free_in_bytes", "elasticsearch_cluster_nodes_os_mem_free_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_mem_free_percent", "elasticsearch_cluster_nodes_os_mem_free_percent", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_mem_total_in_bytes", "elasticsearch_cluster_nodes_os_mem_total_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_mem_used_in_bytes", "elasticsearch_cluster_nodes_os_mem_used_in_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_os_mem_used_percent", "elasticsearch_cluster_nodes_os_mem_used_percent", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_process_cpu_percent", "elasticsearch_cluster_nodes_process_cpu_percent", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_process_open_file_descriptors_avg", "elasticsearch_cluster_nodes_process_open_file_descriptors_avg", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_process_open_file_descriptors_max", "elasticsearch_cluster_nodes_process_open_file_descriptors_max", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_nodes_process_open_file_descriptors_min", "elasticsearch_cluster_nodes_process_open_file_descriptors_min", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_cluster_status", "elasticsearch_cluster_status", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_cluster_timestamp", "elasticsearch_cluster_timestamp", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_delayed_unassigned_shards", "elasticsearch_delayed_unassigned_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_discovery_cluster_state_queue", "elasticsearch_discovery_cluster_state_queue", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_discovery_published_cluster_states", "elasticsearch_discovery_published_cluster_states", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_fs_io_stat_total", "elasticsearch_fs_io_stat_total", 35562);
    metric_test_run(CMP_GREATER, "elasticsearch_fs_total_bytes", "elasticsearch_fs_total_bytes", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_fs_path_total_bytes", "elasticsearch_fs_path_total_bytes", 63189069824);
    metric_test_run(CMP_GREATER, "elasticsearch_http", "elasticsearch_http", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_active_primary_shards", "elasticsearch_index_active_primary_shards", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_active_shards", "elasticsearch_index_active_shards", 3);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_initializing_shards", "elasticsearch_index_initializing_shards", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_index_number_of_replicas", "elasticsearch_index_number_of_replicas", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_number_of_shards", "elasticsearch_index_number_of_shards", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_relocating_shards", "elasticsearch_index_relocating_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_completion_bytes", "elasticsearch_indices_completion_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_docs", "elasticsearch_indices_docs", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_fielddata", "elasticsearch_indices_fielddata", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_fielddata_bytes", "elasticsearch_indices_fielddata_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_flush", "elasticsearch_indices_flush", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_get", "elasticsearch_indices_get", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_active", "elasticsearch_index_shard_active", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_active_shards", "elasticsearch_index_shard_active_shards", 3);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_initializing_shards", "elasticsearch_index_shard_initializing_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_relocating_shards", "elasticsearch_index_shard_relocating_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_status{status=\"green\"}", "elasticsearch_index_shard_status", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_status{status=\"yellow\"}", "elasticsearch_index_shard_status", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_status{status=\"red\"}", "elasticsearch_index_shard_status", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_shard_unassigned_shards", "elasticsearch_index_shard_unassigned_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_indexing", "elasticsearch_indices_indexing", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_merges", "elasticsearch_indices_merges", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_merges_bytes", "elasticsearch_indices_merges_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_query_cache", "elasticsearch_indices_query_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_query_cache_bytes", "elasticsearch_indices_query_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_recovery", "elasticsearch_indices_recovery", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_refresh", "elasticsearch_indices_refresh", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_request_cache", "elasticsearch_indices_request_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_request_cache_bytes", "elasticsearch_indices_request_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_search", "elasticsearch_indices_search", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_indices_segments", "elasticsearch_indices_segments", -92236854776001);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_segments_bytes", "elasticsearch_indices_segments_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_store_bytes", "elasticsearch_indices_store_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_status{status=\"green\"}", "elasticsearch_index_status", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_status{status=\"yellow\"}", "elasticsearch_index_status", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_status{status=\"red\"}", "elasticsearch_index_status", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_translog", "elasticsearch_indices_translog", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_translog_bytes", "elasticsearch_indices_translog_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_warmer", "elasticsearch_indices_warmer", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_index_unassigned_shards", "elasticsearch_index_unassigned_shards", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_ingest_pipeline_xpack_monitoring_2", "elasticsearch_ingest_pipeline_xpack_monitoring_2", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_ingest_pipeline_xpack_monitoring_6", "elasticsearch_ingest_pipeline_xpack_monitoring_6", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_ingest_pipeline_xpack_monitoring_7", "elasticsearch_ingest_pipeline_xpack_monitoring_7", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_ingest_total", "elasticsearch_ingest_total", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_initializing_shards", "elasticsearch_initializing_shards", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_jvm", "elasticsearch_jvm", 43656526450);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_buffer_pools_direct", "elasticsearch_jvm_buffer_pools_direct", 253);
    metric_test_run(CMP_GREATER, "elasticsearch_jvm_buffer_pools_direct_bytes", "elasticsearch_jvm_buffer_pools_direct_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_buffer_pools_mapped", "elasticsearch_jvm_buffer_pools_mapped", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_buffer_pools_mapped_bytes", "elasticsearch_jvm_buffer_pools_mapped_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_buffer_pools_mapped_non_volatile_memory", "elasticsearch_jvm_buffer_pools_mapped_non_volatile_memory", 2);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_gc_collectors{gc=\"young\",key=\"collection_count\"}", "elasticsearch_jvm_gc_collectors", 164890);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_mem_pools_bytes{pool=\"young\",key=\"used\"}", "elasticsearch_jvm_mem_pools_bytes", 12113149952);
    metric_test_run(CMP_GREATER, "elasticsearch_jvm_classes", "elasticsearch_jvm_classes", 488);
    metric_test_run(CMP_EQUAL, "elasticsearch_jvm_mem", "elasticsearch_jvm_mem", 39);
    metric_test_run(CMP_GREATER, "elasticsearch_jvm_mem_bytes", "elasticsearch_jvm_mem_bytes", 132529407);
    metric_test_run(CMP_GREATER, "elasticsearch_jvm_threads", "elasticsearch_jvm_threads", 243);
    metric_test_run(CMP_EQUAL, "elasticsearch_node_role{role=\"master\"}", "elasticsearch_node_role", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_disk_watermark_low_percent", "elasticsearch_disk_watermark_low_percent", 85);
    metric_test_run(CMP_EQUAL, "elasticsearch_disk_watermark_high_percent", "elasticsearch_disk_watermark_high_percent", 90);
    metric_test_run(CMP_EQUAL, "elasticsearch_disk_watermark_flood_stage_bytes", "elasticsearch_disk_watermark_flood_stage_bytes", 107374182400);
    metric_test_run(CMP_EQUAL, "elasticsearch_disk_threshold_enabled", "elasticsearch_disk_threshold_enabled", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_nodes_failed", "elasticsearch_nodes_failed", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_nodes_successful", "elasticsearch_nodes_successful", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_nodes_total", "elasticsearch_nodes_total", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_number_of_data_nodes", "elasticsearch_number_of_data_nodes", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_number_of_in_flight_fetch", "elasticsearch_number_of_in_flight_fetch", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_number_of_nodes", "elasticsearch_number_of_nodes", 1);
    metric_test_run(CMP_EQUAL, "elasticsearch_number_of_pending_tasks", "elasticsearch_number_of_pending_tasks", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_timed_out", "elasticsearch_timed_out", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_os_cgroup_cpu", "elasticsearch_os_cgroup_cpu", -2);
    metric_test_run(CMP_EQUAL, "elasticsearch_os_cgroup_cpuacct", "elasticsearch_os_cgroup_cpuacct", 74957665140927376);
    metric_test_run(CMP_GREATER, "elasticsearch_os_cpu_load_average", "elasticsearch_os_cpu_load_average", 1.2);
    metric_test_run(CMP_EQUAL, "elasticsearch_os_cpu", "elasticsearch_os_cpu", 1);
    metric_test_run(CMP_GREATER, "elasticsearch_os_mem", "elasticsearch_os_mem", 3);
    metric_test_run(CMP_GREATER, "elasticsearch_os_mem_bytes", "elasticsearch_os_mem_bytes", 4914302975);
    metric_test_run(CMP_EQUAL, "elasticsearch_os_swap_bytes", "elasticsearch_os_swap_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_completion_bytes", "elasticsearch_primaries_completion_bytes", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_docs", "elasticsearch_primaries_docs", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_fielddata", "elasticsearch_primaries_fielddata", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_fielddata_bytes", "elasticsearch_primaries_fielddata_bytes", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_flush", "elasticsearch_primaries_flush", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_get", "elasticsearch_primaries_get", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_indexing", "elasticsearch_primaries_indexing", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_indexing{key=\"is_throttled\"}", "elasticsearch_primaries_indexing", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_indexing{key=\"is_throttled\"}", "elasticsearch_indices_indexing", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_indexing_pressure_memory_current_bytes{key=\"all\"}", "elasticsearch_indexing_pressure_memory_current_bytes", 100);
    metric_test_run(CMP_EQUAL, "elasticsearch_search_backpressure_search_task{key=\"cancellation_count\"}", "elasticsearch_search_backpressure_search_task", 2);
    metric_test_run(CMP_EQUAL, "elasticsearch_search_backpressure_search_task_cancellation_stats{key=\"cancellation_count\"}", "elasticsearch_search_backpressure_search_task_cancellation_stats", 5);
    metric_test_run(CMP_EQUAL, "elasticsearch_search_backpressure_search_shard_task_cancellation_stats{key=\"cancellation_count\"}", "elasticsearch_search_backpressure_search_shard_task_cancellation_stats", 7);
    metric_test_run(CMP_EQUAL, "elasticsearch_indices_segments_segment_replication{key=\"max_bytes_behind\"}", "elasticsearch_indices_segments_segment_replication", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_segments_segment_replication{key=\"max_bytes_behind\"}", "elasticsearch_primaries_segments_segment_replication", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_segments_segment_replication{key=\"max_bytes_behind\"}", "elasticsearch_total_segments_segment_replication", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_plugin_custom{key=\"threads\"}", "elasticsearch_thread_pool_plugin_custom", 1);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_merges", "elasticsearch_primaries_merges", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_merges_bytes", "elasticsearch_primaries_merges_bytes", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_query_cache", "elasticsearch_primaries_query_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_query_cache_bytes", "elasticsearch_primaries_query_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_recovery", "elasticsearch_primaries_recovery", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_refresh", "elasticsearch_primaries_refresh", -2);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_request_cache", "elasticsearch_primaries_request_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_request_cache_bytes", "elasticsearch_primaries_request_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_search", "elasticsearch_primaries_search", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_segments", "elasticsearch_primaries_segments", -2);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_segments_bytes", "elasticsearch_primaries_segments_bytes", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_primaries_store_bytes", "elasticsearch_primaries_store_bytes", 14178662);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_translog", "elasticsearch_primaries_translog", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_translog_bytes", "elasticsearch_primaries_translog_bytes", 54);
    metric_test_run(CMP_GREATER, "elasticsearch_primaries_warmer", "elasticsearch_primaries_warmer", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_process", "elasticsearch_process", 1028);
    metric_test_run(CMP_GREATER, "elasticsearch_process_cpu", "elasticsearch_process_cpu", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_process_mem_bytes", "elasticsearch_process_mem_bytes", 111763275776);
    metric_test_run(CMP_EQUAL, "elasticsearch_relocating_shards", "elasticsearch_relocating_shards", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_script", "elasticsearch_script", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_settings_index_blocks_read_only_allow_delete", "elasticsearch_settings_index_blocks_read_only_allow_delete", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_settings_index_blocks_write", "elasticsearch_settings_index_blocks_write", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_settings_index_mapper_dynamic", "elasticsearch_settings_index_mapper_dynamic", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_settings_index_version_created", "elasticsearch_settings_index_version_created", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_settings_index_version_upgraded", "elasticsearch_settings_index_version_upgraded", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_shards_failed", "elasticsearch_shards_failed", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_shards_successful", "elasticsearch_shards_successful", 19);
    metric_test_run(CMP_EQUAL, "elasticsearch_shards_total", "elasticsearch_shards_total", 19);
    metric_test_run(CMP_EQUAL, "elasticsearch_task_max_waiting_in_queue_millis", "elasticsearch_task_max_waiting_in_queue_millis", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_analyze", "elasticsearch_thread_pool_analyze", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_ccr", "elasticsearch_thread_pool_ccr", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_data_frame_indexing", "elasticsearch_thread_pool_data_frame_indexing", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_fetch_shard_started", "elasticsearch_thread_pool_fetch_shard_started", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_fetch_shard_store", "elasticsearch_thread_pool_fetch_shard_store", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_flush", "elasticsearch_thread_pool_flush", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_force_merge", "elasticsearch_thread_pool_force_merge", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_thread_pool_generic", "elasticsearch_thread_pool_generic", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_get", "elasticsearch_thread_pool_get", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_listener", "elasticsearch_thread_pool_listener", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_thread_pool_management", "elasticsearch_thread_pool_management", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_ml_datafeed", "elasticsearch_thread_pool_ml_datafeed", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_ml_job_comms", "elasticsearch_thread_pool_ml_job_comms", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_ml_utility", "elasticsearch_thread_pool_ml_utility", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_refresh", "elasticsearch_thread_pool_refresh", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_rollup_indexing", "elasticsearch_thread_pool_rollup_indexing", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_thread_pool_search", "elasticsearch_thread_pool_search", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_search_throttled", "elasticsearch_thread_pool_search_throttled", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_security_token_key", "elasticsearch_thread_pool_security_token_key", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_snapshot", "elasticsearch_thread_pool_snapshot", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_warmer", "elasticsearch_thread_pool_warmer", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_watcher", "elasticsearch_thread_pool_watcher", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_thread_pool_write", "elasticsearch_thread_pool_write", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_completion_bytes", "elasticsearch_total_completion_bytes", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_total_docs", "elasticsearch_total_docs", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_fielddata", "elasticsearch_total_fielddata", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_fielddata_bytes", "elasticsearch_total_fielddata_bytes", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_total_flush", "elasticsearch_total_flush", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_get", "elasticsearch_total_get", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_total_indexing", "elasticsearch_total_indexing", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_total_merges", "elasticsearch_total_merges", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_total_merges_bytes", "elasticsearch_total_merges_bytes", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_query_cache", "elasticsearch_total_query_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_query_cache_bytes", "elasticsearch_total_query_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_recovery", "elasticsearch_total_recovery", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_total_refresh", "elasticsearch_total_refresh", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_request_cache", "elasticsearch_total_request_cache", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_request_cache_bytes", "elasticsearch_total_request_cache_bytes", 0);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_search", "elasticsearch_total_search", 0);
    metric_test_run(CMP_GREATER, "elasticsearch_total_segments", "elasticsearch_total_segments", -2);
    metric_test_run(CMP_GREATER, "elasticsearch_total_segments_bytes", "elasticsearch_total_segments_bytes", -1);
    metric_test_run(CMP_EQUAL, "elasticsearch_total_store_bytes", "elasticsearch_total_store_bytes", 45251826);
    metric_test_run(CMP_GREATER, "elasticsearch_total_translog", "elasticsearch_total_translog", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_total_translog_bytes", "elasticsearch_total_translog_bytes", 164);
    metric_test_run(CMP_GREATER, "elasticsearch_total_warmer", "elasticsearch_total_warmer", -1);
    metric_test_run(CMP_GREATER, "elasticsearch_transport", "elasticsearch_transport", 177);
    metric_test_run(CMP_GREATER, "elasticsearch_transport_bytes", "elasticsearch_transport_bytes", 67317858381796);
    metric_test_run(CMP_EQUAL, "elasticsearch_unassigned_shards", "elasticsearch_unassigned_shards", 0);

es_path_done:
    free(nodes_json_path);
}

void api_test_parser_dummy_consul_hadoop()
{
    context_arg *carg = calloc(1, sizeof(*carg));

    /* dummy parser handler + parser_push */
    dummy_handler("abc", 3, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    dummy_parser_push();
    aggregate_context *dctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "dummy", tommy_strhash_u32(0, "dummy"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "dummy", dctx->handler[0].key);
    aggregate_context *drm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "dummy", tommy_strhash_u32(0, "dummy"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, drm);
    free(drm->handler);
    free(drm->key);
    free(drm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;

    /* consul parser: labels + non-labels + invalid json branch */
    char *consul_ok =
        "{\"Gauges\":[{\"Name\":\"runtime.alloc_bytes\",\"Value\":11,\"Labels\":{\"host\":\"n1\"}}],"
        "\"Counters\":[{\"Name\":\"http.req\",\"Sum\":7}],"
        "\"Samples\":[{\"Name\":\"raft.apply\",\"Sum\":2}]}";
    carg->parser_status = 0;
    consul_handler(consul_ok, strlen(consul_ok), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "consul_runtime_alloc_bytes{host=\"n1\"}", "consul_runtime_alloc_bytes", 11);
    metric_test_run(CMP_EQUAL, "consul_http_req_total", "consul_http_req_total", 7);
    metric_test_run(CMP_GREATER, "consul_raft_apply", "consul_raft_apply", 0);

    carg->parser_status = 0;
    consul_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    /* hadoop parser: integer + real + modelerType label + invalid json */
    char *hadoop_ok =
        "{\"beans\":["
        "{\"modelerType\":\"NameNode\",\"Threads\":5,\"CpuLoad\":1.5},"
        "{\"HeapUsed\":10}"
        "]}";
    carg->parser_status = 0;
    hadoop_handler(hadoop_ok, strlen(hadoop_ok), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "hadoop_threads{modeler_type=\"NameNode\"}", "hadoop_threads", 5);
    metric_test_run(CMP_EQUAL, "hadoop_heapused", "hadoop_heapused", 10);

    carg->parser_status = 0;
    hadoop_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
}

void api_test_parser_auditd_gdnsd()
{
    context_arg *carg = calloc(1, sizeof(*carg));

    char *audit_msg = "type=SYSCALL msg=audit(1.1:2): success=yes auid=1000 uid=1000 gid=1000 exe=\"/usr/bin/bash\" key=\"k1\"\n";
    auditd_handler(audit_msg, strlen(audit_msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "auditd_events_total", "auditd_events_total", 1);

    char *audit_more = "type=SYSCALL success=yes auid=1000 uid=1000 gid=1000 exe=\"/usr/bin/bash\" key=\"k1\"\n\n\n";
    auditd_handler(audit_more, strlen(audit_more), carg);
    metric_test_run(CMP_EQUAL, "auditd_events_total", "auditd_events_total", 2);

    char *audit_spaces = "type=EXECVE success=yes exe=\"/usr/bin/node /app/server.js\" key=(null)\n";
    auditd_handler(audit_spaces, strlen(audit_spaces), carg);

    /* gdnsd handler expects 8-byte header prefix and JSON payload afterwards. */
    carg->pquery = calloc(1, sizeof(void*));
    carg->pquery[0] = strdup(".k");
    carg->pquery_size = 1;
    carg->parser_status = 0;
    gdnsd_handler("12345678{\"k\":1}", strlen("12345678{\"k\":1}"), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    string *gm = gdnsd_mesg(hi, NULL, NULL, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gm);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 8, gm->l);
    string_free(gm);
    free(hi);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    gdnsd_parser_push();
    aggregate_context *gctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "gdnsd", tommy_strhash_u32(0, "gdnsd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gctx);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "gdnsd", gctx->handler[0].key);
    aggregate_context *grm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "gdnsd", tommy_strhash_u32(0, "gdnsd"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, grm);
    free(grm->handler);
    free(grm->key);
    free(grm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_eventstore_and_opentsdb()
{
    context_arg *carg = calloc(1, sizeof(*carg));

    /* opentsdb: valid and invalid JSON branches */
    char *opentsdb_ok = "[{\"metric\":\"requests\",\"value\":\"42\"}]";
    carg->parser_status = 0;
    opentsdb_handler(opentsdb_ok, strlen(opentsdb_ok), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "opentsdb_requests", "opentsdb_requests", 42);

    carg->parser_status = 0;
    opentsdb_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    /* eventstore handlers on invalid JSON should not crash and keep status at 0 */
    carg->parser_status = 0;
    eventstore_stats_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    carg->parser_status = 0;
    eventstore_projections_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    carg->parser_status = 0;
    eventstore_info_handler("{", 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);

    opentsdb_parser_push();
    aggregate_context *octx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "opentsdb", tommy_strhash_u32(0, "opentsdb"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, octx);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "opentsdb", octx->handler[0].key);

    eventstore_parser_push();
    aggregate_context *ectx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "eventstore", tommy_strhash_u32(0, "eventstore"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ectx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, ectx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "eventstore_stats", ectx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "eventstore_projections", ectx->handler[1].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "eventstore_info", ectx->handler[2].key);

    /* add two more low-risk registration checks */
    consul_parser_push();
    aggregate_context *cctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "consul", tommy_strhash_u32(0, "consul"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "consul", cctx->handler[0].key);

    hadoop_parser_push();
    aggregate_context *hctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "hadoop", tommy_strhash_u32(0, "hadoop"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, hctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hadoop", hctx->handler[0].key);

    aggregate_context *rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "opentsdb", tommy_strhash_u32(0, "opentsdb"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "eventstore", tommy_strhash_u32(0, "eventstore"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "consul", tommy_strhash_u32(0, "consul"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "hadoop", tommy_strhash_u32(0, "hadoop"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_tftp_and_gearmand()
{
    context_arg *carg = calloc(1, sizeof(*carg));

    char tftp_query[] = "\0\1sendfile.txt\0octet\0";
    carg->mesg = tftp_query;
    /* sizeof includes the C string terminator; RRQ wire size excludes it. */
    carg->mesg_len = sizeof(tftp_query) - 1;
    char tftp_reply[] = {0, 3, 0, 1, 'O', 'K', 0};
    tftp_handler(tftp_reply, sizeof(tftp_reply), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "tftp_file_exists{name=\"sendfile.txt\"}", "tftp_file_exists", 1);

    char *gearmand_msg = "fnA\t1\t2\t3\n.\n";
    carg->parser_status = 0;
    gearmand_handler(gearmand_msg, strlen(gearmand_msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 1);
    metric_test_run(CMP_GREATER, "gearmand_server_running", "gearmand_server_running", 0);
    metric_test_run(CMP_EQUAL, "gearmand_server_available_workers", "gearmand_server_available_workers", 3);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, gearmand_validator(carg, gearmand_msg, strlen(gearmand_msg)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, gearmand_validator(carg, "fnA\t1\t2\t3\n", strlen("fnA\t1\t2\t3\n")));

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    tftp_parser_push();
    gearmand_parser_push();
    aggregate_context *tctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "tftp", tommy_strhash_u32(0, "tftp"));
    aggregate_context *gctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "gearmand", tommy_strhash_u32(0, "gearmand"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tctx);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, gctx);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tftp", tctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "gearmand", gctx->handler[0].key);

    /* tftp_mesg must preserve leading opcode NUL and filename/mode NULs end-to-end. */
    {
        host_aggregator_info hi;
        string *rrq;
        const char expect[] = "\0\1sendfile.txt\0octet\0";
        size_t expect_len = sizeof(expect) - 1;
        memset(&hi, 0, sizeof(hi));
        hi.query = "sendfile.txt";
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tctx->handler[0].mesg_func);
        rrq = tctx->handler[0].mesg_func(&hi, NULL, NULL, NULL);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rrq);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)expect_len, (int)rrq->l);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rrq->l > strlen(rrq->s));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(rrq->s, expect, expect_len));
        /* Length must survive aconf_mesg_set → request_buffer (transmission size). */
        {
            context_arg *wire = calloc(1, sizeof(*wire));
            char *owned = malloc(rrq->l + 1);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wire);
            assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, owned);
            memcpy(owned, rrq->s, rrq->l);
            owned[rrq->l] = 0;
            aconf_mesg_set(wire, owned, rrq->l);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)rrq->l, (int)wire->mesg_len);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)rrq->l, (int)wire->request_buffer.len);
            assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
                memcmp(wire->request_buffer.base, expect, expect_len));
            carg_free(wire);
        }
        string_free(rrq);
    }

    aggregate_context *rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "tftp", tommy_strhash_u32(0, "tftp"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "gearmand", tommy_strhash_u32(0, "gearmand"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);

    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
    free(carg);
}

void api_test_parser_gearmand_bounds()
{
    context_arg *carg;
    char *wire;
    static const char gearmand_trailing_garbage[] = "foo\t1\t2\t3\nZZZZ\n.\n";
    static const char gearmand_no_terminator[] = "foo\t1\t2\t3\nZZZZ\n";
    static const char gearmand_short_row[] = "fnA\t1\n.\n";
    static const char gearmand_one_char_fn[] = "x\t4\t5\t6\n.\n";
    static const char gearmand_terminator_only[] = ".\n";
    static const char gearmand_two_fn[] = "fnA\t1\t2\t3\nfnB\t4\t5\t6\n.\n";

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 17, (int)sizeof(gearmand_trailing_garbage) - 1);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    wire = malloc(17);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wire);
    memcpy(wire, gearmand_trailing_garbage, 17);
    gearmand_handler(wire, 17, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 1);
    metric_test_run(CMP_EQUAL, "gearmand_server_running", "gearmand_server_running", 2);
    metric_test_run(CMP_EQUAL, "gearmand_server_available_workers", "gearmand_server_available_workers", 3);
    metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"foo\"}", "gearmand_jobs", 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, gearmand_validator(carg, wire, 17));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, gearmand_validator(carg, NULL, 17));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, gearmand_validator(carg, wire, 2));
    free(wire);
    carg_free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        gearmand_validator(carg, (char *)gearmand_no_terminator, sizeof(gearmand_no_terminator) - 1));
    free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    gearmand_handler((char *)gearmand_short_row, sizeof(gearmand_short_row) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"fnA\"}", "gearmand_jobs", 1);
    metric_test_run(CMP_EQUAL, "gearmand_running{function=\"fnA\"}", "gearmand_running", 0);
    metric_test_run(CMP_EQUAL, "gearmand_available_workers{function=\"fnA\"}", "gearmand_available_workers", 0);
    carg_free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    gearmand_handler((char *)gearmand_one_char_fn, sizeof(gearmand_one_char_fn) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"x\"}", "gearmand_jobs", 4);
    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 4);
    metric_test_run(CMP_EQUAL, "gearmand_server_running", "gearmand_server_running", 5);
    metric_test_run(CMP_EQUAL, "gearmand_server_available_workers", "gearmand_server_available_workers", 6);
    carg_free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    gearmand_handler((char *)gearmand_terminator_only, sizeof(gearmand_terminator_only) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 0);
    metric_test_run(CMP_EQUAL, "gearmand_server_running", "gearmand_server_running", 0);
    metric_test_run(CMP_EQUAL, "gearmand_server_available_workers", "gearmand_server_available_workers", 0);
    gearmand_handler((char *)gearmand_terminator_only, 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    carg_free(carg);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    gearmand_handler((char *)gearmand_two_fn, sizeof(gearmand_two_fn) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"fnA\"}", "gearmand_jobs", 1);
    metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"fnB\"}", "gearmand_jobs", 4);
    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 5);
    metric_test_run(CMP_EQUAL, "gearmand_server_running", "gearmand_server_running", 7);
    metric_test_run(CMP_EQUAL, "gearmand_server_available_workers", "gearmand_server_available_workers", 9);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        gearmand_validator(carg, (char *)gearmand_two_fn, sizeof(gearmand_two_fn) - 1));
    carg_free(carg);

    {
        static const char gearmand_eof_partial_name[] = "foo\t1\t2\t3\nABCD";
        size_t len = sizeof(gearmand_eof_partial_name) - 1;

        carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        wire = malloc(len);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wire);
        memcpy(wire, gearmand_eof_partial_name, len);
        gearmand_handler(wire, len, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"foo\"}", "gearmand_jobs", 1);
        metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 1);
        free(wire);
        carg_free(carg);
    }

    {
        static const char gearmand_post_dot_junk[] = "foo\t1\t2\t3\n.\nZZZZ";
        size_t len = sizeof(gearmand_post_dot_junk) - 1;

        carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        wire = malloc(len);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wire);
        memcpy(wire, gearmand_post_dot_junk, len);
        gearmand_handler(wire, len, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        metric_test_run(CMP_EQUAL, "gearmand_jobs{function=\"foo\"}", "gearmand_jobs", 1);
        metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 1);
        free(wire);
        carg_free(carg);
    }

    {
        static const char gearmand_tail_only[] = "WWWWXXXXYYYYZZZZ";
        size_t len = sizeof(gearmand_tail_only) - 1;

        carg = calloc(1, sizeof(*carg));
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        wire = malloc(len);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, wire);
        memcpy(wire, gearmand_tail_only, len);
        gearmand_handler(wire, len, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        free(wire);
        carg_free(carg);
    }

#if defined(__APPLE__) || defined(__linux__)
    {
        static const char gearmand_guard_payload[] = "foo\t1\t2\t3\nZZZZ\n.\n";
        long psz = sysconf(_SC_PAGESIZE);
        size_t len = sizeof(gearmand_guard_payload) - 1;
        void *map;
        char *payload;

        if (psz > 0 && (size_t)psz >= len)
        {
            map = mmap(NULL, (size_t)psz * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
            if (map != MAP_FAILED)
            {
                payload = (char *)map + (size_t)psz - len;
                memcpy(payload, gearmand_guard_payload, len);
                if (mprotect((char *)map + psz, (size_t)psz, PROT_NONE) == 0)
                {
                    carg = calloc(1, sizeof(*carg));
                    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
                    gearmand_handler(payload, len, carg);
                    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
                    metric_test_run(CMP_EQUAL, "gearmand_server_jobs", "gearmand_server_jobs", 1);
                    carg_free(carg);
                }
                munmap(map, (size_t)psz * 2);
            }
        }
    }
#endif
}

void api_test_parser_riak_and_json()
{
    context_arg *carg = calloc(1, sizeof(*carg));

    carg->pquery = calloc(1, sizeof(void*));
    carg->pquery[0] = strdup(".v");
    carg->pquery_size = 1;
    riak_handler("{\"v\":1}", strlen("{\"v\":1}"), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    free(carg->pquery[0]);
    free(carg->pquery);
    carg->pquery = calloc(1, sizeof(void*));
    carg->pquery[0] = strdup(".x");
    carg->pquery_size = 1;
    carg->parser_status = 0;
    json_handler("{\"x\":2}", strlen("{\"x\":2}"), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);
    riak_parser_push();
    json_parser_push();
    json_query_push();

    aggregate_context *rctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "riak", tommy_strhash_u32(0, "riak"));
    aggregate_context *jctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "jsonparse", tommy_strhash_u32(0, "jsonparse"));
    aggregate_context *jqctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "json_query", tommy_strhash_u32(0, "json_query"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rctx);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jctx);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, jqctx);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "riak", rctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jsonparse", jctx->handler[0].key);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "json_query", jqctx->handler[0].key);

    aggregate_context *rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "riak", tommy_strhash_u32(0, "riak"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler); free(rm->key); free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "jsonparse", tommy_strhash_u32(0, "jsonparse"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler); free(rm->key); free(rm);
    rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "json_query", tommy_strhash_u32(0, "json_query"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler); free(rm->key); free(rm);

    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_parser_mongodb_push_and_data()
{
    alligator_ht *saved_ctx = ac->aggregate_ctx;
    ac->aggregate_ctx = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregate_ctx);

    mongodb_parser_push();
    aggregate_context *mctx = alligator_ht_search(ac->aggregate_ctx, actx_compare, "mongodb", tommy_strhash_u32(0, "mongodb"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mctx);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, mctx->handlers);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "mongodb", mctx->handler[0].key);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mctx->data_func);

    host_aggregator_info *hi = calloc(1, sizeof(*hi));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
    json_t *obj = json_object();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, obj);
    json_object_set_new(obj, "ok", json_integer(1));

    char *dump = mctx->data_func(hi, NULL, obj);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dump);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(dump, "\"ok\"") != NULL);
    free(dump);
    json_decref(obj);
    free(hi);

    aggregate_context *rm = alligator_ht_remove(ac->aggregate_ctx, actx_compare, "mongodb", tommy_strhash_u32(0, "mongodb"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, rm);
    free(rm->handler);
    free(rm->key);
    free(rm);
    alligator_ht_done(ac->aggregate_ctx);
    free(ac->aggregate_ctx);
    ac->aggregate_ctx = saved_ctx;
}

void api_test_openmetrics_help_type_ordering()
{
    char *msg =
        "# HELP ut_order_metric_total test help text\n"
        "# TYPE ut_order_metric_total counter\n"
        "ut_order_metric_total 1\n"
        "ut_order_metric_total{state=\"ok\"} 2\n"
        "ut_order_fallback_metric 5\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    multicollector(NULL, msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(1024);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    char *help_counter = strstr(out->s, "# HELP ut_order_metric_total test help text\n");
    char *type_counter = strstr(out->s, "# TYPE ut_order_metric_total counter\n");
    char *sample_counter = strstr(out->s, "\nut_order_metric_total ");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, help_counter);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, type_counter);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sample_counter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, help_counter < type_counter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, type_counter < sample_counter);

    char *help_fallback = strstr(out->s, "# HELP ut_order_fallback_metric ut_order_fallback_metric\n");
    char *type_fallback = strstr(out->s, "# TYPE ut_order_fallback_metric unknown\n");
    char *sample_fallback = strstr(out->s, "\nut_order_fallback_metric ");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, help_fallback);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, type_fallback);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, sample_fallback);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, help_fallback < type_fallback);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, type_fallback < sample_fallback);
    /* Value may be serialized as int or float depending on parser storage. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sample_fallback[strlen("\nut_order_fallback_metric ")] == '5');

    string_free(out);
}

void api_test_openmetrics_type_suffix_and_normalization()
{
    char *msg =
        "# HELP ut_hist histogram help\n"
        "# TYPE ut_hist histogram\n"
        "ut_hist_bucket{le=\"1\"} 1\n"
        "ut_hist_sum 2\n"
        "ut_hist_count 3\n"
        "# TYPE ut_summary summary\n"
        "ut_summary_sum 4\n"
        "ut_summary_count 5\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    multicollector(NULL, msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(2048);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    /* One TYPE line per histogram/summary family. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE ut_hist histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE ut_hist_bucket histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE ut_hist_sum histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE ut_hist_count histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "ut_hist_bucket{le=\"1\"}") != NULL);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE ut_summary summary\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE ut_summary_sum summary\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE ut_summary_count summary\n") != NULL);

    string_free(out);
}

void api_test_prometheus_invalid_names_not_merged()
{
    /* Invalid Prometheus names must be rejected, not rewritten into another
       series (a-b / a.b must never silently become a_b). */
    char *msg =
        "a-b 1\n"
        "a.b 2\n"
        "a_b 3\n"
        "# TYPE a-b counter\n"
        "# HELP a-b invalid help\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    multicollector(NULL, msg, strlen(msg), carg);
    free(carg);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "a_b 3\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "a_b 1") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "a_b 2") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE a_b counter") != NULL);

    string_free(out);
}

void api_test_openmetrics_histogram_type_on_components()
{
    char *msg =
        "# HELP widget_oauth_login_time_bucket widget_oauth_login_time_bucket\n"
        "# TYPE widget_oauth_login_time_bucket histogram\n"
        "widget_oauth_login_time_bucket{le=\"1\"} 1\n"
        "# HELP widget_oauth_login_time_sum widget_oauth_login_time_sum\n"
        "# TYPE widget_oauth_login_time_sum histogram\n"
        "widget_oauth_login_time_sum 38.063\n"
        "# HELP widget_oauth_login_time_count widget_oauth_login_time_count\n"
        "# TYPE widget_oauth_login_time_count histogram\n"
        "widget_oauth_login_time_count 1\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    multicollector(NULL, msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE widget_oauth_login_time histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE widget_oauth_login_time_bucket histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE widget_oauth_login_time_sum histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "# TYPE widget_oauth_login_time_count histogram\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "widget_oauth_login_time_bucket{le=\"1\"}") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "widget_oauth_login_time_sum ") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "widget_oauth_login_time_count ") != NULL);

    string_free(out);
}

void api_test_openmetrics_metadata_overwrite()
{
    char *msg1 =
        "# HELP ut_overwrite_metric first help\n"
        "# TYPE ut_overwrite_metric gauge\n"
        "ut_overwrite_metric 1\n";
    char *msg2 =
        "# HELP ut_overwrite_metric second help\n"
        "# TYPE ut_overwrite_metric counter\n"
        "ut_overwrite_metric 2\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    multicollector(NULL, msg1, strlen(msg1), carg);
    multicollector(NULL, msg2, strlen(msg2), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(1024);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# HELP ut_overwrite_metric second help\n") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "# TYPE ut_overwrite_metric counter\n") != NULL);

    string_free(out);
}

void api_test_multicollector_mixed_formats()
{
    char *msg =
        "# HELP ut_gauge_metric A gauge\n"
        "# TYPE ut_gauge_metric gauge\n"
        "ut_gauge_metric{host=\"a\"} 1.5\n"
        "ut_counter_plain 2\n"
        "app.requests:1|c\n"
        "app.latency:200|ms\n"
        "# TYPE ut_summary_m summary\n"
        "ut_summary_m{quantile=\"0.5\"} 0.42\n"
        "ut_summary_m_sum 10\n"
        "ut_summary_m_count 20\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    multicollector(NULL, msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "ut_gauge_metric") != NULL);
    string_free(out);
}

#define PG_UT_TYPE_COUNTER 0
#define PG_UT_TYPE_GAUGE 1
#define PG_UT_TYPE_SUMMARY 2
#define PG_UT_TYPE_UNTYPED 3
#define PG_UT_TYPE_HISTOGRAM 4
#define PG_UT_TYPE_GAUGE_HISTOGRAM 5

static void pg_ut_put_string(string *dst, uint32_t field, const char *value)
{
	pbwire_write_tag(dst, field, 2);
	pbwire_write_len(dst, (char *)value, strlen(value));
}

static void pg_ut_put_double(string *dst, uint32_t field, double value)
{
	uint64_t raw = 0;
	memcpy(&raw, &value, sizeof(raw));
	pbwire_write_field_fixed64(dst, field, raw);
}

static void pg_ut_put_uint(string *dst, uint32_t field, uint64_t value)
{
	pbwire_write_tag(dst, field, 0);
	pbwire_write_varint(dst, value);
}

static string *pg_ut_family(const char *name, const char *help, uint32_t type)
{
	string *family = string_init(256);
	pg_ut_put_string(family, 1, name);
	if (help)
		pg_ut_put_string(family, 2, help);
	pg_ut_put_uint(family, 3, type);
	return family;
}

static string *pg_ut_metric(void)
{
	return string_init(256);
}

static void pg_ut_add_label(string *metric, const char *name, const char *value)
{
	string *pair = string_init(64);
	pg_ut_put_string(pair, 1, name);
	pg_ut_put_string(pair, 2, value);
	pbwire_write_field_lenmsg(metric, 1, pair);
	string_free(pair);
}

static void pg_ut_add_label_bytes(string *metric, const char *name, const char *value, size_t value_len)
{
	string *pair = string_init(64 + value_len);
	pg_ut_put_string(pair, 1, name);
	pbwire_write_tag(pair, 2, 2);
	pbwire_write_len(pair, (char *)value, value_len);
	pbwire_write_field_lenmsg(metric, 1, pair);
	string_free(pair);
}

static void pg_ut_add_value(string *metric, uint32_t field, double value)
{
	string *msg = string_init(32);
	pg_ut_put_double(msg, 1, value);
	pbwire_write_field_lenmsg(metric, field, msg);
	string_free(msg);
}

static void pg_ut_add_summary(string *metric, uint64_t count, double sum,
	const double *quantiles, const double *values, size_t quantiles_count)
{
	string *summary = string_init(256);
	pg_ut_put_uint(summary, 1, count);
	pg_ut_put_double(summary, 2, sum);
	for (size_t i = 0; i < quantiles_count; ++i)
	{
		string *quantile = string_init(32);
		pg_ut_put_double(quantile, 1, quantiles[i]);
		pg_ut_put_double(quantile, 2, values[i]);
		pbwire_write_field_lenmsg(summary, 3, quantile);
		string_free(quantile);
	}
	pbwire_write_field_lenmsg(metric, 4, summary);
	string_free(summary);
}

static void pg_ut_add_histogram(string *metric, uint64_t count, double sum,
	const uint64_t *counts, const double *bounds, size_t buckets_count)
{
	string *histogram = string_init(256);
	pg_ut_put_uint(histogram, 1, count);
	pg_ut_put_double(histogram, 2, sum);
	for (size_t i = 0; i < buckets_count; ++i)
	{
		string *bucket = string_init(32);
		pg_ut_put_uint(bucket, 1, counts[i]);
		pg_ut_put_double(bucket, 2, bounds[i]);
		pbwire_write_field_lenmsg(histogram, 3, bucket);
		string_free(bucket);
	}
	pbwire_write_field_lenmsg(metric, 7, histogram);
	string_free(histogram);
}

static void pg_ut_add_metric(string *family, string *metric)
{
	pbwire_write_field_lenmsg(family, 4, metric);
}

static void pg_ut_add_family(string *stream, string *family)
{
	pbwire_write_varint(stream, family->l);
	string_cat(stream, family->s, family->l);
}

static void pg_ut_push(string *stream, const char *headers, const char *uri, context_arg *carg)
{
	http_reply_data hd = {0};
	hd.method = HTTP_METHOD_POST;
	hd.headers = (char *)headers;
	hd.headers_size = headers ? strlen(headers) : 0;
	hd.uri = (char *)uri;
	hd.uri_size = uri ? strlen(uri) : 0;
	hd.body = stream ? stream->s : NULL;
	hd.body_size = stream ? stream->l : 0;
	multicollector(&hd, NULL, 0, carg);
}

void api_test_pushgateway_proto_body_format()
{
	const char *full = "POST /metrics/job/x HTTP/1.1\r\nHost: example\r\n"
		"Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n"
		"Content-Length: 5\r\n\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_DELIM,
		pushgateway_body_format(full, strlen(full)));

	const char *reordered = "Content-Type: Application/X-Protobuf; encoding=\"delimited\"; proto=\"io.prometheus.client.MetricFamily\"\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_DELIM,
		pushgateway_body_format(reordered, strlen(reordered)));

	const char *no_encoding = "Content-Type: application/x-protobuf\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_DELIM,
		pushgateway_body_format(no_encoding, strlen(no_encoding)));

	const char *text_encoding = "Content-Type: application/vnd.google.protobuf; encoding=text\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_UNSUPPORTED,
		pushgateway_body_format(text_encoding, strlen(text_encoding)));

	const char *compact_encoding = "Content-Type: application/x-protobuf; encoding=compact-text\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_UNSUPPORTED,
		pushgateway_body_format(compact_encoding, strlen(compact_encoding)));

	const char *openmetrics = "Content-Type: application/openmetrics-text; version=2.0.0; charset=utf-8\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(openmetrics, strlen(openmetrics)));

	const char *plain = "Content-Type: text/plain\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(plain, strlen(plain)));

	const char *other_proto = "Content-Type: application/x-protobuf; proto=example.Other\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(other_proto, strlen(other_proto)));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(NULL, 0));
}

void api_test_pushgateway_proto_gauge_url_labels()
{
	string *family = pg_ut_family("ut_pgpb_gauge", "gauge help", PG_UT_TYPE_GAUGE);
	string *metric = pg_ut_metric();
	pg_ut_add_label(metric, "env", "prod");
	pg_ut_add_value(metric, 2, 1.5);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_url_job/instance/ut_pgpb_url_inst", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_gauge"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "job=\"ut_pgpb_url_job\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "instance=\"ut_pgpb_url_inst\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "env=\"prod\""));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_counter_untyped()
{
	string *counter = pg_ut_family("ut_pgpb_counter", "counter help", PG_UT_TYPE_COUNTER);
	string *counter_metric = pg_ut_metric();
	pg_ut_add_value(counter_metric, 3, 42);
	pg_ut_add_metric(counter, counter_metric);

	string *untyped = pg_ut_family("ut_pgpb_untyped", NULL, PG_UT_TYPE_UNTYPED);
	string *untyped_metric = pg_ut_metric();
	pg_ut_add_value(untyped_metric, 5, 7);
	pg_ut_add_metric(untyped, untyped_metric);

	string *stream = string_init(512);
	pg_ut_add_family(stream, counter);
	pg_ut_add_family(stream, untyped);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	carg->metric_aggregation = 1;
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_counter_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# TYPE ut_pgpb_counter counter\n"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_counter"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_untyped"));

	string_free(out);
	string_free(stream);
	string_free(counter);
	string_free(counter_metric);
	string_free(untyped);
	string_free(untyped_metric);
	free(carg);
}

void api_test_pushgateway_proto_counter_accumulates()
{
	string *family = pg_ut_family("ut_pgpb_acc_counter", NULL, PG_UT_TYPE_COUNTER);
	string *metric = pg_ut_metric();
	pg_ut_add_value(metric, 3, 42);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	for (int i = 0; i < 2; ++i)
	{
		context_arg *carg = calloc(1, sizeof(*carg));
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
		carg->metric_aggregation = 1;
		pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
			"/metrics/job/ut_pgpb_acc_job", carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);
		free(carg);
	}

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_acc_counter{"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "} 84"));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
}

void api_test_pushgateway_proto_headers_bounds()
{
	const char *headers = "Host: x\r\nContent-Type: application/x-protobuf; encoding=delimited\r\n";
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(headers, strlen("Host: x\r\nContent-Type: application")));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_TEXT,
		pushgateway_body_format(headers, strlen("Host: x\r\nContent-Type")));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PG_BODY_PROTO_DELIM,
		pushgateway_body_format(headers, strlen(headers)));
}

void api_test_pushgateway_proto_summary()
{
	const double quantiles[2] = {0.5, 0.9};
	const double values[2] = {0.42, 0.9};

	string *family = pg_ut_family("ut_pgpb_summary", "summary help", PG_UT_TYPE_SUMMARY);
	string *metric = pg_ut_metric();
	pg_ut_add_label(metric, "method", "get");
	pg_ut_add_summary(metric, 3, 10.5, quantiles, values, 2);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_summary_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# TYPE ut_pgpb_summary summary\n"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "quantile=\"0.5\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "quantile=\"0.9\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_summary_sum"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_summary_count"));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_histogram()
{
	const uint64_t counts[3] = {2, 5, 7};
	const double bounds[3] = {0.5, 1.0, INFINITY};

	string *family = pg_ut_family("ut_pgpb_hist", "histogram help", PG_UT_TYPE_HISTOGRAM);
	string *metric = pg_ut_metric();
	pg_ut_add_label(metric, "path", "/");
	pg_ut_add_histogram(metric, 7, 3.5, counts, bounds, 3);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_hist_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 5, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# TYPE ut_pgpb_hist histogram\n"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_hist_bucket"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"0.5\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"1\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"+Inf\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_hist_sum"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_hist_count"));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_histogram_implicit_inf()
{
	/* client_golang omits the +Inf bucket from the protobuf; it must come back from sample_count */
	const uint64_t counts[2] = {2, 5};
	const double bounds[2] = {0.5, 1.0};

	string *family = pg_ut_family("ut_pgpb_hist_noinf", "histogram help", PG_UT_TYPE_HISTOGRAM);
	string *metric = pg_ut_metric();
	pg_ut_add_histogram(metric, 7, 3.5, counts, bounds, 2);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_hist_noinf_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	int inf_line = 0;
	for (char *ln = strstr(out->s, "ut_pgpb_hist_noinf_bucket"); ln; ln = strstr(ln + 1, "ut_pgpb_hist_noinf_bucket"))
	{
		size_t n = strcspn(ln, "\n");
		char saved = ln[n];
		ln[n] = 0;
		if (strstr(ln, "le=\"+Inf\"") && strstr(ln, "} 7"))
			inf_line = 1;
		ln[n] = saved;
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, inf_line);

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_histogram_inf_without_count()
{
	/* no sample_count: the synthesized +Inf must fall back to the last cumulative bucket, not 0 */
	string *histogram = string_init(128);
	pg_ut_put_double(histogram, 2, 3.5);
	const uint64_t counts[2] = {2, 5};
	const double bounds[2] = {0.5, 1.0};
	for (size_t i = 0; i < 2; ++i)
	{
		string *bucket = string_init(32);
		pg_ut_put_uint(bucket, 1, counts[i]);
		pg_ut_put_double(bucket, 2, bounds[i]);
		pbwire_write_field_lenmsg(histogram, 3, bucket);
		string_free(bucket);
	}

	string *family = pg_ut_family("ut_pgpb_hist_nocount", "h", PG_UT_TYPE_HISTOGRAM);
	string *metric = pg_ut_metric();
	pbwire_write_field_lenmsg(metric, 7, histogram);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_hist_nocount_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	int inf_line = 0;
	for (char *ln = strstr(out->s, "ut_pgpb_hist_nocount_bucket"); ln; ln = strstr(ln + 1, "ut_pgpb_hist_nocount_bucket"))
	{
		size_t n = strcspn(ln, "\n");
		char saved = ln[n];
		ln[n] = 0;
		if (strstr(ln, "le=\"+Inf\"") && strstr(ln, "} 5"))
			inf_line = 1;
		ln[n] = saved;
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, inf_line);

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	string_free(histogram);
	free(carg);
}

void api_test_pushgateway_proto_histogram_go_float_format()
{
	/* le must match Go's FormatFloat(v,'g',-1,64), not C %g ("1e+01") */
	const uint64_t counts[7] = {1, 2, 3, 4, 5, 6, 7};
	const double bounds[7] = {10, 50, 100000, 1e6, 0.00001, 123456.5, INFINITY};

	string *family = pg_ut_family("ut_pgpb_hist_fmt", "h", PG_UT_TYPE_HISTOGRAM);
	string *metric = pg_ut_metric();
	pg_ut_add_histogram(metric, 7, 1, counts, bounds, 7);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(512);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_hist_fmt_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"10\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"50\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"100000\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"1e+06\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"1e-05\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "le=\"123456.5\""));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_multiple_families()
{
	string *gauge = pg_ut_family("ut_pgpb_multi_a", "a", PG_UT_TYPE_GAUGE);
	string *gauge_metric = pg_ut_metric();
	pg_ut_add_value(gauge_metric, 2, 1.5);
	pg_ut_add_metric(gauge, gauge_metric);

	string *counter = pg_ut_family("ut_pgpb_multi_b", "b", PG_UT_TYPE_COUNTER);
	string *counter_metric = pg_ut_metric();
	pg_ut_add_value(counter_metric, 3, 2);
	pg_ut_add_metric(counter, counter_metric);

	string *negative = pg_ut_family("ut_pgpb_negative", "n", PG_UT_TYPE_GAUGE);
	string *negative_metric = pg_ut_metric();
	pg_ut_add_value(negative_metric, 2, -2.5);
	pg_ut_add_metric(negative, negative_metric);

	string *stream = string_init(768);
	pg_ut_add_family(stream, gauge);
	pg_ut_add_family(stream, counter);
	pg_ut_add_family(stream, negative);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_multi_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_multi_a"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_multi_b"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_negative"));

	string_free(out);
	string_free(stream);
	string_free(gauge);
	string_free(gauge_metric);
	string_free(counter);
	string_free(counter_metric);
	string_free(negative);
	string_free(negative_metric);
	free(carg);
}

void api_test_pushgateway_proto_empty_body()
{
	string *stream = string_init(8);
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_empty_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->push_accepted_lines);

	string_free(stream);
	free(carg);
}

void api_test_pushgateway_proto_framing_errors()
{
	string *too_long = string_init(8);
	pbwire_write_varint(too_long, 100);
	string_cat(too_long, "abc", 3);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(too_long, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_bad_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->push_accepted_lines);
	free(carg);

	string *truncated = string_init(4);
	string_cat(truncated, "\x80", 1);
	carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(truncated, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_bad_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, carg->pg_http_status);
	free(carg);

	string *family = pg_ut_family("ut_pgpb_trailing", "t", PG_UT_TYPE_GAUGE);
	string *metric = pg_ut_metric();
	pg_ut_add_value(metric, 2, 1);
	pg_ut_add_metric(family, metric);
	string *trailing = string_init(256);
	pg_ut_add_family(trailing, family);
	string_cat(trailing, "\x01", 1);

	carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(trailing, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_bad_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "ut_pgpb_trailing") != NULL);

	string_free(out);
	string_free(trailing);
	string_free(family);
	string_free(metric);
	string_free(too_long);
	string_free(truncated);
	free(carg);
}

void api_test_pushgateway_proto_label_escaping()
{
	const char *label_value = "a\"b\\c\nx";
	const char *help_value = "h\"i\\j\nk";

	string *family = pg_ut_family("ut_pgpb_escape", help_value, PG_UT_TYPE_GAUGE);
	string *metric = pg_ut_metric();
	pg_ut_add_label_bytes(metric, "reason", label_value, strlen(label_value));
	pg_ut_add_value(metric, 2, 4);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	string *direct = string_init(512);
	uint64_t families = 0;
	uint64_t series = 0;
	uint64_t rejected = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		pushgateway_proto_delimited_to_text(stream->s, stream->l, direct, &families, &series, &rejected));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, families);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, series);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, rejected);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(direct->s, "reason=\"a\\\"b\\\\c\\nx\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(direct->s, "h\\\"i\\\\j\\nk"));
	string_free(direct);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_escape_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "reason=\"a\\\"b\\\\c\\nx\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# HELP ut_pgpb_escape h\\\"i\\\\j\\nk"));

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_url_label_collision()
{
	string *family = pg_ut_family("ut_pgpb_collision", NULL, PG_UT_TYPE_GAUGE);
	string *metric = pg_ut_metric();
	pg_ut_add_label(metric, "job", "ut_pgpb_body_job");
	pg_ut_add_value(metric, 2, 3);
	pg_ut_add_metric(family, metric);
	string *stream = string_init(256);
	pg_ut_add_family(stream, family);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_url_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_collision"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "job=\"ut_pgpb_url_job\""));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "job=\"ut_pgpb_body_job\"") != NULL);

	string_free(out);
	string_free(stream);
	string_free(family);
	string_free(metric);
	free(carg);
}

void api_test_pushgateway_proto_unsupported_encoding()
{
	string *stream = string_init(16);
	string_cat(stream, "name: \"x\"\n", 11);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/vnd.google.protobuf; proto=io.prometheus.client.MetricFamily; encoding=text\r\n",
		"/metrics/job/ut_pgpb_unsupported_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 415, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->push_accepted_lines);

	carg->pg_http_status = 0;
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=compact-text\r\n",
		"/metrics/job/ut_pgpb_unsupported_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 415, carg->pg_http_status);

	string_free(stream);
	free(carg);
}

void api_test_pushgateway_proto_text_content_types()
{
	char body[] = "# TYPE ut_pgpb_text gauge\nut_pgpb_text 1\n";
	string *stream = string_init(64);
	string_cat(stream, body, strlen(body));

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: text/plain\r\n", "/metrics/job/ut_pgpb_text_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);
	free(carg);

	string_free(stream);
	stream = string_init(64);
	string_cat(stream, body, strlen(body));
	carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/openmetrics-text; version=2.0.0; charset=utf-8\r\n",
		"/metrics/job/ut_pgpb_openmetrics_job", carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);

	string_free(stream);
	free(carg);
}

void api_test_pushgateway_proto_gauge_histogram_skipped()
{
	string *gauge_hist = pg_ut_family("ut_pgpb_gauge_hist_skipped", NULL, PG_UT_TYPE_GAUGE_HISTOGRAM);
	string *gauge_hist_metric = pg_ut_metric();
	pg_ut_add_value(gauge_hist_metric, 2, 1);
	pg_ut_add_metric(gauge_hist, gauge_hist_metric);

	string *gauge = pg_ut_family("ut_pgpb_after_gauge_hist", NULL, PG_UT_TYPE_GAUGE);
	string *gauge_metric = pg_ut_metric();
	pg_ut_add_value(gauge_metric, 2, 9);
	pg_ut_add_metric(gauge, gauge_metric);

	string *stream = string_init(512);
	pg_ut_add_family(stream, gauge_hist);
	pg_ut_add_family(stream, gauge);

	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: application/x-protobuf; encoding=delimited\r\n",
		"/metrics/job/ut_pgpb_gauge_hist_job", carg);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, carg->pg_http_status);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->push_accepted_lines);

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_pgpb_after_gauge_hist"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "ut_pgpb_gauge_hist_skipped") != NULL);

	string_free(out);
	string_free(stream);
	string_free(gauge_hist);
	string_free(gauge_hist_metric);
	string_free(gauge);
	string_free(gauge_metric);
	free(carg);
}

static void pg_ut_push_text(const char *body, const char *uri)
{
	string *stream = string_init(128);
	string_cat(stream, (char *)body, strlen(body));
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	pg_ut_push(stream, "Content-Type: text/plain\r\n", uri, carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
	free(carg);
	string_free(stream);
}

static int pg_ut_delete(const char *uri)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	int st = pushgateway_delete(uri, strlen(uri), carg);
	free(carg);
	return st;
}

static int pg_ut_scrape_has(const char *needle)
{
	string *out = string_init(65536);
	metric_str_build(NULL, out, 1, NULL);
	int found = strstr(out->s, needle) != NULL;
	string_free(out);
	return found;
}

void api_test_pushgateway_delete_single_group()
{
	pg_ut_push_text("# TYPE ut_del_gauge gauge\nut_del_gauge 7\n# TYPE ut_del_gauge2 gauge\nut_del_gauge2{env=\"x\"} 8\n",
		"/metrics/job/ut_del_job/instance/ut_del_inst");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("ut_del_gauge{"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("ut_del_gauge2{"));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202,
		pg_ut_delete("/metrics/job/ut_del_job/instance/ut_del_inst"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("ut_del_gauge"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("ut_del_job"));

	/* repeat is a no-op */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202,
		pg_ut_delete("/metrics/job/ut_del_job/instance/ut_del_inst"));
}

void api_test_pushgateway_delete_other_group_remains()
{
	pg_ut_push_text("# TYPE ut_del2_gauge gauge\nut_del2_gauge 1\n", "/metrics/job/ut_del2_job/instance/ut_del2_a");
	pg_ut_push_text("# TYPE ut_del2_gauge gauge\nut_del2_gauge 2\n", "/metrics/job/ut_del2_job/instance/ut_del2_b");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("instance=\"ut_del2_a\""));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("instance=\"ut_del2_b\""));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202,
		pg_ut_delete("/metrics/job/ut_del2_job/instance/ut_del2_a"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("instance=\"ut_del2_a\""));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("instance=\"ut_del2_b\""));

	/* selector semantics: job-only URL removes every group under the job */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, pg_ut_delete("/metrics/job/ut_del2_job"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("ut_del2_gauge"));
}

void api_test_pushgateway_delete_missing_noop()
{
	pg_ut_push_text("# TYPE ut_del3_gauge gauge\nut_del3_gauge 1\n", "/metrics/job/ut_del3_job");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, pg_ut_delete("/metrics/job/ut_del3_missing"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, pg_ut_delete("/metrics/job/ut_del3_job/instance/nope"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("ut_del3_gauge{"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, pg_ut_delete("/metrics/job/ut_del3_job"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("ut_del3_gauge"));
}

void api_test_pushgateway_delete_odd_components_and_plan()
{
	pg_ut_push_text("# TYPE ut_del4_gauge gauge\nut_del4_gauge 1\n", "/metrics/job/ut_del4_job/instance/ut_del4_a");

	/* dangling label name must not widen the delete to the whole job */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, pg_ut_delete("/metrics/job/ut_del4_job/instance"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("ut_del4_gauge{"));

	/* a selector label unknown to the sort plan matches nothing and must not extend the plan */
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
	namespace_struct *ns = get_namespace_by_carg(carg);
	size_t before = ns->metrictree->sort_plan->size;
	int st = pushgateway_delete("/metrics/job/ut_del4_job/ut_del4_never_pushed_label/x", strlen("/metrics/job/ut_del4_job/ut_del4_never_pushed_label/x"), carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, st);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)before, (int)ns->metrictree->sort_plan->size);
	free(carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, pg_ut_scrape_has("ut_del4_gauge{"));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 202, pg_ut_delete("/metrics/job/ut_del4_job/instance/ut_del4_a/"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pg_ut_scrape_has("ut_del4_gauge"));
}

void api_test_pushgateway_delete_bad_requests()
{
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, pg_ut_delete("/metrics/"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, pg_ut_delete("/metrics/instance/foo"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 400, pg_ut_delete("/metrics/job"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 404, pg_ut_delete("/not-metrics"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 404, pg_ut_delete("/"));
}

void api_test_multicollector_pushgateway()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->metric_aggregation = 1;
    char body[] = "# TYPE ut_pg_metric gauge\nut_pg_metric 42\n";
    http_reply_data hd = {0};
    hd.uri = "/metrics/job/ut_job/instance/ut_inst";
    hd.uri_size = strlen(hd.uri);
    hd.body = body;
    hd.body_size = strlen(body);
    multicollector(&hd, NULL, 0, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

/* Digit-leading URL grouping keys are not valid Prometheus label names.
 * They must not create a separate series such as metric{job=…,0="x"}. */
void api_test_pushgateway_rejects_digit_label_name()
{
	const char *body =
		"# TYPE ut_pg_digit_fds gauge\n"
		"ut_pg_digit_fds 14519\n";
	pg_ut_push_text(body, "/metrics/job/ut_pg_digit_job/0/x");

	string *out = string_init(4096);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_pg_digit_fds{job=\"ut_pg_digit_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		strstr(out->s, "ut_pg_digit_fds{job=\"ut_pg_digit_job\",0=") != NULL);
	string_free(out);
}

/* Scientific-notation sample values must not invent a bogus label named "0".
 * Real traffic: process_resident_memory_bytes 5.42273536e+08 on a clean
 * /metrics/job/<name> URL was suspected of producing {job=…,0="…"}. */
void api_test_pushgateway_scientific_value_no_digit_label()
{
	const char *body =
		"# HELP ut_pg_sci_rss Resident memory size in bytes.\n"
		"# TYPE ut_pg_sci_rss gauge\n"
		"ut_pg_sci_rss 5.42273536e+08\n"
		"ut_pg_sci_rss2 1.20000512e+08\n";
	pg_ut_push_text(body, "/metrics/job/ut_pg_sci_job");

	string *out = string_init(8192);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_pg_sci_rss{job=\"ut_pg_sci_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_pg_sci_rss2{job=\"ut_pg_sci_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		strstr(out->s, ",0=") != NULL);
	/* value must round-trip to the integer magnitude */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "542273536") != NULL || strstr(out->s, "5.42273536e+08") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "120000512") != NULL || strstr(out->s, "1.20000512e+08") != NULL);
	string_free(out);
}

/* cluster_sync_handler must not turn trailing oplog fields (dt_type=0, ts_set=0, …)
 * into a label named "0". With the old `j != line_len` label guard, non-final "0"
 * tokens were labels; str_get_next left the prior value in the field buffer so
 * label 0 took a suffix such as "0000512" from value "120000512". */
void api_test_cluster_sync_trailing_zero_not_label()
{
	cluster_server_oplog srv = {0};
	srv.name = "ut_cl_srv";
	cluster_node cn = {0};
	cn.name = "ut_cl";
	cn.servers = &srv;
	cn.servers_size = 1;

	context_arg carg = {0};
	carg.cluster_node = &cn;
	carg.ttl = 300;
	carg.curr_ttl = 300;

	char line[] =
		"primary\tut_cl_rss\tjob=ut_cl_job\t\t120000512\t0\t0\t0\t1\n"
		"primary\tut_cl_rss2\tjob=ut_cl_job\t\t5.42273536e+08\t0\t0\t0\t1\n"
		"primary\tut_cl_fds\tjob=ut_cl_job\t\t11.000000\t0\t0\t0\t1\n";
	cluster_sync_handler(line, sizeof(line) - 1, &carg);

	string *out = string_init(8192);
	metric_str_build(NULL, out, 1, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_cl_rss{job=\"ut_cl_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "120000512") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_cl_rss2{job=\"ut_cl_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		strstr(out->s, "ut_cl_fds{job=\"ut_cl_job\"}") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		strstr(out->s, ",0=") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		strstr(out->s, "0=\"0000512\"") != NULL);
	string_free(out);
}

void api_test_multicollector_empty_label_value()
{
    char *msg =
        "ut_empty_label{error=\"push_metrics_error\",reason=\"\",scope=\"common\"} 11\n"
        "ut_empty_first{reason=\"\",scope=\"common\"} 2\n";

    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    multicollector(NULL, msg, strlen(msg), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);

    string *out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "ut_empty_label") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "ut_empty_first") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "reason=\"\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "error=\"push_metrics_error\"") != NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(out->s, "scope=\"common\"") != NULL);
    string_free(out);

    char *bad = "ut_empty_label_bad{reason=\"unterminated} 1\n";
    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    multicollector(NULL, bad, strlen(bad), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);

    out = string_init(4096);
    metric_str_build(NULL, out, 1, NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(out->s, "ut_empty_label_bad") != NULL);
    string_free(out);
}

void api_test_multicollector_histogram_help()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->metric_aggregation = 1;
    char body[] =
        "# HELP ut_hist_lines request latency\n"
        "# TYPE ut_hist_lines histogram\n"
        "ut_hist_lines_bucket{le=\"0.5\"} 3\n"
        "ut_hist_lines_bucket{le=\"+Inf\"} 5\n"
        "ut_hist_lines_sum 1.2\n"
        "ut_hist_lines_count 5\n";
    multicollector(NULL, body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_redis_and_dynatrace()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    string *resp = string_new();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resp);
    char dt_buf[4096];
    size_t off = 0;
    for (int i = 0; i < 25; i++) {
        int n = snprintf(dt_buf + off, sizeof(dt_buf) - off,
            "cpu.usage_%d,host=h%d,region=eu %d.%d\n", i, i, i, i);
        if (n < 0 || (size_t)n >= sizeof(dt_buf) - off)
            break;
        off += (size_t)n;
    }
    const char *dt_body = dt_buf;
    http_reply_data hd = {0};
    hd.body = (char *)dt_body;
    hd.body_size = strlen(dt_body);
    hd.method = HTTP_METHOD_POST;
    dynatrace_metrics_ingest_handler(resp, &hd, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, resp->l > 0);

    carg->parser_status = 0;
    dynatrace_response_catch((char *)"{\"linesOk\":2,\"linesInvalid\":0}", 30, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);

    carg->parser_status = 0;
    dynatrace_response_catch((char *)"{\"linesOk\":1,\"linesInvalid\":1,\"error\":{\"message\":\"bad line\",\"invalidLines\":[{\"line\":2,\"error\":\"syntax\"}]}}", 120, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);

    string *resp_get = string_new();
    http_reply_data hd_get = {0};
    hd_get.method = HTTP_METHOD_GET;
    dynatrace_metrics_ingest_handler(resp_get, &hd_get, NULL, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp_get->s, "405") != NULL);
    string_free(resp_get);

    string_free(resp);
    free(carg);
}

void api_test_parser_redis_query()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char **keys = calloc(3, sizeof(char *));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, keys);
    keys[0] = strdup("used_memory");
    keys[1] = strdup("uptime_in_seconds");
    carg->data = keys;
    char query_body[] = "used_memory\r\n100\r\nuptime_in_seconds\r\n3600\r\n";
    redis_query(query_body, strlen(query_body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_redis_info()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char info_body[] =
        "# Server\r\nredis_version:7.0.0\r\nredis_role:master\r\n"
        "# Memory\r\nused_memory:12345\r\nused_memory_rss:20000\r\n"
        "maxmemory:0\r\nmem_fragmentation_ratio:1.5\r\n"
        "# CPU\r\nused_cpu_sys:1.2\r\nused_cpu_user:3.4\r\n"
        "# Errorstats\r\nerrorstat_CLUSTERDOWN:count=3\r\n"
        "# Commandstats\r\ncmdstat_get:calls=10,usec=100,usec_per_call=10.00\r\n"
        "# Keyspace\r\ndb0:keys=10,expires=2,avg_ttl=100\r\n"
        "# Clients\r\nconnected_clients:3\r\nblocked_clients:0\r\n"
        "# Stats\r\ntotal_connections_received:1000\r\ntotal_commands_processed:5000\r\n";
    redis_handler(info_body, strlen(info_body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "redis_cmdstat_calls_total{cmd=\"get\"}", "redis_cmdstat_calls_total", 10);
    metric_test_run(CMP_GREATER, "redis_cmdstat_duration_seconds_total{cmd=\"get\"}", "redis_cmdstat_duration_seconds_total", 0);
    metric_test_run(CMP_GREATER, "redis_cmdstat_duration_seconds{cmd=\"get\"}", "redis_cmdstat_duration_seconds", 0);
    free(carg);
}

void api_test_parser_redis_latency_stat()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    /* LATENCY LATEST: event, timestamp, latency_ms, max_latency_ms — emit ms→seconds at arg==1 */
    char latency_body[] = "*1\r\n*4\r\n$3\r\ncmd\r\n:111\r\n:5000\r\n:9000\r\n";
    redis_latency_stat_handler(latency_body, strlen(latency_body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "redis_latency_stat_seconds{operation=\"cmd\"}", "redis_latency_stat_seconds", 5);
    free(carg);
}

void api_test_parser_redis_keysdump_hostile_array()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] = "*999999999999999\r\n";
    redis_keysdump(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);
}

void api_test_parser_redis_keysdump_embedded_nul()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    /* Embedded NUL before CRLF: strcspn/strspn would not advance without redis_advance_line */
    static const char body[] = "*\x01\r\n\0";
    redis_keysdump((char *)body, sizeof(body) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, carg->parser_status);
    free(carg);
}

void api_test_parser_bounds_strlcpy_and_embedded_nul(void)
{
    {
        char small[] = "objects=1;uptime=2";
        context_arg *carg = calloc(1, sizeof(*carg));

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        plain_parse(small, strlen(small), "=", ";", "plain_ut_", 9, carg);
        metric_test_run(CMP_EQUAL, "plain_ut_objects", "plain_ut_objects", 1);
        metric_test_run(CMP_EQUAL, "plain_ut_uptime", "plain_ut_uptime", 2);
        free(carg);
    }
    {
        host_aggregator_info *hi = parse_url("http://host:80/metrics", strlen("http://host:80/metrics"));

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, hi);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "80", hi->port);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "/metrics", hi->query);
        url_free(hi);
    }
    {
        char huge[1100];
        context_arg *carg = calloc(1, sizeof(*carg));

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        memset(huge, 'x', sizeof(huge) - 5);
        memcpy(huge + sizeof(huge) - 5, "=42;", 5);
        plain_parse(huge, strlen(huge), "=", ";", "plain_ut_", 9, carg);
        free(carg);
    }
    {
        char name_buf[1100];
        char json[1300];
        context_arg *carg = calloc(1, sizeof(*carg));

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        memset(name_buf, 'm', sizeof(name_buf) - 1);
        name_buf[sizeof(name_buf) - 1] = 0;
        snprintf(json, sizeof(json), "[{\"metric\":\"%s\",\"value\":\"7\"}]", name_buf);
        opentsdb_handler(json, strlen(json), carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        free(carg);
    }
    {
        char longkey[1050];
        char inner[1200];
        char statsbody[1300];
        char stats[1400];
        size_t bodylen;
        context_arg *carg = calloc(1, sizeof(*carg));

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        memset(longkey, 'z', sizeof(longkey) - 1);
        longkey[sizeof(longkey) - 1] = 0;
        snprintf(inner, sizeof(inner), "%s=1;", longkey);
        snprintf(statsbody, sizeof(statsbody), "statistics\t%s", inner);
        bodylen = strlen(statsbody);
        memcpy(stats, "\2\1\0\0\0\0\0\0", 8);
        memcpy(stats + 8, statsbody, bodylen);
        aerospike_statistics_handler(stats, 8 + bodylen, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        free(carg);
    }
    {
        context_arg *carg = calloc(1, sizeof(*carg));
        static const char body[] = "BusyWorkers: 2\n\0stuck";

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        httpd_status_handler((char *)body, sizeof(body) - 1, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        free(carg);
    }
    {
        context_arg *carg = calloc(1, sizeof(*carg));
        query_node qn;
        static const char body[] = "STAT items:2:number 1\r\n\0";

        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
        memset(&qn, 0, sizeof(qn));
        qn.expr = "items";
        carg->data = &qn;
        carg->url = strdup("memcached://127.0.0.1:11211");
        strlcpy(carg->host, "127.0.0.1", sizeof(carg->host));
        carg->remote_addr.sin_port = htons(11211);
        memcached_stats_items((char *)body, sizeof(body) - 1, carg);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
        free(carg->url);
        free(carg);
    }
}

void api_test_parser_redis_keysdump_huge_declared_count()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    query_node qn;
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    memset(&qn, 0, sizeof(qn));
    qn.expr = "ut_keys";
    carg->data = &qn;
    strlcpy(carg->host, "127.0.0.1", sizeof(carg->host));
    strlcpy(carg->port, "16379", sizeof(carg->port));
    /* Declared array is huge; only one key line is present — must cap scan and return */
    char body[] = "*999999999999999\r\n$4\r\nkey1\r\n";
    redis_keysdump(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_clickhouse_custom_blank_line()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    query_node qn;
    memset(&qn, 0, sizeof(qn));
    carg->data = &qn;
    char body[] = "m\t\nInt64\n\n42\n";
    clickhouse_custom_execute_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_clickhouse_custom_wider_data_row()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    query_node qn;
    memset(&qn, 0, sizeof(qn));
    carg->data = &qn;
    /* Header names two columns; data row has an extra tab field — must not spin */
    char body[] = "a\tb\nInt64\tInt64\n1\t2\textra\n";
    clickhouse_custom_execute_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_patroni_cluster_lag_bytes()
{
    /* patroni_settings is { char *node_name; } — layout-compatible local stand-in */
    struct { char *node_name; } pset = { .node_name = "replica1" };
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->data = &pset;
    char *cluster =
        "{\"members\":["
        "{\"name\":\"leader1\",\"role\":\"leader\",\"state\":\"running\",\"host\":\"10.0.0.1\",\"port\":5432},"
        "{\"name\":\"replica1\",\"role\":\"replica\",\"state\":\"streaming\",\"host\":\"10.0.0.2\",\"port\":5432,"
        "\"receive_lag\":1000,\"replay_lag\":2000,\"lag\":3000}"
        "]}";
    patroni_cluster_handler(cluster, strlen(cluster), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "patroni_cluster_members", "patroni_cluster_members", 2);
    metric_test_run(CMP_EQUAL, "patroni_cluster_receive_lag_bytes{host=\"10.0.0.2\",role=\"replica\"}", "patroni_cluster_receive_lag_bytes", 1000);
    metric_test_run(CMP_EQUAL, "patroni_cluster_replay_lag_bytes{host=\"10.0.0.2\",role=\"replica\"}", "patroni_cluster_replay_lag_bytes", 2000);
    metric_test_run(CMP_EQUAL, "patroni_cluster_lag_bytes{host=\"10.0.0.2\",role=\"replica\"}", "patroni_cluster_lag_bytes", 3000);
    free(carg);
}

void api_test_parser_json_and_named()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char json_body[] = "{\"ut_json_metric\": 42}\n";
    json_handler(json_body, strlen(json_body), carg);

    char ndjson_body[] = "{\"ut_json_a\":1}\n{\"ut_json_b\":2}\n";
    json_handler(ndjson_body, strlen(ndjson_body), carg);

    char yaml_body[] = "ut_yaml_metric: 7\n";
    json_handler(yaml_body, strlen(yaml_body), carg);

    context_arg *carg2 = calloc(1, sizeof(*carg2));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg2);
    char xml_body[] =
        "<statistics>"
        "<traffic><IPv4>"
        "<udp><counters type=\"opcode\"><name>query</name><counter>5</counter></counters></udp>"
        "</IPv4></traffic>"
        "</statistics>";
    named_handler(xml_body, strlen(xml_body), carg2);

    free(carg2);
    free(carg);
}

void api_test_parser_squid_counters()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] =
        "aborted_requests = 0\n"
        "sample_time = 1.0\n"
        "client_http.requests = 100\n"
        "client_http.hits = 80\n"
        "client_http.errors = 2\n"
        "server.all.requests = 50\n"
        "server.all.errors = 1\n"
        "swap.outs = 0\n"
        "swap.ins = 0\n"
        "dns.replies = 25\n"
        "dns.failures = 0\n";
    squid_counters_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_squid_info()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] =
        "Number of clients accessing cache: 5\n"
        "Hits as % of all requests:     5min: 10.0%, 60min: 12.0%\n"
        "Hits as % of bytes sent:       5min: 20.0%, 60min: 22.0%\n"
        "Memory hits as % of hit requests: 5min: 30.0%, 60min: 32.0%\n"
        "Disk hits as % of hit requests:   5min: 40.0%, 60min: 42.0%\n"
        "Storage Swap size:             1024 KB\n"
        "Storage Swap capacity:         15.5%\n"
        "Storage Mem size:              512 KB\n"
        "Storage Mem capacity:          25.5%\n"
        "Mean Object Size:              8.5 KB\n"
        "Total accounted:               2048 KB\n"
        "memPoolAlloc calls:            1000\n"
        "memPoolFree calls:             900\n"
        "Number of file desc currently in use: 42\n";
    squid_info_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_squid_forward()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] =
        "Status\n"
        "200 10 20 30\n"
        "\n\nby kid1\n"
        "Status\n"
        "404 5 6\n";
    squid_forward_handler(body, strlen(body), carg);
    free(carg);
}

void api_test_parser_squid_fqdncache()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] =
        "by kid1\n"
        "FQDNcache Entries In Use: 5\n"
        "FQDNcache Entries Cached: 10\n"
        "FQDNcache Requests: 100\n"
        "FQDNcache Hits: 80\n"
        "FQDNcache Negative Hits: 5\n"
        "FQDNcache Misses: 15\n";
    squid_fqdncache_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_squid_mem()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char body[] =
        "Current memory usage\n"
        "Pool\tobj_size\tkb/chunk\tobj/chunk\n"
        "data\t1024\t64\t16\t2\t1\t1\t0\t0.5\t10\t100\t200\t1.5\t50.0\t8\t80\t90\t2.0\t80.0\t5\t40\t50\t3\t30\t40\t1.5\n"
        "gap\t2048\t\t\t3\t1\t0\t0\t0\t4\t50\n"
        "Cumulative allocated volume\t4096\n";
    squid_mem_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    metric_test_run(CMP_EQUAL, "squid_pool_object_size_bytes{pool=\"data\"}", "squid_pool_object_size_bytes", 1024);
    metric_test_run(CMP_EQUAL, "squid_pool_chunk_size_bytes{pool=\"data\"}", "squid_pool_chunk_size_bytes", 65536);
    metric_test_run(CMP_EQUAL, "squid_pool_objects_per_chunk{pool=\"data\"}", "squid_pool_objects_per_chunk", 16);
    metric_test_run(CMP_EQUAL, "squid_pool_chunk_count{pool=\"data\"}", "squid_pool_chunk_count", 2);
    metric_test_run(CMP_EQUAL, "squid_pool_allocated_count{pool=\"data\"}", "squid_pool_allocated_count", 10);
    metric_test_run(CMP_EQUAL, "squid_pool_memory_allocated_bytes{pool=\"data\"}", "squid_pool_memory_allocated_bytes", 102400);
    metric_test_run(CMP_EQUAL, "squid_pool_memory_in_use_bytes{pool=\"data\"}", "squid_pool_memory_in_use_bytes", 81920);
    /* Empty KB/ch and obj/ch cells must not shift later columns. */
    metric_test_run(CMP_EQUAL, "squid_pool_object_size_bytes{pool=\"gap\"}", "squid_pool_object_size_bytes", 2048);
    metric_test_run(CMP_EQUAL, "squid_pool_chunk_count{pool=\"gap\"}", "squid_pool_chunk_count", 3);
    metric_test_run(CMP_EQUAL, "squid_pool_allocated_count{pool=\"gap\"}", "squid_pool_allocated_count", 4);
    metric_test_run(CMP_EQUAL, "squid_pool_memory_allocated_bytes{pool=\"gap\"}", "squid_pool_memory_allocated_bytes", 51200);
    free(carg);
}

void api_test_parser_json_pquery()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->key = "json_pq_ut";
    char *pquery_str = ".[service].metrics.[host]";
    char *pquery[] = { pquery_str };
    carg->pquery = pquery;
    carg->pquery_size = 1;
    char body[] = "[{\"service\":\"api\",\"metrics\":[{\"host\":\"h1\",\"load\":3}]}]";
    json_handler(body, strlen(body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_named_extended()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    char xml_body[] =
        "<statistics>"
        "<traffic><IPv4>"
        "<udp><counters type=\"opcode\"><name>query</name><counter>5</counter></counters>"
        "<counters type=\"rcode\"><name>NOERROR</name><counter>12</counter></counters></udp>"
        "<tcp><counters type=\"opcode\"><name>query</name><counter>8</counter></counters></tcp>"
        "</IPv4></traffic>"
        "<socket><IPv4><udp><open>3</open><closed>1</closed></udp></IPv4></socket>"
        "</statistics>";
    named_handler(xml_body, strlen(xml_body), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_mogilefs_host_no_eq()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    char msg[] = "OK host&running=1";
    mogilefs_fsck_status(msg, sizeof(msg) - 1, carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    free(carg);
}

void api_test_parser_elasticsearch_long_key()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    carg->data = calloc(1, sizeof(elastic_settings));
    char key[301];
    char json[1024];
    memset(key, 'a', 300);
    key[300] = 0;
    snprintf(json, sizeof(json),
        "{\"cluster_name\":\"c\",\"_nodes\":{\"total\":1,\"successful\":1,\"failed\":0},"
        "\"nodes\":{\"n1\":{\"name\":\"n\",\"%s\":{\"hits\":1}}}}", key);
    elasticsearch_nodes_handler(json, strlen(json), carg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->parser_status);
    if (((elastic_settings *)carg->data)->cluster_name)
        free(((elastic_settings *)carg->data)->cluster_name);
    free(carg->data);
    free(carg);
}

static uint8_t *bson_wrap_doc(uint8_t *inner, size_t inner_len, size_t *out_len)
{
    size_t total = 4 + 1 + 1 + 1 + inner_len + 1;
    uint8_t *out = malloc(total);
    uint32_t doc_len = (uint32_t)total;
    memcpy(out, &doc_len, 4);
    out[4] = 0x03;
    out[5] = 'a';
    out[6] = 0;
    memcpy(out + 7, inner, inner_len);
    out[total - 1] = 0;
    free(inner);
    *out_len = total;
    return out;
}

void api_test_bson_nesting_limit()
{
    uint32_t empty_len = 5;
    uint8_t *d = malloc(5);
    size_t len = 5;
    json_t *j = NULL;
    int i;
    memcpy(d, &empty_len, 4);
    d[4] = 0;
    for (i = 0; i < 4; i++)
        d = bson_wrap_doc(d, len, &len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, bson_to_json_document(d, len, &j, 0) != 0);
    json_decref(j);
    j = NULL;
    for (i = 0; i < 80; i++)
        d = bson_wrap_doc(d, len, &len);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, bson_to_json_document(d, len, &j, 0));
    if (j)
        json_decref(j);
    free(d);
}

void api_test_ngram_token_nul()
{
    ngram_index_t *idx = ngram_index_init(8);
    ngram_node_t **ret = (ngram_node_t **)0x1;
    uint64_t n = ngram_token_add(idx, 3, "abcdef", (void *)1);
    uint64_t found;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n >= 1);
    found = ngram_token_search(idx, &ret, 3, "abc");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, found);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ret == NULL);
    ngram_clear(idx, NULL);
}

void api_test_parser_kafka_query_and_filters()
{
    char out[64];

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        kafka_query_param("topic_filter=^app&group_filter=cg-.*", "topic_filter", out, sizeof(out)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "^app", out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        kafka_query_param("topic_filter=^app&sasl.mechanism=PLAIN", "sasl.mechanism", out, sizeof(out)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "PLAIN", out);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        kafka_query_param("topic_filter=^app", "missing", out, sizeof(out)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        kafka_query_param(NULL, "topic_filter", out, sizeof(out)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        kafka_query_param("?group_filter=cg-.*&topic_exclude=^__", "group_filter", out, sizeof(out)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "cg-.*", out);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kafka_name_allowed("app-events", ".*", "^$"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kafka_name_allowed("app-events", "^app", "^$"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, kafka_name_allowed("__consumer_offsets", "^app", "^$"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, kafka_name_allowed("internal", ".*", "^internal$"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, kafka_name_allowed(NULL, ".*", "^$"));
}

static void jmx_assert_hex(const char *file, const char *func, int line, const uint8_t *buf, size_t n, const char *hex)
{
    size_t i;
    char got[512];
    size_t hexlen = strlen(hex);

    assert_equal_int(file, func, line, (int)(hexlen / 2), (int)n);
    if (n * 2 >= sizeof(got))
        return;
    for (i = 0; i < n; i++)
        snprintf(got + i * 2, 3, "%02x", buf[i]);
    assert_equal_string(file, func, line, (char *)hex, got);
}

void api_test_parser_jmx_url_and_serialization(void)
{
    char host[64], name[64], object[64], err[128];
    int port = 0;
    uint8_t *buf = NULL;
    size_t n = 0;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_parse_url("jmx://127.0.0.1:19191/jmxrmi?object=java.lang:*", host, sizeof(host), &port,
            name, sizeof(name), object, sizeof(object), err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 19191, port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jmxrmi", name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java.lang:*", object);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_parse_url("service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi", host, sizeof(host), &port,
            name, sizeof(name), object, sizeof(object), err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 12345, port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jmxrmi", name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "*", object);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_parse_url("jmx://[::1]:1099", host, sizeof(host), &port,
            name, sizeof(name), object, sizeof(object), err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "::1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1099, port);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_parse_url("tls://127.0.0.1:1099/jmxrmi?object=java.lang:*", host, sizeof(host), &port,
            name, sizeof(name), object, sizeof(object), err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1099, port);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jmxrmi", name);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java.lang:*", object);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_parse_url("service:jmx:iiop:///jndi/iiop://127.0.0.1:12345/jmxrmi", host, sizeof(host), &port,
            name, sizeof(name), object, sizeof(object), err, sizeof(err)));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_ser_write_object_name(&buf, &n, "java.lang:type=Memory"));
    jmx_assert_hex(__FILE__, __FUNCTION__, __LINE__, buf, n,
        "aced00057372001b6a617661782e6d616e6167656d656e742e4f626a6563744e616d650f03a71beb6d15cf0300007078707400156a6176612e6c616e673a747970653d4d656d6f727978");
    free(buf);
    buf = NULL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_ser_write_marshalled_null(&buf, &n));
    jmx_assert_hex(__FILE__, __FUNCTION__, __LINE__, buf, n,
        "aced0005737200196a6176612e726d692e4d61727368616c6c65644f626a6563747cbd1e97ed63fc3e020003490004686173685b00086c6f6342797465737400025b425b00086f626a427974657371007e00017078700000000d7070");
    free(buf);
}

static uint8_t *jmx_read_fixture(const char *name, size_t *n)
{
    const char *dirs[] = {
        "src/tests/jmx/fixtures",
        "../src/tests/jmx/fixtures",
        "../../src/tests/jmx/fixtures",
        NULL
    };
    int i;

    for (i = 0; dirs[i]; i++) {
        char path[512];
        FILE *f;
        long sz;
        uint8_t *buf;

        snprintf(path, sizeof(path), "%s/%s", dirs[i], name);
        f = fopen(path, "rb");
        if (!f)
            continue;
        if (fseek(f, 0, SEEK_END) != 0) {
            fclose(f);
            continue;
        }
        sz = ftell(f);
        if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) {
            fclose(f);
            continue;
        }
        buf = malloc((size_t)sz);
        if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
            free(buf);
            fclose(f);
            return NULL;
        }
        fclose(f);
        *n = (size_t)sz;
        return buf;
    }
    return NULL;
}

typedef struct {
    char items[16][128];
    int64_t vals[16];
    int n;
} jmx_flat_acc;

static void jmx_flat_cb(void *arg, const char *object, const char *attribute, const char *item,
    int is_int, int64_t ival, double dval, const char *text,
    const jmx_sample_label *extra, int nextra)
{
    jmx_flat_acc *acc = arg;
    (void)object;
    (void)attribute;
    (void)dval;
    (void)text;
    (void)extra;
    (void)nextra;
    if (!acc || acc->n >= 16 || is_int < 0)
        return;
    snprintf(acc->items[acc->n], sizeof(acc->items[acc->n]), "%s", item ? item : "");
    acc->vals[acc->n] = ival;
    acc->n++;
}

static int jmx_flat_has(jmx_flat_acc *acc, const char *item, int64_t val)
{
    int i;
    for (i = 0; i < acc->n; i++) {
        if (!strcmp(acc->items[i], item) && acc->vals[i] == val)
            return 1;
    }
    return 0;
}

void api_test_parser_jmx_secure_and_values(void)
{
    json_t *root;
    json_error_t jerr;
    jmx_target_cfg *cfg;
    char err[160];
    uint8_t *buf;
    size_t n = 0;
    char host[128];
    int port = 0;
    int ssl = 0;
    jmx_flat_acc acc;
    uint8_t *ser = NULL;
    size_t ser_n = 0;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_object_pattern_match("java.lang:type=Memory", "java.lang:type=Memory"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_object_pattern_match("java.lang:type=Memory,*", "java.lang:type=Memory,name=x"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_object_pattern_match("java.lang:type=Memory", "java.lang:type=Threading"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_glob_match("java.lang:*", "java.lang:type=Memory"));

    root = json_loads("{\"username\":\"monitor\",\"password\":\"secret\","
        "\"jmx_connector_tls\":\"on\",\"jmx_registry_tls\":\"off\","
        "\"jmx_include_object_name\":[\"java.lang:type=Memory\"],"
        "\"jmx_exclude_object_name\":\"java.lang:type=Threading\","
        "\"jmx_include_attribute\":[\"HeapMemoryUsage\",\"Verbose\"],"
        "\"jmx_exclude_attribute\":\"Verbose\","
        "\"jmx_rules\":[{\"pattern\":\"java.lang<type=Memory>HeapMemoryUsage: (.*)\","
        "\"name\":\"jvm_memory_heap\",\"valueFactor\":1,\"type\":\"gauge\","
        "\"help\":\"heap\",\"labels\":{\"area\":\"heap\"}}]}", 0, &jerr);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, root);
    cfg = jmx_cfg_from_json(root, err, sizeof(err));
    json_decref(root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_cfg_auth_enabled(cfg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JMX_TLS_ON, cfg->connector_tls);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, JMX_TLS_OFF, cfg->registry_tls);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_object_allowed(cfg, "java.lang:*", "java.lang:type=Memory"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_object_allowed(cfg, "*", "java.lang:type=Threading"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_object_allowed(cfg, "java.util:*", "java.lang:type=Memory"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_attr_allowed(cfg, "java.lang:type=Memory", "HeapMemoryUsage"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_attr_allowed(cfg, "java.lang:type=Memory", "Verbose"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_attr_allowed(cfg, "java.lang:type=Memory", "ObjectPendingFinalizationCount"));
    {
        int use_default = 0;
        char caps[10][256];
        int ncaps = 0;
        char expanded[64];
        const jmx_rule *rule = jmx_rule_match_caps(cfg, "java.lang<type=Memory>HeapMemoryUsage: 12",
            &use_default, caps, 10, &ncaps);
        assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, (void *)rule);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, use_default);
        jmx_rule_expand(rule->name, caps, ncaps, expanded, sizeof(expanded));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "jvm_memory_heap", expanded);
        rule = jmx_rule_match(cfg, "java.lang<type=Threading>Count: 1", &use_default);
        assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, rule);
    }
    jmx_cfg_free(cfg);

    root = json_loads("{\"jmx_rules\":[{\"name\":\"x\"}]}", 0, &jerr);
    cfg = jmx_cfg_from_json(root, err, sizeof(err));
    json_decref(root);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, cfg);

    root = json_loads("{\"jmx_exporter_names\":\"on\",\"jmx_lowercase_output_name\":true}", 0, &jerr);
    cfg = jmx_cfg_from_json(root, err, sizeof(err));
    json_decref(root);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cfg->exporter_names);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cfg->lowercase_output_name);
    jmx_cfg_free(cfg);
    root = json_loads("{\"jmx_exporter_names\":\"maybe\"}", 0, &jerr);
    cfg = jmx_cfg_from_json(root, err, sizeof(err));
    json_decref(root);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, cfg);
    {
        char name[512];
        char labels[JMX_EXPORTER_LABELS][2][256];
        int nlabels = 0;
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("java.lang:type=Memory", "HeapMemoryUsage", "used", 1,
                name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java_lang_memory_heapmemoryusage_used", name);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, nlabels);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("java.lang:name=CodeCacheManager,type=MemoryManager", "Valid", NULL, 1,
                name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java_lang_codecachemanager_valid", name);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, nlabels);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "type", labels[0][0]);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "MemoryManager", labels[0][1]);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("kafka.cluster:type=Partition,name=AtMinIsr,topic=my-topic,partition=0",
                "Value", NULL, 1, name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kafka_cluster_partition_value", name);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, nlabels);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "AtMinIsr", labels[0][1]);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "my-topic", labels[1][1]);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "0", labels[2][1]);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("java.lang:name=CodeHeap 'non-nmethods',type=MemoryPool",
                "Usage", "used", 1, name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java_lang_codeheap_non_nmethods_usage_used", name);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "MemoryPool", labels[0][1]);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("d:type=T,name=\"a,b\"", "Value", NULL, 0,
                name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "d_T_Value", name);
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "a,b", labels[0][1]);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
            jmx_exporter_format("java.lang:type=Runtime", "Uptime", NULL, 0,
                name, sizeof(name), labels, &nlabels));
        assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "java_lang_Runtime_Uptime", name);
    }

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_ser_write_string_array(&ser, &ser_n, "monitor", "secret"));
    buf = jmx_read_fixture("auth-array.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    /* ObjectOutputStream fixture, plus the RMI codebase null before classAnnotation end. */
    {
        size_t cut = 0;
        size_t i;
        for (i = 0; i + 1 < n; i++) {
            if (buf[i] == 0x78 && buf[i + 1] == 0x70) {
                cut = i;
                break;
            }
        }
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, cut > 0);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)n + 1, (int)ser_n);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(buf, ser, cut));
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x70, ser[cut]);
        assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, memcmp(buf + cut, ser + cut + 1, n - cut));
    }
    free(buf);
    free(ser);

    buf = jmx_read_fixture("stub-clear.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_stub_stream(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ssl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, port > 0);
    free(buf);

    buf = jmx_read_fixture("stub-ssl.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_stub_stream(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ssl);
    free(buf);

    buf = jmx_read_fixture("stub-java8.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_stub_stream(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ssl);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, port > 0);
    free(buf);

    buf = jmx_read_fixture("stub-bad-factory.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_test_stub_stream(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    free(buf);

    buf = jmx_read_fixture("stub-truncated.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_test_stub_stream(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    free(buf);

    buf = jmx_read_fixture("ann-format0.bin", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_stub_inspect(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "127.0.0.1", host);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1099, port);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ssl);
    free(buf);

    buf = jmx_read_fixture("ann-format2.bin", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_stub_inspect(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    free(buf);

    buf = jmx_read_fixture("ann-short.bin", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        jmx_stub_inspect(buf, n, host, sizeof(host), &port, &ssl, err, sizeof(err)));
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("heap.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_flat_has(&acc, "used", acc.vals[0]) || acc.n == 4);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, acc.n);
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("nested.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_flat_has(&acc, "inner.n", 7));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_flat_has(&acc, "flag", 1));
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("table.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_flat_has(&acc, "a.used", 3));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jmx_flat_has(&acc, "b.used", 5));
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("empty-table.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, acc.n);
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("date.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc.n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc.vals[0] == 1700000000123LL);
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("enum.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc.n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc.vals[0] == 1);
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("bool.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, acc.n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)acc.vals[0]);
    free(buf);

    memset(&acc, 0, sizeof(acc));
    buf = jmx_read_fixture("long.ser", &n);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        jmx_test_flatten_value(buf, n, jmx_flat_cb, &acc, err, sizeof(err)));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 42, (int)acc.vals[0]);
    free(buf);
}

void api_test_kafka_aggregator_appears_in_config_get()
{
    /* kafka_aggregator also starts a process-wide uv_timer; exercise conf dump
     * the same way production will after registering into ac->aggregators. */
    void aggregator_generate_conf(void *funcarg, void *arg);
    alligator_ht *saved = ac->aggregators;
    context_arg *carg;
    json_t *dst;
    json_t *aggregate;
    json_t *agg0;
    const char *url;
    const char *handler;
    context_arg *found;

    ac->aggregators = alligator_ht_init(NULL);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ac->aggregators);

    carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->url = strdup("kafka://127.0.0.1:9093?security.protocol=SSL");
    carg->parser_name = "kafka";
    carg->transport = APROTO_KAFKA;
    carg->transport_string = "kafka";
    strlcpy(carg->host, "127.0.0.1", sizeof(carg->host));
    strlcpy(carg->port, "9093", sizeof(carg->port));
    carg->query_url = strdup("?security.protocol=SSL");

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kafka_aggregator(carg));
    found = alligator_ht_search(ac->aggregators, aggregator_compare, carg->key,
        tommy_strhash_u32(0, carg->key));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, found);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, found == carg);

    dst = json_object();
    aggregator_generate_conf(dst, carg);
    aggregate = json_object_get(dst, "aggregate");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, aggregate);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, json_array_size(aggregate));
    agg0 = json_array_get(aggregate, 0);
    url = json_string_value(json_object_get(agg0, "url"));
    handler = json_string_value(json_object_get(agg0, "handler"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, url);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, handler);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(url, "kafka://127.0.0.1:9093") != NULL);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "kafka", handler);
    json_decref(dst);

    carg->remove_from_hash = 1;
    kafka_client_del(carg);

    alligator_ht_done(ac->aggregators);
    free(ac->aggregators);
    ac->aggregators = saved;
}

void api_test_kafka_consumer_split_query()
{
    char *topic = NULL;
    char *opts = NULL;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        kafka_consumer_split_query("app-logs", &topic, &opts));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "app-logs", topic);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, opts);
    free(topic);
    topic = NULL;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        kafka_consumer_split_query("app-logs?group.id=alligator-grok&auto.offset.reset=earliest",
            &topic, &opts));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "app-logs", topic);
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__,
        "group.id=alligator-grok&auto.offset.reset=earliest", opts);
    free(topic);
    free(opts);
    topic = NULL;
    opts = NULL;

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        kafka_consumer_split_query("", &topic, &opts));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        kafka_consumer_split_query(NULL, &topic, &opts));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
        kafka_consumer_split_query("?group.id=x", &topic, &opts));
}

void api_test_postgresql_error_reason()
{
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "route_not_found",
        postgresql_error_reason(
            "connection to server at \"dbhost.example\" (203.0.113.10), port 9000 failed:\n"
            "ERROR:  odyssey: deadbeef01234: route for 'testdb_stage....' is not found"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "backend_connect_failed",
        postgresql_error_reason("failed to connect to remote server s1abc01234567"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "pool_size_reached",
        postgresql_error_reason("too many active clients for user (pool_size for user a.b reached 10)"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "database_missing",
        postgresql_error_reason("no such database: foo"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "auth_failed",
        postgresql_error_reason("password authentication failed"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "too_many_connections",
        postgresql_error_reason("Sorry, too many clients already"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "all_backends_down",
        postgresql_error_reason("all backend nodes are down, pgpool requires at least one valid node"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "connection_refused",
        postgresql_error_reason("connection to server at \"x\" (1.2.3.4), port 5432 failed: Connection refused"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "timeout",
        postgresql_error_reason("timeout expired"));
    /* libpq/server text; scrape timer uses "timeout expired" (same reason). */
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "timeout",
        postgresql_error_reason("timed out"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "auth_failed",
        postgresql_error_reason("password authentication failed for user \"u\""));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "hba_rejected",
        postgresql_error_reason("no pg_hba.conf entry for host \"1.2.3.4\", user \"u\", database \"d\", no encryption"));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "unknown",
        postgresql_error_reason(""));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "unknown",
        postgresql_error_reason(NULL));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "other",
        postgresql_error_reason("ERROR:  syntax error at or near \"SELCT\""));
    assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "console_command_error",
        postgresql_error_reason("ERROR:  odyssey: c2c95235ad6a9: console command error: SHOW MEM\n"));
}

void api_test_postgresql_error_name_falls_back_to_parser(void)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->parser_name = "odyssey";
    snprintf(carg->host, sizeof(carg->host), "%s", "pg-ut-odyssey-name.invalid");

    postgresql_error_metric(NULL, carg);
    metric_test_run(CMP_EQUAL,
        "postgresql_errors_total{name=\"odyssey\",reason=\"unknown\"}",
        "postgresql_errors_total", 1);

    free(carg);
}

void api_test_postgresql_error_counter_accumulates()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->name = strdup("pg-ut-error-counter");
    carg->parser_name = "postgresql";
    snprintf(carg->host, sizeof(carg->host), "%s", "pg-ut-error.invalid");

    postgresql_error_metric(NULL, carg);
    metric_test_run(CMP_EQUAL,
        "postgresql_errors_total{name=\"pg-ut-error-counter\",reason=\"unknown\"}",
        "postgresql_errors_total", 1);

    postgresql_error_metric(NULL, carg);
    metric_test_run(CMP_EQUAL,
        "postgresql_errors_total{name=\"pg-ut-error-counter\",reason=\"unknown\"}",
        "postgresql_errors_total", 2);

    free(carg->name);
    free(carg);
}

void api_test_postgresql_session_connect_metrics()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->parser_name = "postgresql";
    snprintf(carg->host, sizeof(carg->host), "%s", "127.0.0.1");
    snprintf(carg->port, sizeof(carg->port), "%s", "5432");

    postgresql_connect_ok(carg, 0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->conn_counter);
    metric_test_run(CMP_EQUAL, "alligator_session_connect_ok{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_connect_ok", 0);
    metric_test_run(CMP_EQUAL, "alligator_session_connects_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_connects_total", 1);
    metric_test_run(CMP_EQUAL, "alligator_parser_ok{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_parser_ok", 0);

    postgresql_connect_ok(carg, 1);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, carg->conn_counter);
    metric_test_run(CMP_EQUAL, "alligator_session_connect_ok{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_connect_ok", 1);
    metric_test_run(CMP_EQUAL, "alligator_session_connects_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_connects_total", 2);

    free(carg);
}

void api_test_session_io_metrics()
{
    context_arg *carg = calloc(1, sizeof(*carg));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->parser_name = "postgresql";
    snprintf(carg->host, sizeof(carg->host), "%s", "127.0.0.1");
    snprintf(carg->port, sizeof(carg->port), "%s", "5432");

    alligator_session_account_read(carg, 100);
    alligator_session_account_read(carg, 50);
    alligator_session_account_write(carg, 20);
    alligator_session_account_write(carg, 0);
    carg->parser_status = 1;
    aggregator_events_metric_add(carg, carg, NULL, "tcp", "aggregator", carg->host);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)carg->read_counter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 150, (int)carg->read_bytes_counter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)carg->write_counter);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 20, (int)carg->write_bytes_counter);

    metric_test_run(CMP_EQUAL, "alligator_session_reads_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_reads_total", 2);
    metric_test_run(CMP_EQUAL, "alligator_session_read_bytes_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_read_bytes_total", 150);
    metric_test_run(CMP_EQUAL, "alligator_session_writes_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_writes_total", 2);
    metric_test_run(CMP_EQUAL, "alligator_session_written_bytes_total{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_session_written_bytes_total", 20);
    metric_test_run(CMP_EQUAL, "alligator_parser_ok{host=\"127.0.0.1\",parser=\"postgresql\"}", "alligator_parser_ok", 1);

    free(carg);
}

void api_test_otlp_logs_ingest()
{
	const char *path = "/tmp/alligator-ut2-otlp-logs.out";
	const char *payload =
		"{\"resourceLogs\":[{\"resource\":{\"attributes\":["
		"{\"key\":\"service.name\",\"value\":{\"stringValue\":\"demo\"}}]},"
		"\"scopeLogs\":[{\"logRecords\":[{"
		"\"timeUnixNano\":\"1700000000000000000\","
		"\"severityText\":\"ERROR\","
		"\"severityNumber\":17,"
		"\"body\":{\"stringValue\":\"stock sync failed\"},"
		"\"attributes\":[{\"key\":\"host\",\"value\":{\"stringValue\":\"web01\"}}],"
		"\"traceId\":\"4bf92f3577b34da6a3ce929d0e0e4736\""
		"}]}]}]}";
	log_channel *ch;
	context_arg carg = {0};
	log_channel *out[1];
	http_reply_data hd = {0};
	string *resp;
	char buf[2048];
	FILE *f;
	size_t n;

	unlink(path);
	ch = log_channel_upsert("ut-otlp-logs", "file:///tmp/alligator-ut2-otlp-logs.out",
		-1, 0, NULL, LOG_FORMAT_JSON, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	out[0] = ch;
	carg.log_ch_out = out;
	carg.log_ch_out_n = 1;

	hd.method = HTTP_METHOD_POST;
	hd.uri = "/v1/logs";
	hd.body = (char *)payload;
	hd.body_size = strlen(payload);

	resp = string_init(1024);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resp);
	otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "\"linesOk\":1") != NULL);
	string_free(resp);

	if (ch->socket > 2)
		close(ch->socket);

	f = fopen(path, "r");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "stock sync failed") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "\"severity\":\"ERROR\"") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "\"service.name\":\"demo\"") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "\"host\":\"web01\"") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "4bf92f3577b34da6a3ce929d0e0e4736") != NULL);

	metric_test_run(CMP_EQUAL,
		"alligator_otlp_logs_records_total{result=\"ok\"}",
		"alligator_otlp_logs_records_total", 1);
	metric_test_run(CMP_EQUAL,
		"alligator_otlp_logs_requests_total{status=\"202\"}",
		"alligator_otlp_logs_requests_total", 1);

	/* method not allowed */
	resp = string_init(256);
	hd.method = HTTP_METHOD_GET;
	otlp_logs_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "405") != NULL);
	string_free(resp);
	metric_test_run(CMP_EQUAL,
		"alligator_otlp_logs_requests_total{status=\"405\"}",
		"alligator_otlp_logs_requests_total", 1);

	unlink(path);
}

void api_test_otlp_traces_ingest()
{
	const char *path = "/tmp/alligator-ut2-otlp-traces.out";
	const char *payload =
		"{\"resourceSpans\":[{\"resource\":{\"attributes\":["
		"{\"key\":\"service.name\",\"value\":{\"stringValue\":\"checkout\"}}]},"
		"\"scopeSpans\":[{\"spans\":[{"
		"\"traceId\":\"4bf92f3577b34da6a3ce929d0e0e4736\","
		"\"spanId\":\"00f067aa0ba902b7\","
		"\"name\":\"POST /checkout\","
		"\"kind\":2,"
		"\"startTimeUnixNano\":\"1700000000000000000\","
		"\"endTimeUnixNano\":\"1700000000120000000\","
		"\"attributes\":["
		"{\"key\":\"http.route\",\"value\":{\"stringValue\":\"/checkout\"}},"
		"{\"key\":\"http.request.method\",\"value\":{\"stringValue\":\"POST\"}},"
		"{\"key\":\"db.statement\",\"value\":{\"stringValue\":\"SELECT secret\"}}"
		"],"
		"\"events\":[{\"timeUnixNano\":\"1700000000100000000\",\"name\":\"exception\","
		"\"attributes\":[{\"key\":\"exception.message\",\"value\":{\"stringValue\":\"boom\"}}]}],"
		"\"status\":{\"code\":2,\"message\":\"checkout failed\"}"
		"},{"
		"\"traceId\":\"4bf92f3577b34da6a3ce929d0e0e4736\","
		"\"spanId\":\"00f067aa0ba902b8\","
		"\"parentSpanId\":\"00f067aa0ba902b7\","
		"\"name\":\"SELECT payments\","
		"\"kind\":1,"
		"\"startTimeUnixNano\":\"1700000000000000000\","
		"\"endTimeUnixNano\":\"1700000000070000000\","
		"\"status\":{\"code\":2,\"message\":\"db failed\"}"
		"}]}]}]}";
	log_channel *ch;
	context_arg carg = {0};
	log_channel *out[1];
	http_reply_data hd = {0};
	string *resp;
	char buf[4096];
	FILE *f;
	size_t n;

	unlink(path);
	ch = log_channel_upsert("ut-otlp-traces", "file:///tmp/alligator-ut2-otlp-traces.out",
		-1, 0, NULL, LOG_FORMAT_JSON, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ch);
	out[0] = ch;
	carg.log_ch_out = out;
	carg.log_ch_out_n = 1;

	hd.method = HTTP_METHOD_POST;
	hd.uri = "/v1/traces";
	hd.body = (char *)payload;
	hd.body_size = strlen(payload);

	resp = string_init(1024);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resp);
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "\"linesOk\":2") != NULL);
	string_free(resp);

	if (ch->socket > 2)
		close(ch->socket);

	f = fopen(path, "r");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, f);
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "checkout failed") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "\"span_name\":\"POST /checkout\"") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "4bf92f3577b34da6a3ce929d0e0e4736") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "\"event_name\":\"exception\"") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(buf, "SELECT secret") == NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(buf, "db failed") != NULL);

	metric_test_run(CMP_EQUAL,
		"traces_span_calls_total{service.name=\"checkout\",span.name=\"POST /checkout\",span.kind=\"server\",status.code=\"ERROR\"}",
		"traces_span_calls_total", 1);
	metric_test_run(CMP_EQUAL,
		"traces_span_errors_total{service.name=\"checkout\",span.name=\"POST /checkout\",span.kind=\"server\",status.code=\"ERROR\"}",
		"traces_span_errors_total", 1);
	metric_test_run(CMP_EQUAL,
		"traces_span_duration_seconds_count{service.name=\"checkout\",span.name=\"POST /checkout\",span.kind=\"server\",status.code=\"ERROR\"}",
		"traces_span_duration_seconds_count", 1);
	metric_test_run(CMP_EQUAL,
		"alligator_otlp_traces_spans_total{result=\"ok\"}",
		"alligator_otlp_traces_spans_total", 2);
	metric_test_run(CMP_EQUAL,
		"alligator_otlp_traces_requests_total{status=\"202\"}",
		"alligator_otlp_traces_requests_total", 1);

	{
		string *kv = string_init(64);
		string *any = string_init(32);
		string *res = string_init(64);
		string *span = string_init(128);
		string *scope = string_init(160);
		string *rs = string_init(256);
		string *req = string_init(280);
		uint8_t trace_id[16] = {0x4b,0xf9,0x2f,0x35,0x77,0xb3,0x4d,0xa6,0xa3,0xce,0x92,0x9d,0x0e,0x0e,0x47,0x36};
		uint8_t span_id[8] = {0x00,0xf0,0x67,0xaa,0x0b,0xa9,0x02,0xb7};
		uint64_t start = 1700000000000000000ULL;
		uint64_t end = 1700000000120000000ULL;

		pbwire_write_tag(any, 1, 2);
		pbwire_write_len(any, "checkout", 8);
		pbwire_write_tag(kv, 1, 2);
		pbwire_write_len(kv, "service.name", 12);
		pbwire_write_field_lenmsg(kv, 2, any);
		pbwire_write_field_lenmsg(res, 1, kv);

		pbwire_write_tag(span, 1, 2);
		pbwire_write_len(span, (char *)trace_id, 16);
		pbwire_write_tag(span, 2, 2);
		pbwire_write_len(span, (char *)span_id, 8);
		pbwire_write_tag(span, 5, 2);
		pbwire_write_len(span, "POST /checkout", 14);
		pbwire_write_tag(span, 6, 0);
		pbwire_write_varint(span, 2);
		pbwire_write_field_fixed64(span, 7, start);
		pbwire_write_field_fixed64(span, 8, end);
		{
			string *st = string_init(16);
			pbwire_write_tag(st, 3, 0);
			pbwire_write_varint(st, 2);
			pbwire_write_field_lenmsg(span, 15, st);
			string_free(st);
		}
		pbwire_write_field_lenmsg(scope, 2, span);
		pbwire_write_field_lenmsg(rs, 1, res);
		pbwire_write_field_lenmsg(rs, 2, scope);
		pbwire_write_field_lenmsg(req, 1, rs);

		hd.method = HTTP_METHOD_POST;
		hd.body = req->s;
		hd.body_size = req->l;
		hd.headers = "Content-Type: application/x-protobuf\r\n";
		resp = string_init(256);
		otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "202") != NULL);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "\"linesOk\":1") != NULL);
		string_free(resp);
		{
			FILE *pf = fopen(path, "r");
			char pbuf[4096];
			size_t pn = 0;

			assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, pf);
			pn = fread(pbuf, 1, sizeof(pbuf) - 1, pf);
			fclose(pf);
			pbuf[pn] = '\0';
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
				strstr(pbuf, "4bf92f3577b34da6a3ce929d0e0e4736") != NULL);
		}
		metric_test_run(CMP_EQUAL,
			"traces_span_calls_total{service.name=\"checkout\",span.name=\"POST /checkout\",span.kind=\"server\",status.code=\"ERROR\"}",
			"traces_span_calls_total", 2);

		string_free(kv);
		string_free(any);
		string_free(res);
		string_free(span);
		string_free(scope);
		string_free(rs);
		string_free(req);
		hd.headers = NULL;
		hd.body = (char *)payload;
		hd.body_size = strlen(payload);
	}

	resp = string_init(256);
	hd.method = HTTP_METHOD_POST;
	hd.headers = "Content-Encoding: gzip\r\n";
	hd.body = "not-gzip";
	hd.body_size = 8;
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strstr(resp->s, "415") != NULL);
	string_free(resp);
	hd.headers = NULL;

	resp = string_init(256);
	hd.method = HTTP_METHOD_GET;
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "405") != NULL);
	string_free(resp);

	resp = string_init(256);
	hd.method = HTTP_METHOD_POST;
	hd.body = "not-otlp";
	hd.body_size = 8;
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
	string_free(resp);

	unlink(path);
}

void do_http_get(char *buf, size_t len, string *response, http_reply_data* http_data, context_arg *carg);

static void otlp_traces_test_drain_forwards(void)
{
	int i;

	if (!ac || !ac->loop)
		return;
	for (i = 0; i < 500; i++) {
		if (!otlp_traces_forward_inflight_get())
			break;
		uv_run(ac->loop, UV_RUN_NOWAIT);
		usleep(2000);
	}
}

void api_test_otlp_traces_extras()
{
	context_arg carg = {0};
	http_reply_data hd = {0};
	string *resp;
	uint64_t seq_before;
	uint64_t seq_after;
	json_t *cfg;

	resp = string_init(256);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, resp);
	hd.method = HTTP_METHOD_GET;
	hd.uri = "/v1/traces";
	do_http_get(NULL, 0, resp, &hd, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "405") != NULL);
	string_free(resp);

	resp = string_init(256);
	hd.method = HTTP_METHOD_POST;
	hd.body = "{\"notResourceSpans\":true}";
	hd.body_size = strlen(hd.body);
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(resp->s, "400") != NULL);
	string_free(resp);

	cfg = json_pack("{s:s,s:s,s:{s:s,s:s}}",
		"name", "fwd-seq-test",
		"forward", "http://127.0.0.1:9/v1/traces",
		"metrics", "enable", "off",
		"logs", "enable", "off");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
	otlp_traces_push(cfg);
	json_decref(cfg);
	carg.otlp_traces = "fwd-seq-test";
	hd.method = HTTP_METHOD_POST;
	hd.body = "{\"resourceSpans\":[]}";
	hd.body_size = strlen(hd.body);
	seq_before = otlp_traces_forward_seq_get();
	resp = string_init(256);
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	string_free(resp);
	seq_after = otlp_traces_forward_seq_get();
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)(seq_after - seq_before));
	otlp_traces_test_drain_forwards();
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)otlp_traces_forward_inflight_get());
	otlp_traces_del(json_pack("{s:s}", "name", "fwd-seq-test"));

	cfg = json_pack("{s:s,s:s,s:s,s:{s:s},s:{s:s}}",
		"name", "fwd-dns-fail",
		"forward", "http://otlp-traces-fwd-dns-fail.invalid/v1/traces",
		"forward_enable", "on",
		"metrics", "enable", "off",
		"logs", "enable", "off");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
	otlp_traces_push(cfg);
	json_decref(cfg);
	carg.otlp_traces = "fwd-dns-fail";
	hd.body = "{\"resourceSpans\":[]}";
	hd.body_size = strlen(hd.body);
	resp = string_init(256);
	otlp_traces_ingest_handler(resp, &hd, NULL, &carg);
	string_free(resp);
	otlp_traces_test_drain_forwards();
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)otlp_traces_forward_inflight_get());
	otlp_traces_del(json_pack("{s:s}", "name", "fwd-dns-fail"));

	cfg = json_pack("{s:s,s:s,s:s,s:{s:s},s:{s:s}}",
		"name", "fwd-redact",
		"forward", "http://user:secret-pass@example.org/v1/traces",
		"forward_enable", "off",
		"metrics", "enable", "off",
		"logs", "enable", "off");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, cfg);
	otlp_traces_push(cfg);
	json_decref(cfg);
	{
		json_t *conf = json_object();
		otlp_traces_node *node = otlp_traces_get("fwd-redact");
		json_t *arr;
		json_t *entry;
		const char *fwd;

		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, node);
		otlp_traces_generate_conf(conf, node);
		arr = json_object_get(conf, "otlp_traces");
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, arr);
		entry = json_array_get(arr, 0);
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, entry);
		fwd = json_string_value(json_object_get(entry, "forward"));
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fwd);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(fwd, "secret-pass") == NULL);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, strstr(fwd, "*******") != NULL);
		json_decref(conf);
	}
	otlp_traces_del(json_pack("{s:s}", "name", "fwd-redact"));
}
