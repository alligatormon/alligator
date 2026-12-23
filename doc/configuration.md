# Configuration

**Language / Язык:** [English](configuration.md) | [Русский](ru/configuration.md)

## Documentation index

| Topic | Document |
|-------|----------|
| Metric collection (pull) | [aggregate.md](aggregate.md) |
| Metric ingestion (push) and scrape | [entrypoint.md](entrypoint.md) |
| Host metrics | [system.md](system.md) |
| eBPF collectors (metrics, not continuous profiler) | [bpf.md](bpf.md) — [capabilities](bpf.md#capabilities-and-what-this-is-not) |
| PromQL / SQL queries | [query.md](query.md) |
| Export and automation | [action.md](action.md), [scheduler.md](scheduler.md) |
| Metric namespaces | [namespace.md](namespace.md) |
| Log parsing | [grok.md](grok.md), [mtail/README.md](mtail/README.md) |
| VRL (avrl) remap / metrics / DNS builtins | [vrl/README.md](vrl/README.md) |
| Custom modules | [lang.md](lang.md) |
| DNS resolution checks | [resolver.md](resolver.md) |
| TLS certificate monitoring | [x509.md](x509.md) |
| Cluster replication | [cluster.md](cluster.md) |
| Service discovery | [service-discovery.md](service-discovery.md) |
| HTTP API | [api.md](api.md) |
| Blackbox walkthrough (on-demand and scheduled) | [blackbox.md](blackbox.md) |
| Blackbox probe modules | [probe.md](probe.md) |
| Puppeteer / browser checks | [puppeteer.md](puppeteer.md), [chromecdp.md](chromecdp.md) |
| Kubernetes operator | [kubernetes-operator.md](kubernetes-operator.md) |
| Thread pools | [threaded-loop.md](threaded-loop.md) |
| Developer logging (`glog` / `carglog`) | [logging.md](logging.md) |

### Top-level configuration contexts

These blocks can appear in `/etc/alligator.conf` (plain) or JSON configuration:

| Context | Purpose |
|---------|---------|
| `entrypoint` | Listen addresses, handlers, scrape/export endpoints |
| `aggregate` | Poll external targets and run parsers |
| `system` | Collect host and container metrics |
| `bpf` | eBPF kprobe/uprobe and built-in probes as Prometheus metrics (not flamegraphs); see [bpf.md](bpf.md) |
| `query` | Run PromQL or SQL on a schedule |
| `action` | Export metrics or run commands |
| `scheduler` | Trigger actions on an interval |
| `resolver` | DNS servers for blackbox/resolver checks |
| `namespace` | Declare metric namespace prefixes |
| `grok` | Register grok pattern sets |
| `mtail` | Register mtail programs |
| `vrl` | Register avrl programs (`dns_lookup` / `reverse_dns`, negative DNS cache) |
| `otlp_traces` | OTLP `/v1/traces` policy: forward, RED metrics, error logs; see [metric-receive.md](metric-receive.md) |
| `lang` | Load external language modules |
| `probe` | Prometheus-style probe modules (`GET /probe`); see [probe.md](probe.md) |
| `x509` | Monitor certificate files |
| `cluster` / `instance` | Cluster membership |
| `puppeteer` | Headless browser automation (Node.js Puppeteer) |
| `chromecdp` | Browser metrics via Chrome DevTools Protocol (no Node.js) |
| `threaded_loop` | Named worker thread pools |
| `enrichment_table` | CSV / MaxMind lookup tables for VRL; see [vrl/README.md](vrl/README.md) |
| `persistence` | Save metrics to disk between restarts |
| `modules` | Map names to `.so` paths for parsers and `lang so` |

### Global directives

These appear outside context blocks (plain config) or as top-level JSON keys:

| Directive | Purpose |
|-----------|---------|
| `log_level`, `log_dest`, `log_channel`, `log_form`, `log_time`, `log_time_format` | Logging defaults and named channels |
| `ttl` | Global metric TTL (seconds) |
| `percentile_buffer_min` | Floor for quantile ring size (default 0). Lets `quantiles 0.9` keep label `0.9` while using e.g. 1000 slots; does not shrink finer digit-derived sizes (`0.9000` → 10000). Also accepted per `mapping` (unset → this global) |
| `percentile_calc_every` | Heapsort at most every N inserts into a percentile buffer (0/unset = every insert). Collect ring is snapshotted to a sort buffer before sorting. Also accepted per `mapping` (unset → this global). Ignored when `quantile_window` is set |
| `quantile_window` | Sliding window in seconds for mapping quantiles (0 = sample-count ring). Also accepted per `mapping` (unset → this global). Effective window is `min(window, ring_size / insert_rate)`. Inserts recalculate at most once a second; the expire sweep refreshes the rest |
| `quantile_window_empty` | `delete` (default) or `zero` when the window has no samples. `delete` removes the `*_quantile` series on the next expire sweep; `zero` keeps emitting 0. Also accepted per `mapping`. Unknown values warn and use `delete` |
| `aggregate_period` | Default scrape interval for `aggregate` targets |
| `system_collect_period` | Host metrics scrape interval |
| `tls_collect_period` | Filesystem `x509` collector interval |
| `query_period` | Internal query evaluation interval |
| `synchronization_period` | Cluster sync interval |
| `workers` | libuv thread pool size (`auto` or integer) |
| `metrictree_hashfunc` | Metric tree hash: `lookup3`, `murmur`, `crc32`, `XXH3` |
| `process_shell` | Shell for process spawner (default `/bin/sh`) |
| `url_scheme_allow` | Schemes a remote configuration source may use. Local file and environment configuration are applied as written. [Details](#url_scheme_allow). |
| `persistence` | `{ directory, period, promql }` — metric persistence directory, flush interval, and optional PromQL selectors |

`promql` is an array of PromQL instant selectors (`"promql": ["metric_name{label=\"x\"}", "other_metric"]`). In plain config repeat `promql` inside the `persistence` block. A selector may be a bare name (`other_metric`), a quoted string, or unquoted with braces (`node_cpu_seconds_total{mode="idle"}`). Absent or empty means every series is written to `metric_dump`. A series is written when it matches any selector. Invalid selectors are skipped; if all of them are invalid, nothing is written.

See [Available units for time data](#available-units-for-time-data-in-configuration-file) for duration syntax.

## url_scheme_allow

A process-wide list of URL schemes that a **remote** configuration source may use. The configuration file and the environment are applied as written. Only those two can change the list: the same key in an HTTP API body, or in JSON from etcd, Consul, or a Kubernetes scrape, is ignored and logged (`url_scheme_allow ignored from remote/API source`).

The directive **replaces** the built-in list. To keep the defaults and add a scheme, repeat every default name and append the extra one.

```
url_scheme_allow http https tcp tls udp dtls icmp kmsg fastcgi postgresql mysql cassandra zookeeper resolver ws wss kafka grpc jmx;
```

```json
"url_scheme_allow": ["http", "https", "tcp", "unix"]
```

Names are matched without regard to case (`EXEC` and `exec` are the same entry). A JSON string is one scheme; a JSON array is the whole list. A token may be a bare name (`http`) or a URL (`http://…`); only the scheme is stored. A value that is neither an array nor a string leaves the current list in place. An empty array allows no schemes.

### Default

| On by default | Off by default |
|---------------|----------------|
| `http` `https` | `exec` |
| `tcp` `tls` `udp` `dtls` `icmp` | `file` |
| `kmsg` `fastcgi` | `unix` |
| `postgresql` `mysql` `cassandra` `zookeeper` | `unixgram` |
| `resolver` `ws` `wss` `kafka` `grpc` `jmx` | |

`grpcs` is a different scheme from `grpc` and stays off until it is listed.

### Where a URL is checked

| Source | What is checked |
|--------|-----------------|
| HTTP API (`/api/v1/`) | `aggregate` `url`; `action` `expr` when it contains `://`; `system.cadvisor` `docker` |
| Consul and etcd configuration | the JSON document, under the same rules as the HTTP API |
| Consul discovery | `alligator_url`, or the URL built as `{alligator_proto}://{host}:{port}{path}` |
| Kubernetes pod annotations | the scrape URL alligator builds, `{proto}://{podIP}:{containerPort}{path}` |
| `GET /probe` | the URL the probe module builds from its scheme and the `target` argument |

A rejected URL is logged and skipped. The API body is `url scheme not allowed`. Look for `not in url_scheme_allow` or `url scheme not allowed` in the log.

These keys are dropped on a remote source before any URL is considered: `url_scheme_allow`, `modules`, `probe`, `lang`, `puppeteer`, `chromecdp`, and the `system` path overrides `sysfs`, `procfs`, `rundir`, `usrdir`, `etcdir`. A probe **module** therefore has to be in the local file; a later `GET /probe` still checks the target URL against this list.

### Unix sockets

The scheme in front of `://` is checked first. When the authority is a Unix socket, `unix` or `unixgram` has to be on the list as well. `http://unix:/var/run/docker.sock:…` is allowed when the list contains both `http` and `unix`.

| URL | List must contain |
|-----|-------------------|
| `http://127.0.0.1/metrics` | `http` |
| `exec:///bin/true` | `exec` |
| `file:///etc/passwd` | `file` |
| `unix:///var/run/docker.sock` | `unix` |
| `unixgram:///tmp/chrony.sock` | `unixgram` |
| `http://unix:/var/run/docker.sock:/containers/json` | `http` and `unix` |
| `https://unix:/var/run/docker.sock:…` | `https` and `unix` |
| `tcp://unix:/var/run/app.sock` | `tcp` and `unix` |
| `tls://unix:/var/run/app.sock` | `tls` and `unix` |
| `udp://unix:/var/run/app.sock` | `udp` and `unix` |
| `dtls://unix:/var/run/app.sock` | `dtls` and `unix` |
| `fastcgi://unix:/run/php.sock` | `fastcgi` and `unix` |

`scheme://unixgram:…` needs that scheme and `unixgram`.

The cadvisor default socket URL is `http://unix:/var/run/docker.sock:/containers/json`. A local file may use it with the built-in list. The same object from the API, etcd, or Consul is rejected until the local list contains both `http` and `unix`.

### Redirects

An absolute `Location` on 301, 302, 307, and 308 is a separate check. It is accepted only for `http://` and `https://`. A `://unix:` or `://unixgram:` transport in that `Location` is rejected, including when `unix` is on this list. A relative `Location` (`/path`) stays on the current host.

### Kubernetes annotations

A pod annotation is not a free-form URL. Alligator builds `{proto}://{podIP}:{containerPort}{path}` and then checks that string against this list.

| Annotation | Rule |
|------------|------|
| `alligator/<port>-proto` | `http` or `https`. `exec` is rejected as soon as the annotation is read. A value that contains `:` or `://` is rejected. |
| `alligator/<port>-path` | Empty, or a path that starts with `/` and contains no `@`. The host stays the pod IP. |
| `alligator/<port>-handler` | Any parser except `kubernetes_endpoint`, `kubernetes_ingress`, and `kubernetes_operator` (those inject an API token). |

With the default list, `http` and `https` pass. See [kubernetes-operator.md](kubernetes-operator.md). The Helm chart leaves `config.entrypoint.api` off, so this list is not reachable from inside the cluster unless the chart is changed.

### Docker socket from a remote source

Name `unix` in the local file, together with every scheme that should stay allowed:

```
url_scheme_allow http https tcp tls udp dtls icmp kmsg fastcgi postgresql mysql cassandra zookeeper resolver ws wss kafka grpc jmx unix;
```

A remote document can then set:

```json
{
  "system": {
    "cadvisor": {
      "docker": "http://unix:/var/run/docker.sock:/containers/json"
    }
  }
}
```

Leaving `http` out of that line removes `http`: the directive replaces the default list.

## Available log levels
- off
- fatal
- error
- warn
- info
- debug
- trace

## Log destinations
```
log_dest <dest>;
```

Destination can be standard streams of a Unix OS, a file, a UDP port, or a TCP socket. For example, this directive can be set as follows:
```
- stdout
- stderr
- file:///var/log/messages
- udp://127.0.0.1:514
- tcp://127.0.0.1:1514
- http://127.0.0.1:9200/alligator-logs/_bulk
- kafka://127.0.0.1:9092/alligator-logs
```

Kafka destinations (`kafka://brokers/topic`) publish logs asynchronously via `librdkafka`. Use them on named `log_channel` entries only; the global `log_dest` default channel is unchanged unless you explicitly configure it.

Broker list format: `host:port` or comma-separated `host1:port1,host2:port2`. Topic name is the URI path.
You can set optional `kafka_key` and `kafka_options` per channel, or pass options in URI query parameters.

Kafka channels are non-blocking. If the internal producer queue is full or the broker is unavailable, log lines are dropped and a throttled diagnostic is written to stderr.

### Log channel shipper metrics

Alligator exports counters (via `system_carg`) for every log channel write:

| Metric | Labels | Meaning |
|--------|--------|---------|
| `alligator_log_channel_sent_total` | `channel`, `kind` | accepted by sink (queued/written) |
| `alligator_log_channel_dropped_total` | `channel`, `kind`, `reason` | intentionally dropped |
| `alligator_log_channel_errors_total` | `channel`, `kind`, `reason` | produce/serialize failure |
| `alligator_log_channel_buffer_bytes` | `channel`, `tier` | bytes in the send spool (`memory` or `disk`) |

`kind`: `raw` (`log_channel_raw`), `out` (transformed `log_channel_out`), `diag` (`carglog` / `glog`).

`reason` examples: `queue_full`, `disconnected`, `busy`, `buffer_full`, `too_large`, `produce`, `serialize`, `oom`.

```promql
rate(alligator_log_channel_dropped_total{kind="out"}[5m])
  /
clamp_min(
  rate(alligator_log_channel_sent_total{kind="out"}[5m])
  + rate(alligator_log_channel_dropped_total{kind="out"}[5m]),
  1e-9)
```

### TCP/HTTP send buffer (`buffer_*`)

TCP and HTTP log destinations use a per-channel temporary send spool so multithreaded entrypoints can enqueue finished lines without blocking on the socket. Producers only copy into the memory window under a mutex. Disk I/O and socket writes run on the send path.

| Option | Default | Meaning |
|--------|---------|---------|
| `buffer_memory` | `8MB` | In-memory window. `0` disables the spool and keeps the legacy one-slot `busy` / `disconnected` drops. |
| `buffer_disk` | unset | Directory for the on-disk spill file `{dir}/{channel}.spool`. When unset, only memory is used. |
| `buffer_disk_size` | `256MB` | Cap for spill + on-disk bytes when `buffer_disk` is set. |
| `buffer_threads` | `1` | Disk worker pool size (process max across channels) and TCP in-flight write pipeline depth (`auto` = CPU count, hard cap 16). HTTP still sends one request at a time. |

Sizes are integer bytes or a `K`/`M`/`G` suffix (1024). While the in-memory window has room and no disk backlog is present, records stay in memory; otherwise they go to an in-memory spill queue and a background worker migrates spill to the disk file. When memory drops below half the cap, the worker refills from disk. Lines drop with `buffer_full` only after every enabled tier is full; a single record larger than both caps is `too_large`.

While a live TCP/HTTP sink is reconnecting, lines stay in the spool (`sent`). `disconnected` is only for a missing or closing sink. The spool file is not `fsync`'d per record; it is resumed on the next open of the same channel name and removed when the channel is freed.

```
log_channel {
    name es;
    dest http://127.0.0.1:9200/alligator-logs/_bulk;
    buffer_memory 8MB;
    buffer_disk /var/lib/alligator/logspool;
    buffer_disk_size 256MB;
    buffer_threads 2;
}
```

TCP log destinations connect asynchronously via libuv. With `buffer_memory 0`, if the remote side is not connected or a write is already in progress, log lines are dropped (`reason=disconnected|busy`). Reconnection is retried in the background every few seconds.

When both URI query parameters and `kafka_options` are present, `kafka_options` values take precedence.

Recommended formats for Kafka consumers: `log_format json` or `log_format elastic`.

```json
{
  "log_channel": [
    {
      "name": "kafka-aggregate",
      "dest": "kafka://127.0.0.1:9092/alligator-aggregate-logs?key=aggregate",
      "kafka_options": {
        "acks": "all",
        "compression.type": "lz4",
        "linger.ms": 20
      },
      "log_format": "json",
      "log_time": true
    }
  ],
  "aggregate": [
    {
      "url": "tcp://127.0.0.1:9100",
      "handler": "prometheus",
      "log_channel": "kafka-aggregate"
    }
  ]
}
```

TCP log destinations connect asynchronously via libuv. If the remote side is not connected or a write is already in progress, log lines are dropped. Reconnection is retried in the background every few seconds.

HTTP destinations (`http://host:port/path` or `https://host:port/path`) POST logs to Elasticsearch-compatible endpoints using the bulk NDJSON protocol (`Content-Type: application/x-ndjson`). HTTP(S) channels default to `log_format elastic`. Bulk actions use `create` (not `index`) so OpenSearch/ES **data streams** accept writes; plain indices without an explicit `_id` work the same.

Optional **client TLS** for `https://` log destinations (Elasticsearch/OpenSearch mTLS). Paths are PEM files. Plain `http://` ignores these fields.

- `tls_certificate` / `tls_key` — client certificate and private key (mTLS). Set both. A certificate without a key, a key without a certificate, or an empty path is logged at configure time and the channel is not installed. A previous channel with the same name is left in place.
- `tls_ca` — optional CA bundle used when verifying the server certificate. A CA with no client certificate is valid.
- `tls_verify` — `on` checks the server certificate. For `https://`, verification defaults to **on** (OpenSSL default CA paths when `tls_ca` is unset). Setting `tls_ca` also implies verify on when `tls_verify` is omitted. Explicit `off` disables verification (not recommended for production). The client certificate is still presented when both files are set, including when verification is off.

For Logstash TCP inputs with a JSON codec, use `tcp://` with `log_format elastic` — each log line is a JSON document terminated by newline.

`log_format json` writes one JSON object per line with `message`, `key` (from context `carg->key`), and `date` (channel timestamp). Works with any destination: stdout, file, UDP, TCP.

Optional per-channel fields for remote logging:

- `log_format` — `plain` (default for TCP/stdout/file), `json`, or `elastic` / `elasticsearch` / `ecs`
- `log_index` — Elasticsearch index name template, strftime-compatible (default `alligator-%Y.%m.%d`)
- `kafka_key` — partition key for Kafka destination
- `kafka_options` — object with `librdkafka` producer options (`name: value`)
  - JSON config: `"kafka_options": {"acks":"all","linger.ms":20}`
  - Plain config: repeat `kafka_options key:value;` inside `log_channel { ... }`
- `tls_certificate` / `tls_key` / `tls_ca` / `tls_verify` — HTTPS client TLS (see above)

```json
{
  "log_channel": [
    {
      "name": "elk-http",
      "dest": "http://127.0.0.1:9200/alligator-logs/_bulk",
      "log_index": "alligator-%Y.%m.%d"
    },
    {
      "name": "elk-mtls",
      "dest": "https://es.example:9200/_bulk",
      "tls_certificate": "/etc/alligator/tls/client.crt",
      "tls_key": "/etc/alligator/tls/client.key",
      "tls_ca": "/etc/alligator/tls/ca.crt",
      "tls_verify": "on",
      "log_index": "alligator-%Y.%m.%d"
    },
    {
      "name": "logstash-tcp",
      "dest": "tcp://127.0.0.1:5044",
      "log_format": "elastic"
    },
    {
      "name": "json-file",
      "dest": "file:///var/log/alligator.json.log",
      "log_format": "json",
      "log_time": true
    }
  ]
}
```

## Log channels

Named log channels route context logs to different destinations. Global `log_dest` remains the default channel.

```json
{
  "log_dest": "stdout",
  "log_channel": [
    {"name": "aggregate", "dest": "file:///var/log/alligator-aggregate.log"},
    {"name": "system", "dest": "udp://127.0.0.1:514", "log_time": true}
  ],
  "aggregate": [
    {
      "url": "tcp://127.0.0.1:9100",
      "handler": "prometheus",
      "log_channel": "aggregate"
    }
  ]
}
```

Each channel accepts the same destination values as `log_dest`. Optional per-channel fields: `log_form`, `log_time`, `log_time_format`.

Context logs written via `carglog` are prefixed with `[context_key]` or `[channel_name/context_key]` when a named channel is used.

### Raw stream passthrough (`log_channel_raw`)

On **entrypoint** and **aggregate** contexts that read user data from **files, kmsg, or sockets** (`file://`, `kmsg://`, `tcp://`, `udp://`, `unix://`, `unixgram://`, `tls://`), `log_channel_raw` forwards incoming payload to a named channel **line by line** (split on `\n`; a trailing `\r` is stripped). Bytes that do not end with a newline are buffered until the next read. The **message body is not rewritten** (no `carglog`-style `[channel/key]` prefix); channel settings only add an outer envelope:

- `log_format plain` + `log_time off` — each line sent as a separate write (payload without the newline)
- `log_format plain` + `log_time on` — channel timestamp prefix, then one line per write
- `log_format json` — one JSON object per line with `message` (payload), optional `key`, and `date`
- `log_format elastic` — ECS-style document per line with `@timestamp`, `message`, and metadata (HTTP destinations use bulk NDJSON)

Use it as an extra sink alongside grok/mtail metric parsing, or with `handler log` for log shipping without metrics.

`log_channel` (diagnostic logs via `carglog`) and `log_channel_raw` (incoming user payload) are independent.

**Multi-sink:** `log_channel_raw` and `log_channel_out` accept one or more channel names.
JSON/YAML: a string or an array of strings. Plain: comma-separated values and/or
repeated keys. Each complete line/event is written to every resolved sink independently
(best-effort fan-out; one failure does not stop the others). Unknown names are warned
and skipped (no fallback to the default stdout channel). Diagnostic `log_channel` /
`log_dest` remain single-destination.

```conf
entrypoint {
    handler log;
    tcp 1514;
    log_channel_raw kafka-raw,file-raw;
}
```

```json
"log_channel_raw": ["kafka-raw", "file-raw"]
```

### Transformed log sink (`log_channel_out`)

After **VRL / grok / amtail** remap, alligator can ship **transformed** events to one or
more named channels. This is separate from `log_channel_raw` (passthrough of input bytes).

| Option | Payload |
|--------|---------|
| `log_channel_raw` | original stream, physical lines |
| `log_channel_out` | remapped events (explicit operator per engine) |

**VRL (Alligator extension, not Vector VRL):** only explicit `.log` / `.logs`.
Flat objects are written as flat JSON documents; strings use the same wrapping as
`log_channel_write_raw`. Metrics via `.metrics` can run on the same record.

```conf
log_channel {
    name pg-json;
    dest kafka://127.0.0.1:9092/pg-parsed;
    log_format json;
}

aggregate {
    vrl "file:///var/log/postgresql.csv" name=postgresql_csv
        log_channel_out=pg-json
        start_pattern='^\d{4}-\d{2}-\d{2}'
        condition_pattern='^\s'
        multiline_mode=continue_through;
}
```

Both sinks may be set at once (raw audit + structured). Prefer one for most cases.

**amtail:** call `emit_log("...")` or `emit_log($capture)` inside the script (Alligator extension).
No call → no log to `log_channel_out` (metrics still work).

**grok:** on successful match, if `log_channel_out` is set, emit one flat JSON document
with named captures plus `message` (the matched line). Metrics are unchanged, except
`type none`, which emits the document and no series.

`handler log` only supports passthrough via `log_channel_raw`. For rewritten fields you need
`handler grok` (or `mtail` / `vrl`) together with `log_channel_out`.

#### Example: rewrite syslog headers and ship to OpenSearch / Elasticsearch

Receive RFC5424-style syslog over UDP, parse PRI / timestamp / host / program / pid / message,
and POST ECS-style bulk documents to an OpenSearch-compatible `_bulk` endpoint.
HTTP Basic credentials may be embedded in the channel `dest` URL (`http://user:pass@host/...`).
Bulk actions use `create` (compatible with data streams and plain indices without `_id`).

Input line example:

```text
<6>2026-09-09T19:03:15+03:00 app01.prod.example.com inventoryd[830815]: : stock sync failed sku=42
```

```conf
grok_patterns /etc/grok-patterns/patterns.conf;

grok {
    key app_syslog;
    name app_syslog;
    match '^<%{NONNEGINT:syslog_pri}>%{TIMESTAMP_ISO8601:syslog_ts} %{SYSLOGHOST:host} %{PROG:process_name}(?:\[%{POSINT:process_pid}\])?:\s*(?::\s*)?%{GREEDYDATA:message}$';
}

log_channel {
    name app-syslog-os;
    dest "http://writer:secret@logs.example.com:9200/app-logs/_bulk";
    log_format elastic;
    log_index "app-logs-%Y.%m";
}

entrypoint {
    handler grok;
    grok app_syslog;
    allow 127.0.0.1;
    udp 127.0.0.1:1514;
    log_channel_out app-syslog-os;
}
```

JSON equivalent:

```json
{
  "grok_patterns": ["/etc/grok-patterns/patterns.conf"],
  "grok": [
    {
      "key": "app_syslog",
      "name": "app_syslog",
      "match": "^<%{NONNEGINT:syslog_pri}>%{TIMESTAMP_ISO8601:syslog_ts} %{SYSLOGHOST:host} %{PROG:process_name}(?:\\[%{POSINT:process_pid}\\])?:\\s*(?::\\s*)?%{GREEDYDATA:message}$"
    }
  ],
  "log_channel": [
    {
      "name": "app-syslog-os",
      "dest": "http://writer:secret@logs.example.com:9200/app-logs/_bulk",
      "log_format": "elastic",
      "log_index": "app-logs-%Y.%m"
    }
  ],
  "entrypoint": [
    {
      "handler": "grok",
      "grok": "app_syslog",
      "allow": ["127.0.0.1"],
      "udp": ["127.0.0.1:1514"],
      "log_channel_out": "app-syslog-os"
    }
  ]
}
```

On a match, the shipped document includes captures such as `syslog_pri`, `syslog_ts`, `host`,
`process_name`, `process_pid`, and `message`, plus `@timestamp` / channel metadata from
`log_format elastic`.

Verify:

```bash
printf '%s\n' '<6>2026-09-09T19:03:15+03:00 app01.prod.example.com inventoryd[830815]: : stock sync failed sku=42' \
  | nc -u -w1 127.0.0.1 1514
curl -s localhost:1111/conf | jq '.log_channel, (.entrypoint[] | select(.key|test("1514")))'
curl -s localhost:1111/metrics | grep 'alligator_log_channel_.*kind="out"'
```

`alligator_log_channel_sent_total{kind="out",channel="app-syslog-os"}` should increase.
If it stays at zero, the grok `match` did not hit the line (raw passthrough would still work
with `handler log` + `log_channel_raw`, but without field extraction).

```json
{
  "log_channel": [
    {
      "name": "kafka-raw",
      "dest": "kafka://127.0.0.1:9092/alligator-raw-logs",
      "kafka_key": "syslog",
      "log_format": "json",
      "log_time": true
    }
  ],
  "entrypoint": [
    {
      "handler": "log",
      "tcp": "1514",
      "log_channel_raw": "kafka-raw"
    }
  ],
  "aggregate": [
    {
      "url": "file:///var/log/app.log",
      "handler": "log",
      "log_channel_raw": "kafka-raw"
    }
  ]
}
```

Plain config (log-only forwarding):

```conf
entrypoint {
    handler log;
    tcp 1514;
    log_channel_raw kafka-raw;
}

aggregate {
    log "file:///var/log/app.log" log_channel_raw=kafka-raw;
}
```

With metrics parsing (grok/mtail) on the same stream:

```json
  "entrypoint": [
    {
      "handler": "grok",
      "grok": "syslog",
      "tcp": "1514",
      "log_channel_raw": "kafka-raw"
    }
  ],
  "aggregate": [
    {
      "url": "file:///var/log/app.log",
      "handler": "mtail",
      "mtail": "app.mtail",
      "log_channel_raw": "kafka-raw"
    }
  ]
```

Plain:

```conf
entrypoint {
    handler grok;
    grok syslog;
    tcp 1514;
    log_channel_raw kafka-raw;
}

aggregate {
    mtail "file:///var/log/app.log" handler=mtail mtail=app.mtail log_channel_raw=kafka-raw;
}
```

On aggregate URL lines use `log_channel_raw=name`; inside `entrypoint` blocks use `log_channel_raw name;`.

### Plain configuration: per-context log files

Define one channel per context, each writing to its own file under `/var/log/`, then reference the channel from that context:

```conf
# Global fallback log (startup, config parser, uncategorized messages)
log_level info;
log_dest file:///var/log/alligator.log;
log_time on;

# Channel definitions (one file per area)
log_channel {
    name aggregate;
    dest file:///var/log/alligator-aggregate.log;
    log_time on;
}

log_channel {
    name system;
    dest file:///var/log/alligator-system.log;
    log_time on;
}

log_channel {
    name entrypoint;
    dest file:///var/log/alligator-entrypoint.log;
    log_time on;
}

log_channel {
    name action;
    dest file:///var/log/alligator-action.log;
    log_time on;
}

log_channel {
    name remote-tcp;
    dest tcp://127.0.0.1:1514;
    log_time on;
}

log_channel {
    name elk;
    dest http://127.0.0.1:9200/alligator-logs/_bulk;
    log_index alligator-%Y.%m.%d;
    log_time on;
}

log_channel {
    name elk-mtls;
    dest https://es.example:9200/_bulk;
    tls_certificate /etc/alligator/tls/client.crt;
    tls_key /etc/alligator/tls/client.key;
    tls_ca /etc/alligator/tls/ca.crt;
    tls_verify on;
    log_index alligator-%Y.%m.%d;
    log_time on;
}

log_channel {
    name json-log;
    dest file:///var/log/alligator.json.log;
    log_format json;
    log_time on;
}

log_channel {
    name kafka-aggregate;
    dest kafka://127.0.0.1:9092/alligator-aggregate-logs;
    kafka_key aggregate;
    kafka_options acks:all;
    kafka_options compression.type:lz4;
    kafka_options linger.ms:20;
    log_format json;
    log_time on;
}

# --- contexts: pick channel + verbosity ---

system {
    base;
    network;
    log_level debug;
    log_channel system;
}

entrypoint {
    log_level debug;
    log_channel entrypoint;
    tcp 9100;
    handler prometheus;
}

aggregate {
    prometheus "http://127.0.0.1:9100/metrics" log_level=debug log_channel=aggregate;
    redis "tcp://localhost:6379" log_level=info log_channel=aggregate;
}

action {
    name export-metrics;
    serializer prometheus;
    expr http://127.0.0.1:9100/metrics;
    log_level trace;
    log_channel action;
}
```

`dest` and `log_dest` are equivalent inside a `log_channel` block. On aggregate URL lines use `log_channel=name` and `log_channel_raw=name`; inside `system`, `entrypoint`, `action` blocks use `log_channel name;` and `log_channel_raw name;`.

Query and other contexts that log via global `glog()` still use `log_dest` (the default channel).

## Available units for time data in configuration file:
- `ms` — milliseconds
- `s` — seconds (bare numbers in a string are also seconds)
- `m` — minutes
- `h` — hours
- `d` — days
- `w` — weeks

Examples: `timeout 5s;`, `period 1m;`, `dns_timeout 2s;`, `"ttl": "1h"`.
JSON integers for millisecond fields are raw milliseconds (`2000` == `"2000ms"`).
See also [vrl/README.md](vrl/README.md) for VRL DNS duration options.
## Comments in plain config
The plain configuration parser supports both single-line and multiline comments:
- `# comment text` for single-line comments.
- `/* comment text */` for multiline comments.


## /etc/alligator.conf
Below is an example of the structure of a configuration file for Alligator:
```
log_level <level>;
ttl <time>;

entrypoint {
    <options>;
}

resolver {
    <server1>;
    <server2>;
    ...
    <serverN>;
}

system {
    <option1>;
    <option2>;
    ...
    <optionN> [<param1>] ... [<paramN>];
}

bpf {
    <probe or kprobe or uprobe>;
}

aggregate {
    <option1>;
    <option2>;
    ...
    <optionN>;
}

query {
    <query1 options>;
}

query {
    <query2 options>;
}

action {
    <action1 options>;
}

action {
    <action2 options>;
}

scheduler {
    <scheduler1 options>;
}

scheduler {
    <scheduler2 options>;
}

x509 {
    <certificate options>;
}

x509 {
    <certificate options>;
}

puppeteer {
    <puppeteer options>;
}
```

# Support environment variables
`__` is a nesting separator of contexts
Example:
```
export ALLIGATOR__ENTRYPOINT0__TCP0=1111
export ALLIGATOR__ENTRYPOINT0__TCP1=1112
export ALLIGATOR__TTL=1200
export ALLIGATOR__LOG_LEVEL=0
export ALLIGATOR__AGGREGATE0__HANDLER=tcp
export ALLIGATOR__AGGREGATE0__URL="tcp://google.com:80"
```
converts to configuration:
```
{
  "entrypoint": [
    {
      "tcp": [
        "1111",
        "1112"
      ]
    }
  ],
  "ttl": "1200",
  "log_level": "0",
  "aggregate": [
    {
      "handler": "tcp",
      "url": "tcp://google.com:80"
    }
  ]
}
```

