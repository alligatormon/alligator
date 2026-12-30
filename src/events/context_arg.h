#pragma once
#define PORT_SIZE 6
#include <stddef.h>
#define HOSTHEADER_SIZE 232
#define AUTH_SIZE 1024
#define EVENT_BUFFER 65536
#include <uv.h>
#include <sys/socket.h>
#include <stdint.h>
#include "common/atomic.h"
#include <jansson.h>
#include "common/authorize.h"
#include "common/rtime.h"
#include "common/pcre_parser.h"
#include "common/multiline.h"
#include "metric/metrictree.h"
#include "dstructures/tommy.h"
#include "common/netlib.h"
#include "cluster/type.h"

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/bio.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>
#include "dstructures/queue.h"

#include "common/selector.h"
#include "common/url.h"
#include "common/patricia.h"
#include "common/revocation.h"
#include "mapping/type.h"
#include "picohttpparser.h"
#include "events/proxy.h"
#define ENTRYPOINT_RETURN_EMPTY 1
#define ENTRYPOINT_AGGREGATION_COUNT 1
/* docker_sock_state. 0 matches a calloc'd carg. */
enum {
	DOCKER_SOCK_UNKNOWN = 0,
	DOCKER_SOCK_ABSENT = 1,
	DOCKER_SOCK_PRESENT = 2
};
enum ssl_mode { SSLMODE_SERVER, SSLMODE_CLIENT };

struct log_channel;

typedef struct env_struct {
	char *k;
	char *v;

	tommy_node node;
} env_struct;

typedef struct threaded_loop_slot {
	uv_loop_t *loop;
	uv_async_t async;
	uv_mutex_t work_lock;
	tommy_list work_list;
	int work_lock_ready;
} threaded_loop_slot;

typedef struct threaded_loops {
	uv_loop_t **loop;
	threaded_loop_slot *slot;
	alligator_atomic_u64 cur;
	uint64_t max;
	uv_thread_t *threads;
	char *key;
	tommy_node node;
} threaded_loop;

typedef struct metric_datatypes {
	char *key;
	uint8_t type;

	tommy_node node;
} metric_datatypes;

typedef struct amtail_variable amtail_variable;
/* Owned expanded-key reference queued for touched export (no raw variable pointers). */
typedef struct amtail_touch_entry {
	char *key;
	size_t key_len;
} amtail_touch_entry;
struct amtail_context_binding;

/* selector.h already has: typedef struct context_arg context_arg; (C99 forbids a second typedef). */
struct context_arg
{
	char *name;
	char *otlp_traces;
	struct sockaddr_in remote_addr;
	struct sockaddr_storage ping_addr;
	socklen_t ping_addr_len;
	uint8_t ping_ipv6;
	uint8_t ip_version;
	struct sockaddr_in *local_addr;
	//uv_connect_t *connect;
	uv_tcp_t *socket;
	uv_timer_t *tt_timer;
	//uv_handle_t * server;
	uv_fs_event_t fs_handle;
	char *key;
	char *parser_name;
	void *parser_handler;
	void *jmx_cfg;
	uint8_t jmx_cfg_bad;
	char *mesg;
	size_t mesg_len;
	char *stdin_s;
	size_t stdin_l;
	char *auth_header;
	queue *pg_queue;
	char *query_url;
	//char *port;
	uint16_t lock; // lock for aggregator scrape
	/* docker_labels only (unix socket or TCP/TLS). A missing socket and a
	   refused, timed out, or unreachable endpoint log once per state change.
	   PRESENT is set only after connect succeeds, not when the socket file
	   merely exists. docker_sock_state: DOCKER_SOCK_UNKNOWN / ABSENT / PRESENT. */
	uint8_t docker_sock_probe;
	uint8_t docker_sock_state;
	uint8_t data_lock; // lock for parser scrape
	/* Oneshot is waiting on async getaddrinfo; skip crawl re-resolve spam. */
	uint8_t dns_awaiting;
	uint8_t proto;
	uint8_t transport;
	char *transport_string;
	int write;
	//size_t http_body_size;
	//size_t expect_http_length;
	uv_buf_t *buffer;
	size_t buflen;
	//char *http_body;
	regex_match **rematch;
	mapping_metric *mm;
	uint32_t grok_mm_epoch; /* last gps->mm_epoch copied into carg->mm */
	struct phr_chunked_decoder chunked_dec;
	char *bind_address;
	uint16_t bind_port;
	/* UDP DNS probes that share bind_address:port: 1 if this carg uses the shared socket. */
	uint8_t resolver_udp_shared;
	/* 1 while uv_udp_send on this carg is queued (shared or dedicated). */
	uint8_t resolver_udp_send_active;
	/* 1 if carg->rd was allocated for this probe and must be freed with it.
	 * 0 when rd aliases ac->srv_resolver[i] (crawl / APROTO_RESOLVER paths). */
	uint8_t resolver_rd_owned;
	/* resolver_udp_pending* while a shared-socket query is in flight. */
	void *resolver_udp_pending;

	// chunk body read
	string *full_body;
	//int8_t expect_json;
	uint64_t expect_body_length;
	uint8_t no_exit_status;
	uint8_t no_exec_timeout;
	int64_t chunked_expect;
	char *chunked_ptr;
	int8_t (*expect_function)(struct context_arg*, char *, size_t);
	uint8_t expect_count;
	uint8_t read_count;
	uint64_t pingloop;
	double pingpercent_success;
	char *probe_payload;
	size_t probe_payload_len;
	uint32_t icmp_payload_size;
	int icmp_ttl;
	int icmp_tos;
	uint64_t icmp_interval_ms;
	uint8_t icmp_continuous;
	uint8_t icmp_last_ttl;
	/* Outstanding uv_close callbacks for poll + t_{timeout,towrite,seq_timer}. */
	uint8_t icmp_uv_pending;
	/* After handles close: run icmp_finish_oneshot (oneshot delete). */
	uint8_t icmp_finish_pending;
	/* Dup of the ICMP socket watched by poll_socket. carg->fd is the real
	 * socket used for sendto/recvmsg; close that freely. Close this only from
	 * the poll uv_close callback (libuv does not close poll fds). -1 if unset. */
	int icmp_poll_dup_fd;
	uint64_t icmp_duplicates;
	uint32_t icmp_last_rtt_ms;
	uint8_t probe_qr_idx;
	uint8_t probe_qr_done;
	uint8_t probe_regex_fail;
	uint8_t negative_test;
	uint64_t *hist_buckets;
	double hist_sum;
	uint64_t hist_count;

	uint64_t buffer_request_size;
	uint64_t buffer_response_size;

	char *namespace;
	uint8_t namespace_allocated;
	alligator_ht *auth_basic;
	alligator_ht *auth_bearer;
	alligator_ht *auth_other;
	/* Time-based authorize secret. period 0 or empty secret means disabled.
	   authorize_set: cookie=0 header=1 json=2. authorize_validate: cookie=0 header=1.
	   satisfy: any=0 all=1. */
	char *authorize_secret;
	uint64_t authorize_period;
	uint8_t authorize_set;
	uint8_t authorize_validate;
	char *authorize_cookie_name;
	char *authorize_header_name;
	/* Ordered binds mixed into the HMAC message. authorize_peer is the accepted
	   address without a port, filled when the TCP client is accepted. */
	authorize_bind *authorize_binds;
	uint8_t authorize_bind_count;
	/* Set when a configured bind was rejected. Requests are denied. */
	uint8_t authorize_config_error;
	char authorize_peer[AUTHORIZE_PEER_SIZE];
	/* Shared by carg_copy across listener threads. Connections borrow the pointer. */
	struct http_limit *http_limit;
	/* Set when a configured limit could not be installed. Requests are denied. */
	uint8_t http_limit_config_error;
	uint8_t satisfy;
	char *body;
	uint8_t body_read;
	patricia_t *net_tree_acl;
	patricia_t *net6_tree_acl;

	// for process spawn
	uv_process_options_t options;
	uv_pipe_t channel;
	uv_pipe_t child_stdin;
	char *exec_script;
	size_t exec_script_len;
	uv_stdio_container_t child_stdio[3];
	uv_process_t child_req;
	char** args;
	string *work_dir;
	/* Set when process_insert() has linked carg->node into ac->process_spawner. */
	uint8_t process_spawner_registered;
	/* Deferred free after uv_spawn pipes/process handles finish closing. */
	uint8_t process_release_scheduled;
	/* Set from process_try_release until process_finalize; carg must stay alive. */
	uint8_t process_finalize_pending;
	uint8_t process_released;
	/* Diagnostic: set after _on_exit parses stdout (process.c). */
	uint8_t process_exit_parsed;
	size_t process_body_at_exit;

	char *lang;

	char *uvbuf;

	alligator_ht *labels;
	alligator_ht *env;
	json_t *metricstransform;
	char *metric_name_transform_pattern;
	char *metric_name_transform_replacement;
	pcre2_code *metric_name_transform_compiled;
	/* Ingest name filter (entrypoint / aggregate). JSON + compiled rules. */
	json_t *metric_filter;
	struct metric_filter *metric_filter_rules;

	// counters
	uint64_t open_counter;
	uint64_t conn_counter;
	uint64_t read_counter;
	uint64_t write_counter;
	uint64_t timeout_counter;
	uint64_t tls_read_counter;
	uint64_t tls_write_counter;
	uint64_t tls_init_counter;
	uint64_t shutdown_counter;
	uint64_t close_counter;
	uint64_t write_bytes_counter;
	uint64_t tls_write_bytes_counter;
	uint64_t read_bytes_counter;
	uint64_t tls_read_bytes_counter;
	/* Minimum seconds between alligator_session_reads_total / alligator_session_read_bytes_total pushes; 0 = default 10. */
	uint32_t read_metric_interval_sec;
	uint64_t entrypoint_read_metric_last_push_sec;
	/* HTTP entrypoint: allow multiple requests per TCP connection. */
	uint8_t http_keepalive;
	uint8_t http_close_after_response;
	uint32_t http_idle_timeout_sec;
	size_t http_request_size;
	uint8_t http_write_pending;
	uint8_t http_idle_timer_active;
	uv_timer_t *http_idle_timer;

	uint8_t no_metric;
	uint8_t no_collect;
	r_time connect_time;
	r_time connect_time_finish;
	r_time write_time;
	r_time write_time_finish;
	r_time read_time;
	r_time read_time_finish;
	r_time exec_time;
	r_time exec_time_finish;
	r_time tls_connect_time;
	r_time tls_connect_time_finish;
	r_time tls_write_time;
	r_time tls_write_time_finish;
	r_time tls_read_time;
	r_time tls_read_time_finish;
	r_time shutdown_time;
	r_time shutdown_time_finish;
	r_time close_time;
	r_time close_time_finish;

	percentile_buffer* q_request_time;
	percentile_buffer* q_read_time;
	percentile_buffer* q_connect_time;

	uint64_t push_parsing_time;
	uint64_t push_metric_time;
	uint64_t push_split_data;
	uint64_t push_accepted_lines;
	uint16_t pg_http_status;

	void *data; // for parser-data
	/* 1 when data is a strdup owned by this carg (resolve name). Borrowed parser pointers stay 0. */
	uint8_t data_allocated;
	/* Internal: aggregator_oneshot_await wait token. Do not set from parsers. */
	void *oneshot_await;
	char *ns; // for parsers ns
	uint64_t parser_status;
	uint16_t last_http_code;
	int8_t running;

	uv_tcp_t server;
	uv_tcp_t client; // move only with pclient
	uv_pipe_t pclient; // move only with client!
	uv_loop_t* loop;
	int loop_allocated;
	uv_connect_t connect;
	uv_write_t write_req;
	uv_write_t write_tls;
	uv_shutdown_t shutdown_req;
	uv_udp_t udp_server;
	uv_pipe_t *pipe;
	uv_udp_t udp_client;
	uv_udp_send_t udp_send;
	uv_fs_t *open;
	uv_fs_t *read;
	const char *filename;
	char *path;
	uint8_t is_dir;
	/* Optional basename glob (fnmatch) for directory file:// crawl/notify.
	 * Set via aggregate match=/glob=, or auto-extracted from URL basename
	 * containing *, ? or [. Example: file:///var/log/postgresql-2026-08-*.csv */
	char *file_match;
	//uint64_t offset;
	uint64_t files_count;

	uint64_t file_stat;
	char *checksum;
	char *script;
	uint8_t calc_lines;
	uint8_t notify;
	uint8_t state; // stream | begin | save

	uint8_t is_http_query;
	uint8_t follow_redirects;
	uint8_t tls;
	proxy_settings *proxy;
	uint8_t proxy_phase;
	uint8_t proxy_udp_associate;
	uint8_t proxy_udp_control;
	char proxy_hs_buf[PROXY_HS_SIZE];
	size_t proxy_hs_len;
	struct sockaddr_in proxy_udp_relay;
	SSL_CTX *ssl_ctx;
	SSL *ssl;
	BIO *rbio;
	BIO *wbio;
	uint8_t tls_handshake_done;
	char *tls_ca_file;
	char *tls_cert_file;
	char *tls_key_file;
	char *tls_server_name;
	uint8_t tls_verify;
	/* 1 when tls_verify was set by config. 0 is a real "off", not "unset". */
	uint8_t tls_verify_defined;
	uint8_t tls_verify_client;
	/* Offer ALPN "h2" on the client TLS handshake (OTLP/gRPC export). */
	uint8_t tls_alpn_h2;
	/* Entrypoint handler otlp_grpc: HTTP/2 server, not HTTP/1. */
	uint8_t handler_otlp_grpc;
	uint64_t grpc_max_recv;
	uint64_t grpc_max_inflate;
	void *http2_server;
	string *http2_out_pending;
	uint8_t http2_idle_ping;
	/* Oneshot HTTP/2: at least one SETTINGS ACK was written. */
	uint8_t http2_settings_ack_sent;
	/* Offset of the SETTINGS frame whose window delta was already applied.
	 * Later SETTINGS frames (different offset) are applied and ACKed too. */
	uint8_t http2_settings_apply_valid;
	size_t http2_settings_apply_off;
	/* Logged once while pending DATA waits for WINDOW_UPDATE. */
	uint8_t http2_flow_stall_logged;
	/* Bytes of full_body already consumed by otlp_grpc_expect_complete (avoid re-ACKing). */
	size_t http2_feed_offset;
	/* Send flow-control: remaining gRPC-framed body not yet written as DATA. */
	char *http2_send_body;
	size_t http2_send_body_len;
	size_t http2_send_body_off;
	int64_t http2_conn_send_window;
	int64_t http2_stream_send_window;
	uint32_t http2_peer_max_frame;
	uint32_t http2_peer_init_window;
	/* Receive window for peer DATA. 0 means exhausted. Not replenished. */
	int64_t http2_conn_recv_window;
	int64_t http2_stream_recv_window;
	/* Distinguishes exhausted (0) from not-yet-initialized. */
	uint8_t http2_recv_window_inited;
	revocation_policy rev;
	uint64_t rev_gen;

	uv_buf_t write_buffer;
	uv_buf_t user_read_buf;
	char ssl_read_buffer[EVENT_BUFFER];
	char net_buffer_in[EVENT_BUFFER]; // preallocated buffer for uv alloc
	char* ssl_write_buffer;
	uv_buf_t request_buffer;
	uv_buf_t response_buffer;
	string *response; // temporary buffer for pass to parsers

	char host[HOSTHEADER_SIZE];
	char port[PORT_SIZE];
	uint16_t numport;
	char user[AUTH_SIZE];
	char password[AUTH_SIZE];
	uint64_t timeout;
	uint64_t count;
	uv_thread_t thread;
	uint64_t threads; //listener
	char* threaded_loop_name; //aggregator

	uint64_t parsed;

	/* Long-lived HTTP body stream (Kubernetes watch, etc.). */
	uint8_t http_stream_body;
	size_t http_stream_offset;
	void (*http_stream_body_cb)(struct context_arg *carg, const char *data, size_t len);
	void (*http_stream_close_cb)(struct context_arg *carg);

	int64_t ttl; // TTL for this context metrics
	int64_t curr_ttl;
	uint8_t headers_pass;
	uint64_t headers_size;
	uint8_t api_enable;

	alligator_ht *amtail_variables;
	// Incomplete log line buffered between aggregate/file reads for mtail handler.
	string *amtail_tail;

	/* Vector-compatible multiline (amtail / grok / vrl). Config from aggregate
	 * or JSON: start_pattern=, condition_pattern=, multiline_mode=. */
	char *ml_start_pattern;
	char *ml_condition_pattern;
	alligator_ml_mode ml_mode;
	uint8_t ml_enabled;
	alligator_linebuf ml_lb;
	uint8_t ml_lb_ready;
	// Mtail: variables touched in the current handler pass (export + TTL refresh).
	uint32_t amtail_touch_seq;
	amtail_touch_entry *amtail_touch_buf;
	size_t amtail_touch_n;
	size_t amtail_touch_cap;
	/* Wall-clock second of last full mtail export (TTL refresh for idle series). */
	int64_t amtail_last_ttl_refresh_sec;
	/* Seconds between full mtail variable exports (idle-series TTL refresh). 0 = default 10. */
	uint32_t amtail_full_export_ttl_interval_sec;
	// Set after VARIABLE decls from shared bytecode are inserted into amtail_variables.
	uint8_t amtail_variables_prepared;
	/* Per-context amtail binding (lock + owned script node ref); owned by amtail runtime. */
	struct amtail_context_binding *amtail_binding;

	/* Per-stream avrl/VRL runtime (opaque vrl_stream* owned by this carg). */
	void *vrl_stream;
	/* Per-aggregate supervisor log tail state (opaque sup_log_state* owned by this carg). */
	void *supervisor_log_state;
	uv_idle_t filetailer_restart_idle;
	uint8_t filetailer_restart_idle_active;
	/* Paths with read_dirty that need another open→read→close (directory
	 * aggregates). Replaces the old single filetailer_restart_path which
	 * lost catch-up when sibling files overwrote the slot. */
	alligator_ht *filetailer_pending;
	/* Last path started by the fair idle drain (round-robin cursor). */
	char filetailer_rr_after[1024];
	uint8_t remove_from_hash; // enable if deleting 1 object

	char *url;

	void *srv_carg;


	// unixgram info
	struct sockaddr_un *local;
	socklen_t local_len;
	struct sockaddr_un *remote;
	socklen_t remote_len;
	int fd;

	int log_level;
	/* 1 when log_level was set for this context (including L_OFF). 0 = inherit ac->log_level. */
	uint8_t log_level_defined;
	struct log_channel *log_ch;
	/* Raw stream sinks (file/kmsg/socket passthrough).
	 * log_ch_raw / log_ch_out: owned pointer arrays (free with free()); channel
	 * objects live in ac->log_channels. Accept paths must log_channel_list_dup
	 * after memcpy so client teardown does not free the listener's arrays.
	 * log_ch_raw_tail: owned incomplete-line buffer (string_free); reset to NULL
	 * on accept (do not share the listener's tail). */
	struct log_channel **log_ch_raw;
	size_t log_ch_raw_n;
	string *log_ch_raw_tail;
	/* Transformed log sinks (VRL .log/.logs, grok, amtail emit_log). Independent of log_ch_raw. */
	struct log_channel **log_ch_out;
	size_t log_ch_out_n;
	int64_t context_ttl;

	//uint64_t sequence_size;
	uint64_t sequence_done;
	uint64_t sequence_success;
	uint64_t sequence_error;
	uint64_t packets_send_period;
	uint64_t timeout_time;
	uint64_t sequence_time;
	uint16_t sequence_id;
	uint16_t packets_id;
	uint8_t check_receive;

	uv_poll_t poll_socket;
	uv_async_t entrypoint_stop_async;
	uint8_t entrypoint_stop_async_ready;
	uv_poll_t *dynamic_socket;
	uv_timer_t t_timeout;
	uv_timer_t t_towrite;
	uv_timer_t t_seq_timer;
	uv_timer_t resolver_timer;

	char *rrtype;
	uint8_t rrtype_allocated;
	uint32_t rrclass;
	uint8_t resolver;
	/* Hostname probe from aggregator_get_addr, not a permanent dns aggregate. */
	uint8_t resolver_ephemeral;
	uint8_t resolver_ephemeral_freeing;
	/* 1 when the latest DNS reply contained at least one usable A/AAAA RR
	 * (waiters were restarted); 0 for NXDOMAIN/SERVFAIL/empty/malformed. */
	uint8_t dns_usable;
	/* 1 once alligator_dns_resolution_status was emitted for this attempt;
	 * prevents duplicate outcome rows from the read and fail paths. */
	uint8_t dns_status_reported;
	/* resolver_del waits for embedded resolver_timer uv_close before carg_free. */
	uint8_t resolver_del_pending;
	/* Outstanding uv_close / shared-send completions before carg_free. */
	uint8_t resolver_ephemeral_closes;
	/* Release is waiting for resolver_send_udp (shared bind; no udp_client close). */
	uint8_t resolver_ephemeral_wait_send;
	void *rd; //resolver_data
	r_time resolve_time;
	r_time resolve_time_finish;
	r_time total_time;
	r_time total_time_finish;

	uint32_t ping_key;

	char *cluster;
	uint8_t cluster_size;
	cluster_node *cluster_node;
	char *instance; // only for entrypoint, not aggregate!
	uint8_t rreturn; // only for entrypoint, not aggregate!
	uint8_t metric_aggregation; // only for entrypoint, not aggregate!
	/* Metrics exposition format for prometheus handler scrape (0=prometheus, 1=openmetrics). */
	uint8_t metrics_openmetrics;
	uint8_t metrics_openmetrics_set;
	char **pquery; // parser query
	uint8_t pquery_size;

	// overwrited period
	uint64_t period;
	uv_timer_t *period_timer;

	struct context_arg *parental_carg;

	tommy_node node;
	tommy_node context_node;
	tommy_node ping_node;
};

context_arg *carg_copy(context_arg *src);
context_arg* context_arg_json_fill(json_t *root, host_aggregator_info *hi, void *handler, char *parser_name, char *mesg, size_t mesg_len, void *data, void *expect_function, uint8_t headers_pass, uv_loop_t *loop, alligator_ht *env, uint64_t follow_redirects, char *stdin_s, size_t stdin_l);
alligator_ht *env_struct_parser(json_t *root);
alligator_ht* env_struct_duplicate(alligator_ht *src);
json_t* env_struct_dump(alligator_ht *src);
void env_struct_duplicate_foreach(void *funcarg, void* arg);
void env_struct_free(void *funcarg, void* arg);
void carg_inherited_uv_reset(context_arg *carg);
void carg_uv_detach_timers(context_arg *carg);
/* Stop/close embedded UV handles still registered on carg->loop. Caller must
 * drain the loop (uv_run) before carg_free() so close callbacks finish first. */
void carg_close_embedded_uv_handles(context_arg *carg);
void carg_free(context_arg *carg);
void aconf_mesg_set(context_arg *carg, char *mesg, size_t mesg_len);
void env_struct_push_alloc(alligator_ht* hash, char *k, char *v);
int env_struct_compare(const void *arg, const void *obj);
void env_free(alligator_ht *env);
void carglog(context_arg *carg, int priority, const char *format, ...);
void carglog_raw(context_arg *carg, const char *data, size_t len);
/* Emit one transformed log line/document to all carg->log_ch_out sinks (no-op if unset). */
void carg_emit_log(context_arg *carg, const char *data, size_t len);
/* Emit a flat JSON document to all carg->log_ch_out sinks (does not wrap as {"message":...}). */
void carg_emit_log_document(context_arg *carg, json_t *doc);
/* Bind log_channel_raw / log_channel_out from JSON string or array of strings. */
void carg_bind_log_channel_raw(context_arg *carg, json_t *node);
void carg_bind_log_channel_out(context_arg *carg, json_t *node);
/* After accept memcpy: own independent log_ch_raw/out arrays; clear raw_tail. */
void carg_accept_dup_log_channels(context_arg *client, context_arg *listener);
/* Free owned log_ch_raw/out arrays + raw_tail on accept-client teardown (not carg_free). */
void carg_accept_free_log_channels(context_arg *carg);
void carg_or_glog(context_arg *carg, int priority, const char *format, ...);
void parse_add_label(context_arg *carg, json_t *root);
void parse_metricstransform(context_arg *carg, json_t *root);
void parse_metric_name_transform(context_arg *carg, json_t *root);
void parse_metric_filter(context_arg *carg, json_t *root);

/* Init carg->ml_lb once; attach multiline assembler if ml_enabled. */
int carg_linebuf_ensure(context_arg *carg);
void thread_loop_set(char *key, uint64_t size);
void thread_loop_free(void);
threaded_loop *get_threaded_loop(char *key);
uv_loop_t *get_threaded_loop_t(char *key);
uv_loop_t *get_threaded_loop_t_or_default(char *key);
uv_loop_t *threaded_loop_pin_loop(threaded_loop *thl, const char *pin_key);
int threaded_loop_queue_work(uv_loop_t *loop, void (*fn)(void *), void *arg);
int threaded_loop_is_worker(uv_loop_t *loop);
uint64_t get_threads_num(json_t *value);
int carg_set_socket_addr(struct sockaddr_in **addr, char *address, uint16_t port);