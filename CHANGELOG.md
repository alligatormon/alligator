Changelog

## 3.5.0

- **ttl:** process self-metrics (`alligator_version`, `alligator_expire_backptr_violations`, `alligator_sortplan_entries`, and the other general-loop series previously written with no context) use the immutable `_internal` context with a fixed 60s TTL. A large global `ttl` no longer keeps those series alive. They stay in the default namespace.

- **cluster:** Maglev label `sharding_key` lookup uses `metrictree_hashfunc_get`, matching label HT inserts. The previous `tommy_strhash_u32` search missed labels on the default XXH3 hash, so a label-only `sharding_key` produced an empty Maglev key.

- **probe:** `GET /probe` WebSocket and DNS kicks are oneshot. WebSocket kicks honor module `timeout`, emit `probe_success` on failure/timeout, and remove the aggregator after handshake, connect failure, or timeout (no reconnect). DNS `/probe` owns the query type, runs once via `resolver_timer`, and removes the resolver aggregator after the answer, timeout, or transport failure, with `probe_success` on transport failure; `resolver_timer` is closed before `carg_free`. Scheduled `aggregate { blackbox ws://… }` still reconnects. See `doc/probe.md`.

- **otlp traces:** fixed a double free of the traces table on shutdown, which crashed Alligator on `SIGTERM` under musl.

## 3.4.2

- **system / NVMe SMART:** the controller SMART/Health log is read from `/dev/nvmeX` with NSID `0xffffffff` (fallback `0`) and exported as `disk=nvmeX` `nsid=0`. Per-namespace SMART runs only when Identify Controller LPA bit 0 is set, and keeps `disk=nvmeXnY`. ioctl `< 0` is logged as errno; a positive return is the NVMe status. Temperature `0` K is skipped. See `doc/system.md`.

- **system / disk I/O:** `disk_io_bytes_total` multiplies `/proc/diskstats` sector counters by 512 (kernel standard 512-byte sectors), including partitions. Does not use `hw_sector_size`.

- **system / cpufreq:** missing cpufreq sysfs files are skipped instead of exporting `cpu_frequency_hertz` `0`. If `cpuN/cpufreq` is absent, `cpufreq/policy*` is mapped with `related_cpus` / `affected_cpus`.

- **system / files:** `get_file_size()` and `get_file_atime()` return `0` when `stat` fails, so a missing `/var/log/btmp` no longer exports garbage `btmp_file_size_bytes`.

- **system / wifi:** nl80211 Generic Netlink skips ACK, binds the socket, and logs dump failures. An interface is kept when frequency is unknown. AP `wifi_station_info` comes from `GET_INTERFACE` (interface MAC, `NL80211_ATTR_SSID`, `mode=ap`), because the scan cache often has no local BSS and no `NL80211_BSS_STATUS`. AP_VLAN is not exported: it shares the parent AP MAC and has no SSID of its own. `GET_SCAN` exports `wifi_station_info` only when BSS status is present, and not on AP or AP_VLAN interfaces. Neighbor BSS entries without status are not exported. Associated client/ad-hoc BSS entries keep `mode=client` / `ad-hoc` from BSS status.

## 3.4.1

- **exec / prometheus_metrics:** `prometheus_metrics` and `process` register a NULL parser handler, and `alligator_multiparser` then uses the default OpenMetrics parser. Since 1.14.205 (`1762bd6`, 2026-06-18) a normal `exec://` exit parsed stdout only when `parser_handler` was set. A script that printed Prometheus text and exited 0 still exported `alligator_process_exit_status`, and its series never appeared. The timeout path still parsed stdout that had already been printed. Stdout EOF and a normal process exit now parse that body again when the handler is NULL. See `doc/parsers/prometheus_metrics.md`.

- **docs:** `doc/parsers/prometheus_metrics.md` describes collecting a local script that prints Prometheus text or OpenMetrics on stdout with `prometheus_metrics 'exec://…'`. The aggregate `script` key is the path stored on the context; the `exec://` command is the URL. Kafka broker JMX is documented as a native `jmx` scrape, and jmx_exporter stays the optional sidecar path. See `doc/parsers/kafka.md`.

## 3.4.0

- **jmx:** native JRMP/RMI client for the JMX 1.4 RMI connector. `aggregate { jmx …; }` accepts `jmx://`, `tcp://`, `tls://`, and `service:jmx:rmi:///jndi/rmi://host:port/jmxrmi`, with an optional `?object=` glob. The scrape uses the standard TCP/TLS client, looks up the registry, calls `RMIServer.newClient`, then reads attributes with `queryNames`, `getMBeanInfo`, and bulk `getAttributes`. An attribute omitted from the bulk reply is retried once with `getAttribute`. `username` and `password` call `newClient` with the standard two-element string array; a failed login fails the scrape with `jmx authentication failed`. Registry TLS (`jmx_registry_tls`, on by default for `tls://`) and connector TLS (`jmx_connector_tls` `auto`, `on`, or `off`) are independent. A cleartext lookup may still return `javax.rmi.ssl.SslRMIClientSocketFactory`, and that connector hop then uses TLS. Certificate verification stays on unless `tls_verify=off` is set; `tls_ca`, `tls_certificate`, `tls_key`, and `tls_server_name` reuse the existing TLS settings. Java 8 dynamic proxies are accepted for `RMIServer` and `RMIConnection` when the handler is the standard RMI invocation handler. ObjectName and attribute filters (`jmx_include_object_name`, `jmx_exclude_object_name`, `jmx_include_attribute`, `jmx_exclude_attribute`, `jmx_include_object_attributes`, `jmx_exclude_object_attributes`) run before collection; excludes win. `CompositeData` and `TabularData` are flattened to depth 8. `java.util.Date` and the SQL date types are Unix epoch milliseconds. An enum is emitted as `1` with the constant in `jmx_enum`. Boolean attributes are `0` or `1`. Default series are `jmx_value` with ObjectName labels, plus `jmx_up`, `jmx_mbeans`, and `jmx_samples`. `jmx_rules` applies a documented subset of Prometheus JMX Exporter rules: the first match wins, and a sample that matches no rule is dropped when any rule is set. `jmx_exporter_names=on` emits the exporter default metric names; `jmx_lowercase_output_name=on` lowercases those names. A scrape reads up to 100000 MBeans after ObjectName filters, 64 readable attributes per MBean, and 100000 samples, and logs a warning when a limit stops collection. IIOP, JMXMP, and `/stub/` service URLs are rejected. See `doc/parsers/jmx.md`.

- **entrypoint / OTLP traces:** `handler prometheus` accepts `POST /v1/traces` as JSON or protobuf, including `Content-Encoding: gzip`. Each span is processed on its own. With no `otlp_traces` block the entrypoint uses the built-in defaults: RED metrics on, error span and event logs, and no forward. A named `otlp_traces` policy is selected with entrypoint `otlp_traces <name>`. `forward` queues the ingest payload to a Jaeger or OTLP HTTP URL; `forward_enable off` keeps the URL and stops forwarding. Gzip bodies are inflated first and forwarded with the original `Content-Type`. The handler does not wait for the backend, local metric and log filters leave the forwarded payload unchanged, and at most 64 forwards may be in flight (`alligator_otlp_traces_forward_total{result="drop"}` counts the rest). URL `user:pass@host` is sent as HTTP Basic auth. Metrics are `traces_span_calls_total`, `traces_span_errors_total`, and the `traces_span_duration_seconds` histogram. Default labels are `service.name`, `span.name`, `span.kind`, and `status.code`. `trace_id`, `span_id`, `db.statement`, `url.full`, and user ids are left out of metric labels. Default kinds are `server`, `client`, `consumer`, and `producer`; `internal` is included only when listed in `include_kind`. Logs write one JSON document per span and per span event to `log_channel_out`, errors only by default, and every line keeps `trace_id`. Optional entrypoint `vrl` remaps the document the same way as `/v1/logs`. Default excluded attributes are `db.statement` and `http.request.header.authorization`. Caps per request: 10000 spans, 128 attributes, 128 events. A successful ingest returns `202`; any invalid span returns `400`. Counters: `alligator_otlp_traces_spans_total{result}`, `alligator_otlp_traces_requests_total{status}`, `alligator_otlp_traces_forward_total{result}`. gRPC trace Export uses the same span processing. See `doc/metric-receive.md`.

- **entrypoint / OTLP gzip and gRPC receive:** HTTP `/v1/metrics`, `/v1/logs`, and `/v1/traces` accept `Content-Encoding: gzip`. Other encodings return `415`. A truncated gzip body, or an inflate over the 16 MiB cap, returns `400`. `handler otlp_grpc` listens on a dedicated port for unary OTLP Export of metrics, logs, and traces (`MetricsService/Export`, `LogsService/Export`, `TraceService/Export`). Cleartext clients use HTTP/2 prior knowledge. TLS selects ALPN `h2`. Prometheus scrape and HTTP `/v1/*` stay on `handler prometheus`. gRPC gzip is accepted when the compress flag is `1` and `grpc-encoding` is `gzip`; responses stay uncompressed. `grpc_max_recv` defaults to 4 MiB and `grpc_max_inflate` defaults to 16 MiB. At most 32 streams are accepted on one connection. `allow`, `auth`, `authorize`, `limit`, `log_channel_out`, and `otlp_traces` reuse the HTTP ingest policy; auth is read from gRPC metadata. Failures still use HTTP/2 `200` with a gRPC trailer: `12` unknown method, `3` bad content-type, gzip, or protobuf, `9` rejected `limit { }`, `16` missing auth, `7` rejected auth, `8` rate limit or payload over the cap, `14` no parser context. An `allow` denial closes the connection before any gRPC response. Counters include `alligator_otlp_grpc_requests_total{signal,status}`, `alligator_otlp_grpc_connections_total`, `alligator_otlp_grpc_streams_total`, `alligator_otlp_grpc_gzip_total{result}`, `alligator_otlp_grpc_auth_failures_total`, and `alligator_otlp_grpc_drops_total`. See `doc/metric-receive.md`.

- **supervisor (aggregate parser):** native `supervisor` handler scrapes `supervisord` over XML-RPC with one `system.multicall` request (`getAllProcessInfo`, `getState`, `getPID`, `getAPIVersion`, `getSupervisorVersion`, `getIdentification`) and/or tails the main `supervisord.log` for lifecycle counters (`spawned`, `success`, `exited`, `stopped`, `gave up`). Supports HTTP/HTTPS/unix sockets, per-item multicall faults, numeric XML entities, and emits process/group state and log event metrics; resource usage stays with the system process collector or cAdvisor.

## 3.3.1

- PowerDNS: fixed `powerdns_parser_push()` is registered at startup. The parser existed, but it was never pushed, so PowerDNS aggregates produced no series.

## 3.3.0

- **grok:** `type none;` ships named captures to `log_channel_out` and emits no series (primary or `counter` / `gauge` / `bucket` / `quantiles` / `splited_*`). `name` stays the pattern id. Without `log_channel_out` a match produces nothing. mtail already skips `hidden` variables; see `doc/mtail/README.md`.

- **entrypoint / raw TCP push:** `tcp_server_release_client` again feeds non-HTTP
  payloads (StatsD, Graphite, plain metrics) into `alligator_multiparser` when
  the default prometheus handler is used (`parser_handler == NULL`). 3.2.0
  required a non-NULL `parser_handler` on close, so TCP push to pushgateway-style
  entrypoints was accepted on the socket but never parsed; `/metrics` kept
  serving stale persisted series. Auth-configured entrypoints still skip the
  raw close-path parse so TCP cannot bypass HTTP auth.

## 3.1.0

- **system / firewall (nftables, BSD):** nftables set sizes `nfset_address_total` / `nfset_ports_total` → `nfset_addresses` / `nfset_ports` — they are GAUGEs, so the `_total` counter suffix was wrong. FreeBSD/macOS `firewall_works` → `firewall_up`, matching the `*_up` status convention. `firewall_bytes_total` / `firewall_packets_total` were already correct in both collectors.

- **system / thermal:** `core_temperature_celsius` is emitted for unlabeled `temp*_input` (Raspberry Pi `cpu_thermal` / `rp1_adc` have no `temp*_label`). Also `hwmon_alarm` (`in0_lcrit_alarm`, …), `hwmon_pwm`, `/sys/class/thermal` zones/trips/cooling devices, and Raspberry Pi firmware `get_throttled` (`raspberrypi_throttled*`, with `vcgencmd` fallback).

- **system / device-tree:** `system_product_name` / `system_serial` from `/proc/device-tree` is a DMI/SMBIOS fallback (skipped when `/sys/class/dmi/id/product_name` or `product_serial` is non-empty). Not part of `get_thermal()`; still runs when DMI files are absent (Raspberry Pi), including in containers.

- **system / uptime:** `system_uptime_seconds` is still the age of PID 1 (the old LXC method), but from `/proc/1/stat` `starttime` ticks / USER_HZ subtracted from `/proc/uptime` instead of `stat(/proc/1)` atime. Classic LXC / Docker / nspawn expose host `/proc/uptime`; the difference is container age. Bare metal PID 1 starts near boot so the value matches kernel uptime. Detect lxcfs via FUSE on `/proc/uptime` (`statfs` `FUSE_SUPER_MAGIC`) or `/proc/self/mountinfo` (then `/proc/1/mountinfo`) for a `/proc/uptime` mount of `fuse.lxcfs`/`lxcfs`, and keep `/proc/uptime` as-is (lxcfs does not virtualize PID 1 starttime). Do not use `/proc/1` atime: procfs is often `noatime` so atime is epoch and uptime became wall clock.

- **system / os-release:** match `NAME=` / `VERSION=` / `PRETTY_NAME=` exactly (do not treat `VERSION_ID` as `VERSION`); uninitialized `version` on rolling images such as Arch Linux ARM is gone; fall back to `VERSION_ID` then `BUILD_ID`.

- **system / cpufreq:** skip `cpu_throttle_*` when `thermal_throttle/` is absent (ARM) instead of emitting zeros from `getkvfile` on ENOENT.

- **nvme:** Identify WCTEMP/CCTEMP are Kelvin; `nvme_temperature_threshold_celsius` now subtracts 273 like the live SMART temperature.

- **gearmand:** status parser bounds tab/numeric field reads to the remaining TCP payload so a trailing non-numeric line after function rows cannot scan past the buffer end.

- **security / url schemes:** remote config sources no longer accept `exec://` by default. New global `url_scheme_allow` lists schemes permitted for the HTTP API, etcd/consul configuration and discovery, and Kubernetes annotation scrape URLs (local file/env config is unchanged). Default is every built-in scheme except `exec`, `file`, `unix`, and `unixgram`. URLs such as `http://unix:/…` (and the same `tcp`/`tls`/`udp`/`dtls`/`fastcgi`/`https` forms) require an explicit `unix` entry on the allowlist; `scheme://unixgram:` requires `unixgram`. Absolute HTTP `Location` redirects must be `http://` or `https://` and cannot use `://unix:` / `://unixgram:` transports. Kubernetes annotation `alligator/<port>-proto: exec` is rejected; scrape `proto`/`path` cannot retarget another host and operator handlers that inject API tokens are blocked on pod scrapes. **exec** stdin/env values are single-quoted for `/bin/sh -s` with POSIX `'` escaping. Helm chart `config.entrypoint.api` defaults to **off**.

- **log_channel / TCP+HTTP buffer:** named TCP and HTTP destinations buffer outbound lines in memory (default `8MB`) and optionally spill to disk (`buffer_disk`, default cap `256MB`) before the socket write. Multithreaded entrypoints only enqueue under a mutex; disk migrate/refill runs on a shared worker pool sized by `buffer_threads` (also the TCP in-flight write depth). Drops use `buffer_full` / `too_large` only after every enabled tier is full. `buffer_memory 0` keeps the legacy one-slot `busy`/`disconnected` behavior. Gauge: `alligator_log_channel_buffer_bytes{channel,tier}`.

- **system / ttl:** `system { ttl <time>; }` (JSON `"system": { "ttl": … }`) overrides host-metric TTL on `system_carg`. Global `ttl` still inherits into `system_carg` (with floor **600s**) unless `system { ttl }` was set. Default remains **600s**; values `< 600` (including `≤ 0`) clamp to 600 so slow collectors (e.g. `packages` ~5m) do not expire between scrapes. `cadvisor` keeps its own carg TTL.

- **cadvisor / docker:** a down docker endpoint no longer logs `tcp client: connect failed` on every scrape. `docker_labels` (unix socket or TCP/TLS) logs once at info when the endpoint disappears and once when a connection succeeds again, and retries on the next aggregator cycle. A missing unix socket (`ENOENT`) skips the connect. A leftover socket file is not treated as recovery: a refused connect stays silent after the first absence line. Refused, timed out, unreachable, and reset connections are the same one-shot info. `alligator_session_connect_ok{parser="docker_labels"}` stays 0 until a connect succeeds. Permission and other errors still use the normal connect path.

## 3.0.2

- **system / wireguard:** WireGuard metrics are no longer collected under
  `network`. Enable them explicitly with `system { wireguard; }`. The genetlink
  `WG_CMD_GET_DEVICE` dump autoloads the kernel `wireguard` module, so the
  collector is opt-in like `wifi` / `ethtool`.

## 3.0.1

- **metrictree / logging:** OTLP (and any) metric-tree serialize no longer
  self-deadlocks when a name transform logs at INFO. Serialize holds the tree
  `rwlock` for read; `metricstransform` logging then accounted the write via
  `metric_update`, which takes a write lock on the same tree. A thread cannot
  upgrade rdlock→wrlock, so the event loop hung in `futex_wait` after the first
  `metricstransform: metric name …` line. A thread-local nest now records every
  metrictree `rwlock` hold; `log_channel_account` returns before `metric_update_*`
  when the lock is already held. The log line is still written.

- **aerospike:** namespace-scoped metrics are exported again. Current servers answer
  `namespaces` with `namespaces\t<name>\n` and `namespace/<name>` with
  `k=v;k=v\n`, i.e. without a trailing `;` after the last element. The 3.0.0 list
  parser required a `;`, so the last namespace of every node was dropped: nodes
  with one namespace lost all namespace families (`aerospike_client`,
  `aerospike_query`, `aerospike_migrate`, `aerospike_master_objects`, …), nodes
  with two namespaces silently lost the second. The list iterator and the body
  parser now terminate a field at `;`, `\r`, `\n` or the end of the buffer and
  still accept servers that append a trailing `;`. The info response is also
  parsed only once the 8-byte frame announces its full payload, so a body split
  across TCP segments is no longer truncated at the first segment.

## 3.0.0

- **kubernetes_operator:** fixed four bugs that made the native operator reconcile zero targets. `mesg_func` received the `aggregate_context` but was cast to `kubernetes_operator_opts`, so `node_local` / `node_name` were read from unrelated struct fields and produced a malformed `fieldSelector` (API server `400 Bad Request`); options are now taken from `actx->data`. The aggregate URL query (`?node_local=on`, `namespace=…`) is no longer prepended to the request path (`GET /?node_local=on/api/v1/pods/…`) because it is already parsed into the options; the same fix applies to `kubernetes_ingress`. `data_func` no longer double-frees the previous options (they are released by the config layer), which corrupted the heap on reload and crashed with two operator aggregates. An uninitialized stack `alligator_ht` in `kubernetes_reconcile_pod` crashed with SIGSEGV as soon as a labelled pod carried `alligator/<port>-*` annotations. Aggregate options are now read after the `?` of the request target, because for HTTP(S) aggregates `parse_url()` keeps the whole target in `hi->query` (`/?node_local=on&…`) — previously `node_local`, `watch` and `namespace` were silently dropped for the documented `https://kubernetes.default.svc/?node_local=on` form. An explicit `node_local=off` now wins over `NODE_NAME` instead of being overridden by it. A `mesg_func` returning `(string*)-1` no longer registers an empty aggregator (it reconnected every period and sent nothing), and the watch stream now keeps its own copy of the operator options, so a config re-apply can no longer leave it with freed memory.

- **Helm chart (`deploy/charts/alligator`):** OTLP export for operator mode — new `otlp.*` values render `scheduler` + `action` (`datasource internal`) with optional client TLS Secret, metric-name prefix and `add_label`s; new `extraEnv` / `extraVolumes` / `extraVolumeMounts` and `config.extra` escape hatches; `daemonset.command` now defaults to `/usr/bin/alligator`, because the published image uses a shell-form `ENTRYPOINT` that silently drops `args` (the rendered ConfigMap was ignored); `extraEnv` overrides built-in env without duplicate keys. Docs fixed: `alligator.io/enabled=true` is mandatory, the `alligator/scrape` annotation alone never matches the API label selector.

- **firewall (iptables parser):** rule counters `firewall_bytes` / `firewall_packets` → `firewall_bytes_total` / `firewall_packets_total`, matching the chain-policy counters and the nftables system collector; `dashboards/alligator-firewall.json` updated.
- Parsers (OpenMetrics naming/types follow-up, wave 2):
  - **druid:** literal camelCase → snake_case (`self_discovered`, `is_leader`, `curr_size`, …); compaction dynamic keys camel→snake; broker/historical loadstatus → `*_inventory_initialized` / `*_cache_initialized`; labels `data_source` / `group_id` / `detailed_state`.
  - **unbound:** `unbound_query_edns_do_total`, `unbound_num_total`, `unbound_time_elapsed_seconds_total`.
  - **couchbase:** labels `bucket_type` / `node_uuid` (was camelCase).
  - **beanstalkd:** counter families gain `_total` (`cmd_*`, `total_*`, `job_timeouts`, `uptime`, tube stats).
  - **proxysql:** global/pool COUNTER metrics gain `_total`.
  - **frr:** drop false `_total` on gauges (`frr_bgp_*_count`, `frr_routes` / `frr_routes_fib`, peer prefix counts).
  - **openclaw:** `openclaw_cron_jobs_total` → `openclaw_cron_jobs` (gauge).
  - **elasticsearch:** `elasticsearch_indice_*` → `elasticsearch_index_*` (label `index`).
  - **clickhouse:** `clickhouse_replica_total` → `clickhouse_replicas` (gauge).
- Parsers (OpenMetrics naming/types follow-up):
  - **beanstalkd:** `beanstalkd_error` → `beanstalkd_errors_total` (increments via `metric_update`); `cmd_*` / `total_*` / `uptime` / `job_timeouts` typed as COUNTER (incl. `plain_parse` family callback).
  - **auditd:** `auditd_event` → `auditd_events_total`; labels `auid`/`uid`/`gid` (lowercase).
  - **gearmand:** `gearmand_total` / `gearmand_server_total` → `gearmand_jobs` / `gearmand_server_jobs` (gauges, not counters).
  - **nifi / hadoop:** prefixes `nifi_` / `hadoop_` (lowercase); dynamic keys normalized + lowercased; Hadoop label `modeler_type`.
  - **nats:** COUNTER for cumulative `*_total` / in|out msgs|bytes / http_req_stats; route/varz counters gain `_total` where missing.
  - **squid:** `mgr:counters` emitted as COUNTER; names ending in `_total` typed as COUNTER elsewhere.
  - **consul:** prefix `consul_` when missing; Counters get `_total`; Samples stay gauges; values via `json_number_value` (no float→0).
  - **snmp:** Counter32/Counter64 BER tags set `# TYPE` to COUNTER (names unchanged).
  - **labels:** OpenStack `admin_state` / `disabled_reason`; Couchbase `status_id` / `design_document` / `error_message` + name normalizer on dynamic keys; Druid `data_source` / `group_id`.
  - **opennebula:** datastore metrics use label `name` (was misleading `hostname`).
- Parsers (OpenMetrics typing/naming): **powerdns** — hyphens normalized; cumulative stats → `COUNTER` + `_total` (incl. `*_answers_bytes_total`; only true cache/memory `*_bytes` stay gauges), size/latency/uptime/`xfr_queue` stay gauges; **flower** — cluster `flower_cluster_tasks_*` / per-worker `flower_tasks_*_total` with correct COUNTER/GAUGE (replaces `flower_tasks_total_*` and untyped gauges); **keepalived** — lowercase `keepalived_*` / `keepalived_data_*`, stats counters + `_total`, data `… counter` → `*_total`; **varnish** — use varnishstat `flag` (`c`→COUNTER+`_total`, else GAUGE) and description as HELP.
- Parsers: more OpenMetrics unit/name fixes — `ntp_precision_seconds` (was ms); lighttpd `requests_total` parse fix; flower `succeeded`/`worker_up` and shared total/worker task families; `frr_bfd_peer_uptime_seconds`; `monit_service_response_time_seconds`; redis memory/cpu/errors/ttl (`*_bytes`, `redis_cpu_seconds_total`, `redis_errors_total`, `redis_avg_ttl_seconds` ms→s); httpd Prom-style families; ProxySQL/PgBouncer latency/wait → seconds; squid/opennebula/openstack/aerospike sizes → bytes (aerospike `*_kbytes`→`*_bytes` ×1024; opennebula datastore MB→bytes); druid task duration → seconds; memcached listen-disabled → seconds; dnsmasq/nsd/openvpn/named/nats/wazuh/squid fqdn+disk counters gain `_total`. Elasticsearch left unchanged.
- Squid `mgr:mem`: actually export per-pool gauges (`squid_pool_*`); former skipped chunk/allocated counts; `*_kb` / `kilobytes_per_chunk` → `*_bytes` / `chunk_size_bytes` (×1024); empty TSV cells no longer shift columns. PgBouncer/Odyssey system test expectations updated for `*_wait_seconds`.
- OpenNebula: VM `TEMPLATE/MEMORY` is MB → `opennebula_monitoring_vm_memory_bytes` uses ×1024² (was ×1024).
- Flower: cluster totals restored as `flower_tasks_total_*` (separate from per-worker `flower_tasks_*{worker}`); keep `succeeded` spelling / `flower_worker_up`.
- Aerospike: keep signed INT stats as signed (do not cast negatives to uint).
- Redis: Commandstats remapped to OpenMetrics units — `redis_cmdstat_calls` → `redis_cmdstat_calls_total`, `redis_cmdstat_usec` → `redis_cmdstat_duration_seconds_total` (µs→seconds), `redis_cmdstat_usec_per_call` → `redis_cmdstat_duration_seconds`. Docs list metric families (`doc/parsers/redis.md`).
- PHP-FPM: parser was unfinished (not registered in `aggregate_ctx`, HTTP `mesg` sent HAProxy `show sess\n`, generic `json_query` dump). Now registers `php-fpm`, scrapes status `?json` via HTTP, exports pool gauges/counters (`php_fpm_up`, `php_fpm_listen_queue`, `php_fpm_accepted_connections_total`, …) and optional `php_fpm_process_state` for `?full`. Docs: `doc/parsers/php-fpm.md`. Grafana dashboard: `dashboards/alligator-php-fpm.json`.
- uWSGI: fixed idle count (was using leftover `tvalue`), avg_rt is mean not sum, optional fields no longer skip the rest of a worker; counters renamed with `_total` / seconds / bytes (`uwsgi_worker_requests_total`, `uwsgi_worker_running_time_seconds_total`, `uwsgi_worker_avg_response_time_seconds`, …); added `uwsgi_up` / `uwsgi_workers` / `uwsgi_worker_busy`. Docs fixed (removed erroneous php-fpm `pm.status_path` note). Grafana dashboard: `dashboards/alligator-uwsgi.json`.
- RabbitMQ: docs now catalog metric families and cardinality caveats (`doc/parsers/rabbitmq.md`).
- Parsers (breaking metric renames toward OpenMetrics / exporter-style names):
  - **Unbound:** histogram fixed for Prometheus (`unbound_duration_microseconds{bucket=µs}` → cumulative `unbound_response_time_seconds_{bucket,sum,count}` with `le` in seconds, like unbound_exporter); timing/counters renamed (`unbound_recursion_time_seconds_*`, `unbound_queries_total{thread}`, `unbound_unwanted_*_total`, `unbound_time_up_seconds_total`, `unbound_memory_caches_bytes`, …); added `unbound_up`.
  - **ClickHouse:** `Clickhouse_System_*` → `clickhouse_metrics_*`; `Clickhouse_Asynchronous_*` → `clickhouse_async_metrics_*`; `Clickhouse_Events_*` → `clickhouse_profile_events_*_total` (counter); `Clickhouse_*_Stats{type=…}` split into dedicated families (`clickhouse_table_*_bytes`, `clickhouse_column_*`, `clickhouse_merge_*`, `clickhouse_dictionary_*`, `clickhouse_replica_*`).
  - **HAProxy:** `haproxy_stat{type=…,name,svname}` → per-column families with labels `proxy`/`server` (`haproxy_bytes_in_total`, `haproxy_http_responses_total{code}`, `haproxy_server_up`, …); timings ms→seconds; `Haproxy_*` info → `haproxy_<lowercase>`; pool totals drop false `_total` (`haproxy_pools_allocated_bytes`); `haproxy_sess_count` → `haproxy_sessions`.
  - **RabbitMQ:** plural prefixes → singular (`rabbitmq_nodes_*` → `rabbitmq_node_*`, `rabbitmq_queues_*` → `rabbitmq_queue_*`, …); `rabbitmq_*_state` → `rabbitmq_queue_up` / `rabbitmq_connection_up`; exchange publish → `rabbitmq_exchange_messages_published_{in,out}_total`; cluster links → `rabbitmq_node_cluster_link_{recv,sent}_bytes_total`.
  - **ZooKeeper:** `zk_avg/min/max_latency` → `*_latency_seconds` (ms→seconds); `zk_packets_{received,sent}` → `*_total`; `zk_approximate_data_size` → `*_bytes`; `zk_readwrite` → `zk_read_only` + `zk_isro_status`; `zk_total_watches` → `zk_watches`; added `zk_up`.
  - **Redis:** `redis_latency_stat_ms` → `redis_latency_stat_seconds` (ms→seconds).
  - **Patroni:** `patroni_cluster_{receive_lag,replay_lag,lag}` → `*_bytes` (WAL lag is bytes, not time).
  - **Nginx:** added `nginx_up` for stub_status scrape success.
  - **Nginx upstream check:** flush last upstream group (live/dead/percent were dropped at EOF); renames `nginx_upstream_upstream_{live,dead}{_count,_percent}` → `nginx_upstream_{live,dead}{_percent}`; `nginx_upstream_check_{rise,fall}_count` stay (current success/failure streak, not config thresholds); added `nginx_upstream_check_up`. Grafana: `dashboards/alligator-nginx-upstream-check.json`.
- ICMP: drop legacy `icmp_entrypoint_read` (always `1` on `/probe` oneshots; redundant with `alligator_icmp_*_total` for scheduled blackbox). `read_counter` remains an internal lifecycle flag.
- Fix: ICMP `uv_getaddrinfo` in-flight oneshots set `lock`/`dns_awaiting` so a second `GET /probe` does not `smart_aggregator_del`+`carg_free` the carg before `icmp_resolved` (event-loop UAF). Delete during resolve is deferred until the resolve callback.
- Probe: optional `namespace` on `probe { … }` stores `/probe` results in that metric namespace (write + OpenMetrics export). Default remains `default`. See `doc/probe.md`.
- Fix: `GET /probe` host filter was a no-op (`query_context_new` left `mqc->lbl` NULL; `query_context_set_label` silently dropped `host=<target>`). Every scrape could dump other targets' series (e.g. request `target=A` returned metrics for `host=B`). `query_context_set_label` now lazy-inits the label hash; `labels_hash_insert_nocache` rejects a NULL hash instead of leaking.
- Fix: `GET /probe` ICMP kicks were not marked oneshot (`context_ttl` unset), so the first target stuck in `aggregators`/`iggregator`, the global ICMP timer kept re-running it, and every later target failed `duplicate datasource name '<module>'`. Probe kicks now set `context_ttl`; oneshots skip the unique-name check; ICMP oneshots are removed after the burst and are not restarted by the timer.
- Fix: ICMP oneshot teardown no longer `carg_free`s while embedded `uv_poll_t` / timers are still loop-owned (UAF). Poll + `t_timeout` / `t_towrite` / `t_seq_timer` are `uv_close`d first; delete runs from the last close callback. DNS resolve failure and early `socket`/`setsockopt`/`bind`/`fcntl` failures finish oneshots (and emit `probe_success=0` for blackbox) instead of leaking in `aggregators` or restarting forever via the ICMP crawl timer.
- Fix: ICMP poll watches a `dup` of the raw socket (same ownership as `postgresql_poll_bind`). Teardown can `close` the send/recv fd immediately without racing libuv `epoll_ctl` on a watched fd (`EBADF` abort on libuv 1.44.2). The dup is closed from the poll `uv_close` callback. `fd` / `icmp_poll_dup_fd` init to `-1` so a live `socket()` of 0 is not skipped.
- Fix: scheduled ICMP with explicit `period` runs again after the first burst. The per-aggregate `period_timer` no longer shares the crawl gate that skips `period && read_counter` (that gate remains for the global ICMP crawl only). After each burst, permanent period aggregates re-arm with `uv_timer_stop`/`uv_timer_start` (not `set_repeat` alone), matching TCP/UDP blackbox — otherwise a fire while `lock` is held leaves the one-shot timer dead.
- PostgreSQL/Odyssey/PgBouncer: scrape error series renamed `postgresql_error` → `postgresql_errors_total` (Prometheus counter `_total`); values accumulate via `metric_update` instead of overwriting each scrape. New reason `console_command_error` for pooler admin `console command error: …`. Label `name` falls back to `parser_name` when datasource `name` is unset. Odyssey drops PgBouncer-only `SHOW MEM` and scrapes `SHOW HOST_UTILIZATION` (`odyssey_host_cpu` / `odyssey_host_mem`); `console_command_error` skips to the next queued SHOW instead of closing the session. PgBouncer float columns no longer also hit the int branch. Multi-DB child lock/close lifecycle hardened (see `doc/parsers/postgresql.md`).
- Kafka: Conan builds `librdkafka` with `ssl=True` so `security.protocol=SSL` / `ssl.*` TLS options work (previously rejected with `OpenSSL not available at build time`).
- Kafka: broker scrapes are registered in `ac->aggregators` so `/api` conf dumps them; scrape logs emit `cycle start` / `cycle done` with topic/partition/watermark counts at INFO. Scrape failures clear `parser_status`; idle scrape timer stops when the last target is removed. Aggregate delete keys are normalized like insert keys.
- Entrypoint OTLP logs: `POST /v1/logs` (JSON/protobuf HTTP) maps each `logRecord` to a flat JSON document on `log_channel_out`. Optional entrypoint `vrl <name>` remaps the document before emit. Counters: `alligator_otlp_logs_records_total{result}`, `alligator_otlp_logs_requests_total{status}`. See `doc/metric-receive.md`.
- BPF: off-CPU gains `state` and opt-in `waker` (`label waker;`) on `bpf_offcpu_seconds` / `bpf_offcpu_switches_total`; lock contention gains `type` and `cgroup_labels`; `cgroup_memory` also emits `memory.current` plus a small `memory.stat` set (`bpf_cgroup_memory_stat_bytes` gauges and `bpf_cgroup_memory_stat_total` counters for `pgfault`/`pgmajfault`); new probes `page_faults` (requires `comm`) and `oom_kill`. See `doc/bpf.md`.
- BPF: new built-ins `softirq_latency` (`bpf_softirq_{entry,service}_latency_seconds{kind}`), `kfree_skb` (`bpf_kfree_skb_total{eth_proto,ip_proto,reason}` — no port/IP; `reason` is decimal `skb_drop_reason`), `tcp_accept_latency` (`bpf_tcp_accept_latency_seconds{port}`; queue-add→accept-return, LRU start map), `tcp_syn_backlog` (size histogram `bpf_tcp_syn_backlog`, `le` is backlog count not seconds), `cfs_throttling` (`bpf_cfs_throttling_seconds` via throttle/unthrottle `bpf_ktime_get_ns()` pair, cgroup labels when enabled), `udp_rcvbuf_drops` (`bpf_udp_rcvbuf_drops_total{port}`, ephemeral ≥32768 → `port="0"`). Attach failures set `bpf_probe_skipped`. See `doc/bpf.md`.
- BPF: tcp skeleton no longer loads accept/syn kprobe programs unless those probes are enabled (`set_autoload`); if that load still fails, alligator retries without them so `tcp_retransmit` / `tcp_connect_latency` / `tcp_rtt` / `tcp_reset` keep working. Histogram helpers copy `extra` with `bpf_copy_str` instead of `bpf_probe_read_kernel_str` (stack/map-value safe).
- BPF: `tcp_send_reset` reads `__u16 dport` via CO-RE (not sockaddr `daddr`). On kernels such as 6.1 elrepo the old `daddr` relocation failed and libbpf skipped every `tcp_*` probe. Tracepoint programs are also autoloaded only when their probe is enabled.
- Grok: `type constant;` with `value <number>;` (default `1`) sets a fixed last-value sample from config; named captures become labels only. See `doc/grok.md`.

Host metric renames in this release (old name is gone):

- ClickHouse / HAProxy / RabbitMQ / ZooKeeper / Redis / Patroni / Nginx upstream check service parser renames (see unreleased parser bullet above); Nginx stub_status adds `nginx_up` (additive)
- `postgresql_error` → `postgresql_errors_total` (counter; accumulates by `name`,`reason`)
- `cpu_usage_time` → `cpu_time_seconds_total`
- `cpu_usage_core` → `cpu_time_core_seconds_total`
- `cpu_usage_hw_time` → `cpu_time_hw_seconds_total` (2.3.0 briefly shipped `cpu_usage_hw_seconds_total`)
- `cpu_usage_hw_core` → `cpu_time_hw_core_seconds_total`
- `cpu_usage_core`, `cpu_usage_hw_core`, `cpu_usage_core_time` removed; use the `cpu_time_*_core_seconds_total` counters
- `cores_num` / `cores_num_cgroup` / `cores_num_hw` → `cpu_cores` / `cpu_cores_cgroup` / `cpu_cores_hw`
- `if_stat{type}` → `if_receive_*_total`, `if_transmit_*_total`, `if_noproto_total` (label `ifname` only)
- `if_speed` (Mbps) → `if_speed_bytes` (bytes/s)
- `disk_usage` / `disk_size` / `disk_unallocated` → `disk_usage_bytes` / `disk_size_bytes` / `disk_unallocated_bytes`
- `disk_io` → `disk_io_bytes_total{dev,op}` and `disk_io_transfers_total{dev,op}`; `disk_busy` → `disk_busy_seconds_total`
- `memory_usage` / `memory_usage_hw` / `memory_usage_cgroup` → `*_bytes`; `memory_stat` → `memory_pages_{in,out}_total`, `memory_swap_{in,out}_total`, `memory_page_faults_total{type}`, `memory_shmem_bytes`
- `memory_module_size` (KiB) → `memory_module_size_bytes`
- `vmstat_stat_total` → `vmstat_total`
- `utmp_logged_in_timestamp` → `utmp_logged_in_timestamp_seconds`
- `process_stats` → `process_threads`, `process_context_switches_total`, `process_memory_bytes`, `process_open_fds`, `process_cow_faults_total`, `process_status`
- `process_uptime` → `process_uptime_seconds`
- `oom_kill` → `oom_kills_total`; `time_now` → `time_seconds`
- `mounts_num` / `disk_num` / `iface_num` → `filesystem_mounts` / `disk_devices` / `network_interfaces`
- `open_files` / `open_files_process` / `open_files_system` / `open_pipes` / `open_sockets` → `file_descriptors` / `process_open_fds_sum` / `system_open_files` / `file_pipes` / `file_sockets`

- Event loop: `alligator_loop_delay_seconds` (last tick lateness vs the 1s general timer) and `alligator_loop_delay_seconds_total` (sum of lateness) from `general_loop_cb`.
- Namespace: optional `max_series` (default 0 = unlimited). New series past the cap are refused; `alligator_series_dropped_total{namespace}` counts refusals. Separate from `max_emit` (query emission count). See `doc/namespace.md`.
- systemd (libsystemd ≥221): `service_state{service,username}` encodes `ActiveState` as an int (`0=inactive` `1=active` `2=activating` `3=deactivating` `4=failed` `5=reloading` `6=maintenance`, `-1=unknown`); `service_restarts_total{service,username}` from `NRestarts` on `.service` units. Cgroup-only builds keep `service_running` only.
- Linux `base`: `timex_offset_seconds`, `timex_maxerror_seconds`, `timex_sync_status` from `adjtimex` (skipped on failure).
- LXC: keep host `load_average{type}`; also emit `load_average{type,scope="pidns"}` as an EWMA of runnable+uninterruptible threads in the current PID namespace.

- FRR parser: scrape FRR VTY Unix sockets like frr_exporter (`aggregate { frr unix:///var/run/frr; }`). Default collectors status/BGP/BFD/OSPF/route; optional `env=collect.bgp6:1` and `collect.<name>:0` to disable. Metric names match the exporter (`frr_bgp_*`, `frr_bfd_*`, `frr_ospf_*`, `frr_route_*`, `frr_status_up`, `frr_collector_up`). See `doc/parsers/frr.md`.
- LDAP / OpenLDAP parser: minimal BER client scrapes `cn=Monitor` (`aggregate { ldap …; }`) with openldap_exporter-compatible gauges (`openldap_monitor_counter_object`, `openldap_monitored_object`, `openldap_monitor_operation`, `openldap_up`). Bind DN/password from URL user/pass; LDAPS via `tls://` (+ optional `tls_ca` / client cert); `unix://` for ldapi. Unset `tls_verify` with `tls_ca` or a password enables peer verify. `openldap_up` requires LDAP success on both bind and search. See `doc/parsers/ldap.md`.
- ProxySQL parser: built-in admin scrape over `mysql://` (`aggregate { proxysql …; }`) with Percona proxysql_exporter-compatible defaults (`proxysql_mysql_status_*`, `proxysql_connection_pool_*`, processlist by client, `proxysql_info`, `proxysql_up`). Optional collectors via `env=collect.detailed_processlist:1` (alias `collect.detailed.stats_mysql_processlist`), `collect.runtime_mysql_servers:1`, `collect.stats_memory_metrics:1`. Default admin port `6032` when omitted. Per-target MySQL connection state (also for `mysql` / `sphinxsearch`). See `doc/parsers/proxysql.md`.
- MySQL client: after a dropped admin/backend TCP session mark the conn failed and allocate a fresh connection on the next scrape (avoids stuck `STATE_QUERY` with `proxysql_up=1` / empty metrics until restart).
- Linux hwmon: export voltage gauges `hwmon_voltage_volt{name,component,hwmon}` from `in*_input` (millivolts → volts), same walk as `core_temperature_celsius` / power / fan.
- Host Prometheus-style renames: `memory_stat` → `memory_pages_{in,out}_total`, `memory_swap_{in,out}_total`, `memory_page_faults_total{type}` (alongside cross-platform `vm_faults_total` / `io_faults_total`), `memory_shmem_bytes`; `vmstat_stat_total` → `vmstat_total`; `process_stats` split into `process_threads`, `process_context_switches_total`, `process_memory_bytes` (`vsz`/`rss` plus Linux `swap`/`lib`/`executable`/`stack`/`data`/`lock`/`anon`/`file`/`shmem`), `process_open_fds`, `process_cow_faults_total`, `process_status`; `oom_kill` → `oom_kills_total`; `time_now` → `time_seconds`; `cores_num{,_cgroup,_hw}` → `cpu_cores{,_cgroup,_hw}`; `mounts_num`/`disk_num`/`iface_num` → `filesystem_mounts`/`disk_devices`/`network_interfaces`; `open_files`/`open_files_process`/`open_files_system`/`open_pipes`/`open_sockets` → `file_descriptors`/`process_open_fds_sum`/`system_open_files`/`file_pipes`/`file_sockets`.
- More Prometheus base units: NVMe SMART (`nvme_*_total`; busy/power-on/temp-over minutes or hours → seconds); host/process `schedstat_*_seconds_total` (ns→s); `ethtool_{std_stat,driver_stat,rmon_bucket_packets}_total`; `socket_stat` / `socket_receive_queue_{length,limit}`; `ksm_sleep_seconds`; SMBIOS `memory_module_speed_mts`, `processor_{current,max}_frequency_hertz`, `processor_external_clock_hertz` (MHz→Hz).
- Breaking: `if_stat{type=…}` is split into counters `if_receive_*_total` / `if_transmit_*_total` / `if_noproto_total` (label `ifname` only). Per-core percent gauges `cpu_usage_core` / `cpu_usage_hw_core` and `cpu_usage_core_time` are removed; use `cpu_time_core_seconds_total` / `cpu_time_hw_core_seconds_total` (Linux/FreeBSD/macOS emit absolute per-core seconds every scrape; aggregate is `cpu_time_seconds_total`, or `cpu_time_hw_seconds_total` inside a cgroup). Percent/avg still need a non-zero tick delta.
- Breaking: CPU time counters renamed for Prometheus naming: `cpu_usage_time` → `cpu_time_seconds_total`, `cpu_usage_hw_time` → `cpu_time_hw_seconds_total` (2.3.0 briefly shipped `cpu_usage_hw_seconds_total`), `cpu_usage_core` → `cpu_time_core_seconds_total`, `cpu_usage_hw_core` → `cpu_time_hw_core_seconds_total`. `cpu_usage_average_percent` / `cpu_usage_calc_delta_seconds` / `container_cpu_usage_seconds_total` unchanged.
- `if_speed` renamed to `if_speed_bytes` (bytes/s on all platforms): Linux Mbps from IFLA_SPEED/sysfs × 125000; macOS/FreeBSD `ifi_baudrate` bit/s ÷ 8. Zero/unknown speeds are omitted.
- Linux: export every `/proc/meminfo` field as `memory_usage_bytes` / `memory_usage_hw_bytes` `type` (snake_case; stable aliases keep `total`/`free`/`available`/`cache`/`active_anon`/…/`kreclaimable`/`pagetables`). Derived `usage` / `swap_usage` unchanged. Fix `Active(file)` / `Inactive(file)` hw labels. Dedicated `hugepages_*` / `anon_hugepages_bytes` metrics remain.
- Fix: `cluster_sync_handler` / `str_get_next` no longer burn 100% CPU on multi‑MB `/oplog` bodies. OpenBSD-style `strlcpy` rescanned the whole buffer after every field; parsing now uses `memcpy`. Oversized lines (`>=4096`) are skipped instead of applying a truncated type/value.
- Cluster oplog sync: each `/oplog` shift/get returns at most 1 MiB; leftover entries stay for the next sync so the peer uv loop is not stuck applying a full `size=1e5` ring in one shot.
- Cluster oplog: each ring overflow (one oldest entry dropped) increments `alligator_cluster_oplog_overflow_total{cluster,peer}` in the default namespace (no entrypoint/push TTL or carg labels).
- Cluster oplog: `alligator_cluster_oplog_enqueued_total` / `_overflow_total` / `_applied_total` (`cluster`,`peer`) are atomic on the hot path and flushed once per second (non-expiring TTL). Enqueue is counted only after a successful oplog append. Never-expire flush no longer re-arms expire keys every second.
- Fix: `/conf` cluster `size` exported `servers_size` (node count) instead of oplog ring `size` from config.
- Fix: missing cluster `size` no longer zeroes the oplog ring (`config_get_intstr_json` returned 0); keep default 1000 and reject values `< 2`. `oplog_record_init` also clamps size to `>= 2`.
- `otlp_grpc` implements HTTP/2 send flow-control: framed payloads larger than the default 65535-byte window are no longer refused; remaining DATA is flushed after peer `WINDOW_UPDATE` / `SETTINGS_INITIAL_WINDOW_SIZE`. Each peer window increment is applied once. A shrunk `SETTINGS_INITIAL_WINDOW_SIZE` may leave a negative stream window until a later `WINDOW_UPDATE`. Inbound response DATA is capped at the initial 1 MiB receive window.
- `disk_io` is split into counters `disk_io_bytes_total{dev,op}` and `disk_io_transfers_total{dev,op}` (`op` is `read`, `write`, `free`, or `discard`). `disk_busy` is `disk_busy_seconds_total`.
- Host metric names now use Prometheus base units. `process_uptime_seconds`; `process_memory_bytes` (FreeBSD RSS pages → bytes); `disk_usage_bytes`, `disk_size_bytes`, `disk_unallocated_bytes`; `memory_usage_bytes`, `memory_usage_hw_bytes`, `memory_usage_cgroup_bytes`, `memory_module_size_bytes` (was kibibytes), `btmp_file_size_bytes`. Counters: `vm_faults_total`, `io_faults_total`, `system_calls_total`, `vforks_total`, `rforks_total`. `alligator_gc_duration_seconds` and `alligator_push_{parsing,metrictree,split}_duration_seconds` replace the microsecond and nanosecond gauges.
- Pushgateway-compatible `DELETE /metrics/job/<job>[/<label>/<value>...]`: removes every series in the entrypoint namespace that carries all URL grouping labels (any metric name) and returns `202 Accepted`, also when nothing matched. A URL without a `job` label, or with an odd number of path components, returns `400`; out of memory returns `500`; a path without `/metrics/` returns `404`. Alligator stores no grouping-key registry, so this is a label-selector delete: unlike upstream, `DELETE /metrics/job/x` also removes series pushed under `/metrics/job/x/instance/y`.
- Pushgateway ingest now accepts delimited `io.prometheus.client.MetricFamily` protobuf (`application/vnd.google.protobuf` / `application/x-protobuf`, `encoding=delimited`) and converts COUNTER/GAUGE/UNTYPED/SUMMARY/HISTOGRAM families to the existing text ingest path. `encoding=text`/`compact-text` return 415; malformed framing or an empty decoded protobuf body returns 400. A histogram without an explicit `+Inf` bucket (client_golang never sends one) gets `le="+Inf"` from `sample_count`. Text-parser fixes that apply to every push: label values and `# HELP` text are unescaped (`\\`, `\"`, `\n`) instead of cut at the first escaped quote; a value-only line may start with a sign, `.`, `NaN` or `Inf` (was digits only); label values still map `\\` and `"` to `_`.
- `kmsg://` log source for grok, mtail, and vrl. Reads `/dev/kmsg` from the end of the ring (startup does not replay it) and passes the message text, without the priority/seq/timestamp prefix. See `doc/kmsg.md`.
- Fix: `perf_functions` no longer wedges after a perf ring overrun. A `data_head` gap past the data pages, or a header that is too small, larger than the ring, or past `data_head`, publishes `data_tail = data_head`, adds the skipped samples to `perf_kernel_samples_dropped_total`, logs once, and keeps the fds open. `PERF_RECORD_LOST` adds `lost` and is not a sample. The ring is sized for one system scrape at `freq`, capped at 128 data pages; a higher freq is lowered so that interval fits and the effective rate is logged once. Plain `sys_percent=0.5` stays fractional. cpu-wide open needs `perf_event_paranoid <= 0` (or root / `CAP_PERFMON` / `CAP_SYS_ADMIN`). `exclude_idle=1`. Names past 8192 distinct symbols count as dropped. Discovery ranks samples since the fd was opened; counters reset when it closes.
- Opt-in `system { perf_functions ... }`: kernel leaf cpu-clock samples as `perf_kernel_samples_total{function}`, plus `perf_kernel_samples_dropped_total` and `perf_kernel_sampling`. Armed from the 1s `/proc/stat` `system` percent (`sys_percent`, default 0 = always). Off by default. Does not change `perf_events_total` or `perf_events_scaling_ratio`.
- Persistence: optional `promql` selectors. `metric_dump` writes a series only when it matches at least one instant selector. Absent or empty `promql` still writes every series. Invalid selectors are skipped; if every selector is invalid, the dump is empty.
- Action HTTPS / OTLP mTLS: `tls_certificate`, `tls_key`, `tls_ca`, and `tls_verify` on `action` are passed through `aggregator_oneshot` into the client TLS context (use `https://` `expr`). Unset `tls_verify` turns peer verification on when `tls_ca` is set; explicit `off` disables verification but still presents the client certificate. Explicit `tls_verify on` with no `tls_ca` verifies against OpenSSL's default CA paths. `tls_certificate` and `tls_key` must both be non-empty, otherwise the action is not installed and a previous action of the same name is kept. HTTP redirects copy those TLS fields onto the next hop. Oneshot TLS copy does not reuse the parent `tls_server_name`, so follow-up URLs keep their own SNI.
- Mapping quantiles: optional `quantile_window` (seconds) keeps only samples inside a sliding window, so a sparse metric's p50/p90 is not stuck on hours-old values or a cold zero-filled ring. `quantile_window_empty delete` (default) removes the `*_quantile` series on the expire sweep once the window is empty; `zero` keeps emitting 0 until the source metric expires. Accepted globally and per `mapping`. Inserts recalculate at most once a second; the expire sweep refreshes every windowed series.
- Fix: default `buffer_request_size` / `buffer_response_size` lowered from multi-MB (`1553500` / `6553500`) to `1024`; buffers still grow via `string_cat`. Preallocation plus DNS-failed oneshots (e.g. OTLP to an unresolvable host) drove RSS to the cgroup limit and OOMKilled pushgateway pods.
- Fix: `getaddrinfo` failure abandons unlocked oneshots for that hostname and `dns_awaiting` skips crawl re-resolve spam while a lookup is in flight.
- Quantile rings: `percentile_buffer_min` floors ring size so `quantiles 0.9` can use a 1000-slot buffer while keeping label `quantile="0.9"` (finer digit-derived sizes such as `0.9000` → 10000 are unchanged). Collect and heapsort use separate buffers; `percentile_calc_every` limits how often heapsort runs. Both settings are accepted globally and per `mapping` (mapping unset → global fallback).
- Elasticsearch parser: fix third-level metric name builder off-by-one (`elasticsearch_os_cpu_load_average`, `elasticsearch_indexing_pressure_memory_*`, `elasticsearch_jvm_buffer_pools_*`, `*_segments_segment_replication`), collapse repeated/trailing underscores, read `/_stats` `_shards` (incl. `skipped`), and stop exporting `/_cluster/stats` string leaves / `_`-keys / `nodes.network_types` as gauges. Skip `timestamp`, `max_unsafe_auto_id_timestamp`, and `resource_usage_stats`. Emit green/yellow/red for index and shard status; add JVM GC/pools, disk watermarks (`/_cluster/settings`), `timed_out`, `node_role`, per-path `fs.data`, and boolean leaves such as `is_throttled`.
- Grafana dashboard `dashboards/alligator-elasticsearch.json` updated for elasticsearch parser metric renames and new cluster/health/JVM/disk panels (classic Grafana; layout/queries from work `dashboard.json`).
- Fix: filetailer directory aggregates no longer lose catch-up when sibling files overwrite a single restart path. Pending paths are tracked per aggregate; idle drain runs at most one ~1MB open→read→close chain per turn with round-robin fairness. Expose `alligator_filetailer_lag_bytes{path=…}` (`size - offset`). Prefer a dedicated aggregate for hot logs (see `doc/aggregate.md` notify / catch-up).
- x509: optional `except` patterns (same hybrid substring/fnmatch rules as `match`) to skip files such as `*_key.pem` after a broad `*.pem` match. Also applied in parseJks.
- x509: basename glob in `path` (e.g. `/etc/ssl/*.pem`) splits into directory + fnmatch pattern; `match` optional when path has a basename glob. Patterns with `*?[` use `fnmatch` on basename; legacy substring `match` (e.g. `.crt`) unchanged. Same hybrid matching in parseJks.
- Cassandra, MySQL, and PostgreSQL aggregators export the same session I/O counters as TCP (`alligator_session_reads_total` / `alligator_session_read_bytes_total` / writes). Cassandra and MySQL count native-protocol wire bytes; PostgreSQL write bytes are query payload and read bytes come from `FIONREAD` before `PQconsumeInput`. Handshake success/failure now increments `alligator_session_connects_total` for Cassandra and MySQL (PostgreSQL already did). PostgreSQL also sets `alligator_parser_ok` on scrape close.
- Session I/O metrics renamed to `alligator_session_*` with durations in seconds and a `stage` label (`connect`, `write`, `read`, `tls_handshake`, `tls_write`, `tls_read`, `shutdown`, `total`). Parser result is `alligator_parser_ok` / `alligator_parser_duration_seconds`. Filetailer opens are `alligator_filetailer_opens_total`. Event/HTTP series no longer emit the packed `key` label (`tcp:parser:host:port/path` or `udp://ns/qname:IN:type`); identity is `host`/`parser`/`port`/`path`/`module`, and DNS questions use `name`/`class`/`qtype`.
- HTTP L7: `aggregator_http_*` → `alligator_http_response_status_code` / `alligator_http_response_header_bytes` / `alligator_http_response_body_bytes` / `alligator_http_requests_total`.
- DNS L7: `aggregator_resolve_*` → `alligator_dns_rr_info` / `alligator_dns_rr_count` / `alligator_dns_soa_*` / `alligator_dns_resolve_duration_seconds`. Resolver quantiles stay: `alligator_dns_{read,write,response}_duration_seconds` with `quantile` (values in seconds, was `resolver_*_time_mcs_quantile` microseconds).
- ICMP: `aggregator_packet_*` → `alligator_icmp_replies` / `_losses` / `_duplicates` / `_reply_ratio` / `_loss_ratio` / `_replies_total` / `_losses_total` / `_echoes_total`. Dropped `aggregator_read_time` (use `alligator_icmp_rtt_seconds`).
- Cluster lock gauges: `aggregator_cluster_*` → `alligator_cluster_*`.
- Rename `alligator_connect_ok_total` (counter) to `alligator_session_connect_ok` (gauge): last backend connection success (1) or failure (0).
- PostgreSQL libpq poll path increments `alligator_session_connects_total` on each connect success or failure (same labels as `alligator_session_connect_ok`).
- Probe/blackbox metrics no longer emit blackbox_exporter `probe_*` aliases when a native series already exists. HTTP status/body/cert/phase timings stay on `alligator_http_response_status_code`, `alligator_http_response_body_bytes`, `x509_cert_not_after`, and `alligator_session_duration_seconds`. ICMP last-echo RTT is `alligator_icmp_rtt_seconds`; hop-limit is one series `alligator_icmp_reply_hop_limit`. DNS resolve is `alligator_dns_resolve_duration_seconds`. Timeout/IP family gauges are `alligator_probe_timeout_seconds` / `alligator_probe_ip_protocol` from the resolved socket family, not a hostname colon heuristic. Kept unique: `probe_success`, `probe_failed_due_to_regex`, `probe_expect_info`.
- Probe HTTP `body_file` reads the request body from a file on each `/probe` kick (blackbox_exporter-compatible). Inline `body` and `body_file` together is invalid; `body_file` wins. A missing file returns HTTP 400 and does not kick the probe.
- ICMPv6 `alligator_icmp_reply_hop_limit` is taken from `recvmsg` ancillary data (`IPV6_RECVHOPLIMIT` / `IPV6_HOPLIMIT`). IPv4 still uses the IP header TTL (with the same cmsg helper as fallback).
- ICMP `aggregator_packet_received_percent` / `aggregator_packet_loss_percent` renamed to `alligator_icmp_reply_ratio` / `alligator_icmp_loss_ratio` (values stay 0–1).
- Diagnostic logs no longer dump DNS query wire bytes as `%s` (`FREE context argument ... with mesg`). Unprintable payloads are logged as `[binary N bytes]`.
- Fix: shared `dns udp://… bind_address=<port>` no longer SIGSEGVs in `uv__udp_recvmsg` (jump to NULL). libuv `alloc_buffer` treated the shared bind object as a `context_arg` and could zero `recv_cb`; recv is now started before `uv_udp_send`, and empty `nread=0` datagrams are ignored instead of tearing the socket down.
- Fix: filetailer `period=` no longer calls `uv_timer_set_repeat` on a NULL timer. The period timer is created when missing rather than only on the first crawl (`close_counter==0`).
- Explicit `dns udp://... resolve=<domain>` probes export `name` on `alligator_dns_read_duration_seconds` / `alligator_dns_write_duration_seconds` / `alligator_dns_response_duration_seconds` so timing is per domain, not only per nameserver.
- Fix: shutdown no longer SIGSEGVs in `aggregators_free` when a file (or mysql/cassandra/resolver/postgresql) aggregator is `carg_free`'d while its Tommy `context_node` is still in `ac->aggregators`.
- OpenClaw parser: filesystem scrape of `~/.openclaw` (`openclaw file://~/.openclaw`) with openclaw-exporter-compatible session/cron/workspace metrics. Native Gateway Prometheus (`/api/diagnostics/prometheus`) stays on `prometheus_metrics` plus entrypoint `auth`.
- OpenNebula parser: XML-RPC scrape of hosts/VMs/vnets/datastores (`opennebula https://oneadmin:secret@opennebula:2633`) with nebula_exporter-compatible `opennebula_monitoring_*` metrics.
- Kafka parser: native librdkafka broker scrape (`kafka kafka://127.0.0.1:9092`) with kafka_exporter-compatible topic/offset/consumer-group metrics. JVM and broker internals stay on jmx_exporter + `prometheus_metrics`.
- `system { base; }`: zram from `/sys/block/zram*` (`zram_bytes`, `zram_stat`, `zram_stat_total`, `zram_comp_algorithm`). Missing devices and files are skipped.
- Opt-in `system { zfs; }`: Linux OpenZFS from `/proc/spl/kstat/zfs` (`zfs_arc_stat` / `zfs_arc_bytes`, `zfs_zpool_state`, `zfs_dmu_tx_stat`, `zfs_zil_stat`). Per-dataset `objset-*` is not collected. `disk_usage_bytes` now includes `zfs` mounts.
- Opt-in `system { nfs; }`: host-wide NFS RPC from `/proc/net/rpc/nfs{,d}` (`nfs_client_*` / `nfs_server_*`, previously under `base`) plus per-mount `/proc/self/mountstats` (`nfs_mount_*`).
- Fix: `exec://` oneshots (system `firewall` / iptables) no longer use-after-free when the next scrape or process crawl timer races the deferred `process_finalize` timer.
- Fix: `zoneinfo_stat_total` `stat` labels no longer keep a trailing colon from `/proc/zoneinfo` (`start_pfn:`, `vm_stats_threshold:`).
- CentOS 7 package build stays on GCC 4.8 (`-std=gnu99`). clang 3.4 C11 atomics emit illegal `futex` op `0x7e7f` (kernel 3.10 `ENOSYS` busy-loop). `threaded_loop.cur` uses `common/atomic.h` (`__sync_fetch_and_add` when C11 atomics are unsafe/missing).
- Fix: `maglev_init` treats only `lock_inited == 1` as a live rwlock, so stack garbage no longer skips `pthread_rwlock_init` (CentOS 7 `wrlock` spin in `alligator_tests`).
- Fix: CIDR prefixes above 32 (IPv4) or 128 (IPv6) no longer hang the event loop in `grpow`/`ip_get_mask` (e.g. `allow 1.2.3.4/99`).
- Fix: PromQL `by()` tokens longer than 254 bytes no longer overflow `labels_to_groupkey` / `labels_to_hash` (`/json?query=`).
- Fix: NTP parser rejects UDP payloads shorter than 48 bytes instead of reading past the buffer.
- Fix: DNS name decode caps output at 256 bytes and uses the compression-aware decoder for CNAME/NS/PTR/MX/SOA/TXT/SRV RDATA.
- Fix: `/proc/net/softnet_stat` is parsed as hex (kernel format); `cpuN` labels in `/proc/stat` accept 100+ cores (`%15s`).
- Fix: `api on` JSON config no longer `strdup`s/`strcmp`s NULL from non-string values; DELETE of a missing module/cluster/scheduler/probe/action is a no-op instead of a crash; empty cluster oplog no longer underflows `servers_size`.
- Fix: `strlcpy` dest size is the remaining buffer (cluster namespace, `/probe` URL, ipset name, interrupt code, unbound thread key), not a source length that can walk off the destination.
- Fix: scrape-path NUL/`strchr` guards (meminfo/vmstat empty lines, `/proc/<pid>/stat` without `)`, squid hashtable miss, syslog-ng missing `;`, power_supply inner `opendir` leak, labels word-cache free, action `string_free`, SMART drivedb filter leak).
- Fix: MogileFS `host=` without `=` no longer underflows `strlcpy`; Elasticsearch JSON keys no longer index past 255-byte metric name buffers; MySQL ERR packets shorter than 9 bytes no longer use unbounded `%.*s`/`%s`; Cassandra CQL type nesting and MongoDB BSON document nesting are capped.
- Fix: YAML config no longer leaks the converted buffer when `json_loads` fails; `/labels_cache` frees query args on a missing namespace; cadvisor `stat()` failures skip the entry; WebSocket aggregator delete closes the handle and frees `ws_conn` from `uv_close`.
- Fix: ngram token add/search NUL-terminates in `ngram_size+1`; `ngram_clear` no longer double-frees the deleted-key table; maglev lookup vs rebuild uses an rwlock; CRL cache entries are refcounted; `threaded_loop` index is atomic; TCP log `write_in_flight` stays under the sink mutex.
- system `packages` (breaking on Debian/Ubuntu): package metrics are collected from `/var/lib/dpkg/status` instead of the legacy `/var/lib/dpkg/available`, so only really installed packages are exported (`Status: install ok installed`/`hold ok installed`). The dpkg stanza parser is rewritten: fields are matched at the beginning of a line, `package_total` counts packages instead of loop iterations, the debian revision is taken after the last hyphen (`1.31.3-0.2.5-1.0.4-0.4.1` -> version `1.31.3-0.2.5-1.0.4`, release `0.4.1`) and the epoch is stripped from the version.
- system `packages`: new `arch` label on `package_installed` (multi-arch packages no longer collide); empty on the rpm and pkg backends.
- `read_whole_file()` in `events/fs_read`: reads a file up to EOF with a growing buffer. `read_from_file()` keeps the 1 MB limit but now logs a truncation error instead of silently cutting the content (`/var/lib/dpkg/status` is bigger than 1 MB on a typical host).
- Fix: `dpkg_stat_cb()` leaked `uv_fs_t` and its path on every scrape (whole request on non-Debian hosts, where the file does not exist).
- Fix: `rpmdb_load_failed` is registered by the rpm handler only, it is no longer exported as an empty family on Debian and FreeBSD hosts.
- ZooKeeper parser (breaking): `mntr` Prometheus labels (`{pool="direct"}`, `{quantile="0.5"}`, `{gc="PS MarkSweep"}`, …) are exported as labels instead of being baked into the metric name (`zk_*_pool__direct__`). Grafana dashboard rebuilt to match other Alligator dashboards.
- Query `except` skips databases by exact name or `/regex/` when `datasource` is a wildcard (`pg/*`).
- Fix: query `except` also drops result rows whose `dbname` / `datname` / `psql_database` labels match, so it applies to non-wildcard datasources (`pg`) that enumerate databases in SQL.
- Memcached parser (breaking): STAT fields are no longer all flat gauges. Metrics are renamed/grouped with correct types — e.g. `memcached_commands_total{command,status}`, `memcached_read_bytes_total` / `memcached_written_bytes_total`, `memcached_current_*` gauges, `memcached_uptime_seconds` counter. Aligns with prometheus/memcached_exporter semantics (`cmd_set` minus CAS). Grafana dashboard: `dashboards/alligator-memcached.json`.
- NATS parser: stop dumping every JSON field as a metric. String fields (`tls_version`, `lang`, `uptime`, …) are no longer gauges with value `1`; `/connz` exports aggregates only (no per-`cid` series); `http_req_stats` uses `nats_varz_http_req_stats{endpoint=…}`. Identity strings use `{value="…"} 1`.
- `json_query`: fields listed in `pquery` `[…]` label blocks are labels only and are not emitted as separate series.
- Grafana dashboard `dashboards/alligator-nats.json` for NATS monitoring (varz, connz, subsz, routez metrics).

## [1.15.2] - 23.08.2026
- TCP and UDP aggregator clients can use an HTTP or SOCKS5 proxy (`proxy=http://…`, `proxy=socks5://…` / `socks5h://`). HTTPS/TLS/TCP go through HTTP CONNECT; plaintext HTTP uses an absolute-URI request; UDP uses SOCKS5 UDP ASSOCIATE only. TLS-to-proxy (`https://proxy`) is not supported.
- OCSP fetches can use a separate proxy (`tls_ocsp_proxy=` on aggregate/entrypoint, `ocsp_proxy=` on x509). Same URL schemes as scrape `proxy=`; scrape `proxy=` is not inherited.
- Config dump no longer crashes when an aggregate has no `url` (`aggregator_generate_conf`).
- Grok matching now uses PCRE 8 instead of Oniguruma. Drop Conan dep `oniguruma`. Capture names are sanitized to PCRE identifiers (`[process][name]` → `process_name`). Existing `%{PATTERN:field}` templates stay valid.
- `aggregator_oneshot_await()`: sequential oneshot on the same aggregator client (TCP/TLS/unix/exec/…) using the nested `uv_run` wait in `events/future.c`. Callback `aggregator_oneshot()` / `try_again` stay for fire-and-forget and parallel fan-out.
- OCSP fetch uses `aggregator_oneshot_await` instead of the cleartext-only uva HTTP client, so `https://` responders work. The unused `src/uva` TCP/HTTP/UDP/Unix copies are removed.
- Cluster k8s peer refresh and Redis glob `KEYS`→`MGET` use oneshot await (serial follow-up). Parallel parser fan-out still uses `try_again`.
- `aggregator_oneshot()` starts the transport immediately (TCP/TLS, unix, UDP, exec, file, PostgreSQL, MySQL, Cassandra). IPv4 literals skip DNS; hostname oneshots connect as soon as the A record lands instead of waiting for the crawl timer.
- TLS/x509: CRL (local file) and OCSP (AIA or `tls_ocsp_responder`) revocation checks for TCP client, mTLS entrypoint, and the filesystem x509 collector. Config: `tls_verify`, `tls_crl`, `tls_ocsp*`, `tls_revocation_mode`, `tls_ocsp_fetch`, `tls_verify_client`. Metrics: `x509_cert_valid{reason="revoked"}`, `x509_cert_revocation_status`, `x509_cert_ocsp_next_update`, `ocsp_requests_total`.
- VRL host: enrichment tables (`enrichment_table` config) with `get_enrichment_table_record` / `find_enrichment_table_records` (CSV `file` + MaxMind `mmdb`/`geoip`). Required Conan dep `libmaxminddb/1.12.2`.
- VRL host: `get_secret` / `set_secret` / `remove_secret` / `set_semantic_meaning` (per-event maps on the VRL stream).
- Fix: TCP/TLS connect failure and empty-body TCP timeout now invoke the oneshot parser handler (so `http_request` records `failure` instead of hanging until VRL timeout when the peer refuses, e.g. mock not listening).
- Fix: TCP aggregator oneshots no longer stick with `lock=1` on DNS miss (hostname `http_request` / HTTPS Referer fetches timed out forever). VRL resume poll retries connect after the A record lands.
- VRL: `http_request` metrics count every served call (including cache hits), not only unique URL fetches.
- VRL: add host builtin `http_request(url)` → `{body, status}` with async suspend/resume (same model as `dns_lookup`). Used to fetch Referer URLs from Apache logs and `parse_json` the body.
- VRL: opt-in negative DNS cache for `dns_lookup` / `reverse_dns` (`dns_negative_ttl` / `dns_negative_ttl_ms`, `dns_negative_cache_max`). Duration fields accept human units (`2s`, `2000ms`, …). Documented in `doc/vrl/README.md`.
- Remove embedded lang interpreters (lua, mruby, duktape). `lang` supports only shared libraries (`lang so` + `modules`). Drop Conan deps `lua` and `duktape`, and the `src/external/mruby` submodule.

## [1.14.0] - 07.07.2021
- Add run commands (actions run when query return not empty) https://github.com/alligatormon/alligator/blob/1.14/src/tests/system/action/alligator.conf
- Add support debian 9, 10
- Add support blackbox interface /probe https://github.com/alligatormon/alligator/blob/1.14/src/tests/system/blackbox/alligator.conf
- Add support DRBD
- Add support NFS
- Add support MoouseFS https://github.com/alligatormon/alligator/blob/1.14/src/tests/mock/moosefs/alligator.conf
- Add support MogileFS
- Update async mode in icmp module
- Add support query by params
- Add support json interface for internal query:
```
curl localhost:1111/json?query='uptime'
[
  {
    "labels": [
      {
        "name": "__name__",
        "value": "uptime"
      }
    ],
    "samples": [
      {
        "timestamp": 2147368803,
        "value": 321,
        "expire": 1625645297
      }
    ]
  }
]
```
- Update metric `socket_counters`: add process and address
```
socket_counters {state="LISTEN", proto="tcp", process="alligator", addr="0.0.0.0"} 1
socket_counters {state="TIME_WAIT", proto="tcp", process="", addr="127.0.0.1"} 1
```

## [1.13.1] - 19.05.2021
- Fix bug with process match

## [1.13.0] - 18.05.2021
- Add support memcached query https://github.com/alligatormon/alligator/blob/master/src/tests/system/memcached/alligator.conf
- Add support redis query https://github.com/alligatormon/alligator/blob/master/src/tests/system/redis/alligator.conf
- Add support oracle query https://github.com/alligatormon/alligator/blob/master/src/tests/mock/oracle/alligator.conf
- Add support clickhouse query
- Add support druid query https://github.com/alligatormon/alligator/blob/master/src/tests/mock/druid/alligator.conf
- Add support couchdb
- Add support couchbase
- Migratete repos to packagecloud

## [1.12.2] - 01.04.2021
- Fix in query filter matching internal metrics

## [1.12.1] - 23.03.2021
- Fix match process with regexp

## [1.12.0] - 23.03.2021
- Support environment variables
- Support scrape kubectl certificates information about expires
- Start migration to conan C/C++ package manager
- Fix memory leak when use graphite/statsd metrics with mapping

## [1.11.3] - 12.03.2021
- Fix support prometheus metrics name with ':' symbol

## [1.11.2] - 03.03.2021
- Fix bugs in filecollector: state "save" did not work.
- Fix memory leak for non-debian distros with enabled "system packages" stats collecting.

## [1.11.1] - 25.02.2021
- Fix bugs in parsers: Flower, Clickhouse, Haproxy, RabbitMQ, Redis (cluster stats), Nginx upstream checks
- Update ACL mechanism for access entrypoints: allow, deny for each entrypoint
- Fix bugs in receivers: pushgateway, statsd and graphite
- Support Rsyslog, Syslog-ng scrape
- Support scrape DNS services: Bind, Unbound, Nsd
- Aerospike aggregator doesn't require description of namespaces (detecting automatically)
- IPMI support by ipmitool
- TFTP active checks
- Support LigHTTPD, Apache HTTPD, Varnish
- Support Squid
- OpenSSL changed to MbedTLS
- Support MySQL and it's stack: Manticoresearch, Sphinxsearch, Proxysql by user SQL queries
- Support PostgreSQL and it's stack: patroni, pgbouncer, odyssey, pgpool by user SQL queries
- Support Cadvisor metrics for Podman, Docker, OpenVZ7, LXC, systemd-nspawn, FreeBSD Jail
- Support Kubernetes scrape endpoints and ingresses
- Support scrape X509 PEM certs from FS or from HTTP/TCP URL, JKS certs support is experimental
- Experimental support for MongoDB, JMX scrape
- Support service discovering/dynamic configuration from Etcd, Consul, Zookeeper and K8S (Zookeeper support only in linux)
- Support UDP, TCP, TLS, HTTP, HTTPS, unix-socket(UDP/TCP) blackbox checking
- HTTP/HTTPS requests now support HTTP headers
- Spawn process now support pass Environment variables
- Support scrape metrics from file
- Support file-stat module, murmur3 hash and crc32 for file checksum
- Update linux scrape: support scrape hardware info, rlimit stats by process, PRM(Centos 7 only) and deb-packages
- Support iptables metrics
- Configuration may be written in JSON, Yaml or classic plain conf file
- Support API for manipulating aggregation targets
- Support custom labels for each target
- Experimental support of internal languages: java
- Basic json support for deserialize to metrics their
- Support internal queries with basic promql syntax (analog alligator-level record rule)
- Support S.M.A.R.T (Linux only)
